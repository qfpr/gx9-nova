/*
 * GX9 Platform Adapter for REAL NOVA-CN (nova-zh-cn) — Phase 1 + Phase 2
 *
 * Phase 1:
 *   - Real GX9 camera telemetry in NOVA status bar (Mode, Shutter, Aperture, EV, ISO, RTC Clock)
 *   - Real SD card persistence for A:\NOVA.CFG (p_file_write -> GX9 native FS_WRITE)
 *   - Real touchscreen / mouse control via 0x1ED18000 mailbox (menu_touch press/move/release)
 *
 * Phase 2:
 *   - A:\NOVALUTS.BIN preloaded into RAM @ 0x1EF00000 (87 film LUTs for 3D shelf + Live LUT)
 *   - Active NOVA color engine (9x9x9 YCbCr 3D LUT + WB + Saturation + Tone Curve + Grain)
 *     published to 0x1ED10000 mailbox -> live GX9 RAW ISP (Live View + Shutter JPEG capture!)
 *
 * Memory Map (completely unused GX9 DDR):
 *   0x1E000000 .. 0x1E1FFFFF (2 MiB) : GX9LDR.BIN (code + rodata + data + BSS)
 *   0x1E200000 .. 0x1E3FFFFF (2 MiB) : p_lease() dynamic heap (canister textures)
 *   0x1E400000 .. 0x1E5FFFFF (2 MiB) : A:\NOVAZH.BIN RAM cache (loaded once from SD)
 *   0x1E600000 .. 0x1E983FFF (3.5M)  : NOVA OSD Double-Buffer 0 (1280x720x4)
 *   0x1E984000 .. 0x1ED07FFF (3.5M)  : NOVA OSD Double-Buffer 1 (1280x720x4)
 *   0x1ED10000 .. 0x1ED10FFF (4 KiB) : NOVA -> GX9 ISP Color Mailbox ("NLUT")
 *   0x1ED18000 .. 0x1ED180FF (256 B) : GX9 -> NOVA Touch & RTC Mailbox ("NTCH")
 *   0x1ED20000 .. 0x1EEB4FFF (1.58M) : Closed-menu transparent HUD overlay (864x480x4)
 *   0x1EF00000 .. 0x1EF7FFFF (512K)  : A:\NOVALUTS.BIN RAM cache (loaded once from SD)
 *   0x1EF80000 .. 0x1EFFFFFF (512K)  : Generic SD p_fopen() stream buffer
 */
#include <stdint.h>
#include <stddef.h>
#include "plat.h"
#include "menu.h"
#include "feat.h"
#include "gfx.h"
#include "can.h"
#include "ui.h"
#include "boot.h"
#include "i18n.h"
#include "hud.h"
#include "lut3d.h"
#include "wifi_guard_shared.h"
#include "wifi_guard_blob.h"

void pages_init(void);
void pages_lang_names(void);
void cn_init(void);
void cn_tick(void);
int  cn_active(void);
int  feat_hw_table(u8 *dst);
void feat_ip_edit(u8 *image, u32 type);

void nova_init(void);
void nova_tick(uint32_t *key_status);

/* Header at offset 0 of GX9LDR.BIN (0x1E000000) */
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t init_addr;
    uint32_t tick_addr;
} nova_header_t;

__attribute__((section(".nova_header"), used))
const nova_header_t g_nova_header = {
    .magic     = 0x41564F4Eu,
    .version   = 0x00020100u, /* v0.2.1: Real nova-zh-cn + Phase 1 & 2 */
    .init_addr = (uint32_t)nova_init,
    .tick_addr = (uint32_t)nova_tick,
};

/* ---- GX9 V1.5 hardware/firmware addresses ---- */
#define GX9_OSD_FRONT_PTR   (*(volatile uint32_t *)0x05F8D89Cu)
#define GX9_OSD_STRIDE      1280u
#define GX9_OSD_W           864u
#define GX9_OSD_H           480u
#define GX9_XOFF            ((GX9_OSD_W - SCR_W) / 2u) /* 72 px -> centered 720x480 */

#define GX9_MODE            (*(volatile uint8_t  *)0x0613810Cu)
#define GX9_EV_RAW          (*(volatile uint8_t  *)0x0613B76Fu) /* 0..30, 15 = 0 EV */
#define GX9_WB_AB           (*(volatile int16_t  *)0x06138120u) /* -9..+9 */
#define GX9_WB_GM           (*(volatile int16_t  *)0x06138122u) /* -9..+9 */
#define GX9_PHOTO_STYLE     (*(volatile uint8_t  *)0x06138152u)
#define GX9_AV_CUR          (*(volatile int16_t  *)0x061381FAu) /* APEX Av * 256 */
#define GX9_TV_CUR          (*(volatile int16_t  *)0x06138200u) /* APEX Tv * 256 */
#define GX9_CUR_ISO         (*(volatile uint32_t *)0x06138210u)
#define GX9_ZEBRA_MODE      (*(volatile uint32_t *)0x05EC419Cu)
#define GX9_KEY_FN          0x00004000u   /* ch4 slot3 ('F' key) */

/* Shared RAM Mailboxes with QEMU host (vcam/pvc02v_raw_isp.inc & pvc02v_input_ext.inc).
 * On real GX9 silicon (where 0x11518000 != "NTCH"), 0x01510000..0x030FFFFF belongs to
 * running Core-3 Linux daemons; redirect both mailboxes to local .bss so real hardware
 * performs ZERO writes to 0x11510000..0x11518060 while QEMU remains 100% identical! */
#define NOVA_QEMU_ISP_MBOX_PA 0x11510000u
#define NOVA_ISP_MAGIC        0x54554C4Eu   /* "NLUT" */

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint8_t  active;
    uint8_t  lut_on;
    uint8_t  wb_on;
    uint8_t  sat_on;
    uint8_t  tone_on;
    uint8_t  grain;
    uint8_t  pad[2];
    int16_t  wb_r;
    int16_t  wb_g;
    int16_t  wb_b;
    int16_t  sat_pct;
    uint8_t  tone_rec[42];
    uint8_t  pad2[2];
    uint8_t  lut9[2187];
    uint8_t  pad3;
    uint8_t  mix_on;
    uint8_t  lmonod;
    uint8_t  ecm_on;
    int8_t   mix_sat[8];
    int8_t   mix_hue[8];
    uint16_t ae_iso_lo;
    uint16_t ae_iso_hi;
    uint8_t  ae_minss;
    int8_t   ae_expo_ofs;
    uint8_t  pad4[2];
} nova_isp_mbox_t;

#define NOVA_QEMU_IO_MBOX_PA  0x11518000u
#define NOVA_IO_MAGIC         0x4843544Eu   /* "NTCH" */

typedef struct {
    uint32_t magic;
    uint32_t tp_seq;
    uint16_t tp_x;
    uint16_t tp_y;
    uint8_t  tp_down;
    uint8_t  rtc_hour;
    uint8_t  rtc_min;
    uint8_t  pad0;
    uint32_t nova_owns_touch;
    uint32_t nova_osd_pa;     /* 0 = stock OSD; NOVA_FB0_PA/FB1_PA = race-free NOVA menu */
    uint32_t nova_hud_pa;     /* 0 = no HUD; NOVA_HUD_PA = 864x480 RGBA overlay when menu closed */
    uint32_t nova_hud_seq;    /* incremented when NOVA_HUD_PA content updates */
    uint8_t  night_mode;      /* 0 = off, 1..5 = red night-vision brightness level */
    uint8_t  night_luma;      /* 0 = R channel, 1 = luminance-mapped red */
    uint8_t  pad1[2];
    uint32_t shutter_count;   /* live shutter count maintained by QEMU host */
    uint32_t dbg_slots[24];   /* covers +40u..+132u debug telemetry slots safely in .bss */
} nova_io_mbox_t;

static volatile nova_isp_mbox_t g_hw_isp_mbox __attribute__((aligned(16)));
static volatile nova_io_mbox_t  g_hw_io_mbox  __attribute__((aligned(16)));
static uint8_t                  g_qemu_host_mode = 2u; /* 2=unprobed, 1=QEMU, 0=real GX9 HW */

static inline uint8_t gx9_is_qemu_host(void)
{
    uint8_t m = g_qemu_host_mode;
    if (__builtin_expect(m == 2u, 0)) {
        m = (*(volatile const uint32_t *)NOVA_QEMU_IO_MBOX_PA == NOVA_IO_MAGIC) ? 1u : 0u;
        g_qemu_host_mode = m;
    }
    return m;
}

#define NOVA_ISP_MBOX_PA (gx9_is_qemu_host() ? (uintptr_t)NOVA_QEMU_ISP_MBOX_PA : (uintptr_t)&g_hw_isp_mbox)
#define NOVA_IO_MBOX_PA  (gx9_is_qemu_host() ? (uintptr_t)NOVA_QEMU_IO_MBOX_PA  : (uintptr_t)&g_hw_io_mbox)

/* Native GX9 V1.5 program.bin SD file I/O functions (Thumb bit0=1) */
typedef int (*fs_parse_path_fn)(const char *path, uint32_t *drive_id,
                                const char **rel_path, uint32_t *flags);
typedef int (*fs_open_fn)(uint32_t drive_id, uint32_t *fd_out,
                          const char *rel_path, uint32_t mode,
                          uint32_t flags, uint32_t zero);
typedef int (*fs_stat_fn)(uint32_t fd, uint32_t *stat_buf);
typedef int (*fs_read_fn)(uint32_t fd, void *buf, uint32_t len,
                          uint32_t *read_out, uint32_t z1, uint32_t z2);
typedef int (*fs_write_fn)(uint32_t fd, const void *buf, uint32_t len,
                           uint32_t *written_out, uint32_t z1, uint32_t z2);
typedef int (*fs_close_fn)(uint32_t fd, uint32_t zero);

#define FS_PARSE_PATH ((fs_parse_path_fn)0x040EBB49u)
#define FS_OPEN       ((fs_open_fn)0x04178701u)
#define FS_STAT       ((fs_stat_fn)0x0417988Bu)
#define FS_READ       ((fs_read_fn)0x04178929u)
#define FS_WRITE      ((fs_write_fn)0x041789EBu)
#define FS_CLOSE      ((fs_close_fn)0x04178837u)

/* ---- Freestanding libc / EABI helpers ---- */
void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n >= 4 && (((uintptr_t)d | (uintptr_t)s) & 3u) == 0u) {
        *(uint32_t *)d = *(const uint32_t *)s;
        d += 4; s += 4; n -= 4;
    }
    while (n--) *d++ = *s++;
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    uint8_t b = (uint8_t)c;
    uint32_t w = (uint32_t)b | ((uint32_t)b << 8) | ((uint32_t)b << 16) | ((uint32_t)b << 24);
    while (n >= 4 && ((uintptr_t)d & 3u) == 0u) {
        *(uint32_t *)d = w;
        d += 4; n -= 4;
    }
    while (n--) *d++ = b;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n; s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *p = (const uint8_t *)a, *q = (const uint8_t *)b;
    while (n--) {
        if (*p != *q) return (int)*p - (int)*q;
        p++; q++;
    }
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n ? ((int)(uint8_t)*a - (int)(uint8_t)*b) : 0;
}

char *strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++) != 0) {}
    return r;
}

char *strncpy(char *d, const char *s, size_t n)
{
    char *r = d;
    while (n && *s) { *d++ = *s++; n--; }
    while (n--) *d++ = '\0';
    return r;
}

static int str_contains_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return 0;
    for (; *hay; hay++) {
        const char *a = hay, *b = needle;
        while (*a && *b) {
            char ca = *a, cb = *b;
            if (ca >= 'a' && ca <= 'z') ca -= 32;
            if (cb >= 'a' && cb <= 'z') cb -= 32;
            if (ca != cb) break;
            a++; b++;
        }
        if (!*b) return 1;
    }
    return 0;
}

int printf(const char *fmt, ...) { (void)fmt; return 0; }
int snprintf(char *buf, size_t n, const char *fmt, ...)
{
    if (!buf || n == 0) return 0;
    size_t i = 0;
    while (fmt[i] && i + 1 < n) { buf[i] = fmt[i]; i++; }
    buf[i] = '\0';
    return (int)i;
}

void __aeabi_memcpy(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memcpy4(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memcpy8(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memset(void *d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memset4(void *d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memset8(void *d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memclr(void *d, size_t n) { memset(d, 0, n); }
void __aeabi_memclr4(void *d, size_t n) { memset(d, 0, n); }
void __aeabi_memclr8(void *d, size_t n) { memset(d, 0, n); }
void __aeabi_memmove(void *d, const void *s, size_t n) { memmove(d, s, n); }
void __aeabi_memmove4(void *d, const void *s, size_t n) { memmove(d, s, n); }

/* ---- plat.h memory / ticks / SD file I/O ---- */
void *p_memcpy(void *d, const void *s, u32 n) { return memcpy(d, s, n); }
void *p_memset(void *d, int c, u32 n) { return memset(d, c, n); }

static uint32_t g_now_ms = 1000u;
u32 p_ticks(void) { return g_now_ms; }

/* Bump/reset allocator in 0x0AD00000..0x0AEFFFFF (2 MiB cached High DDR, 100% outside Core-3!) */
#define LEASE_BASE 0x0AD00000u
#define LEASE_SIZE 0x00200000u
static uint32_t g_lease_off = 0;
static int g_lease_cnt = 0;

void *p_lease(u32 size)
{
    size = (size + 63u) & ~63u;
    if (g_lease_off + size > LEASE_SIZE) return (void *)0;
    void *p = (void *)(LEASE_BASE + g_lease_off);
    g_lease_off += size;
    g_lease_cnt++;
    return p;
}

void p_unlease(void *p)
{
    (void)p;
    if (g_lease_cnt > 0) g_lease_cnt--;
    if (g_lease_cnt == 0) g_lease_off = 0;
}

/* Normalize "a:\..." -> "A:\..." for GX9 FS_PARSE_PATH */
static void norm_path(char *out, const char *in, int max)
{
    int i = 0;
    while (in[i] && i < max - 1) {
        char c = in[i];
        if (i == 0 && c == 'a') c = 'A';
        out[i++] = c;
    }
    out[i] = '\0';
}

int p_file_read(const char *path, void *dst, u32 max)
{
    char npath[64];
    norm_path(npath, path, (int)sizeof(npath));
    uint32_t drive_id = 0, flags = 0, fd = 0, nread = 0;
    const char *rel = 0;
    uint32_t st[4] = { 0, 0, 0, 0 };
    if (FS_PARSE_PATH(npath, &drive_id, &rel, &flags) != 0) return -1;
    if (FS_OPEN(drive_id, &fd, rel, 0u, 2u, 0u) != 0) return -1;
    if (FS_STAT(fd, st) != 0) { FS_CLOSE(fd, 0u); return -1; }
    uint32_t sz = st[0];
    if (sz > max) sz = max;
    extern void dcache_clean_inval_range_pub(uint32_t start, uint32_t size);
    dcache_clean_inval_range_pub((uint32_t)(uintptr_t)dst, sz);
    int rc = FS_READ(fd, dst, sz, &nread, 0u, 0u);
    dcache_clean_inval_range_pub((uint32_t)(uintptr_t)dst, sz);
    FS_CLOSE(fd, 0u);
    if (rc != 0 && rc != 0xA006 && rc != 0xA407) return -1;
    return (int)nread;
}

int p_file_write(const char *path, const void *src, u32 len)
{
    char npath[64];
    norm_path(npath, path, (int)sizeof(npath));
    uint32_t drive_id = 0, flags = 0, fd = 0, nw = 0;
    const char *rel = 0;
    if (FS_PARSE_PATH(npath, &drive_id, &rel, &flags) != 0) return -1;
    /* mode=1, flags=1 matches 0x04c6939a (O_WRONLY | O_CREAT | O_TRUNC) */
    if (FS_OPEN(drive_id, &fd, rel, 1u, 1u, 0u) != 0) return -1;
    extern void dcache_clean_inval_range_pub(uint32_t start, uint32_t size);
    dcache_clean_inval_range_pub((uint32_t)(uintptr_t)src, len);
    int rc = FS_WRITE(fd, src, len, &nw, 0u, 0u);
    FS_CLOSE(fd, 0u);
    if (rc != 0 || nw != len) return -1;
    return (int)nw;
}

int p_file_remove(const char *path)
{
    /* Truncate file to 0 bytes (NOVA treats 0-byte NOVA.CFG identically to deleted) */
    char npath[64];
    norm_path(npath, path, (int)sizeof(npath));
    uint32_t drive_id = 0, flags = 0, fd = 0;
    const char *rel = 0;
    if (FS_PARSE_PATH(npath, &drive_id, &rel, &flags) != 0) return -1;
    if (FS_OPEN(drive_id, &fd, rel, 1u, 1u, 0u) != 0) return -1;
    FS_CLOSE(fd, 0u);
    return 0;
}

/* In-RAM cached NOVAZH.BIN @ 0x0AF00000 (2 MiB) & NOVALUTS.BIN @ 0x0AC80000 (320 KiB), 100% outside Core-3! */
#define NOVAZH_RAM_BASE     0x0AF00000u
#define NOVAZH_MAX_SIZE     0x00200000u
#define NOVALUTS_RAM_BASE   0x0AC80000u
#define NOVALUTS_MAX_SIZE   0x00050000u

static uint32_t g_zh_size = 0, g_zh_pos = 0;
static int g_zh_open = 0;

static uint32_t g_luts_size = 0;
static const uint8_t *g_strm_base = 0;
static uint32_t g_strm_size = 0, g_strm_pos = 0;

static void dcache_clean_inval_range(uint32_t start, uint32_t size);
void dcache_clean_inval_range_pub(uint32_t start, uint32_t size) { dcache_clean_inval_range(start, size); }
static void dcache_clean_inval_range(uint32_t start, uint32_t size)
{
    uint32_t addr = start & ~31u;
    uint32_t end = start + size;
    while (addr < end) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c14, 1" :: "r"(addr) : "memory"); /* DCCIMVAC */
        addr += 32u;
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

static void dcache_inval_range(uint32_t start, uint32_t size)
{
    uint32_t addr = start & ~31u;
    uint32_t end = start + size;
    while (addr < end) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c6, 1" :: "r"(addr) : "memory"); /* DCIMVAC */
        addr += 32u;
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

static void preload_sd_packs(void)
{
    /* 1. Flush & discard any stale dirty cache lines on 0x0E... BEFORE SD DMA writes to 0x1E...,
     *    preventing dirty-line eviction from corrupting NOVAZH.BIN / NOVALUTS.BIN mid-read!
     * 2. Invalidate 0x0E... again after DMA completes so cached reads are 100% coherent. */
    dcache_clean_inval_range(NOVAZH_RAM_BASE, NOVAZH_MAX_SIZE);
    int n = p_file_read("A:\\NOVAZH.BIN", (void *)(NOVAZH_RAM_BASE | 0x10000000u), NOVAZH_MAX_SIZE);
    if (n > 64) {
        dcache_inval_range(NOVAZH_RAM_BASE, (uint32_t)n);
        g_zh_size = (uint32_t)n;
    }
    dcache_clean_inval_range(NOVALUTS_RAM_BASE, NOVALUTS_MAX_SIZE);
    int m = p_file_read("A:\\NOVALUTS.BIN", (void *)(NOVALUTS_RAM_BASE | 0x10000000u), NOVALUTS_MAX_SIZE);
    if (m > 64) {
        dcache_inval_range(NOVALUTS_RAM_BASE, (uint32_t)m);
        g_luts_size = (uint32_t)m;
    }
}

int cn_io_open(const char *path)
{
    (void)path;
    if (g_zh_size == 0u) return -1;
    g_zh_open = 1;
    g_zh_pos = 0;
    return 0;
}

int cn_io_seek(u32 off)
{
    if (!g_zh_open || off > g_zh_size) return -1;
    g_zh_pos = off;
    return 0;
}

int cn_io_read(void *dst, u32 n)
{
    if (!g_zh_open) return -1;
    if (g_zh_pos + n > g_zh_size) n = g_zh_size - g_zh_pos;
    if (n > 0) {
        /* Read from uncached 0x1E... alias (zero speed loss since cn.c caches glyphs in 0x0E... BSS)
         * to permanently eliminate any 0x0E/0x1E cache-alias '?' glyph corruption! */
        memcpy(dst, (const void *)((NOVAZH_RAM_BASE | 0x10000000u) + g_zh_pos), n);
        g_zh_pos += n;
    }
    return (int)n;
}

void cn_io_close(void) { g_zh_open = 0; }

/* Stream I/O for NOVALUTS.BIN, NOVAZH.BIN, and arbitrary SD files (.GX3 / .CUB up to 65^3!) */
#define GEN_STRM_RAM_BASE   0x0ACF0000u
#define GEN_STRM_CHUNK_MAX  0x00010000u   /* 64 KiB uncached DMA staging window (0x1ACF0000) */
static uint32_t g_sd_fd = 0;
static uint8_t  g_sd_open = 0;
static char     g_sd_path[64];

int p_fopen(const char *path)
{
    if (g_sd_open) { FS_CLOSE(g_sd_fd, 0u); g_sd_open = 0; g_sd_fd = 0; }
    g_strm_base = 0; g_strm_size = 0; g_strm_pos = 0;
    if (str_contains_ci(path, "NOVALUTS")) {
        if (g_luts_size == 0u) return -1;
        g_strm_base = (const uint8_t *)NOVALUTS_RAM_BASE;
        g_strm_size = g_luts_size;
        return 0;
    }
    if (str_contains_ci(path, "NOVAZH")) {
        if (g_zh_size == 0u) return -1;
        g_strm_base = (const uint8_t *)NOVAZH_RAM_BASE;
        g_strm_size = g_zh_size;
        return 0;
    }
    norm_path(g_sd_path, path, (int)sizeof(g_sd_path));
    uint32_t drive_id = 0, flags = 0, fd = 0;
    const char *rel = 0;
    uint32_t st[4] = { 0, 0, 0, 0 };
    if (FS_PARSE_PATH(g_sd_path, &drive_id, &rel, &flags) != 0) return -1;
    if (FS_OPEN(drive_id, &fd, rel, 0u, 2u, 0u) != 0) return -1;
    if (FS_STAT(fd, st) != 0) { FS_CLOSE(fd, 0u); return -1; }
    g_sd_fd = fd;
    g_sd_open = 1u;
    g_strm_size = st[0];
    g_strm_pos = 0;
    return 0;
}

int p_fread(void *dst, u32 len)
{
    if (g_strm_base) {
        if (g_strm_pos + len > g_strm_size) len = g_strm_size - g_strm_pos;
        if (len > 0) {
            memcpy(dst, g_strm_base + g_strm_pos, len);
            g_strm_pos += len;
        }
        return (int)len;
    }
    if (!g_sd_open) return -1;
    if (g_strm_pos >= g_strm_size) return 0;
    if (len > g_strm_size - g_strm_pos) len = g_strm_size - g_strm_pos;
    uint8_t *out = (uint8_t *)dst;
    uint32_t total = 0;
    while (total < len) {
        uint32_t chunk = len - total;
        if (chunk > GEN_STRM_CHUNK_MAX) chunk = GEN_STRM_CHUNK_MAX;
        uint32_t nread = 0;
        dcache_clean_inval_range(GEN_STRM_RAM_BASE, chunk);
        int rc = FS_READ(g_sd_fd, (void *)(GEN_STRM_RAM_BASE | 0x10000000u), chunk, &nread, 0u, 0u);
        if ((rc != 0 && rc != 0xA006 && rc != 0xA407) || nread == 0u) break;
        memcpy(out + total, (const void *)(GEN_STRM_RAM_BASE | 0x10000000u), nread);
        total += nread;
        g_strm_pos += nread;
        if (nread < chunk) break;
    }
    return (int)total;
}

void p_fclose(void)
{
    if (g_sd_open) { FS_CLOSE(g_sd_fd, 0u); g_sd_open = 0; g_sd_fd = 0; }
    g_strm_base = 0; g_strm_size = 0; g_strm_pos = 0;
}
int p_fseek(u32 off)
{
    if (g_strm_base) {
        if (off > g_strm_size) return -1;
        g_strm_pos = off;
        return 0;
    }
    if (!g_sd_open || off > g_strm_size) return -1;
    if (off == g_strm_pos) return 0;
    if (off < g_strm_pos) {
        /* Reopen from start and skip forward */
        FS_CLOSE(g_sd_fd, 0u);
        g_sd_open = 0; g_sd_fd = 0;
        uint32_t drive_id = 0, flags = 0, fd = 0;
        const char *rel = 0;
        if (FS_PARSE_PATH(g_sd_path, &drive_id, &rel, &flags) != 0) return -1;
        if (FS_OPEN(drive_id, &fd, rel, 0u, 2u, 0u) != 0) return -1;
        g_sd_fd = fd; g_sd_open = 1u; g_strm_pos = 0;
    }
    while (g_strm_pos < off) {
        uint32_t skip = off - g_strm_pos;
        if (skip > GEN_STRM_CHUNK_MAX) skip = GEN_STRM_CHUNK_MAX;
        uint32_t nread = 0;
        dcache_clean_inval_range(GEN_STRM_RAM_BASE, skip);
        int rc = FS_READ(g_sd_fd, (void *)(GEN_STRM_RAM_BASE | 0x10000000u), skip, &nread, 0u, 0u);
        if ((rc != 0 && rc != 0xA006 && rc != 0xA407) || nread == 0u) return -1;
        g_strm_pos += nread;
    }
    return 0;
}
int p_fsize(void) { return (g_strm_base || g_sd_open) ? (int)g_strm_size : -1; }

/* ---- Phase 2: Publish active NOVA Color Engine -> GX9 Virtual RAW ISP Mailbox ---- */
static uint8_t g_dummy_ip_img[0x210c];
static uint32_t g_isp_seq = 0;
static int g_isp_on = 0;
static int g_isp_hook_enabled = 0;
static volatile uint8_t g_ab_bypass = 0;
static uint32_t g_prev_keys;
static int gx9_effective_grain_level(int base);
extern int gx9_quick_card, gx9_clean_level, gx9_compact_hist;

static void publish_ae_and_extras(volatile nova_isp_mbox_t *mb)
{
    static const uint16_t isolo_tbl[17] = {
        0, 100, 125, 160, 200, 250, 320, 400, 500, 640, 800, 1000, 1250, 1600, 2000, 2500, 3200
    };
    static const uint16_t isohi_tbl[23] = {
        0, 200, 250, 320, 400, 500, 640, 800, 1000, 1250, 1600, 2000, 2500, 3200,
        4000, 5000, 6400, 8000, 10000, 12800, 16000, 20000, 25600
    };
    const int *cs = &cfg.cm_s0;
    const int *ch = &cfg.cm_h0;
    uint8_t mix_on = 0;
    for (int i = 0; i < 8; i++) {
        int s = cs[i]; if (s < -100) s = -100; if (s > 100) s = 100;
        int h = ch[i]; if (h < -24) h = -24; if (h > 24) h = 24;
        mb->mix_sat[i] = (int8_t)s;
        mb->mix_hue[i] = (int8_t)((h * 5) / 2); /* -24..+24 -> -60..+60 deg full neighbor-band shift */
        if (s != 0 || h != 0) mix_on = 1u;
    }
    mb->mix_on = mix_on;
    {
        int lm = 0;
        if (cfg.lmonod) {
            int s = (cfg.look > 0) ? cfg.look_strength : 100;
            if (s < 0) s = 0;
            if (s > 100) s = 100;
            lm = (s == 1) ? 2 : s; /* reserve 1 for legacy 100% compat */
        }
        mb->lmonod = (uint8_t)lm;
    }
    mb->ecm_on = (uint8_t)(cfg.ecm ? 1u : 0u);
    int ilo = (cfg.g9_isolo >= 0 && cfg.g9_isolo < 17) ? cfg.g9_isolo : 0;
    int ihi = (cfg.g9_isohi >= 0 && cfg.g9_isohi < 23) ? cfg.g9_isohi : 0;
    mb->ae_iso_lo = isolo_tbl[ilo];
    mb->ae_iso_hi = isohi_tbl[ihi];
    mb->ae_minss  = (uint8_t)((cfg.g9_minss >= 0 && cfg.g9_minss <= 43) ? cfg.g9_minss : 0);
    int eo = cfg.g9_eo_multi;
    if (eo < -6) eo = -6;
    if (eo > 6) eo = 6;
    mb->ae_expo_ofs = (int8_t)eo;
}

static void gx9_apply_bw_split_lut9(uint8_t lut[2187], int has_base);
extern int gx9_bw_filter, gx9_split_hi, gx9_split_sh, gx9_split_str;

static void publish_isp_mbox(int on)
{
    g_isp_on = on ? 1 : 0;
    int eff_on = (on && !g_ab_bypass) ? 1 : 0;
    int extra_lut = (!g_ab_bypass && (gx9_bw_filter > 0 || (gx9_split_str > 0 && (gx9_split_hi > 0 || gx9_split_sh > 0)))) ? 1 : 0;
    volatile nova_isp_mbox_t *mb = (volatile nova_isp_mbox_t *)NOVA_ISP_MBOX_PA;
    publish_ae_and_extras(mb);
    if (g_ab_bypass) {
        mb->mix_on = 0u;
        mb->lmonod = 0u;
    }
    if (!eff_on) {
        if (extra_lut) {
            static uint8_t lut_ex[2187];
            gx9_apply_bw_split_lut9(lut_ex, 0);
            memcpy((void *)mb->lut9, lut_ex, 2187u);
            mb->lut_on = 1u;
        } else {
            mb->lut_on = 0;
        }
        mb->wb_on = 0;
        int gl0 = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level());
        if (gl0 < 0) gl0 = 0;
        if (gl0 > 3) gl0 = 3;
        mb->grain = (uint8_t)gl0;
        if (!g_ab_bypass && cfg.cinelike > 0 && !cfg.look && !tone_active()) {
            const void *crec = (cfg.cinelike == 2) ? (const void *)0x044CB4BCu : (const void *)0x044CB564u;
            memcpy((void *)mb->tone_rec, crec, 42u);
            mb->tone_on = 1u;
            mb->sat_pct = (cfg.cinelike == 2) ? 96 : 88;
            mb->sat_on = 1u;
            mb->active = 1u;
        } else {
            mb->sat_on = 0;
            mb->tone_on = 0;
            mb->active = (uint8_t)((mb->lut_on || mb->mix_on || mb->lmonod || mb->grain || mb->ecm_on ||
                                    mb->ae_iso_lo || mb->ae_iso_hi ||
                                    mb->ae_minss || mb->ae_expo_ofs) ? 1u : 0u);
        }
        mb->magic = NOVA_ISP_MAGIC;
        mb->seq = ++g_isp_seq;
        __asm__ volatile ("dsb sy" ::: "memory");
        return;
    }

    /* Seed dummy_ip_img with non-all-1024 WB (B=2048, G=1024, R=2048 so wb_scale3's
     * all-0x400 guard doesn't skip it) and chroma gains at +0x804 (4 x u16 = 128). */
    memset(g_dummy_ip_img, 0, sizeof(g_dummy_ip_img));
    uint16_t *wb_src = (uint16_t *)(g_dummy_ip_img + 0x4cu);
    wb_src[0] = 2048; wb_src[1] = 1024; wb_src[2] = 1024; wb_src[3] = 2048;
    uint16_t *wb_dst = (uint16_t *)(g_dummy_ip_img + 0x10u);
    wb_dst[0] = 2048; wb_dst[1] = 1024; wb_dst[2] = 1024; wb_dst[3] = 2048;
    uint16_t *ch_g = (uint16_t *)(g_dummy_ip_img + 0x804u);
    ch_g[0] = 128; ch_g[1] = 128; ch_g[2] = 128; ch_g[3] = 128;

    feat_ip_edit(g_dummy_ip_img, 0u);

    /* Extract 9x9x9 YCbCr 3D LUT directly from feat_hw_table() (static: zero stack usage!) */
    static uint8_t lut_tmp[2187];
    int has_lut = feat_hw_table(lut_tmp);
    if (extra_lut) {
        gx9_apply_bw_split_lut9(lut_tmp, has_lut);
        has_lut = 1;
    }
    if (has_lut) {
        memcpy((void *)mb->lut9, lut_tmp, 2187u);
    }
    mb->lut_on = (uint8_t)(has_lut ? 1u : 0u);

    /* Extract WB R/G/B percentage from wb_dst (B=0/2048, G=1/1024, R=3/2048) */
    int wb_b = ((int)wb_dst[0] * 100 + 1024) / 2048;
    int wb_g = ((int)wb_dst[1] * 100 + 512) / 1024;
    int wb_r = ((int)wb_dst[3] * 100 + 1024) / 2048;
    mb->wb_r = (int16_t)wb_r;
    mb->wb_g = (int16_t)wb_g;
    mb->wb_b = (int16_t)wb_b;
    mb->wb_on = (uint8_t)((wb_r != 100 || wb_g != 100 || wb_b != 100) ? 1u : 0u);

    /* Extract Saturation % from +0x804 (128 = 100%) */
    int sat = ((int)ch_g[0] * 100 + 64) / 128;
    mb->sat_pct = (int16_t)sat;
    mb->sat_on = (uint8_t)(sat != 100 ? 1u : 0u);

    /* Re-pack 42-byte tone curve from tone_install() offsets (+0x6c nibbles, +0xa4 deltas) */
    int has_tone = 0;
    for (int i = 0; i < 28; i++) {
        if (*(uint16_t *)(g_dummy_ip_img + 0xa4u + 2u * (uint32_t)i) != 0u) { has_tone = 1; break; }
    }
    if (has_tone) {
        uint8_t rec[42];
        memset(rec, 0, sizeof(rec));
        for (int i = 0; i < 28; i++) {
            uint8_t nib = (uint8_t)(*(uint16_t *)(g_dummy_ip_img + 0x6cu + 2u * (uint32_t)i) & 15u);
            rec[i >> 1] |= (uint8_t)(nib << ((i & 1) * 4));
            rec[14 + i] = (uint8_t)(*(uint16_t *)(g_dummy_ip_img + 0xa4u + 2u * (uint32_t)i) & 0xffu);
        }
        memcpy((void *)mb->tone_rec, rec, 42u);
    }
    if (!has_tone && !g_ab_bypass && cfg.cinelike > 0 && !cfg.look && !tone_active()) {
        const void *crec = (cfg.cinelike == 2) ? (const void *)0x044CB4BCu : (const void *)0x044CB564u;
        memcpy((void *)mb->tone_rec, crec, 42u);
        has_tone = 1;
        if (!mb->sat_on) {
            mb->sat_pct = (cfg.cinelike == 2) ? 96 : 88;
            mb->sat_on = 1u;
        }
    }
    mb->tone_on = (uint8_t)has_tone;
    int glv = gx9_effective_grain_level(feat_grain_level());
    int tx  = gx9_effective_grain_level(cfg.texture);
    if (glv < tx) glv = tx;
    if (glv < 0) glv = 0;
    if (glv > 3) glv = 3;
    mb->grain = (uint8_t)glv;
    mb->active = 1u;
    mb->magic = NOVA_ISP_MAGIC;
    mb->seq = ++g_isp_seq;
    __asm__ volatile ("dsb sy" ::: "memory");
}

/* ---- plat.h camera / hardware hooks ---- */
/* GX9 V1.5 29:59 recording limit predicate: 0x0400EA88 (b510) + 0x0400EA8A (f7ff fff5)
 * Identical bytes to GX80 0xbe23e / 0xbe240 -> translate transparently for feat.c! */
#define GX9_REC_LIMIT_FN    0x0400EA88u
#define GX9_REC_LIMIT_PATCH 0x0400EA8Au

static uint8_t g_fake_fw[0x2000];
u8  p_peek8(u32 a)
{
    /* Allow feat_apply_video() to see Rec Format = MP4 (5) so Hidden Quality (cfg.vq) stays enabled for GX9 */
    if (a == 0x01f60224u) return 5u;
    return g_fake_fw[a & 0x1fffu];
}
u16 p_peek16(u32 a)
{
    if (a == 0x000be23eu) return *(volatile uint16_t *)GX9_REC_LIMIT_FN;
    return (u16)(p_peek8(a) | ((u16)p_peek8(a + 1u) << 8));
}
u32 p_peek32(u32 a)
{
    if (a == 0x000be240u) {
        volatile uint16_t *p = (volatile uint16_t *)GX9_REC_LIMIT_PATCH;
        return (u32)p[0] | ((u32)p[1] << 16);
    }
    if (a == 0x01d6dbd4u) return (u32)p_plain_shooting();
    if (a == 0x41e04u) {
        /* Real-HW GX9 V1.5 EEPROM lifetime shutter count @ 0x03EB5A04 (verified +1 per shot!) */
        return *(volatile uint32_t *)0x03EB5A04u;
    }
    return (u32)p_peek16(a) | ((u32)p_peek16(a + 2u) << 16);
}
void p_poke8(u32 a, u8 v)   { g_fake_fw[a & 0x1fffu] = v; }
void p_poke16(u32 a, u16 v) { p_poke8(a, (u8)v); p_poke8(a + 1u, (u8)(v >> 8)); }
void p_poke32(u32 a, u32 v) { p_poke16(a, (u16)v); p_poke16(a + 2u, (u16)(v >> 16)); }
void p_code_patch(u32 a, const u8 *b, u32 n)
{
    if (a == 0x000be240u) a = GX9_REC_LIMIT_PATCH;
    /* Ironclad safety guard: ONLY allow verified GX9 V1.5 program/veneer RAM (0x03E80000..0x04770000).
     * Blocks any unported GX80 V1.2 hardcoded address (e.g. Hidden Video Quality 0x00209FA0) from faulting! */
    if (a < 0x03E80000u || a + n > 0x04770000u) return;
    if (a < 0x04760000u && n > 0u && n <= 8u) {
        volatile wfgd_ctrl_t *wg = (volatile wfgd_ctrl_t *)WFGD_BASE_ADDR;
        if (wg->magic == WFGD_MAGIC && wg->record_patch_fn != 0u) {
            ((void (*)(uint32_t, uint32_t))(wg->record_patch_fn | 1u))(a, n);
        }
    }
    if (n == 4u && (a & 3u) == 0u) {
        uint32_t w = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
                     ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
        *(volatile uint32_t *)(unsigned long)a = w;
    } else if (n == 4u && (a & 1u) == 0u) {
        uint16_t h0 = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
        uint16_t h1 = (uint16_t)b[2] | ((uint16_t)b[3] << 8);
        volatile uint16_t *p16 = (volatile uint16_t *)(unsigned long)a;
        p16[0] = h0; p16[1] = h1;
    } else if (n == 2u && (a & 1u) == 0u) {
        uint16_t h0 = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
        *(volatile uint16_t *)(unsigned long)a = h0;
    } else {
        volatile uint8_t *dst = (volatile uint8_t *)(unsigned long)a;
        for (u32 i = 0; i < n; i++) dst[i] = b[i];
    }
    /* Multi-core Cortex-A7 D-cache clean + Inner-Shareable I-cache & BP invalidate (all cores!) */
    for (u32 p = a & ~31u; p < a + n; p += 32u) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c11, 1" :: "r"(p) : "memory"); /* DCCMVAU */
    }
    __asm__ volatile ("dsb ish" ::: "memory");
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 0" :: "r"(0u) : "memory");  /* ICIALLUIS */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 0" :: "r"(0u) : "memory");  /* ICIALLU */
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 6" :: "r"(0u) : "memory");  /* BPIALLIS */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 6" :: "r"(0u) : "memory");  /* BPIALL */
    __asm__ volatile ("dsb ish\n\tisb" ::: "memory");
}

/* Real-HW Thumb-2 BL hook helper using 8-byte long-branch veneers at 0x04760200 */
#define GX9_VENEER_BASE 0x04760200u
static uint32_t g_veneer_next = GX9_VENEER_BASE;

static int gx9_hook_bl(u32 callsite, void *target_fn, u16 expect_h1, u16 expect_h2)
{
    volatile uint16_t *p = (volatile uint16_t *)(unsigned long)callsite;
    if (p[0] != expect_h1 || p[1] != expect_h2) return 0;
    u32 ven = g_veneer_next;
    if (ven + 8u > 0x04761000u) return 0;
    g_veneer_next += 8u;
    /* 8-byte Thumb-2 veneer (4-byte aligned): ldr.w pc, [pc, #0]; .word target_fn */
    uint32_t t = (uint32_t)(unsigned long)target_fn | 1u;
    uint8_t vbuf[8] = {
        0xdf, 0xf8, 0x00, 0xf0,
        (uint8_t)(t & 0xffu), (uint8_t)((t >> 8) & 0xffu),
        (uint8_t)((t >> 16) & 0xffu), (uint8_t)((t >> 24) & 0xffu)
    };
    p_code_patch(ven, vbuf, 8u);
    /* Encode Thumb-2 BL from callsite -> ven (within +-16 MB) */
    int32_t off = (int32_t)ven - (int32_t)(callsite + 4u);
    u32 s  = ((u32)off >> 24) & 1u;
    u32 i1 = ((u32)off >> 23) & 1u;
    u32 i2 = ((u32)off >> 22) & 1u;
    u16 h1 = (u16)(0xf000u | (s << 10) | (((u32)off >> 12) & 0x3ffu));
    u16 h2 = (u16)(0xd000u | (((~(i1 ^ s)) & 1u) << 13) | (((~(i2 ^ s)) & 1u) << 11) | (((u32)off >> 1) & 0x7ffu));
    uint8_t bbuf[4] = { (uint8_t)h1, (uint8_t)(h1 >> 8), (uint8_t)h2, (uint8_t)(h2 >> 8) };
    p_code_patch(callsite, bbuf, 4u);
    return 1;
}
u32  p_call(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3) { (void)fn; (void)a0; (void)a1; (void)a2; (void)a3; return 0; }
int  p_ui_call(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3) { (void)fn; (void)a0; (void)a1; (void)a2; (void)a3; return 1; }
int  p_cinelike(int on) { return on; }
int  p_touch_enable(int on) { return on; }
void p_log(const char *s) { (void)s; }
void p_key_inject(u32 m) { (void)m; }
void p_block_flip(int on) { (void)on; }

static volatile uint8_t g_custom_lut_clear = 0;

int p_ip_hook(int on)
{
    if (g_isp_hook_enabled && !on) g_custom_lut_clear = 16u;
    g_isp_hook_enabled = on ? 1 : 0;
    publish_isp_mbox(g_isp_hook_enabled);
    return 1; /* Always report hook installed so feat.c keeps live color active! */
}

u32  p_ip_calls(void) { return g_isp_seq; }
int  p_plain_shooting(void)
{
    /* Verified from GX9 V1.5 0x041B2EBA: *(u16 *)0x05EC0B4C == 0x1001 is plain Live View */
    return (*(volatile uint16_t *)0x05EC0B4Cu == 0x1001u) ? 1 : 0;
}
int  p_recording(void)
{
    /* Verified from GX9 V1.5 0x0418D066 / 0x041913CE + live USB 4K30p probe (c84+0x15c).
     * Note: 0x062ED980+0x10 (movie_info.state) is set to 1 at boot and MUST NOT be checked! */
    return (*(volatile uint8_t  *)0x061381B6u != 0u) ||
           (*(volatile uint8_t  *)0x05EC984Au != 0u) ||
           (*(volatile uint8_t  *)(0x06352C84u + 0x15Cu) != 0u);
}
/* Real-HW GX9 Battery ADC (block0 ch0 @ 0x7F030014, firmware cache @ 0x05EC5E7E):
 * 10-bit ADC over 10800 mV full scale (Vref=3.0V, 1:3.6 divider; verified against GX9
 * 0x041ED5F0 thresholds: 0x3C4=10.17V OVP, 0x35C=9.07V AC coupler, 0x2BE=7.40V low-mid,
 * 0x200=5.40V cutoff, and real-HW 3-bar battery reading ~762 -> 8.04V / 84%).
 * 4-sample EMA smooths shutter/IBIS current transients; 8-point 2S Li-ion DMW-BLG10 curve. */
static uint32_t g_batt_adc_q4 = 0u;
static uint32_t gx9_batt_adc_smooth(void)
{
    uint32_t raw = (*(volatile uint32_t *)0x7F030014u) & 0x3FFu;
    if (raw == 0u) raw = (*(volatile uint16_t *)0x05EC5E7Eu) & 0x3FFu;
    if (raw == 0u) return 0u;
    if (g_batt_adc_q4 == 0u) {
        g_batt_adc_q4 = raw << 4;
    } else {
        uint32_t target = raw << 4;
        g_batt_adc_q4 = (g_batt_adc_q4 * 3u + target + 2u) >> 2;
    }
    return (g_batt_adc_q4 + 8u) >> 4;
}

int gx9_batt_mv(void)
{
    uint32_t adc = gx9_batt_adc_smooth();
    if (adc == 0u) return 0;
    return (int)((adc * 10800u + 512u) >> 10);
}

int gx9_batt_pct(void)
{
    int mv = gx9_batt_mv();
    if (mv <= 0) return -1;
    static const struct { int mv; int pct; } tbl[8] = {
        { 8300, 100 }, { 8050, 85 }, { 7800, 70 }, { 7560, 50 },
        { 7360,  30 }, { 7160, 15 }, { 6900,  5 }, { 6500,  0 },
    };
    if (mv >= tbl[0].mv) return 100;
    if (mv <= tbl[7].mv) return 0;
    for (int i = 0; i < 7; i++) {
        if (mv >= tbl[i + 1].mv) {
            int dm = tbl[i].mv - tbl[i + 1].mv;
            int dp = tbl[i].pct - tbl[i + 1].pct;
            return tbl[i + 1].pct + ((mv - tbl[i + 1].mv) * dp + dm / 2) / dm;
        }
    }
    return 0;
}

const char *gx9_batt_text(int with_volt, int two_dec)
{
    static char buf[24];
    int mv  = gx9_batt_mv();
    int pct = gx9_batt_pct();
    if (pct < 0 || mv <= 0) {
        strcpy(buf, "--%");
        return buf;
    }
    char *p = buf;
    if (pct >= 100) { *p++ = '1'; *p++ = '0'; *p++ = '0'; }
    else {
        if (pct >= 10) *p++ = (char)('0' + (pct / 10));
        *p++ = (char)('0' + (pct % 10));
    }
    *p++ = '%';
    if (with_volt) {
        *p++ = ' ';
        if (two_dec) {
            int c = (mv + 5) / 10; /* centivolts, e.g. 788 -> 7.88V */
            *p++ = (char)('0' + (c / 100) % 10);
            *p++ = '.';
            *p++ = (char)('0' + (c / 10) % 10);
            *p++ = (char)('0' + (c % 10));
        } else {
            int d = (mv + 50) / 100; /* decivolts, e.g. 79 -> 7.9V */
            *p++ = (char)('0' + (d / 10) % 10);
            *p++ = '.';
            *p++ = (char)('0' + (d % 10));
        }
        *p++ = 'V';
    }
    *p = '\0';
    return buf;
}

int p_battery_bars(void)
{
    int pct = gx9_batt_pct();
    if (pct < 0) return -1;
    if (pct >= 75) return 3;
    if (pct >= 45) return 2;
    if (pct >= 15) return 1;
    return 0;
}
int  p_arena_free(void) { return !p_recording(); }
static uint32_t g_nova_cur_fb_pa;
int p_screenshot(void)
{
    static uint8_t shot_idx = 1u;
    uint32_t fb_pa = menu_is_open() ? g_nova_cur_fb_pa : GX9_OSD_FRONT_PTR;
    if (fb_pa < 0x10000000u || fb_pa >= 0x20000000u) return -1;

    char path[20] = "A:\\NOVA00.BMP";
    path[7] = (char)('0' + (shot_idx / 10u) % 10u);
    path[8] = (char)('0' + (shot_idx % 10u));
    if (++shot_idx > 99u) shot_idx = 1u;

    uint32_t drive_id = 0, flags = 0, fd = 0, nw = 0;
    const char *rel = 0;
    if (FS_PARSE_PATH(path, &drive_id, &rel, &flags) != 0) return -1;
    if (FS_OPEN(drive_id, &fd, rel, 1u, 1u, 0u) != 0) return -1;

    const uint32_t w = GX9_OSD_W, h = GX9_OSD_H;
    const uint32_t row_bytes = w * 3u;
    const uint32_t img_size = row_bytes * h;
    const uint32_t file_size = 54u + img_size;
    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    hdr[2] = (uint8_t)(file_size);       hdr[3] = (uint8_t)(file_size >> 8);
    hdr[4] = (uint8_t)(file_size >> 16); hdr[5] = (uint8_t)(file_size >> 24);
    hdr[10] = 54u;
    hdr[14] = 40u;
    hdr[18] = (uint8_t)(w);       hdr[19] = (uint8_t)(w >> 8);
    hdr[22] = (uint8_t)(h);       hdr[23] = (uint8_t)(h >> 8);
    hdr[26] = 1u;
    hdr[28] = 24u;
    hdr[34] = (uint8_t)(img_size);       hdr[35] = (uint8_t)(img_size >> 8);
    hdr[36] = (uint8_t)(img_size >> 16); hdr[37] = (uint8_t)(img_size >> 24);
    FS_WRITE(fd, hdr, 54u, &nw, 0u, 0u);

    /* Batch 16 rows per SD write (41,472 B x 30 writes instead of 480 writes)
     * so real SD card write completes in <0.2s without blocking GX9 key-scan task! */
    static uint8_t chunk_bgr[16 * 864 * 3];
    const uint32_t *fb = (const uint32_t *)(unsigned long)fb_pa;
    int y = (int)h - 1;
    while (y >= 0) {
        uint32_t batch = (uint32_t)((y + 1 >= 16) ? 16 : (y + 1));
        uint8_t *d = chunk_bgr;
        for (uint32_t r = 0; r < batch; r++, y--) {
            const uint32_t *src = fb + (uint32_t)y * GX9_OSD_STRIDE;
            for (uint32_t x = 0; x < w; x++) {
                uint32_t p = src[x]; /* RGBA8888: R=31..24, G=23..16, B=15..8 */
                d[0] = (uint8_t)(p >> 8);
                d[1] = (uint8_t)(p >> 16);
                d[2] = (uint8_t)(p >> 24);
                d += 3;
            }
        }
        FS_WRITE(fd, chunk_bgr, batch * row_bytes, &nw, 0u, 0u);
    }
    FS_CLOSE(fd, 0u);
    return 0;
}
int  p_theme(int on) { return on; }
u32  nova_raw_keys(void) { return g_prev_keys; }
int  nova_running(void) { return 1; }
void ovl_tick(u32 now) { (void)now; }

/* ---- Phase 1: Real GX9 Telemetry Formatting for NOVA Status Bar ---- */
static void put_u32(char *dst, uint32_t v)
{
    char tmp[12];
    int n = 0;
    if (v == 0) { dst[0] = '0'; dst[1] = '\0'; return; }
    while (v && n < 11) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    for (int i = 0; i < n; i++) dst[i] = tmp[n - 1 - i];
    dst[n] = '\0';
}

void p_state_text(int what, char *dst)
{
    if (what == 0) {
        /* Shooting Mode */
        uint8_t m = GX9_MODE;
        const char *s = (m == 0x0F) ? "P" : (m == 0x10) ? "A" :
                        (m == 0x11) ? "S" : (m == 0x12) ? "M" :
                        (m == 0x13) ? "C" : "A";
        strcpy(dst, s);
    } else if (what == 1) {
        /* Shutter speed from GX9_TV_CUR (APEX Tv * 256) */
        static const uint16_t tv_den[16] = {
            1, 2, 4, 8, 15, 30, 60, 125, 250, 500, 1000, 2000, 4000, 8000, 16000, 16000
        };
        int tv = (int)GX9_TV_CUR;
        int stop = (tv + 128) >> 8;
        if (stop <= 0) {
            strcpy(dst, "1\"");
        } else {
            if (stop > 14) stop = 14;
            dst[0] = '1'; dst[1] = '/';
            put_u32(dst + 2, tv_den[stop]);
        }
    } else if (what == 2) {
        /* Aperture from GX9_AV_CUR (APEX Av * 256) */
        static const char *const fnums[22] = {
            "F1.0","F1.1","F1.2","F1.4","F1.6","F1.7","F2.0","F2.2","F2.5","F2.8",
            "F3.2","F3.5","F4.0","F4.5","F5.0","F5.6","F6.3","F7.1","F8.0","F9.0",
            "F11","F16"
        };
        int av = (int)GX9_AV_CUR;
        int idx = (av * 3 + 128) >> 8; /* 1/3-stop steps */
        if (idx < 0) idx = 5;
        if (idx > 21) idx = 21;
        strcpy(dst, fnums[idx]);
    } else if (what == 3) {
        /* EV Comp from GX9_EV_RAW (0..30, 15 = 0.0, 1/3 EV steps) */
        int d = (int)GX9_EV_RAW - 15;
        if (d < -15 || d > 15) d = 0;
        int ad = d < 0 ? -d : d;
        int whole = ad / 3;
        int frac = (ad % 3) == 1 ? 3 : (ad % 3) == 2 ? 7 : 0;
        dst[0] = (d < 0) ? '-' : '+';
        dst[1] = (char)('0' + whole);
        dst[2] = '.';
        dst[3] = (char)('0' + frac);
        dst[4] = '\0';
    } else if (what == 4) {
        /* ISO */
        uint32_t iso = GX9_CUR_ISO;
        if (iso < 100u || iso > 25600u) iso = 200u;
        dst[0] = 'I'; dst[1] = 'S'; dst[2] = 'O'; dst[3] = ' ';
        put_u32(dst + 4, iso);
    } else {
        /* Real camera RTC Clock (HH:MM): read GX9 live RTC @ 0x06356844 first, fallback to QEMU mailbox */
        volatile const uint8_t *rtc = (volatile const uint8_t *)0x06356844u;
        uint16_t yr = (uint16_t)rtc[0] | ((uint16_t)rtc[1] << 8);
        uint8_t hh = 18u, mm = 30u;
        if (yr >= 2018u && yr <= 2099u && rtc[4] < 24u && rtc[5] < 60u) {
            hh = rtc[4];
            mm = rtc[5];
        } else {
            volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
            if (io->magic == NOVA_IO_MAGIC && io->rtc_hour < 24u && io->rtc_min < 60u) {
                hh = io->rtc_hour;
                mm = io->rtc_min;
            }
        }
        dst[0] = (char)('0' + hh / 10u);
        dst[1] = (char)('0' + hh % 10u);
        dst[2] = ':';
        dst[3] = (char)('0' + mm / 10u);
        dst[4] = (char)('0' + mm % 10u);
        dst[5] = '\0';
    }
}

static u32 g_scratch_buf[0x8000];
void *p_scratch(u32 *len) { *len = sizeof(g_scratch_buf); return g_scratch_buf; }

/* GX80-specific module stubs */
static const unsigned char g_rom_fam0[0x13e];
/* Real-HW GX9 V1.5 SD card directory scan (verified from 0x0421F6BE / 0x04179B28):
 * Used by cube.c to discover A:\LUTS\*.CUB user LUTs on SD card! */
typedef int (*gx9_fs_get_vol_fn)(int drive, void **vol);
typedef int (*gx9_fs_find_fn)(void *vol, void *spec, int *h, void *arr, int *found, unsigned limit, int *h2);
typedef int (*gx9_fs_find_close_fn)(int h, int h2);
#define GX9_FS_GET_VOLUME  ((gx9_fs_get_vol_fn)0x04179B29u)
#define GX9_FS_FIND        ((gx9_fs_find_fn)0x041796D1u)
#define GX9_FS_FIND_CLOSE  ((gx9_fs_find_close_fn)0x0417984Bu)

int  fs_get_volume(int d, void **v) { return GX9_FS_GET_VOLUME(d, v); }
int  fs_find(void *v, void *s, int *h, void *a, int *f, unsigned l, int *h2) { return GX9_FS_FIND(v, s, h, a, f, l, h2); }
int  fs_find_close(int h, int h2) { return GX9_FS_FIND_CLOSE(h, h2); }
#define GX9_PSTYLE_DIRTY          (*(volatile uint32_t *)0x061293F8u) /* 0x041AFE5E async Venus cmd 0x03 refresh */
#define GX9_STILL_GRAIN_BL_SITE   0x041D443Au /* bl 0x041D4D52 (00 f0 8a fc) at top of 0x041D43FC still capture */
#define GX9_STILL_GRAIN_ORIG_FN   0x041D4D52u
#define GX9_STILL_GRAIN_VEN       0x04760D20u /* Dedicated 8B Thumb-2 veneer in program.bin free 0xFF padding */

int  pstyle_refresh(void) { GX9_PSTYLE_DIRTY = 1u; __asm__ volatile ("dsb sy" ::: "memory"); return 0; }
void pstyle_restore_all_rows(void) {}
void pstyle_restore_all_families(void) {}
int  pstyle_rows_of_style(int s, int *r, int m) { (void)s; (void)r; (void)m; return 0; }
void pstyle_row_ptrs(int r, u32 o[4]) { (void)r; o[0] = o[1] = o[2] = o[3] = 0; }
int  pstyle_row_is_rom(int r) { (void)r; return 1; }
int  pstyle_install_curve(int r, const u8 *rec, int w) { (void)r; (void)rec; (void)w; return 0; }
const u8 *pstyle_rom_family(int f) { (void)f; return g_rom_fam0; }
int  pstyle_names_enable(int on) { return on; }
int  pstyle_current(void) { return (int)GX9_PHOTO_STYLE; }

/* Real-HW GX9 V1.5 Native Factory Still Film Grain (kind = 9, 0x0420A65E -> 0x04266218):
 * Stock firmware reloads [0x03EB2000 + style*8 + 6] = 0 on every shutter half-press (0x0418D428 ->
 * 0x0427F10E), wiping 0x0613814F back to 0 for non-Monochrome styles.
 * Instead of dirtying the 0x03EB2000 EEPROM shadow table, we hook 0x041D443A (bl 0x041D4D52, where
 * r0 = shot_desc) at the entry of 0x041D43FC. When NOVA grain is active and no Creative Control
 * filter (+0x6d0..+0x714) is set, we populate shot_desc + 0x71c = 1 (kind=9 enable) and
 * shot_desc + 0x720 = eff_lv (1=Low, 2=Std, 3=High, sigma 7/10/18 from factory 0x03F18C1E curve).
 * Panasonic's native 0x04266218 Box-Muller Gaussian + Venus hardware resizer (0x0403BD70) + 64 KB
 * cached 2D LUT worker task (0x04211030) then renders authentic luma-only silver-halide film grain
 * onto every captured photo across ALL Color & 3D LUT styles, with zero Playback contention! */
static const uint8_t g_still_grain_bl_orig[4] = { 0x00u, 0xf0u, 0x8au, 0xfcu };
volatile uint32_t    g_grain_cfg = 0; /* 0 = off; else 0x80000000 | level (1..3) */
static uint32_t      g_grain_st = 0;
static uint8_t       g_grain_hooked = 0;
static uint8_t       g_still_grain_hooked = 0;

static uint32_t gx9_still_grain_prep_hook(uint8_t *desc)
{
    typedef uint32_t (*orig_prep_fn)(uint8_t *);
    uint32_t mode = ((orig_prep_fn)(GX9_STILL_GRAIN_ORIG_FN | 1u))(desc);
    if (desc && !g_ab_bypass && (g_grain_cfg & 0x80000000u)) {
        int lv = gx9_effective_grain_level(feat_grain_level());
        if (lv > 0) {
            if (lv > 3) lv = 3;
            uint32_t cc = *(volatile uint32_t *)(desc + 0x6d0u) |
                          *(volatile uint32_t *)(desc + 0x6dcu) |
                          *(volatile uint32_t *)(desc + 0x6e4u) |
                          *(volatile uint32_t *)(desc + 0x6f8u) |
                          *(volatile uint32_t *)(desc + 0x70cu) |
                          *(volatile uint32_t *)(desc + 0x714u);
            if (cc == 0u) {
                *(volatile uint32_t *)(desc + 0x71cu) = 1u;
                *(volatile uint32_t *)(desc + 0x720u) = (uint32_t)lv;
                *(volatile uint32_t *)(desc + 0x724u) = 0u;
                *(volatile uint32_t *)(desc + 0x728u) = 0u;
                volatile uint32_t *gdbg = (volatile uint32_t *)(NOVA_IO_MBOX_PA + 80u);
                *gdbg = ((*gdbg + 1u) & 0x00ffffffu) | ((uint32_t)lv << 24);
            }
        }
    }
    return mode;
}

void grain_off(void);

int  grain_set(int st, int sz)
{
    (void)sz;
    if (st <= 0) { grain_off(); return 0; }
    if (st > 3) st = 3;
    g_grain_cfg = 0x80000000u | (uint32_t)st;
    g_grain_st  = 0x100u | (uint32_t)st;
    volatile nova_io_mbox_t *io_emu = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (!g_still_grain_hooked && io_emu->magic != NOVA_IO_MAGIC) {
        if (memcmp((const void *)GX9_STILL_GRAIN_BL_SITE, g_still_grain_bl_orig, 4u) == 0) {
            uint32_t ven[2];
            ven[0] = 0xf000f8dfu; /* ldr.w pc, [pc, #0] */
            ven[1] = ((uint32_t)(unsigned long)gx9_still_grain_prep_hook) | 1u;
            p_code_patch(GX9_STILL_GRAIN_VEN, (const uint8_t *)ven, 8u);
            int32_t off = (int32_t)GX9_STILL_GRAIN_VEN - (int32_t)(GX9_STILL_GRAIN_BL_SITE + 4u);
            uint32_t s  = ((uint32_t)off >> 24) & 1u;
            uint32_t i1 = ((uint32_t)off >> 23) & 1u;
            uint32_t i2 = ((uint32_t)off >> 22) & 1u;
            uint16_t h1 = (uint16_t)(0xf000u | (s << 10) | (((uint32_t)off >> 12) & 0x3ffu));
            uint16_t h2 = (uint16_t)(0xd000u | (((~(i1 ^ s)) & 1u) << 13) |
                                     (((~(i2 ^ s)) & 1u) << 11) | (((uint32_t)off >> 1) & 0x7ffu));
            uint8_t bbuf[4] = { (uint8_t)h1, (uint8_t)(h1 >> 8), (uint8_t)h2, (uint8_t)(h2 >> 8) };
            p_code_patch(GX9_STILL_GRAIN_BL_SITE, bbuf, 4u);
            g_still_grain_hooked = 1u;
        }
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    publish_isp_mbox(g_isp_on);
    return 0;
}
void grain_off(void)
{
    g_grain_cfg = 0u;
    if (g_still_grain_hooked) {
        p_code_patch(GX9_STILL_GRAIN_BL_SITE, g_still_grain_bl_orig, 4u);
        g_still_grain_hooked = 0u;
    }
    g_grain_hooked = 0u;
    __asm__ volatile ("dsb sy" ::: "memory");
    g_grain_st = 0u;
    publish_isp_mbox(g_isp_on);
}
u32  grain_state(void) { return g_grain_st; }
int  g9g_hook_set(int lv) { return (lv > 0) ? grain_set(lv, 0) : (grain_off(), 0); }
void g9g_hook_off(void) {}
int  mg_lmonod_install(void) { publish_isp_mbox(g_isp_on); return 0; }
void mg_lmonod_remove(void)  { publish_isp_mbox(g_isp_on); }
void mg_grain_edit(u8 *img, u32 t, int s)
{
    (void)t;
    if (!img || s <= 0 || s > 3) return;
    /* Verified on GX9 live Venus Engine IP image (0x0739B77C):
     * +0x99a: 4 x u16 detail gain (128 = neutral, 180/228/255 = Low/Std/High)
     * +0x85c: u16 NR level (1 = min menu NR, 0 = NR off for High)
     * +0x1462: u8 NR post-stage copy */
    static const uint16_t sharp_tbl[4] = { 128u, 180u, 228u, 255u };
    static const uint8_t  nr_tbl[4]    = { 3u,   1u,   1u,   0u   };
    uint16_t g = sharp_tbl[s];
    uint16_t nr = nr_tbl[s];
    volatile uint16_t *sp = (volatile uint16_t *)(img + 0x99au);
    sp[0] = g; sp[1] = g; sp[2] = g; sp[3] = g;
    *(volatile uint16_t *)(img + 0x85cu) = nr;
    *(volatile uint8_t  *)(img + 0x1462u) = (uint8_t)nr;
}
/* ==========================================================================
 * Real-HW GX9 V1.5 Tier-2 Video Features:
 *   1. True 24.00p (Cinema 24p): retimes all three 23.98p CMOS sensor timing
 *      records (81 MHz pixel clock: (4089*826+861)=3,378,375 -> (4080*827+840)
 *      =3,375,000 = exact 24.000000 Hz, L-H=+13 within stock 0..+126) + updates
 *      sub-table VD/4 & VD/2 fields + relabels 4K 23.976p encoder entry #24
 *      (0x0435FCEC: w9 6->5, w18 1001->1000, matching stock 4K 24.00p #19).
 *   2. Synchro Scan (sscan): hooks GX9 Tv->lines @ 0x04033766 via veneer
 *      0x04760D00 (orig trampoline @ 0x04760D10) and calls stock ns->lines
 *      @ 0x04033730|1 for 0.01 Hz precision electronic shutter anti-flicker
 *      in S/M / Creative Video modes.
 * All patches verify stock GX9 V1.5 bytes before writing and restore 100% on Off.
 * ========================================================================== */
typedef struct { uint32_t addr; uint8_t n; uint8_t orig[6]; uint8_t val[6]; } gx9_patch_t;

static const gx9_patch_t g_c24_patches[] = {
    /* 4K 23.976p encoder entry #24 (0x0435FCEC): keep stock w9=6 to avoid engine-mode mismatch hang,
     * only update w18 timescale denominator 1001 -> 1000 alongside exact 24.000 Hz sensor retiming! */
    { 0x0435FD34u, 4, { 0xe9, 3, 0, 0 },    { 0xe8, 3, 0, 0 } },    /* w18: timescale den 1001 -> 1000 */
    /* Sensor timing mode 10 (4K 23.98p @ 0x046828D4): H=826,L=861,VD=4090 -> H=827,L=840,VD=4081 */
    { 0x046828DCu, 6, { 0x3a, 3, 0x5d, 3, 0xfa, 0x0f }, { 0x3b, 3, 0x48, 3, 0xf1, 0x0f } },
    { 0x0468274Eu, 2, { 0xfe, 3 },          { 0xfc, 3 } },          /* sub10 +0x46:  1022 -> 1020 */
    { 0x04682810u, 2, { 0xfe, 3 },          { 0xfc, 3 } },          /* sub10 +0x108: 1022 -> 1020 */
    /* Sensor timing mode 5 (23.98p @ 0x0468181C) */
    { 0x04681824u, 6, { 0x3a, 3, 0x5d, 3, 0xfa, 0x0f }, { 0x3b, 3, 0x48, 3, 0xf1, 0x0f } },
    { 0x04681696u, 2, { 0xff, 3 },          { 0xfd, 3 } },          /* sub5  +0x46:  1023 -> 1021 */
    { 0x04681758u, 2, { 0xfd, 7 },          { 0xf8, 7 } },          /* sub5  +0x108: 2045 -> 2040 */
    /* Sensor timing mode 9 (23.98p @ 0x046823C0) */
    { 0x046823C8u, 6, { 0x3a, 3, 0x5d, 3, 0xfa, 0x0f }, { 0x3b, 3, 0x48, 3, 0xf1, 0x0f } },
    { 0x0468223Au, 2, { 0xff, 3 },          { 0xfd, 3 } },          /* sub9  +0x46:  1023 -> 1021 */
    { 0x046822FCu, 2, { 0xfd, 7 },          { 0xf8, 7 } },          /* sub9  +0x108: 2045 -> 2040 */
};
#define GX9_C24_NPATCH (sizeof(g_c24_patches) / sizeof(g_c24_patches[0]))

static int     g_c24s = 0;
static uint8_t g_c24_applied = 0;

static void gx9_c24_restore(void)
{
    if (!g_c24_applied) return;
    for (uint32_t i = 0; i < GX9_C24_NPATCH; i++) {
        p_code_patch(g_c24_patches[i].addr, g_c24_patches[i].orig, g_c24_patches[i].n);
    }
    g_c24_applied = 0;
}

int c24_set(int m)
{
    if (p_recording()) return -1;
    gx9_c24_restore();
    if (m == 0) { g_c24s = 0; return 0; }
    /* Mode 1 (24.00p) and Mode 3 (24.00p FW) both apply GX9's verified exact 24.000 Hz retiming.
     * Mode 2 (23.98p FW) keeps stock 23.98p sensor timing safely untouched. */
    if (m == 1 || m == 3) {
        for (uint32_t i = 0; i < GX9_C24_NPATCH; i++) {
            if (memcmp((const void *)(unsigned long)g_c24_patches[i].addr,
                       g_c24_patches[i].orig, g_c24_patches[i].n) != 0) {
                return (i < 2u) ? -2 : -3;
            }
        }
        for (uint32_t i = 0; i < GX9_C24_NPATCH; i++) {
            p_code_patch(g_c24_patches[i].addr, g_c24_patches[i].val, g_c24_patches[i].n);
        }
        g_c24_applied = 1;
    }
    g_c24s = m;
    return 0;
}
int  c24_state_get(void) { return g_c24s; }
void c24_poll(void) {}
int  c24_reason_get(void) { return 0; }
int  c24_fix_poll(void) { return 0; }
char c24_fixed[40], c24_fix_path[40];
int  c24_full;
int  c24_fw_raw(int on, int e) { (void)on; (void)e; return 0; }

/* ---- Real-HW GX9 Synchro Scan (0.01 Hz precision shutter @ 0x04033766) ---- */
#define GX9_CAP_REC          0x0612B120u
#define GX9_ISO_IDX_PA       0x0613B580u
#define GX9_SSCAN_HOOK_AT    0x04033766u /* push {r4,r5,r6,lr}; mov r4, r1 */
#define GX9_SSCAN_RESUME_AT  0x0403376Au
#define GX9_NS_TO_LINES_FN   0x04033730u
#define GX9_SSCAN_VEN        0x04760D00u /* 8B long-branch veneer -> gx9_sscan_entry */
#define GX9_SSCAN_ORIG_TRAMP 0x04760D10u /* 8B orig prologue + b.w 0x0403376A */

static const uint8_t g_sscan_orig[4] = { 0x70u, 0xb5u, 0x0cu, 0x46u };
static volatile uint32_t g_ss_hz = 0;
static volatile int32_t  g_ss_anchor = 0x7fffffff;
static uint8_t           g_ss_hooked = 0;

static void gx9_enc_bw(uint32_t from, uint32_t to, uint8_t o[4])
{
    int32_t  off = (int32_t)(to & ~1u) - (int32_t)(from + 4u);
    uint32_t s   = ((uint32_t)off >> 24) & 1u;
    uint32_t i1  = ((uint32_t)off >> 23) & 1u;
    uint32_t i2  = ((uint32_t)off >> 22) & 1u;
    uint32_t j1  = (~(i1 ^ s)) & 1u;
    uint32_t j2  = (~(i2 ^ s)) & 1u;
    uint16_t h1  = (uint16_t)(0xf000u | (s << 10) | (((uint32_t)off >> 12) & 0x3ffu));
    uint16_t h2  = (uint16_t)(0x9000u | (j1 << 13) | (j2 << 11) | (((uint32_t)off >> 1) & 0x7ffu));
    o[0] = (uint8_t)h1; o[1] = (uint8_t)(h1 >> 8);
    o[2] = (uint8_t)h2; o[3] = (uint8_t)(h2 >> 8);
}

static int gx9_ss_mode_ok(void)
{
    uint8_t cap0 = *(volatile uint8_t *)GX9_CAP_REC;
    return (cap0 == 0x11u || cap0 == 0x12u); /* S or M exposure mode (incl. Creative Video S/M) */
}

static uint32_t gx9_sscan_entry(int32_t tv, uint32_t timing)
{
    uint32_t hz = g_ss_hz;
    if (hz >= 2400u && hz <= 100000u &&
        tv >= 0 && tv < 0x0a00 &&
        (int16_t)tv == (int16_t)g_ss_anchor &&
        gx9_ss_mode_ok() &&
        timing >= 0x03000000u && timing < 0x1E000000u && (timing & 1u) == 0u) {
        uint32_t q  = 1000000000u / hz;
        uint32_t r  = 1000000000u % hz;
        uint32_t ns = q * 100u + (r * 100u) / hz;
        uint32_t (*ns_to_lines)(uint32_t, uint32_t) =
            (uint32_t (*)(uint32_t, uint32_t))(GX9_NS_TO_LINES_FN | 1u);
        uint32_t n  = ns_to_lines(ns, timing);
        uint32_t k  = *(volatile uint16_t *)(timing + 0x12u);
        uint32_t vd = *(volatile uint16_t *)(timing + 0x04u);
        uint32_t mg = *(volatile uint16_t *)(timing + 0x0cu);
        if (n < k) n = k;
        if (vd > mg + k && n > vd - mg) n = vd - mg;
        return n;
    }
    uint32_t (*orig_tv_to_lines)(int32_t, uint32_t) =
        (uint32_t (*)(int32_t, uint32_t))(GX9_SSCAN_ORIG_TRAMP | 1u);
    return orig_tv_to_lines(tv, timing);
}

int sscan_set(u32 hz)
{
    if (hz < 2400u || hz > 100000u) return -1;
    if (!gx9_ss_mode_ok()) return -3;
    g_ss_anchor = (int32_t)GX9_TV_CUR;
    g_ss_hz = hz;
    if (!g_ss_hooked) {
        if (memcmp((const void *)GX9_SSCAN_HOOK_AT, g_sscan_orig, 4u) != 0) {
            g_ss_hz = 0;
            return -1;
        }
        /* 1. Build orig trampoline at 0x04760D10: orig 4B + b.w 0x0403376A */
        uint8_t tramp[8];
        memcpy(tramp, g_sscan_orig, 4u);
        gx9_enc_bw(GX9_SSCAN_ORIG_TRAMP + 4u, GX9_SSCAN_RESUME_AT, tramp + 4);
        p_code_patch(GX9_SSCAN_ORIG_TRAMP, tramp, 8u);
        /* 2. Build long-branch veneer at 0x04760D00: ldr.w pc, [pc, #0]; .word entry|1 */
        uint32_t ven[2];
        ven[0] = 0xf000f8dfu;
        ven[1] = ((uint32_t)(unsigned long)gx9_sscan_entry) | 1u;
        p_code_patch(GX9_SSCAN_VEN, (const uint8_t *)ven, 8u);
        /* 3. Patch 0x04033766 -> b.w 0x04760D00 */
        uint8_t bw[4];
        gx9_enc_bw(GX9_SSCAN_HOOK_AT, GX9_SSCAN_VEN, bw);
        p_code_patch(GX9_SSCAN_HOOK_AT, bw, 4u);
        g_ss_hooked = 1;
    }
    return 0;
}
void sscan_off(void)
{
    g_ss_hz = 0;
    if (g_ss_hooked) {
        p_code_patch(GX9_SSCAN_HOOK_AT, g_sscan_orig, 4u);
        g_ss_hooked = 0;
    }
}
void sscan_poll(void)
{
    if (g_ss_hz && gx9_ss_mode_ok()) {
        int16_t cur = GX9_TV_CUR;
        if (cur != (int16_t)g_ss_anchor) g_ss_anchor = (int32_t)cur;
    }
}
/* Real-HW GX9 M-mode Exposure Compensation (ECM) via CAP_REC @ 0x0612B120 (verified live!)
 * byte +0 = mode (0x12 = M), byte +6 bit 4 (0x10) = EC available. */
static int g_ecm_on = 0, g_ecm_autoiso = 0;

void ecm_set(int on, int autoiso_only)
{
    g_ecm_on = on ? 1 : 0;
    g_ecm_autoiso = autoiso_only ? 1 : 0;
    publish_isp_mbox(g_isp_on);
}
void ecm_poll(void)
{
    volatile uint8_t *cap = (volatile uint8_t *)GX9_CAP_REC;
    if (cap[0] != 0x12u) return; /* only in M mode */
    uint8_t b6 = cap[6];
    uint8_t want = (uint8_t)(g_ecm_on && (!g_ecm_autoiso || (*(volatile uint8_t *)GX9_ISO_IDX_PA <= 1u)));
    if (want && !(b6 & 0x10u)) {
        cap[6] = (uint8_t)(b6 | 0x10u);
        __asm__ volatile ("dsb sy" ::: "memory");
    } else if (!want && (b6 & 0x10u)) {
        cap[6] = (uint8_t)(b6 & ~0x10u);
        __asm__ volatile ("dsb sy" ::: "memory");
    }
}
static int g_ucs;
int  ucam_init(void) { return 0; }
int  ucam_start_mjpeg(int a, u32 b) { (void)a; (void)b; g_ucs = 1; return 0; }
int  ucam_stop(void) { g_ucs = 0; return 0; }
int  ucam_state(void) { return g_ucs; }
u32  ucam_frames(void) { return 0; }
int  ucam_last_err(void) { return 0; }
void ucam_poll(void) {}
int  ucam_hud_on, ucam_ui_on;
static hud_stats g_hs;
int  hud_installed(void) { return 1; }
const hud_stats *hud_get_stats(void) { g_hs.presents++; return &g_hs; }

/* Remaining GX80-only / g9_* stubs */
char _end[4096];
void fn_extra_set(int a, int b) { (void)a; (void)b; }
void nova_request_open(void) {}
/* G9P: Auto ISO / Min Shutter / Exposure Offset & Night Mode wired to GX9 QEMU */
/* Real-HW GX9 V1.5 Extended Auto-ISO / Min Shutter Speed tables (verified @ 0x04370A34..0x04370A98)
 * Includes Dual I.S. / OIS / standard program-line variants (0x04370A54/64/74/84)! */
static const uint32_t g_ae_addrs[7] = {
    0x04370A34u, /* standard P/A Auto-ISO:  00 06 00 01 00 05 */
    0x04370A54u, /* Dual I.S. / OIS var 1:  00 06 00 01 00 05 */
    0x04370A64u, /* Dual I.S. / OIS var 2:  e8 06 00 01 00 05 */
    0x04370A74u, /* Dual I.S. / OIS var 3:  a5 06 00 01 00 05 */
    0x04370A84u, /* extended Auto-ISO var:  00 06 00 01 00 05 */
    0x04370A44u, /* flash table 1:          00 06 00 01 00 01 */
    0x04370A98u, /* flash table 2:          00 06 00 01 00 03 */
};
static const uint8_t g_ae_orig[7][6] = {
    { 0x00, 0x06, 0x00, 0x01, 0x00, 0x05 },
    { 0x00, 0x06, 0x00, 0x01, 0x00, 0x05 },
    { 0xe8, 0x06, 0x00, 0x01, 0x00, 0x05 },
    { 0xa5, 0x06, 0x00, 0x01, 0x00, 0x05 },
    { 0x00, 0x06, 0x00, 0x01, 0x00, 0x05 },
    { 0x00, 0x06, 0x00, 0x01, 0x00, 0x01 },
    { 0x00, 0x06, 0x00, 0x01, 0x00, 0x03 },
};
static uint8_t g_ae_patched = 0;

static int16_t gx9_iso_to_sv(uint16_t iso)
{
    static const uint16_t t[25] = {
        100, 125, 160, 200, 250, 320, 400, 500, 640, 800, 1000, 1250, 1600,
        2000, 2500, 3200, 4000, 5000, 6400, 8000, 10000, 12800, 16000, 20000, 25600
    };
    uint32_t best = 0;
    int32_t bd = 0x7fffffff;
    for (uint32_t k = 0; k < 25u; k++) {
        int32_t d = (int32_t)t[k] - (int32_t)iso;
        if (d < 0) d = -d;
        if (d < bd) { bd = d; best = k; }
    }
    return (int16_t)((256u * best + 1u) / 3u);
}

/* Real-HW GX9 Video Auto-ISO Ceiling (0x041FB1D8: movw r9, #0x500 -> 40 f2 00 59) */
#define GX9_MOV_ISOHI_SITE 0x041FB1D8u
static const uint8_t g_mov_isohi_orig[4] = { 0x40, 0xf2, 0x00, 0x59 };
static uint8_t g_mov_isohi_patched = 0;

static void gx9_enc_movw(uint8_t out[4], uint32_t rd, uint32_t imm)
{
    uint16_t h1 = (uint16_t)(0xf240u | ((imm >> 1) & 0x400u) | ((imm >> 12) & 0xfu));
    uint16_t h2 = (uint16_t)(((imm << 4) & 0x7000u) | (rd << 8) | (imm & 0xffu));
    out[0] = (uint8_t)h1; out[1] = (uint8_t)(h1 >> 8);
    out[2] = (uint8_t)h2; out[3] = (uint8_t)(h2 >> 8);
}

int  g9_ae_init(void) { return 0; }
int  g9_ae_apply(int a)
{
    (void)a;
    static const uint16_t isolo_tbl[17] = {
        0, 100, 125, 160, 200, 250, 320, 400, 500, 640, 800, 1000, 1250, 1600, 2000, 2500, 3200
    };
    static const uint16_t isohi_tbl[23] = {
        0, 200, 250, 320, 400, 500, 640, 800, 1000, 1250, 1600, 2000, 2500,
        3200, 4000, 5000, 6400, 8000, 10000, 12800, 16000, 20000, 25600
    };
    int ilo  = (cfg.g9_isolo  >= 0 && cfg.g9_isolo  < 17) ? cfg.g9_isolo  : 0;
    int ihi  = (cfg.g9_isohi  >= 0 && cfg.g9_isohi  < 23) ? cfg.g9_isohi  : 0;
    int ivhi = (cfg.g9_isohiv >= 0 && cfg.g9_isohiv < 23) ? cfg.g9_isohiv : 0;
    int mss  = (cfg.g9_minss  >= 0 && cfg.g9_minss  <= 43) ? cfg.g9_minss : 0;

    int16_t tv_thr = (mss  > 0) ? (int16_t)(3584 - (int32_t)((256u * (uint32_t)(mss - 1) + 1u) / 3u)) : (int16_t)0x0600;
    int16_t sv_lo  = (ilo  > 0) ? gx9_iso_to_sv(isolo_tbl[ilo])  : (int16_t)0x0100;
    int16_t sv_hi  = (ihi  > 0) ? gx9_iso_to_sv(isohi_tbl[ihi])  : (int16_t)0x0500;
    int16_t sv_vhi = (ivhi > 0) ? gx9_iso_to_sv(isohi_tbl[ivhi]) : (int16_t)0x0500;
    if (sv_lo > sv_hi) sv_lo = sv_hi;

    /* Verify all 7 stock GX9 V1.5 Auto-ISO table entries before patching */
    if (!g_ae_patched) {
        int ok = 1;
        for (int i = 0; i < 7; i++) {
            if (memcmp((const void *)(unsigned long)g_ae_addrs[i], g_ae_orig[i], 6u) != 0) {
                ok = 0; break;
            }
        }
        if (ok) g_ae_patched = 1u;
    }
    if (g_ae_patched) {
        for (int i = 0; i < 7; i++) {
            uint8_t rec[6];
            memcpy(rec, g_ae_orig[i], 6u);
            if (mss > 0 && (i < 5 || cfg.g9_minss_flash)) {
                rec[0] = (uint8_t)(tv_thr & 0xff);
                rec[1] = (uint8_t)((tv_thr >> 8) & 0xff);
            }
            if (ilo > 0) {
                rec[2] = (uint8_t)(sv_lo & 0xff);
                rec[3] = (uint8_t)((sv_lo >> 8) & 0xff);
            }
            if (ihi > 0 && i < 5) {
                rec[4] = (uint8_t)(sv_hi & 0xff);
                rec[5] = (uint8_t)((sv_hi >> 8) & 0xff);
            }
            p_code_patch(g_ae_addrs[i], rec, 6u);
        }
    }
    /* Patch Movie Auto-ISO ceiling (0x041FB1D8: movw r9, #vhi) */
    if (ivhi > 0 && sv_vhi != 0x0500) {
        if (g_mov_isohi_patched || memcmp((const void *)GX9_MOV_ISOHI_SITE, g_mov_isohi_orig, 4u) == 0) {
            uint8_t insn[4];
            gx9_enc_movw(insn, 9u, (uint32_t)(uint16_t)sv_vhi);
            p_code_patch(GX9_MOV_ISOHI_SITE, insn, 4u);
            g_mov_isohi_patched = 1u;
        }
    } else if (g_mov_isohi_patched) {
        p_code_patch(GX9_MOV_ISOHI_SITE, g_mov_isohi_orig, 4u);
        g_mov_isohi_patched = 0u;
    }
    publish_isp_mbox(g_isp_on);
    return 0;
}
void g9_ae_remove(void)
{
    if (g_ae_patched) {
        for (int i = 0; i < 7; i++) {
            p_code_patch(g_ae_addrs[i], g_ae_orig[i], 6u);
        }
        g_ae_patched = 0u;
    }
    if (g_mov_isohi_patched) {
        p_code_patch(GX9_MOV_ISOHI_SITE, g_mov_isohi_orig, 4u);
        g_mov_isohi_patched = 0u;
    }
    publish_isp_mbox(g_isp_on);
}

/* Real-HW GX9 4K Video Bitrate Override (100 / 125 / 150 / 200 Mbps)
 * Verified 3840x2160 + 3328x2496 30p (Open Gate) 100M/96M encoder table entries */
static const uint32_t g_br4k_entries[6] = {
    0x0435F620u, 0x0435F694u, 0x0435F7F0u, 0x0435F864u, 0x0435FAA8u, 0x0435FCECu
};
static int g_br4k_last = -1;
static uint8_t g_br4k_ok = 0;

static void gx9_br4k_poll(void)
{
    int want = cfg.br4k;
    if (want < 0 || want > 3) want = 0;
    if (want == g_br4k_last) return;
    if (p_recording()) return; /* never touch encoder bitrate while recording */
    if (!g_br4k_ok) {
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            volatile uint32_t *e = (volatile uint32_t *)(unsigned long)g_br4k_entries[i];
            if (e[0x14 / 4] != 100000000u || e[0x44 / 4] != 96000000u || e[0x4c / 4] != 2u) {
                ok = 0; break;
            }
        }
        if (!ok) { g_br4k_last = want; return; }
        g_br4k_ok = 1u;
    }
    static const uint32_t pk_tbl[4] = { 100000000u, 125000000u, 150000000u, 200000000u };
    uint32_t pk  = pk_tbl[want];
    uint32_t tg  = (pk / 100u) * 96u;
    /* CRITICAL: GX9 stock encoder NEVER uses w19(cls) > 2 (even genuine 200M FHD keeps cls=2!).
     * Writing cls=3/4 hangs the H.264 encoder so recording cannot stop or power off! */
    uint32_t cls = 2u;
    for (int i = 0; i < 6; i++) {
        uint32_t base = g_br4k_entries[i];
        p_code_patch(base + 0x14u, (const u8 *)&pk,  4u);
        p_code_patch(base + 0x44u, (const u8 *)&tg,  4u);
        p_code_patch(base + 0x4cu, (const u8 *)&cls, 4u);
    }
    g_br4k_last = want;
}
/* Real-HW GX9 MP4 FHD 60p/50p Bitrate Unlock (28 / 42 Mbps)
 * Verified 1920x1088 MP4 59.94p (0x043601E8) & 50.00p (0x0436025C) entries.
 * 42M stays smooth on real GX9 hardware without stuttering (cls=1, Level 4.2). */
int gx9_brfhd = 0; /* 0=Camera 28M, 1=42M */
static const uint32_t g_brfhd_entries[2] = { 0x043601E8u, 0x0436025Cu };
static int g_brfhd_last = -1;
static uint8_t g_brfhd_ok = 0;

static void gx9_brfhd_poll(void)
{
    int want = gx9_brfhd;
    if (want < 0 || want > 1) want = 0;
    if (want == g_brfhd_last) return;
    if (p_recording()) return; /* never touch encoder bitrate while recording */
    if (!g_brfhd_ok) {
        int ok = 1;
        for (int i = 0; i < 2; i++) {
            volatile uint32_t *e = (volatile uint32_t *)(unsigned long)g_brfhd_entries[i];
            if (e[0x14 / 4] != 28000000u || e[0x44 / 4] != 27000000u || e[0x4c / 4] != 1u) {
                ok = 0; break;
            }
        }
        if (!ok) { g_brfhd_last = want; return; }
        g_brfhd_ok = 1u;
    }
    static const uint32_t pk_tbl[2] = { 28000000u, 42000000u };
    static const uint32_t tg_tbl[2] = { 27000000u, 40320000u };
    uint32_t pk  = pk_tbl[want];
    uint32_t tg  = tg_tbl[want];
    for (int i = 0; i < 2; i++) {
        uint32_t base = g_brfhd_entries[i];
        p_code_patch(base + 0x14u, (const u8 *)&pk, 4u);
        p_code_patch(base + 0x44u, (const u8 *)&tg, 4u);
    }
    g_brfhd_last = want;
}

static void gx9_vq_poll(void) {}

/* GX9-native replacements for feat.c's br_apply() and feat_apply_video():
 * Eliminates all GX80 hardcoded function calls (0x00341302/0x0033c83a/0x0033dca8)
 * that caused immediate HardFault reboot on real GX9 when selecting Hidden Quality / 4K Bitrate / 24p! */
void gx9_br_apply(void)
{
    gx9_br4k_poll();
    gx9_brfhd_poll();
}

/* Real-HW GX9 Native Open Gate 4:3 30p/25p (3328x2496 29.97p/25p 100M MP4 + AAC) — Approach A:
 * Minimal 9-site surgical route leveraging GX9's own factory-calibrated pipelines:
 * - ZERO IMX272 sensor edits, ZERO Table #1 edits, ZERO c84[+0x0a] aspect overrides (avoids 0x040A747A deadlock!)
 * - Auto-scoped strictly to MP4 4K 30p (rfmt == 5, rq == 3, kp4 == 0); 4K 24p / FHD / 4K Photo
 *   automatically restore to 100% stock via gx9_og_poll().
 * 1. Movie key 0x78 (4K 30p MP4+AAC @ 0x04445F10): f8 8->6, engine_mode (32,33)->(36,37)
 * 2. Camera ID (0x041AE94E/52): PAL 0x2d->0x33, NTSC 0x0b->0x11 (Table #1[14] LVM 31 Mode 4 + 0x05ecd094 24MB ring)
 * 3. Native 4:3 Anamorphic ISP predicate (0x041AEC4C/52): 0x34->0x33, 0x13->0x11 -> automatically selects
 *    ISP resizer mode 5 (3328x2496 + 320x240 thumb @ 0x040A6C16), sensor-to-ISP scale 0x5cf (0x0402FFDC),
 *    output window 3328x2496 (0x0402F5C2), crop scale 0x63b (0x041F843A), and ISP flag r11=2 (0x040A7320)!
 * 4. Capture input window (0x04030662 + 0x0402F70C): 16:9->4:3 index 0 + Mode 4 3568x2676 input (still Mode 7/8 untouched) */
static const gx9_patch_t g_og_patches[] = {
    /* 1. Movie key 0x78 (4K 30p MP4+AAC): f8 8->6, engine_mode (32,33)->(36,37) */
    { 0x04445F30u, 4, { 8,0,0,0 },      { 6,0,0,0 } },
    { 0x04445F3Cu, 4, { 32,0,0,0 },     { 36,0,0,0 } },
    { 0x04445F40u, 4, { 33,0,0,0 },     { 37,0,0,0 } },
    /* 2. Camera ID: MP4 4K 30p/25p -> 0x11 (NTSC Table #1[14] LVM 31) / 0x33 (PAL Table #2[11] LVM 32) */
    { 0x041AE94Eu, 2, { 0x2du, 0x27u }, { 0x33u, 0x27u } },
    { 0x041AE952u, 2, { 0x0bu, 0x27u }, { 0x11u, 0x27u } },
    /* 3. Native 4:3 Anamorphic ISP predicate 0x041AEC4A: recognize cam_id 0x11 / 0x33 */
    { 0x041AEC4Cu, 2, { 0x34u, 0x28u }, { 0x33u, 0x28u } },
    { 0x041AEC52u, 2, { 0x13u, 0x28u }, { 0x11u, 0x28u } },
    /* 4. Capture window: 16:9->4:3 index (GX80 0x000fa7fa equiv) + Mode 4 3568x2676 input */
    { 0x04030662u, 2, { 0x02u, 0x20u }, { 0x00u, 0x20u } },
    { 0x0402F70Cu, 2, { 0x80u, 0xb3u }, { 0x00u, 0xbfu } },
};
#define GX9_OG_NPATCH (sizeof(g_og_patches) / sizeof(g_og_patches[0]))
static uint8_t g_og_want = 0;
static uint8_t g_og_applied = 0;
int og_uv = 0;

static int gx9_is_mp4_4k30_mode(void)
{
    uint8_t sp   = *(volatile uint8_t *)(0x06352E08u + 0x12Cu);
    uint8_t rfmt = *(volatile uint8_t *)(0x06352E08u + 0x156u);
    uint8_t rq   = *(volatile uint8_t *)(0x06352E08u + 0x155u);
    uint8_t kp4  = *(volatile uint8_t *)(0x06352C84u + 0x148u);
    return (sp == 0u && kp4 == 0u && rfmt == 5u && rq == 3u) ? 1 : 0;
}

static int gx9_og_sites_valid(int *all_val_out)
{
    int all_val = 1;
    for (uint32_t i = 0; i < GX9_OG_NPATCH; i++) {
        const void *p = (const void *)(unsigned long)g_og_patches[i].addr;
        int is_val  = (memcmp(p, g_og_patches[i].val,  g_og_patches[i].n) == 0);
        int is_orig = (memcmp(p, g_og_patches[i].orig, g_og_patches[i].n) == 0);
        if (!is_val && !is_orig) return 0;
        if (!is_val) all_val = 0;
    }
    if (all_val_out) *all_val_out = all_val;
    return 1;
}

static void gx9_og_poll(void)
{
    if (p_recording()) return;
    if (cfg.open_gate != (int)g_og_want) g_og_want = cfg.open_gate ? 1u : 0u;
    int all_val = 0;
    if (!gx9_og_sites_valid(&all_val)) return;
    if (all_val) g_og_applied = 1u;
    int want_hw = (g_og_want && gx9_is_mp4_4k30_mode()) ? 1 : 0;
    if (want_hw == (int)g_og_applied) return;
    if (want_hw) {
        for (uint32_t i = 0; i < GX9_OG_NPATCH; i++) {
            p_code_patch(g_og_patches[i].addr, g_og_patches[i].val, g_og_patches[i].n);
        }
        g_og_applied = 1u;
    } else {
        for (uint32_t i = GX9_OG_NPATCH; i-- > 0;) {
            p_code_patch(g_og_patches[i].addr, g_og_patches[i].orig, g_og_patches[i].n);
        }
        g_og_applied = 0u;
    }
}

int og_state(void)     { return g_og_want ? 1 : 0; }
int og_is24(void)      { return 0; } /* suppress GX80 S_BASE+0x1db auto-off check in feat.c:1375 */
int og_is24c(void)     { return 0; }
int og_is24c23(void)   { return 0; }
int og_fh_active(void) { return g_og_applied ? 1 : 0; }
void og_uv_changed(void) {}
int og_fh_poll(void)   { return 0; }

int og_set(int mode)
{
    if (p_recording()) return -2;
    int all_val = 0;
    if (!gx9_og_sites_valid(&all_val)) return -1;
    if (all_val) g_og_applied = 1u;
    g_og_want = mode ? 1u : 0u;
    gx9_og_poll();
    return 0;
}

extern void gx9_set_status(const char *s);
void feat_apply_video(void)
{
    if (p_recording()) return;
    int og_prev = og_state(), c24_prev = c24_state_get();
    if (cfg.vq > 0 && c24_prev) cfg.vq = 0;
    if (cfg.c24 > 1) cfg.c24 = 1;
    if (cfg.open_gate && cfg.c24) {
        /* Mutually exclusive: keep whichever the user just switched on */
        if (cfg.open_gate != og_prev) cfg.c24 = 0;
        else cfg.open_gate = 0;
    }
    if (cfg.open_gate != og_state()) {
        int r = og_set(cfg.open_gate);
        if (r < 0) cfg.open_gate = og_state();
        else gx9_set_status(cfg.open_gate
            ? "Open Gate 4:3 30p \xe5\xb7\xb2\xe5\xbc\x80\xe5\x90\xaf\xef\xbc\x88MP4 4K 30p \xe7\x94\x9f\xe6\x95\x88\xef\xbc\x89"
            : "Open Gate \xe5\xb7\xb2\xe5\x85\xb3\xe9\x97\xad");
    }
    if (cfg.c24 != c24_state_get()) {
        int r = c24_set(cfg.c24);
        if (r < 0) cfg.c24 = c24_state_get();
        else gx9_set_status(cfg.c24
            ? "4K \xe7\x9c\x9f 24.00p \xe5\xb7\xb2\xe5\xbc\x80\xe5\x90\xaf"
            : "4K \xe7\x9c\x9f 24.00p \xe5\xb7\xb2\xe5\x85\xb3\xe9\x97\xad");
    }
    if (cfg.open_gate == og_prev && cfg.c24 == c24_prev) {
        gx9_set_status("4K \xe7\xa0\x81\xe7\x8e\x87\xe5\xb7\xb2\xe6\x9b\xb4\xe6\x96\xb0");
    }
    gx9_og_poll();
    gx9_vq_poll();
    gx9_br4k_poll();
    gx9_brfhd_poll();
}

/* Real-HW GX9 AF Point Scope / MF Assist magnification (verified @ 0x06350876 from 0x041E2A7E) */
#define GX9_MFA_MAG_PA  0x06350876u
static uint16_t g_mfa_orig = 0;
static uint8_t  g_mfa_saved = 0;

int  g9_afscope_init(void) { return 0; }
int  g9_afscope_apply(int a)
{
    (void)a;
    static const uint16_t mag_tbl[4] = { 0u, 300u, 600u, 1000u }; /* Off, 3x, 6x, 10x */
    int idx = (cfg.g9_af_mag >= 0 && cfg.g9_af_mag <= 3) ? cfg.g9_af_mag : 0;
    if (idx == 0) {
        if (g_mfa_saved) {
            *(volatile uint16_t *)GX9_MFA_MAG_PA = g_mfa_orig;
            g_mfa_saved = 0u;
        }
        return 0;
    }
    if (!g_mfa_saved) {
        g_mfa_orig = *(volatile uint16_t *)GX9_MFA_MAG_PA;
        g_mfa_saved = 1u;
    }
    *(volatile uint16_t *)GX9_MFA_MAG_PA = mag_tbl[idx];
    __asm__ volatile ("dsb sy" ::: "memory");
    return 0;
}
void g9_afscope_remove(void)
{
    if (g_mfa_saved) {
        *(volatile uint16_t *)GX9_MFA_MAG_PA = g_mfa_orig;
        g_mfa_saved = 0u;
    }
}
u32  g9_fn_hold_mask(void) { return 0; }
int  g9_fn_run(int a) { (void)a; return 0; }
void g9_fn_set_hold_id(int a) { (void)a; }
int  g9_fnx_init(void) { return 0; }
int  g9_fnx_apply(int a) { (void)a; return 0; }
void g9_fnx_remove(void) {}
int  g9_fnx_oplock(void) { return 0; }

/* Real-HW GX9 V1.5 Night Mode (AVIO MTX gamma curve @ 0x05EC3E34 / 0x7C05646C + HW_SAT @ 0x7C056418)
 * Verified from 0x040896B8 ("avio_lcdevf_venus_MTX"): identical hardware layout to GX80 g9_night.c! */
#define GX9_MTX_OUT   0x05EC3E34u
#define GX9_MTX_STATE 0x05EC3E38u
#define GX9_MTX_TABLE 0x05EC3E40u
#define GX9_HW_MTX    0x7C05646Cu
#define GX9_HW_SAT    0x7C056418u
#define GX9_MTX_WORDS 33u

static uint8_t  g_night_on = 0;
static uint8_t  g_vlog_mtx_on = 0;
static uint8_t  g_night_have_orig = 0;
static uint32_t g_night_orig[2 * GX9_MTX_WORDS];
static uint32_t g_night_want[2][GX9_MTX_WORDS];
static uint16_t g_night_fw_sat = 0x40u;
static uint8_t  g_night_sat_forced = 0; /* 1=night luma(0), 2=vlog assist(1.375x) */
extern int gx9_vlog_assist;

#ifdef GX9_ND_TEST
#include "gx9_nd.inc"
#endif

static void gx9_mtx_build_ch(uint32_t *w, uint32_t inc)
{
    uint32_t pair = inc | (inc << 16);
    w[0] = 1u;
    w[1] = 0x44444444u;
    w[2] = 0x44444444u;
    for (uint32_t k = 0; k < 8u; k++) w[3u + k] = pair;
}

/* Display-only V-Log L -> Rec.709 16-segment hardware AVIO MTX curve (sum = 255):
 * Crushes V-Log black pedestal (32 -> 4), expands shadow/midtone contrast, smooth highlight roll-off.
 * Runs purely in AVIO LCD/EVF display hardware — ZERO effect on recorded MP4/JPEG even while recording! */
static void gx9_mtx_build_vlog709(uint32_t *w)
{
    static const uint8_t inc[16] = { 1, 3, 14, 24, 30, 30, 27, 23, 20, 18, 16, 14, 12, 10, 8, 5 };
    w[0] = 1u;
    w[1] = 0x44444444u;
    w[2] = 0x44444444u;
    for (uint32_t k = 0; k < 8u; k++) {
        w[3u + k] = (uint32_t)inc[k * 2u] | ((uint32_t)inc[k * 2u + 1u] << 16);
    }
}

static uint32_t gx9_mtx_lv_inc(int lv)
{
    if (lv < 1) lv = 1;
    if (lv > 5) lv = 5;
    return (16u * (uint32_t)lv + 2u) / 5u; /* 3, 6, 10, 13, 16 */
}

static void gx9_mtx_write_table(int restore)
{
    volatile uint32_t *tab = (volatile uint32_t *)GX9_MTX_TABLE;
    for (uint32_t out = 0; out < 2u; out++) {
        for (uint32_t i = 0; i < GX9_MTX_WORDS; i++) {
            tab[i * 2u + out] = restore ? g_night_orig[i * 2u + out] : g_night_want[out][i];
        }
    }
    uint32_t act = *(volatile uint32_t *)GX9_MTX_OUT;
    if (act > 1u) act = 0u;
    *(volatile uint32_t *)GX9_MTX_STATE = act;
    __asm__ volatile ("dsb sy" ::: "memory");
}

static void gx9_night_sat_update(void)
{
    volatile uint32_t *sat = (volatile uint32_t *)GX9_HW_SAT;
    uint32_t reg = *sat;
    uint16_t v = (uint16_t)(reg & 0xffffu);
    int mode = (g_night_on && cfg.g9_night_luma) ? 1 : (g_vlog_mtx_on ? 2 : 0);
    if (mode == 1) {
        if (g_night_sat_forced == 0u && v != 0u) g_night_fw_sat = v;
        if (v != 0u) *sat = (reg & 0xffff0000u);
        g_night_sat_forced = 1u;
    } else if (mode == 2) {
        if (g_night_sat_forced == 0u && v != 0u) g_night_fw_sat = v;
        uint16_t target = (uint16_t)(((uint32_t)g_night_fw_sat * 11u) >> 3); /* 1.375x V-709 sat */
        if (target > 0xffu) target = 0xffu;
        if (v != target) *sat = (reg & 0xffff0000u) | (uint32_t)target;
        g_night_sat_forced = 2u;
    } else if (g_night_sat_forced) {
        *sat = (reg & 0xffff0000u) | (uint32_t)g_night_fw_sat;
        g_night_sat_forced = 0u;
    }
}

void g9_night_remove(void);
int  g9_night_init(void) { return 0; }
int  g9_night_apply(int a)
{
    (void)a;
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    int lcd_on = cfg.g9_night_lcd ? 1 : 0;
    int evf_on = cfg.g9_night_evf ? 1 : 0;
    int on = (lcd_on || evf_on);
    int lv = lcd_on ? cfg.g9_night_lcdlv : cfg.g9_night_evflv;
    if (lv < 1) lv = 1;
    if (lv > 5) lv = 5;

    if (!on) {
        g9_night_remove();
        return 0;
    }

    if (!g_night_have_orig) {
        volatile uint32_t *tab = (volatile uint32_t *)GX9_MTX_TABLE;
        for (uint32_t i = 0; i < GX9_MTX_WORDS; i++) {
            g_night_orig[i * 2u]      = tab[i * 2u];
            g_night_orig[i * 2u + 1u] = tab[i * 2u + 1u];
        }
        g_night_have_orig = 1u;
    }

    for (uint32_t out = 0; out < 2u; out++) {
        int en = (out == 0u) ? lcd_on : evf_on;
        int olv = (out == 0u) ? cfg.g9_night_lcdlv : cfg.g9_night_evflv;
        if (!en) {
            for (uint32_t i = 0; i < GX9_MTX_WORDS; i++) g_night_want[out][i] = g_night_orig[i * 2u + out];
        } else {
            gx9_mtx_build_ch(&g_night_want[out][0],  gx9_mtx_lv_inc(olv)); /* R */
            gx9_mtx_build_ch(&g_night_want[out][11], 0u);                  /* G -> 0 */
            gx9_mtx_build_ch(&g_night_want[out][22], 0u);                  /* B -> 0 */
        }
    }

    g_night_on = (uint8_t)lv;
#ifdef GX9_ND_TEST
    g_nd_mtx_on = 0;
    g_vlog_mtx_on = 0;
#endif
    gx9_mtx_write_table(0);
    gx9_night_sat_update();

    /* Also publish to QEMU mailbox so QEMU virtual LCD stays in sync */
    io->night_mode = g_night_on;
    io->night_luma = (uint8_t)(cfg.g9_night_luma ? 1u : 0u);
    __asm__ volatile ("dsb sy" ::: "memory");
    return 0;
}
void g9_night_remove(void)
{
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (g_night_on && g_night_have_orig) {
        gx9_mtx_write_table(1);
    }
    g_night_on = 0u;
    gx9_night_sat_update();
    io->night_mode = 0u;
    __asm__ volatile ("dsb sy" ::: "memory");
}
void g9_night_poll(void)
{
    int want_vlog = (!g_night_on && !g_ab_bypass && gx9_vlog_assist &&
                     (cfg.look == 95 || cfg.look == 96 ||
                      (GX9_PHOTO_STYLE == 0x0fu && !cfg.look && !cfg.lut))) ? 1 : 0;
#ifdef GX9_ND_TEST
    int want_nd = gx9_nd_preview();
    if (want_nd) want_vlog = 0;
    if (g_nd_mtx_on && !want_nd) {
        g_nd_mtx_on = 0;
        if (!g_night_on && !want_vlog) gx9_mtx_write_table(1);
    }
    if ((want_nd && want_nd != g_nd_mtx_on) || (want_vlog && !g_vlog_mtx_on)) {
#else
    if (want_vlog && !g_vlog_mtx_on) {
#endif
        if (!g_night_have_orig) {
            volatile uint32_t *tab = (volatile uint32_t *)GX9_MTX_TABLE;
            for (uint32_t i = 0; i < GX9_MTX_WORDS; i++) {
                g_night_orig[i * 2u]      = tab[i * 2u];
                g_night_orig[i * 2u + 1u] = tab[i * 2u + 1u];
            }
            g_night_have_orig = 1u;
        }
        for (uint32_t out = 0; out < 2u; out++) {
#ifdef GX9_ND_TEST
            if (want_nd) {
                for (uint32_t ch = 0; ch < GX9_MTX_WORDS; ch += 11u)
                    gx9_nd_channel(&g_night_want[out][ch], out, ch, want_nd);
                continue;
            }
#endif
            gx9_mtx_build_vlog709(&g_night_want[out][0]);
            gx9_mtx_build_vlog709(&g_night_want[out][11]);
            gx9_mtx_build_vlog709(&g_night_want[out][22]);
        }
        g_vlog_mtx_on = (uint8_t)want_vlog;
#ifdef GX9_ND_TEST
        g_nd_mtx_on = (uint8_t)want_nd;
#endif
        gx9_mtx_write_table(0);
        gx9_night_sat_update();
    } else if (!want_vlog && g_vlog_mtx_on) {
        g_vlog_mtx_on = 0u;
        if (!g_night_on && g_night_have_orig) gx9_mtx_write_table(1);
        gx9_night_sat_update();
    }
    if (!g_night_on && !g_vlog_mtx_on
#ifdef GX9_ND_TEST
        && !g_nd_mtx_on
#endif
    ) return;
    gx9_night_sat_update();
    uint32_t act = *(volatile uint32_t *)GX9_MTX_OUT;
    if (act > 1u) return;
    if (*(volatile uint32_t *)GX9_MTX_STATE != 2u) return;
    volatile uint32_t *hw = (volatile uint32_t *)GX9_HW_MTX;
    for (uint32_t i = 0; i < GX9_MTX_WORDS; i += 11u) {
        if (hw[i] != g_night_want[act][i] || hw[i + 3u] != g_night_want[act][i + 3u]) {
            *(volatile uint32_t *)GX9_MTX_STATE = act;
            break;
        }
    }
}
int  g9_night_active(void) { return g_night_on ? 1 : 0; }
/* Real-HW GX9 Camera Settings Backup/Check/Delete to SD card (A:\NOVACS01.BIN..08.BIN) */
static void g9cs_path(char *dst, int slot)
{
    if (slot < 1) slot = 1;
    if (slot > 9) slot = 9;
    memcpy(dst, "A:\\NOVACS00.BIN", 16u);
    dst[10] = (char)('0' + slot);
}
void g9cs_init(void) {}
int  g9cs_check(int slot)
{
    char path[20];
    static uint8_t hdr[8];
    g9cs_path(path, slot);
    if (p_file_read(path, hdr, 8u) != 8) return -1;
    if (hdr[0] != 'G' || hdr[1] != 'X' || hdr[2] != '9' || hdr[3] != 'S') return -1;
    return 0;
}
int  g9cs_save(int slot, int flags)
{
    (void)flags;
    char path[20];
    static uint8_t snap[8 + 0x800];
    g9cs_path(path, slot);
    snap[0] = 'G'; snap[1] = 'X'; snap[2] = '9'; snap[3] = 'S';
    snap[4] = 1u;  snap[5] = 0u;  snap[6] = 0u;  snap[7] = 0u;
    memcpy(snap + 8, (const void *)0x06138100u, 0x800u);
    return (p_file_write(path, snap, sizeof(snap)) == (int)sizeof(snap)) ? 0 : -1;
}
int  g9cs_delete(int slot)
{
    char path[20];
    g9cs_path(path, slot);
    return p_file_remove(path);
}

int nm_language(void) { return 6; } /* Simplified Chinese for NOVA i18n */

/* ---- Dedicated double-buffered OSD pages + closed-menu transparent HUD plane ----
 * Placed in verified zero-reference High DDR 0x0B100000..0x0BB5FFFF (Uncached 0x1B100000..0x1BB5FFFF),
 * 100% outside Core-3 Linux (0x00120000..0x03DFFFFF) and below Pool 1 (0x0BC00000)! */
#define NOVA_FB0_PA         0x1B440000u
#define NOVA_FB1_PA         0x1B7D0000u
#define NOVA_HUD_PA         0x1B100000u   /* 864 * 480 * 4 = 1.58 MiB transparent overlay */
#define HUD_CACHED_0        0x0B100000u   /* uncached PA 0x1B100000 (NOVA_HUD_PA) */
#define HUD_CACHED_1        0x0B2A0000u   /* uncached PA 0x1B2A0000 (100% isolated from NOVA_FB0/FB1!) */

typedef struct {
    uint32_t cached_base;
    uint16_t x0, x1, y0, y1;
} hud_slot_t;

static volatile uint32_t g_hud_active_slot = 0u; /* 0=none, 1=slot0, 2=slot1 */
static hud_slot_t        g_hud_slots[2];
static uint8_t           g_hud_ping = 0u;
static uint8_t           g_hud_need_full_clear[2] = { 1u, 1u };
static uint16_t          g_hud_prev_y0[2] = { 0u, 0u };
static uint16_t          g_hud_prev_y1[2] = { GX9_OSD_H, GX9_OSD_H };
static uint8_t           g_hud_fb1_touched = 0u;

static u32 g_band_buf[SCR_W * 48];
static u32 g_chip_spr[240 * 32];
static uint32_t g_saved_osd_ptr;
static uint8_t  g_fb_idx;
static uint32_t g_fn_cooldown;
static uint32_t g_tick_cnt;
static uint8_t  g_was_open;
static uint8_t  g_need_redraw;
static uint32_t g_last_tp_seq;
static uint8_t  g_tp_was_down;
static uint32_t g_hud_seq;
static uint32_t g_last_hud_hash;
static volatile uint8_t  g_shutter_flash_ticks = 0;
static volatile uint32_t g_still_jpeg_cnt = 0;
static uint32_t          g_still_jpeg_seen = 0;
static uint8_t           g_prev_chip_on = 0;
static uint32_t          g_prev_chip_hash = 0;
static volatile uint8_t  g_chip_clear_commits = 0;
extern int gx9_comp_guide, gx9_screen_lock, gx9_shutter_flash, gx9_ab_mode;
extern volatile int32_t g_hl_delta;

static inline uint32_t argb_to_rgba(u32 c) { return (c << 8) | (c >> 24); }

static void hud_hline(uint32_t *fb, int x0, int x1, int y, int t, uint32_t rgba_col)
{
    for (int j = 0; j < t; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= (int)GX9_OSD_H) continue;
        uint32_t *row = fb + (uint32_t)yy * GX9_OSD_W;
        for (int x = x0; x < x1; x++) {
            if (x >= 0 && x < (int)GX9_OSD_W) row[x] = rgba_col;
        }
    }
}

static void hud_plot(uint32_t *fb, int x, int y, int thick, uint32_t rgba_col)
{
    for (int dy = 0; dy < thick; dy++) {
        int yy = y + dy;
        if (yy < 0 || yy >= (int)GX9_OSD_H) continue;
        uint32_t *row = fb + (uint32_t)yy * GX9_OSD_W;
        for (int dx = 0; dx < thick; dx++) {
            int xx = x + dx;
            if (xx >= 0 && xx < (int)GX9_OSD_W) row[xx] = rgba_col;
        }
    }
}

static void hud_line(uint32_t *fb, int x0, int y0, int x1, int y1, int thick, uint32_t rgba_col)
{
    int dx = x1 - x0; if (dx < 0) dx = -dx;
    int sx = (x0 < x1) ? 1 : -1;
    int dy = y1 - y0; if (dy < 0) dy = -dy;
    int sy = (y0 < y1) ? 1 : -1;
    int err = (dx > dy ? dx : -dy) / 2;
    for (;;) {
        hud_plot(fb, x0, y0, thick, rgba_col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err;
        if (e2 > -dx) { err -= dy; x0 += sx; }
        if (e2 <  dy) { err += dx; y0 += sy; }
    }
}

static void hud_golden_spiral(uint32_t *fb, int fx0, int fy0, int fx1, int fy1, int orient, uint32_t lc)
{
    int W = fx1 - fx0, H = fy1 - fy0;
    if (W < 32 || H < 32) return;
    uint32_t sub_col = (lc & 0xFFFFFF00u) | 0x68u;
    int flip_x = (orient == 1 || orient == 2);
    int flip_y = (orient == 0 || orient == 1);
    #define MAP_X(lx) (fx0 + (flip_x ? (W - 1 - (lx)) : (lx)))
    #define MAP_Y(ly) (fy0 + (flip_y ? (H - 1 - (ly)) : (ly)))
    int bx0 = 0, by0 = 0, bx1 = W, by1 = H;
    for (int step = 0; step < 7; step++) {
        int bw = bx1 - bx0, bh = by1 - by0;
        if (bw < 8 || bh < 8) break;
        int d = step & 3;
        int px0 = 0, py0 = 0;
        for (int k = 0; k <= 24; k++) {
            int ang = (k * 16384) / 24;
            int cs = g_cos(ang), sn = g_sin(ang);
            int lx = 0, ly = 0;
            if (d == 0) {
                int xm = bx0 + (bw * 382) / 1000;
                if (k == 0) hud_line(fb, MAP_X(xm), MAP_Y(by0), MAP_X(xm), MAP_Y(by1 - 1), 1, sub_col);
                lx = xm + ((bx1 - xm) * cs) / 4096;
                ly = by1 - (bh * sn) / 4096;
            } else if (d == 1) {
                int ym = by0 + (bh * 618) / 1000;
                if (k == 0) hud_line(fb, MAP_X(bx0), MAP_Y(ym), MAP_X(bx1 - 1), MAP_Y(ym), 1, sub_col);
                lx = bx1 - (bw * sn) / 4096;
                ly = ym - ((ym - by0) * cs) / 4096;
            } else if (d == 2) {
                int xm = bx0 + (bw * 618) / 1000;
                if (k == 0) hud_line(fb, MAP_X(xm), MAP_Y(by0), MAP_X(xm), MAP_Y(by1 - 1), 1, sub_col);
                lx = xm - ((xm - bx0) * cs) / 4096;
                ly = by0 + (bh * sn) / 4096;
            } else {
                int ym = by0 + (bh * 382) / 1000;
                if (k == 0) hud_line(fb, MAP_X(bx0), MAP_Y(ym), MAP_X(bx1 - 1), MAP_Y(ym), 1, sub_col);
                lx = bx0 + (bw * sn) / 4096;
                ly = ym + ((by1 - ym) * cs) / 4096;
            }
            int sx = MAP_X(lx), sy = MAP_Y(ly);
            if (k > 0) hud_line(fb, px0, py0, sx, sy, 2, lc);
            px0 = sx; py0 = sy;
        }
        if (d == 0)      bx1 = bx0 + (bw * 382) / 1000;
        else if (d == 1) by0 = by0 + (bh * 618) / 1000;
        else if (d == 2) bx0 = bx0 + (bw * 618) / 1000;
        else             by1 = by0 + (bh * 382) / 1000;
    }
    #undef MAP_X
    #undef MAP_Y
}

static uint16_t g_plain_stable_ticks = 0;
extern int gx9_batt_hud;
extern int gx9_recipe_idx;
void gx9_recipe_apply_live(void);

void gx9_recipe_apply(void);
void gx9_ext_changed(void);
static void gx9_ext_save(void);
static void update_closed_hud(int force);
#include "gx9_float_card.inc"

static uint8_t g_prev_batt_hud_on = 0;
static uint8_t g_batt_clear_commits = 0;
#ifdef GX9_ND_TEST
enum { ND_X = 118, ND_Y = 46, ND_W = 68, ND_H = 26 };
static uint8_t g_prev_nd_frames;
static volatile uint8_t g_nd_clear_commits;
#include "gx9_nd_progress.inc"
#endif
#include "gx9_steady_1a.inc"

/* Render NOVA's closed-menu Overlays (cinema frame guides, outer dim, safe area,
 * composition guides, battery HUD, film status chip) into transparent 864x480 RGBA buffer @ NOVA_HUD_PA. */
static void update_closed_hud(int force)
{
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    char chip_txt[80];
    chip_txt[0] = '\0';
    int chip_kind = 0;
    if (gx9_screen_lock) {
        strcpy(chip_txt, tr("\xe5\xb7\xb2\xe9\x94\x81\xe5\xb1\x8f\xef\xbc\x9a\xe9\x95\xbf\xe6\x8c\x89\xe8\x8f\x9c\xe5\x8d\x95\xe9\x94\xae\xe8\xa7\xa3\xe9\x94\x81")); /* 已锁屏：长按菜单键解锁 */
        chip_kind = 3;
    } else if (g_ab_bypass) {
        strcpy(chip_txt, tr("\xe5\x8e\x9f\xe5\x9b\xbe\xe5\xaf\xb9\xe6\xaf\x94\xe4\xb8\xad")); /* 原图对比中 */
        chip_kind = 3;
    } else {
        chip_kind = feat_chip_text(chip_txt);
    }
    uint32_t chip_h = (uint32_t)chip_kind;
    for (int i = 0; chip_txt[i]; i++) chip_h = chip_h * 33u ^ (uint8_t)chip_txt[i];
    if (g_prev_chip_on && (chip_kind == 0 || chip_h != g_prev_chip_hash)) {
        g_chip_clear_commits = 8u;
    }
    g_prev_chip_on = (uint8_t)(chip_kind != 0);
    g_prev_chip_hash = chip_h;

    int batt_on = (gx9_batt_hud > 0 && gx9_batt_hud <= 2) ? gx9_batt_hud : 0;
    int batt_pct = batt_on ? gx9_batt_pct() : -1;
    int batt_mv  = batt_on ? gx9_batt_mv()  : 0;
    if (g_prev_batt_hud_on && !batt_on) {
        g_batt_clear_commits = 8u;
    }
    g_prev_batt_hud_on = (uint8_t)(batt_on != 0);

    int fl_open = gx9_float_is_open();
    int a = 0, b = 0;
    int gkind = feat_guide_lines(112, 0, 752, 480, &a, &b);
    int has_any = fl_open || (chip_kind != 0) || (batt_on != 0) || (gkind != 0) ||
                  (cfg.safe == 1 || cfg.safe == 2) ||
                  (gx9_comp_guide > 0) || (cfg.rec_frame2 && p_recording());
#ifdef GX9_ND_TEST
    int nd_frames = gx9_nd_preview();
    if (g_prev_nd_frames && g_prev_nd_frames != nd_frames) g_nd_clear_commits = 8u;
    g_prev_nd_frames = (uint8_t)nd_frames;
    if (nd_frames) has_any = 1;
#endif
    int st1a_on = gx9_steady_1a_visible();
    if (st1a_on) has_any = 1;

    if (!has_any) {
        if (g_hud_active_slot != 0u || io->nova_hud_pa != 0u) {
            g_hud_active_slot = 0u;
            io->nova_hud_pa = 0u;
            io->nova_hud_seq = ++g_hud_seq;
            g_last_hud_hash = 0u;
            __asm__ volatile ("dsb sy" ::: "memory");
        }
        return;
    }

    /* Cheap state hash so we only redraw when HUD content actually changed */
    uint32_t h = (uint32_t)chip_kind ^ ((uint32_t)gkind << 4) ^ ((uint32_t)cfg.guide_color << 8) ^
                 ((uint32_t)cfg.guide_dim << 12) ^ ((uint32_t)cfg.safe << 16) ^
                 ((uint32_t)gx9_comp_guide << 18) ^
                 ((uint32_t)a << 22) ^ ((uint32_t)b << 26);
    if (batt_on) {
        h = h * 33u ^ (uint32_t)batt_on ^ ((uint32_t)(batt_pct & 0xff) << 4) ^ ((uint32_t)((batt_mv + 5) / 10) << 12);
    }
    if (fl_open) h = h * 33u ^ gx9_float_state_hash();
#ifdef GX9_ND_TEST
    if (nd_frames) h = h * 33u ^ (uint32_t)nd_frames;
#endif
    if (st1a_on) h = h * 33u ^ gx9_steady_1a_hash();
    for (int i = 0; chip_txt[i]; i++) h = h * 33u ^ (uint8_t)chip_txt[i];
    if (!force && h == g_last_hud_hash && g_hud_active_slot != 0u && io->nova_hud_pa != 0u) {
        return;
    }
    g_last_hud_hash = h;

    /* Ping-pong into the inactive cached HUD buffer so the 60 Hz AVIO task on Core 1
     * never observes a half-zeroed or half-rendered frame. */
    uint32_t back_idx = (uint32_t)(g_hud_ping ^ 1u);
    uint32_t back_c = back_idx ? HUD_CACHED_1 : HUD_CACHED_0;
    uint32_t *fb = (uint32_t *)(unsigned long)back_c;
    uint16_t clr_y0, clr_y1;
    if (g_hud_need_full_clear[back_idx]) {
        dcache_inval_range(back_c, GX9_OSD_W * GX9_OSD_H * 4u);
        memset(fb, 0, GX9_OSD_W * GX9_OSD_H * 4u);
        clr_y0 = 0u;
        clr_y1 = GX9_OSD_H;
        g_hud_need_full_clear[back_idx] = 0u;
    } else {
        uint16_t py0 = g_hud_prev_y0[back_idx];
        uint16_t py1 = g_hud_prev_y1[back_idx];
        if (py1 > py0 && py1 <= GX9_OSD_H) {
            memset(fb + (uint32_t)py0 * GX9_OSD_W, 0,
                   (uint32_t)(py1 - py0) * GX9_OSD_W * 4u);
        }
        clr_y0 = py0;
        clr_y1 = py1;
    }
    /* Track tight bounding box so gx9_hud_blend_onto_osd() stays <0.05ms in AVIO task! */
    uint16_t bx0 = 864u, bx1 = 0u, by0 = 480u, by1 = 0u;
    if (gkind != 0 || cfg.safe == 1 || cfg.safe == 2 || gx9_comp_guide > 0) {
        bx0 = 112u; bx1 = 752u; by0 = 0u; by1 = GX9_OSD_H;
    }
    if (chip_kind != 0) {
        if (312u < bx0) bx0 = 312u;
        if (552u > bx1) bx1 = 552u;
        if (46u  < by0) by0 = 46u;
        if (74u  > by1) by1 = 74u;
    }
    if (batt_on) {
        if (716u < bx0) bx0 = 716u;
        if (856u > bx1) bx1 = 856u;
        if (46u  < by0) by0 = 46u;
        if (72u  > by1) by1 = 72u;
    }
#ifdef GX9_ND_TEST
    if (nd_frames) {
        if (ND_X < bx0) bx0 = ND_X;
        if (ND_X + ND_W > bx1) bx1 = ND_X + ND_W;
        if (ND_Y < by0) by0 = ND_Y;
        if (ND_Y + ND_H > by1) by1 = ND_Y + ND_H;
    }
#endif
    if (st1a_on) {
        if ((uint16_t)ST1A_X < bx0) bx0 = (uint16_t)ST1A_X;
        if ((uint16_t)(ST1A_X + ST1A_W) > bx1) bx1 = (uint16_t)(ST1A_X + ST1A_W);
        if ((uint16_t)ST1A_Y < by0) by0 = (uint16_t)ST1A_Y;
        if ((uint16_t)(ST1A_Y + ST1A_H) > by1) by1 = (uint16_t)(ST1A_Y + ST1A_H);
    }
    if (bx0 >= bx1 || by0 >= by1) { bx0 = 312u; bx1 = 552u; by0 = 46u; by1 = 74u; }

    /* 1. Cinema frame guide lines + outer darkening over 4:3 Live View (x=112..752) */
    uint32_t lc = argb_to_rgba(feat_guide_colour());
    int fx0 = 112, fy0 = 0, fx1 = 752, fy1 = 480;
    if (gkind != 0) {
        static const uint8_t dim_a[6] = { 0, 51, 102, 153, 204, 255 };
        uint8_t al = (cfg.guide_dim > 0 && cfg.guide_dim <= 5) ? dim_a[cfg.guide_dim] : 0u;
        if (al) {
            uint32_t dim_col = (uint32_t)al; /* R=0, G=0, B=0, A=al */
            for (int y = 0; y < (int)GX9_OSD_H; y++) {
                uint32_t *row = fb + (uint32_t)y * GX9_OSD_W;
                for (int x = 112; x < 752; x++) {
                    int out = (gkind == 1) ? (y < a || y >= b + 2) : (x < a || x >= b + 2);
                    if (out) row[x] = dim_col;
                }
            }
        }
        if (gkind == 1) {
            hud_hline(fb, 112, 752, a, 2, lc);
            hud_hline(fb, 112, 752, b, 2, lc);
            fy0 = a; fy1 = b + 2;
        } else if (gkind == 2) {
            for (int y = 0; y < (int)GX9_OSD_H; y++) {
                uint32_t *row = fb + (uint32_t)y * GX9_OSD_W;
                if (a >= 0 && a + 1 < (int)GX9_OSD_W) { row[a] = lc; row[a + 1] = lc; }
                if (b >= 0 && b + 1 < (int)GX9_OSD_W) { row[b] = lc; row[b + 1] = lc; }
            }
            fx0 = a; fx1 = b + 2;
        }
    }

    /* 1b. Advanced composition guides (diagonals & 4-way Golden Spiral inside active frame) */
    if (gx9_comp_guide == 1 || gx9_comp_guide == 2) {
        hud_line(fb, fx0, fy0, fx1 - 1, fy1 - 1, 2, lc);
        if (gx9_comp_guide == 2) {
            hud_line(fb, fx0, fy1 - 1, fx1 - 1, fy0, 2, lc);
        }
    } else if (gx9_comp_guide >= 3 && gx9_comp_guide <= 6) {
        hud_golden_spiral(fb, fx0, fy0, fx1, fy1, gx9_comp_guide - 3, lc);
    }

    /* 2. Broadcast safe area (5% / 10%) */
    if (cfg.safe == 1 || cfg.safe == 2) {
        int pc = (cfg.safe == 1) ? 5 : 10;
        int l = 112 + (640 * pc) / 100;
        int r = 752 - (640 * pc) / 100;
        int t = (480 * pc) / 100;
        int bo = 480 - (480 * pc) / 100;
        hud_hline(fb, l, r, t, 2, lc);
        hud_hline(fb, l, r, bo - 2, 2, lc);
        for (int y = t; y < bo; y++) {
            uint32_t *row = fb + (uint32_t)y * GX9_OSD_W;
            row[l] = row[l + 1] = lc;
            row[r - 2] = row[r - 1] = lc;
        }
    }

    /* 3. Top film/status chip (240x28 sprite rendered by NOVA's own feat_draw_chip!) */
    if (chip_kind) {
        memset(g_chip_spr, 0, 240u * 28u * 4u);
        g_target(g_chip_spr, 0, 0, 240, 28, 240);
        feat_draw_chip(240, 28, chip_txt, chip_kind);
        int cx = (int)(GX9_OSD_W - 240u) / 2; /* centered at top */
        int cy = 46;
        for (int j = 0; j < 28; j++) {
            uint32_t *row = fb + (uint32_t)(cy + j) * GX9_OSD_W + cx;
            const u32 *src = g_chip_spr + j * 240;
            for (int i = 0; i < 240; i++) {
                u32 c = src[i];
                if (c >> 24) row[i] = argb_to_rgba(c);
            }
        }
    }

    /* 3b. Top-right exact battery percentage + live voltage capsule (716..856, y=46..72) */
    if (batt_on) {
        const char *bt = gx9_batt_text(batt_on == 2, 1);
        int tw = g_text_w(&F_XS, bt) + 28;
        if (tw > 140) tw = 140;
        int sx = 140 - tw;
        u32 dot_c = (batt_pct <= 15) ? RGB(240, 60, 60) :
                    (batt_pct <= 30) ? RGB(255, 196, 0) : RGB(80, 220, 120);
        memset(g_chip_spr, 0, 140u * 26u * 4u);
        g_target(g_chip_spr, 0, 0, 140, 26, 140);
        g_clip(0, 0, 140, 26);
        g_rrect(sx, 1, tw, 24, 12, RGBA(16, 16, 19, 215));
        g_rrect(sx + 8, 9, 8, 8, 4, dot_c);
        g_textb_fit(&F_XS, sx + 22, 18, bt, RGB(242, 242, 246), 0, tw - 26);
        g_noclip();
        for (int j = 0; j < 26; j++) {
            uint32_t *row = fb + (uint32_t)(46 + j) * GX9_OSD_W + 716;
            const u32 *src = g_chip_spr + j * 140;
            for (int i = 0; i < 140; i++) {
                u32 c = src[i];
                if (c >> 24) row[i] = argb_to_rgba(c);
            }
        }
    }

#ifdef GX9_ND_TEST
    /* Same live-view gate as the ND display matrix. The number is a frame count. */
    if (nd_frames) {
        char label[] = { 'N', 'D', (char)('0' + nd_frames), 0 };
        memset(g_chip_spr, 0, ND_W * ND_H * sizeof(u32));
        g_target(g_chip_spr, 0, 0, ND_W, ND_H, ND_W);
        g_clip(0, 0, ND_W, ND_H);
        g_rrect(0, 1, ND_W, 24, 12, RGBA(16, 16, 19, 215));
        g_rrect(8, 9, 8, 8, 4, RGB(64, 204, 255));
        g_textb(&F_MDB, 22, 20, label, RGB(242, 242, 246), 0);
        g_noclip();
        for (int j = 0; j < ND_H; j++) {
            uint32_t *row = fb + (ND_Y + j) * GX9_OSD_W + ND_X;
            for (int i = 0; i < ND_W; i++) {
                u32 c = g_chip_spr[j * ND_W + i];
                if (c >> 24) row[i] = argb_to_rgba(c);
            }
        }
    }
#endif

    if (st1a_on) gx9_steady_1a_render_to_hud(fb);
    /* 3c. Smoked-glass Quick Film/LUT Floating Card (24..310, y=56..412) */
    if (fl_open) {
        gx9_float_render_to_hud(fb, &bx0, &bx1, &by0, &by1);
    }

    /* 4. Red recording border & silent shutter flash are drawn directly in gx9_avio_commit_hook */
    uint16_t flush_y0 = (clr_y0 < by0) ? clr_y0 : by0;
    uint16_t flush_y1 = (clr_y1 > by1) ? clr_y1 : by1;
    if (flush_y1 > GX9_OSD_H) flush_y1 = GX9_OSD_H;
    if (flush_y1 > flush_y0) {
        dcache_clean_inval_range(back_c + (uint32_t)flush_y0 * GX9_OSD_W * 4u,
                                 (uint32_t)(flush_y1 - flush_y0) * GX9_OSD_W * 4u);
    }
    g_hud_prev_y0[back_idx] = by0;
    g_hud_prev_y1[back_idx] = by1;
    if (back_idx == 1u) g_hud_fb1_touched = 1u;

    g_hud_slots[back_idx].cached_base = back_c;
    g_hud_slots[back_idx].x0 = bx0;
    g_hud_slots[back_idx].x1 = bx1;
    g_hud_slots[back_idx].y0 = by0;
    g_hud_slots[back_idx].y1 = by1;
    __asm__ volatile ("dsb sy" ::: "memory");

    g_hud_ping = (uint8_t)back_idx;
    g_hud_active_slot = back_idx + 1u;
    io->nova_hud_pa = back_c | 0x10000000u;
    io->nova_hud_seq = ++g_hud_seq;
    __asm__ volatile ("dsb sy" ::: "memory");
}

/* Real-HW AVIO GFX Commit Hook (0x0407FE3C / 0x0407FF66)
 * Intercepts GX9's native AVIO plane commits so NOVA owns the LCD on real HW too. */
typedef void (*avio_commit_fn)(uint32_t *desc);
#define GX9_AVIO_COMMIT       ((avio_commit_fn)0x0407FE3Du)
#define GX9_AVIO_ZOOM_COMMIT  ((avio_commit_fn)0x0407FF67u)
static uint32_t g_nova_cur_fb_pa = NOVA_FB0_PA;

static void gx9_hud_blend_onto_osd(uint32_t osd_pa)
{
    if (osd_pa < 0x10000000u || osd_pa >= 0x1E000000u) return;
    uint32_t slot = g_hud_active_slot;
    if (slot < 1u || slot > 2u) return;
    hud_slot_t snap = g_hud_slots[slot - 1u];
    uint32_t x0 = snap.x0 & ~1u, x1 = (snap.x1 + 1u) & ~1u;
    uint32_t y0 = snap.y0, y1 = snap.y1;
    if (x1 > GX9_OSD_W) x1 = GX9_OSD_W;
    if (y1 > GX9_OSD_H) y1 = GX9_OSD_H;
    const uint32_t *hud = (const uint32_t *)(unsigned long)snap.cached_base;
    uint32_t *dst_base = (uint32_t *)(unsigned long)osd_pa;
    int fl_on = gx9_float_is_open();
    for (uint32_t y = y0; y < y1; y++) {
        const uint32_t *src = hud + y * GX9_OSD_W;
        uint32_t *dst = dst_base + y * GX9_OSD_STRIDE;
        int in_fl_y = (fl_on && y >= (uint32_t)FL_Y && y < (uint32_t)(FL_Y + FL_H));
        int in_st1a_y = (gx9_steady_1a_visible() && y >= (uint32_t)ST1A_Y && y < (uint32_t)(ST1A_Y + ST1A_H));
        for (uint32_t x = x0; x < x1; x += 2u) {
            uint32_t p0 = src[x], p1 = src[x + 1u];
            if ((p0 | p1) == 0u) continue;
            if ((in_fl_y && x >= (uint32_t)FL_X && x < (uint32_t)(FL_X + FL_W)) ||
                (in_st1a_y && x >= (uint32_t)ST1A_X && x < (uint32_t)(ST1A_X + ST1A_W))) {
                /* 100% idempotent write: AVIO Plane 6 hardware mixes RGBA alpha over Live View,
                 * so direct assignment overwrites stale scroll text without darkening on re-commit! */
                if (p0) dst[x] = p0;
                if (p1) dst[x + 1u] = p1;
            } else {
                if (p0 && ((p0 & 0xffu) >= 240u || dst[x] == 0u)) dst[x] = p0;
                if (p1 && ((p1 & 0xffu) >= 240u || dst[x + 1u] == 0u)) dst[x + 1u] = p1;
            }
        }
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

static void gx9_avio_commit_hook(uint32_t *desc)
{
    volatile uint32_t *dbg = (volatile uint32_t *)(NOVA_IO_MBOX_PA + 40u);
    dbg[0]++;
    uint32_t dpa = (uint32_t)(unsigned long)desc;
    if (dpa >= 0x04000000u && dpa < 0x1E000000u && (dpa & 3u) == 0u) {
        dbg[1] = desc[2]; /* plane id */
        dbg[2] = desc[3]; /* fb_pa */
        if (desc[2] == 6u) {
            if (menu_is_open()) {
                desc[3] = g_nova_cur_fb_pa;
            } else {
                volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
                if (io->magic != NOVA_IO_MAGIC) {
                    if (g_chip_clear_commits > 0u && g_plain_stable_ticks >= 25u &&
                        desc[3] >= 0x10000000u && desc[3] < 0x1E000000u && (desc[3] & 3u) == 0u) {
                        uint32_t *db = (uint32_t *)(unsigned long)desc[3];
                        for (uint32_t y = 46u; y < 74u; y++) {
                            memset(db + y * GX9_OSD_STRIDE + 312u, 0, 240u * 4u);
                        }
                        __asm__ volatile ("dsb sy" ::: "memory");
                        g_chip_clear_commits--;
                    }
                    if (g_batt_clear_commits > 0u && g_plain_stable_ticks >= 25u &&
                        desc[3] >= 0x10000000u && desc[3] < 0x1E000000u && (desc[3] & 3u) == 0u) {
                        uint32_t *db = (uint32_t *)(unsigned long)desc[3];
                        for (uint32_t y = 46u; y < 72u; y++) {
                            memset(db + y * GX9_OSD_STRIDE + 716u, 0, 140u * 4u);
                        }
                        __asm__ volatile ("dsb sy" ::: "memory");
                        g_batt_clear_commits--;
                    }
#ifdef GX9_ND_TEST
                    if (g_nd_clear_commits && g_plain_stable_ticks >= 25u &&
                        desc[3] >= 0x10000000u && desc[3] < 0x1E000000u && (desc[3] & 3u) == 0u) {
                        uint32_t *db = (uint32_t *)(unsigned long)desc[3] + ND_Y * GX9_OSD_STRIDE + ND_X;
                        /* Only clear a reused plane that still carries our cyan dot. */
                        if (db[13 * GX9_OSD_STRIDE + 12] == argb_to_rgba(RGB(64, 204, 255))) {
                            for (int y = 0; y < ND_H; y++)
                                memset(db + y * GX9_OSD_STRIDE, 0, ND_W * sizeof(uint32_t));
                            __asm__ volatile ("dsb sy" ::: "memory");
                        }
                        g_nd_clear_commits--;
                    }
#endif
                    if (g_float_clear_commits > 0u && g_plain_stable_ticks >= 25u &&
                        desc[3] >= 0x10000000u && desc[3] < 0x1E000000u && (desc[3] & 3u) == 0u) {
                        uint32_t *db = (uint32_t *)(unsigned long)desc[3];
                        for (uint32_t y = (uint32_t)FL_Y; y < (uint32_t)(FL_Y + FL_H); y++) {
                            memset(db + y * GX9_OSD_STRIDE + (uint32_t)FL_X, 0, (uint32_t)FL_W * 4u);
                        }
                        __asm__ volatile ("dsb sy" ::: "memory");
                        g_float_clear_commits--;
                    }
                    if (g_steady_clear_commits > 0u && g_plain_stable_ticks >= 25u &&
                        desc[3] >= 0x10000000u && desc[3] < 0x1E000000u && (desc[3] & 3u) == 0u) {
                        uint32_t *db = (uint32_t *)(unsigned long)desc[3];
                        for (uint32_t y = (uint32_t)ST1A_Y; y < (uint32_t)(ST1A_Y + ST1A_H); y++) {
                            memset(db + y * GX9_OSD_STRIDE + (uint32_t)ST1A_X, 0, (uint32_t)ST1A_W * 4u);
                        }
                        __asm__ volatile ("dsb sy" ::: "memory");
                        g_steady_clear_commits--;
                    }
                    if (g_hud_active_slot != 0u && io->nova_hud_pa != 0u &&
                        g_plain_stable_ticks >= 25u && (desc[3] & 3u) == 0u) {
                        gx9_hud_blend_onto_osd(desc[3]);
                    }
                }
                if (cfg.rec_frame2 && p_recording() &&
                    desc[3] >= 0x10000000u && desc[3] < 0x1E000000u && (desc[3] & 3u) == 0u) {
                    uint32_t *db = (uint32_t *)(unsigned long)desc[3];
                    const uint32_t rc = 0xFF2020FFu;
                    for (uint32_t y = 0; y < 4u; y++) {
                        uint32_t *r0 = db + y * GX9_OSD_STRIDE;
                        uint32_t *r1 = db + (GX9_OSD_H - 1u - y) * GX9_OSD_STRIDE;
                        for (uint32_t x = 0; x < GX9_OSD_W; x++) { r0[x] = rc; r1[x] = rc; }
                    }
                    for (uint32_t y = 4u; y < GX9_OSD_H - 4u; y++) {
                        uint32_t *r = db + y * GX9_OSD_STRIDE;
                        r[0] = r[1] = r[2] = r[3] = rc;
                        r[GX9_OSD_W - 4] = r[GX9_OSD_W - 3] = r[GX9_OSD_W - 2] = r[GX9_OSD_W - 1] = rc;
                    }
                } else if (g_shutter_flash_ticks > 0u && gx9_shutter_flash > 0 &&
                           desc[3] >= 0x10000000u && desc[3] < 0x1E000000u && (desc[3] & 3u) == 0u) {
                    uint32_t *db = (uint32_t *)(unsigned long)desc[3];
                    const uint32_t fc = (gx9_shutter_flash == 2) ? 0xFFC400FFu :
                                        (gx9_shutter_flash == 3) ? 0xFF2828FFu : 0xFFFFFFFFu;
                    for (uint32_t y = 0; y < 3u; y++) {
                        uint32_t *r0 = db + y * GX9_OSD_STRIDE;
                        uint32_t *r1 = db + (GX9_OSD_H - 1u - y) * GX9_OSD_STRIDE;
                        for (uint32_t x = 0; x < GX9_OSD_W; x++) { r0[x] = fc; r1[x] = fc; }
                    }
                    for (uint32_t y = 3u; y < GX9_OSD_H - 3u; y++) {
                        uint32_t *r = db + y * GX9_OSD_STRIDE;
                        r[0] = r[1] = r[2] = fc;
                        r[GX9_OSD_W - 3] = r[GX9_OSD_W - 2] = r[GX9_OSD_W - 1] = fc;
                    }
                }
            }
        }
    }
    GX9_AVIO_COMMIT(desc);
}

static void gx9_avio_zoom_hook(uint32_t *desc)
{
    volatile uint32_t *dbg = (volatile uint32_t *)(NOVA_IO_MBOX_PA + 40u);
    dbg[0]++;
    uint32_t dpa = (uint32_t)(unsigned long)desc;
    if (dpa >= 0x04000000u && dpa < 0x1E000000u && (dpa & 3u) == 0u &&
        menu_is_open() && desc[2] == 6u) {
        desc[3] = g_nova_cur_fb_pa;
    }
    GX9_AVIO_ZOOM_COMMIT(desc);
}

/* Real-HW Venus Engine ISP Push Hook (0x0403EE84: bl 0x0405056C)
 * Exact GX9 V1.5 equivalent of GX80 0xe6842 (bl 0xf7024). Returns the 0x210C-byte
 * IP register image (WB +0x10/+0x4c, Tone +0x5c/+0x68, Chroma +0x800, 3D LUT +0x14e4). */
typedef uint8_t *(*gx9_ip_get_fn)(uint32_t type, uint32_t idx);
#define GX9_IP_GET ((gx9_ip_get_fn)0x0405056Du)

/* Real-HW 8-Band Colour Mixer + L.Monochrome D + GX9 Split Toning composed into Venus Engine 9x9x9 3D LUT */
static u16      g_mix_packed[2][LUT3D_PACKED_U16] __attribute__((aligned(4)));
static volatile uint8_t g_mix_slot = 0;
static uint32_t g_mix_hash = 0;
static volatile uint32_t g_mix_serial = 0x584D0001u;
static volatile uint8_t g_mix_ready = 0;

/* ---- GX9 Exclusive Imaging Extensions (persisted in A:\GX9EXT.CFG) ---- */
int gx9_organic_iq      = 0;   /* 0=Off, 1=Light(50%,NR1), 2=Cinema(20%,NR0), 3=Ultra-Soft(0%,NR0) */
int gx9_split_hi        = 0;   /* 0=Off, 1=Amber, 2=Teal, 3=Green, 4=Red, 5=Blue, 6=Magenta */
int gx9_split_sh        = 0;   /* 0=Off, 1=Amber, 2=Teal, 3=Green, 4=Red, 5=Blue, 6=Magenta */
int gx9_split_str       = 40;  /* 0..100% split-toning strength */
int gx9_vlog_assist     = 0;   /* 0=Off, 1=Show V-709 preview on Live View (type=0) while recording V-Log L (type=1) */
int gx9_jpeg_hq         = 0;   /* 0=Off(Stock), 1=Fine+(95%, 0.5x Q), 2=SuperFine(98%, 0.25x Q) */
int gx9_hl_protect      = 0;   /* 0=Off, 1=Light(-0.7EV), 2=Std(-1.0EV), 3=Strong(-1.3EV) */
int gx9_recipe_idx      = 0;   /* 0=Off, 1..6=Presets, 7=Custom1, 8=Custom2 */
int gx9_comp_guide      = 0;   /* 0=Off, 1=Diag, 2=2xDiag, 3..6=Golden Curve TL/TR/BR/BL */
int gx9_grain_iso_atten = 0;   /* 0=Off, 1=Std(>=1600), 2=Strong(>=800) */
int gx9_shutter_flash   = 0;   /* 0=Off, 1=White, 2=Yellow, 3=Red */
int gx9_ab_mode         = 0;   /* 0=Off, 1=Hold DISP., 2=Hold Fn1 */
int gx9_screen_lock     = 0;   /* Runtime-only: 1=lock touch & keys when menu closes */
int gx9_boot_mode       = 0;   /* 0=Auto restore last, 1=Fixed boot default (A:\GX9BOOT.BIN) */
int gx9_batt_hud        = 0;   /* 0=Off, 1=Percentage, 2=Percentage + Voltage */
int gx9_bw_filter       = 0;   /* 0=Off, 1=Yellow, 2=Orange, 3=Red, 4=Green (3D LUT B&W optical filter) */
int gx9_awb_lock        = 0;   /* Runtime-only: 0=Off, 1=Lock current AWB colour temperature gains */

static uint8_t  g_awb_latched = 0;
static uint16_t g_awb_wb[4]   = { 1024u, 1024u, 1024u, 1024u };

void gx9_awb_lock_changed(void)
{
    g_awb_latched = 0;
    if (gx9_awb_lock) {
        menu_toast(tr("\xe5\xb7\xb2\xe9\x94\x81\xe5\xae\x9a\xe5\xbd\x93\xe5\x89\x8d\xe7\x99\xbd\xe5\xb9\xb3\xe8\xa1\xa1\xe8\x89\xb2\xe6\xb8\xa9"), 1600); /* 已锁定当前白平衡色温 */
    } else {
        menu_toast(tr("\xe5\xb7\xb2\xe8\xa7\xa3\xe9\x99\xa4\xe7\x99\xbd\xe5\xb9\xb3\xe8\xa1\xa1\xe8\x89\xb2\xe6\xb8\xa9\xe9\x94\x81\xe5\xae\x9a"), 1600); /* 已解除白平衡色温锁定 */
    }
}

void gx9_osd_clean_apply(void);
void gx9_osd_clean_poll(void);

typedef struct {
    uint32_t magic;
    int32_t  organic_iq;
    int32_t  split_hi;
    int32_t  split_sh;
    int32_t  split_str;
    int32_t  vlog_assist;
    int32_t  jpeg_hq;
    int32_t  hl_protect;
    int32_t  recipe_idx;
    int32_t  comp_guide;
    int32_t  grain_iso_atten;
    int32_t  shutter_flash;
    int32_t  ab_mode;
    int32_t  batt_hud;
    int32_t  boot_mode;
    int32_t  bw_filter;
    int32_t  reserved0;
    int32_t  quick_card;
    int32_t  clean_level;
    int32_t  compact_hist;
    int32_t  brfhd;
} gx9_ext_cfg_t;
#define GX9_EXT_MAGIC_V1 0x39584745u /* "EGX9" */
#define GX9_EXT_MAGIC_V2 0x32584745u /* "EGX2" */
#define GX9_EXT_MAGIC_V3 0x33584745u /* "EGX3" */
#define GX9_EXT_MAGIC_V4 0x34584745u /* "EGX4" */
#define GX9_EXT_MAGIC_V5 0x35584745u /* "EGX5" */
#define GX9_EXT_MAGIC    0x36584745u /* "EGX6" */

typedef struct {
    int16_t look, lut, look_strength, look_sat, look_colour, lmonod, grain, texture;
    int16_t t_contrast, t_shadows, t_highlights, t_black, t_white, t_mid;
    int8_t  cm_s[8], cm_h[8];
    int8_t  film_wb_on, wb_ab, wb_gm, organic_iq, split_hi, split_sh, split_str, jpeg_hq;
} gx9_recipe_data_t;

typedef struct {
    uint32_t          magic;
    uint8_t           valid[2];
    uint8_t           bw_filter[2];
    gx9_recipe_data_t slot[2];
} gx9_rcp_file_t;
#define GX9_RCP_MAGIC 0x50435239u /* "9RCP" */
static gx9_rcp_file_t g_rcp_file;

typedef struct {
    uint32_t      magic;
    config        nova_cfg;
    int32_t       film_wb_on;
    int32_t       wb_ab;
    int32_t       wb_gm;
    gx9_ext_cfg_t ext_cfg;
} gx9_boot_snap_t;
#define GX9_BOOT_MAGIC 0x54423947u /* "G9BT" */

static int gx9_effective_grain_level(int base)
{
    if (base <= 0) return 0;
    uint32_t iso = GX9_CUR_ISO;
    if (iso < 100u || iso > 25600u) iso = 200u;
    int drop = 0;
    if (gx9_grain_iso_atten == 1) {
        if (iso >= 6400u) drop = 3;
        else if (iso >= 3200u) drop = 2;
        else if (iso >= 1600u) drop = 1;
    } else if (gx9_grain_iso_atten == 2) {
        if (iso >= 3200u) drop = 3;
        else if (iso >= 1600u) drop = 2;
        else if (iso >= 800u) drop = 1;
    }
    int out = base - drop;
    return (out > 0) ? out : 0;
}

static void gx9_ext_fill_struct(gx9_ext_cfg_t *c)
{
    c->magic           = GX9_EXT_MAGIC;
    c->organic_iq      = gx9_organic_iq;
    c->split_hi        = gx9_split_hi;
    c->split_sh        = gx9_split_sh;
    c->split_str       = gx9_split_str;
    c->vlog_assist     = gx9_vlog_assist;
    c->jpeg_hq         = gx9_jpeg_hq;
    c->hl_protect      = gx9_hl_protect;
    c->recipe_idx      = gx9_recipe_idx;
    c->comp_guide      = gx9_comp_guide;
    c->grain_iso_atten = gx9_grain_iso_atten;
    c->shutter_flash   = gx9_shutter_flash;
    c->ab_mode         = (gx9_ab_mode >= 0 && gx9_ab_mode <= 2) ? gx9_ab_mode : 0;
    c->batt_hud        = (gx9_batt_hud >= 0 && gx9_batt_hud <= 2) ? gx9_batt_hud : 0;
    c->boot_mode       = gx9_boot_mode;
    c->bw_filter       = (gx9_bw_filter >= 0 && gx9_bw_filter <= 4) ? gx9_bw_filter : 0;
    c->reserved0       = gx9_steady_pack_cfg();
    c->quick_card      = gx9_quick_card ? 1 : 0;
    c->clean_level     = gx9_clean_level ? 1 : 0;
    c->compact_hist    = gx9_compact_hist ? 1 : 0;
    c->brfhd           = gx9_brfhd ? 1 : 0;
}

static void gx9_ext_apply_struct(const gx9_ext_cfg_t *c)
{
    gx9_organic_iq      = (c->organic_iq >= 0 && c->organic_iq <= 3) ? c->organic_iq : 0;
    gx9_split_hi        = (c->split_hi >= 0 && c->split_hi <= 6) ? c->split_hi : 0;
    gx9_split_sh        = (c->split_sh >= 0 && c->split_sh <= 6) ? c->split_sh : 0;
    gx9_split_str       = (c->split_str >= 0 && c->split_str <= 100) ? c->split_str : 40;
    gx9_vlog_assist     = c->vlog_assist ? 1 : 0;
    gx9_jpeg_hq         = (c->jpeg_hq >= 0 && c->jpeg_hq <= 2) ? c->jpeg_hq : 0;
    gx9_hl_protect      = (c->hl_protect >= 0 && c->hl_protect <= 3) ? c->hl_protect : 0;
    gx9_recipe_idx      = (c->recipe_idx >= 0 && c->recipe_idx <= 8) ? c->recipe_idx : 0;
    gx9_comp_guide      = (c->comp_guide >= 0 && c->comp_guide <= 6) ? c->comp_guide : 0;
    gx9_grain_iso_atten = (c->grain_iso_atten >= 0 && c->grain_iso_atten <= 2) ? c->grain_iso_atten : 0;
    gx9_shutter_flash   = (c->shutter_flash >= 0 && c->shutter_flash <= 3) ? c->shutter_flash : 0;
    gx9_ab_mode         = (c->ab_mode >= 0 && c->ab_mode <= 2) ? c->ab_mode : 0;
    gx9_batt_hud        = (c->batt_hud >= 0 && c->batt_hud <= 2) ? c->batt_hud : 0;
    gx9_boot_mode       = c->boot_mode ? 1 : 0;
    gx9_bw_filter       = (c->bw_filter >= 0 && c->bw_filter <= 4) ? c->bw_filter : 0;
    gx9_quick_card      = c->quick_card ? 1 : 0;
    gx9_clean_level     = c->clean_level ? 1 : 0;
    gx9_compact_hist    = c->compact_hist ? 1 : 0;
    gx9_brfhd           = (c->brfhd == 1) ? 1 : 0;
    gx9_steady_unpack_cfg(c->reserved0);
}

void gx9_ext_load(void)
{
    gx9_ext_cfg_t c;
    memset(&c, 0, sizeof(c));
    c.split_str   = 40;
    c.quick_card  = 1;
    gx9_quick_card = 1;
    int n = p_file_read("A:\\GX9EXT.CFG", &c, sizeof(c));
    if (n >= 24 && (c.magic == GX9_EXT_MAGIC || c.magic == GX9_EXT_MAGIC_V5 ||
                    c.magic == GX9_EXT_MAGIC_V4 || c.magic == GX9_EXT_MAGIC_V3 ||
                    c.magic == GX9_EXT_MAGIC_V2 || c.magic == GX9_EXT_MAGIC_V1)) {
        gx9_organic_iq  = (c.organic_iq >= 0 && c.organic_iq <= 3) ? c.organic_iq : 0;
        gx9_split_hi    = (c.split_hi >= 0 && c.split_hi <= 6) ? c.split_hi : 0;
        gx9_split_sh    = (c.split_sh >= 0 && c.split_sh <= 6) ? c.split_sh : 0;
        gx9_split_str   = (c.split_str >= 0 && c.split_str <= 100) ? c.split_str : 40;
        gx9_vlog_assist = c.vlog_assist ? 1 : 0;
        if (c.magic != GX9_EXT_MAGIC_V1 && n >= 32) {
            gx9_jpeg_hq    = (c.jpeg_hq >= 0 && c.jpeg_hq <= 2) ? c.jpeg_hq : 0;
            gx9_hl_protect = (c.hl_protect >= 0 && c.hl_protect <= 3) ? c.hl_protect : 0;
        }
        if ((c.magic == GX9_EXT_MAGIC_V3 || c.magic == GX9_EXT_MAGIC_V4 ||
             c.magic == GX9_EXT_MAGIC_V5 || c.magic == GX9_EXT_MAGIC) && n >= 60) {
            gx9_recipe_idx      = (c.recipe_idx >= 0 && c.recipe_idx <= 8) ? c.recipe_idx : 0;
            gx9_comp_guide      = (c.comp_guide >= 0 && c.comp_guide <= 6) ? c.comp_guide : 0;
            gx9_grain_iso_atten = (c.grain_iso_atten >= 0 && c.grain_iso_atten <= 2) ? c.grain_iso_atten : 0;
            gx9_shutter_flash   = (c.shutter_flash >= 0 && c.shutter_flash <= 3) ? c.shutter_flash : 0;
            gx9_ab_mode         = (c.ab_mode >= 0 && c.ab_mode <= 2) ? c.ab_mode : 0;
            gx9_batt_hud        = (c.batt_hud >= 0 && c.batt_hud <= 2) ? c.batt_hud : 0;
            gx9_boot_mode       = c.boot_mode ? 1 : 0;
        }
        if ((c.magic == GX9_EXT_MAGIC_V4 || c.magic == GX9_EXT_MAGIC_V5 ||
             c.magic == GX9_EXT_MAGIC) && n >= 68) {
            gx9_bw_filter = (c.bw_filter >= 0 && c.bw_filter <= 4) ? c.bw_filter : 0;
        }
        if ((c.magic == GX9_EXT_MAGIC_V5 || c.magic == GX9_EXT_MAGIC) && n >= 80) {
            gx9_quick_card   = c.quick_card ? 1 : 0;
            gx9_clean_level  = c.clean_level ? 1 : 0;
            gx9_compact_hist = c.compact_hist ? 1 : 0;
        }
        if (c.magic == GX9_EXT_MAGIC && n >= (int)sizeof(c)) {
            gx9_ext_apply_struct(&c);
        }
    }
    memset(&g_rcp_file, 0, sizeof(g_rcp_file));
    int rn = p_file_read("A:\\GX9RCP.BIN", &g_rcp_file, sizeof(g_rcp_file));
    if (rn != (int)sizeof(g_rcp_file) || g_rcp_file.magic != GX9_RCP_MAGIC) {
        memset(&g_rcp_file, 0, sizeof(g_rcp_file));
    }
}

static void gx9_ext_save(void)
{
    gx9_ext_cfg_t c;
    gx9_ext_fill_struct(&c);
    p_file_write("A:\\GX9EXT.CFG", &c, sizeof(c));
}

static void gx9_ext_changed_nosave(void)
{
    g_mix_hash = 0u; /* force 3D LUT rebuild on next tick */
    gx9_osd_clean_apply();
    publish_isp_mbox(g_isp_hook_enabled);
}

void gx9_ext_changed(void)
{
    gx9_ext_changed_nosave();
    gx9_brfhd_poll();
    gx9_ext_save();
}

void gx9_ext_reset_all(void)
{
#ifdef GX9_ND_TEST
    gx9_nd_choice = 0;
    gx9_nd_align_mode = ND_HANDHELD;
    g_nd_frames = 0;
#endif
    gx9_organic_iq      = 0;
    gx9_split_hi        = 0;
    gx9_split_sh        = 0;
    gx9_split_str       = 40;
    gx9_vlog_assist     = 0;
    gx9_jpeg_hq         = 0;
    gx9_hl_protect      = 0;
    gx9_recipe_idx      = 0;
    gx9_comp_guide      = 0;
    gx9_grain_iso_atten = 0;
    gx9_shutter_flash   = 0;
    gx9_ab_mode         = 0;
    gx9_screen_lock     = 0;
    gx9_boot_mode       = 0;
    gx9_batt_hud        = 0;
    gx9_bw_filter       = 0;
    gx9_awb_lock        = 0;
    gx9_quick_card      = 1;
    gx9_clean_level     = 0;
    gx9_compact_hist    = 0;
    gx9_brfhd           = 0;
    gx9_brfhd_poll();
    g_awb_latched       = 0;
    g_hl_delta          = 0;
    g_mix_hash          = 0u;
    g_mix_ready         = 0u;
    gx9_steady_reset_defaults();
    p_file_remove("A:\\GX9EXT.CFG");
    grain_off();
    gx9_osd_clean_apply();
    g9_night_poll();
    publish_isp_mbox(g_isp_hook_enabled);
}

static const gx9_recipe_data_t g_recipe_presets[6] = {
    /* 1. 富士负片 (Classic Neg street) */
    { 34, 0,  90, -4, 1, 0, 2, 1,  12,  -8, -10, 4, 0,  0, {-6, 4,-8,-12, 6,-6, 0,-4}, { 2, 2,-3,-4, 3, 0, 0, 0}, 1,  2,  1, 1, 1, 3, 30, 0 },
    /* 2. 人像暖调 (Portra / Golden skin) */
    { 10, 0,  85, -2, 1, 0, 2, 0,  -6,   8, -12, 2, 0,  4, {-4, 6, 4, -6, 0,-4, 0,-4}, { 2, 2, 0, 2, 0, 0, 0, 0}, 1,  3, -1, 2, 1, 4, 20, 0 },
    /* 3. 电影青橙 (CineStill 800T neon/night) */
    { 67, 0,  90,  0, 1, 0, 3, 1,  10,  -6, -15, 5, 0, -2, { 4,12,-6,-10,14, 8,-6,-4}, { 2,-2,-4, 0, 3,-2, 0, 0}, 1, -3,  0, 2, 1, 2, 45, 0 },
    /* 4. 富士清透 (Japanese airy daylight) */
    { 18, 0,  80, -6, 1, 0, 1, 0, -10,  14,  -8, 0, 4,  6, {-6,-2,-4,  6,10, 6,-6,-6}, { 0, 2, 3, 3, 2, 0, 0, 0}, 1,  1,  2, 1, 1, 5, 25, 0 },
    /* 5. 暗调正片 (Kodachrome 64 documentary) */
    { 36, 0,  95,  4, 1, 0, 2, 1,  16, -12,  -6, 6, 0, -4, { 8, 6, 4, -8, 4, 6,-4,-4}, { 1, 1,-2,-2, 0,-2, 0, 0}, 1,  3,  0, 1, 1, 2, 20, 0 },
    /* 6. 徕卡黑白 (Leica Monochrom micro-contrast) */
    { 89, 0, 100,  0, 1, 1, 3, 2,  18, -10,   6, 6, 2,  0, { 0, 0, 0,  0, 0, 0, 0, 0}, { 0, 0, 0, 0, 0, 0, 0, 0}, 0,  0,  0, 1, 0, 0,  0, 0 },
};

static int gx9_mix_or_lmonod_active(void);
static void gx9_rebuild_mix_lut_if_needed(void);
void feat_lut_select(int lut1);

uint8_t g_gx9_live_switch = 0u;

extern int ui_lut_strength;
static void gx9_reset_recipe_overrides(int do_save)
{
    if (gx9_recipe_idx != 0) {
        gx9_recipe_idx = 0;
        gx9_bw_filter  = 0;
        gx9_organic_iq = 0;
        gx9_split_hi   = 0;
        gx9_split_sh   = 0;
        gx9_split_str  = 40;
        cfg.look_sat    = 0;
        cfg.look_colour = 0;
        cfg.lmonod      = 0;
        cfg.grain       = 0;
        cfg.texture     = 0;
        cfg.t_contrast   = 0;
        cfg.t_shadows    = 0;
        cfg.t_highlights = 0;
        cfg.t_black      = 0;
        cfg.t_white      = 0;
        cfg.t_mid        = 0;
        int *cs = &cfg.cm_s0, *ch = &cfg.cm_h0;
        for (int i = 0; i < 8; i++) {
            cs[i] = 0;
            ch[i] = 0;
        }
        film_wb_on  = 0;
        wb_shift_ab = 0;
        wb_shift_gm = 0;
        feat_grain_changed();
        if (do_save) {
            gx9_ext_changed();
        } else {
            gx9_ext_changed_nosave();
            g_mix_ready = 0u;
            if (g_grain_hooked || g_still_grain_hooked) grain_off();
        }
    }
}

void gx9_on_film_selected(void)
{
    gx9_reset_recipe_overrides(!g_gx9_live_switch);
}

void gx9_on_lut_selected(void)
{
    gx9_reset_recipe_overrides(!g_gx9_live_switch);
}

static void gx9_apply_recipe_struct_ex(const gx9_recipe_data_t *r, int bw_flt, int apply_jhq, int do_save)
{
    extern int n_luts;
    if (cfg.lut != 0) feat_lut_select(0);
    cfg.look          = (r->look >= 0 && r->look <= look_count()) ? r->look : 0;
    cfg.lut           = (cfg.look == 0 && r->lut > 0 && r->lut <= n_luts) ? r->lut : 0;
    cfg.film_var      = 0;
    cfg.look_strength = r->look_strength;
    ui_lut_strength   = r->look_strength;
    cfg.look_sat      = r->look_sat;
    cfg.look_colour   = r->look_colour;
    cfg.lmonod        = r->lmonod;
    cfg.grain         = r->grain;
    cfg.texture       = r->texture;
    cfg.t_contrast    = r->t_contrast;
    cfg.t_shadows     = r->t_shadows;
    cfg.t_highlights  = r->t_highlights;
    cfg.t_black       = r->t_black;
    cfg.t_white       = r->t_white;
    cfg.t_mid         = r->t_mid;
    int *cs = &cfg.cm_s0, *ch = &cfg.cm_h0;
    for (int i = 0; i < 8; i++) {
        cs[i] = r->cm_s[i];
        ch[i] = r->cm_h[i];
    }
    film_wb_on     = r->film_wb_on ? 1 : 0;
    wb_shift_ab    = r->wb_ab;
    wb_shift_gm    = r->wb_gm;
    gx9_bw_filter  = (bw_flt >= 0 && bw_flt <= 4) ? bw_flt : 0;
    gx9_organic_iq = r->organic_iq;
    gx9_split_hi   = r->split_hi;
    gx9_split_sh   = r->split_sh;
    gx9_split_str  = r->split_str;
    if (apply_jhq) gx9_jpeg_hq = (r->jpeg_hq >= 0 && r->jpeg_hq <= 2) ? r->jpeg_hq : 0;
    feat_apply_look();
    feat_grain_changed();
    if (do_save) {
        gx9_ext_changed();
    } else {
        gx9_ext_changed_nosave();
        if (gx9_mix_or_lmonod_active()) {
            gx9_rebuild_mix_lut_if_needed();
            g_mix_ready = 1u;
        } else {
            g_mix_ready = 0u;
        }
        int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level());
        if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0);
        else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off();
    }
}

static void gx9_apply_recipe_struct(const gx9_recipe_data_t *r, int bw_flt, int apply_jhq)
{
    gx9_apply_recipe_struct_ex(r, bw_flt, apply_jhq, 1);
}

const char *gx9_recipe_name(void)
{
    static const char *const names[9] = {
        "\xe5\x85\xb3\xe9\x97\xad",                                     /* 关闭 */
        "\xe5\xaf\x8c\xe5\xa3\xab\xe8\xb4\x9f\xe7\x89\x87",             /* 富士负片 */
        "\xe4\xba\xba\xe5\x83\x8f\xe6\x9a\x96\xe8\xb0\x83",             /* 人像暖调 */
        "\xe7\x94\xb5\xe5\xbd\xb1\xe9\x9d\x92\xe6\xa9\x99",             /* 电影青橙 */
        "\xe5\xaf\x8c\xe5\xa3\xab\xe6\xb8\x85\xe9\x80\x8f",             /* 富士清透 */
        "\xe6\x9a\x97\xe8\xb0\x83\xe6\xad\xa3\xe7\x89\x87",             /* 暗调正片 */
        "\xe5\xbe\x95\xe5\x8d\xa1\xe9\xbb\x91\xe7\x99\xbd",             /* 徕卡黑白 */
        "\xe8\x87\xaa\xe5\xae\x9a\xe4\xb9\x89 1",                       /* 自定义 1 */
        "\xe8\x87\xaa\xe5\xae\x9a\xe4\xb9\x89 2",                       /* 自定义 2 */
    };
    int idx = (gx9_recipe_idx >= 0 && gx9_recipe_idx <= 8) ? gx9_recipe_idx : 0;
    return tr(names[idx]);
}

#include "gx9_osd_clean.inc"

void gx9_recipe_apply_live(void)
{
    static const gx9_recipe_data_t neutral = {
        0, 0, 100, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0,
        { 0,0,0,0,0,0,0,0 }, { 0,0,0,0,0,0,0,0 },
        0, 0, 0, 0, 0, 0, 40, 0
    };
    if (gx9_recipe_idx <= 0) {
        gx9_recipe_idx = 0;
        gx9_apply_recipe_struct_ex(&neutral, 0, 0, 0);
        return;
    }
    if (gx9_recipe_idx <= 6) {
        gx9_apply_recipe_struct_ex(&g_recipe_presets[gx9_recipe_idx - 1], 0, 0, 0);
        return;
    }
    int slot = gx9_recipe_idx - 7;
    if (slot < 0 || slot > 1 || g_rcp_file.magic != GX9_RCP_MAGIC || !g_rcp_file.valid[slot]) {
        gx9_apply_recipe_struct_ex(&neutral, 0, 0, 0);
        return;
    }
    gx9_apply_recipe_struct_ex(&g_rcp_file.slot[slot], (int)g_rcp_file.bw_filter[slot], 1, 0);
}

void gx9_recipe_apply(void)
{
    if (gx9_recipe_idx <= 0) {
        static const gx9_recipe_data_t neutral = {
            0, 0, 100, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0,
            { 0,0,0,0,0,0,0,0 }, { 0,0,0,0,0,0,0,0 },
            0, 0, 0, 0, 0, 0, 40, 0
        };
        gx9_recipe_idx = 0;
        gx9_apply_recipe_struct(&neutral, 0, 0);
        menu_toast(tr("\xe8\x83\xb6\xe7\x89\x87\xe9\x85\x8d\xe6\x96\xb9\xe5\xb7\xb2\xe5\x85\xb3\xe9\x97\xad"), 1600); /* 胶片配方已关闭 */
        return;
    }
    if (gx9_recipe_idx <= 6) {
        gx9_apply_recipe_struct(&g_recipe_presets[gx9_recipe_idx - 1], 0, 0);
        menu_toast(tr("\xe5\xb7\xb2\xe5\x8a\xa0\xe8\xbd\xbd\xe8\x83\xb6\xe7\x89\x87\xe9\x85\x8d\xe6\x96\xb9"), 1800); /* 已加载胶片配方 */
        return;
    }
    int slot = gx9_recipe_idx - 7;
    if (slot < 0 || slot > 1 || g_rcp_file.magic != GX9_RCP_MAGIC || !g_rcp_file.valid[slot]) {
        gx9_recipe_idx = 0;
        gx9_ext_save();
        menu_toast(tr("\xe8\x87\xaa\xe5\xae\x9a\xe4\xb9\x89\xe9\x85\x8d\xe6\x96\xb9\xe4\xb8\xba\xe7\xa9\xba\xef\xbc\x8c\xe8\xaf\xb7\xe5\x85\x88\xe4\xbf\x9d\xe5\xad\x98"), 2000); /* 自定义配方为空，请先保存 */
        return;
    }
    gx9_apply_recipe_struct(&g_rcp_file.slot[slot], (int)g_rcp_file.bw_filter[slot], 1);
    menu_toast(tr("\xe5\xb7\xb2\xe5\x8a\xa0\xe8\xbd\xbd\xe8\x83\xb6\xe7\x89\x87\xe9\x85\x8d\xe6\x96\xb9"), 1800); /* 已加载胶片配方 */
}

void gx9_recipe_save_slot(int slot)
{
    if (slot < 0 || slot > 1) return;
    gx9_recipe_data_t *r = &g_rcp_file.slot[slot];
    r->look          = (int16_t)cfg.look;
    r->lut           = (int16_t)cfg.lut;
    r->look_strength = (int16_t)cfg.look_strength;
    r->look_sat      = (int16_t)cfg.look_sat;
    r->look_colour   = (int16_t)cfg.look_colour;
    r->lmonod        = (int16_t)cfg.lmonod;
    r->grain         = (int16_t)cfg.grain;
    r->texture       = (int16_t)cfg.texture;
    r->t_contrast    = (int16_t)cfg.t_contrast;
    r->t_shadows     = (int16_t)cfg.t_shadows;
    r->t_highlights  = (int16_t)cfg.t_highlights;
    r->t_black       = (int16_t)cfg.t_black;
    r->t_white       = (int16_t)cfg.t_white;
    r->t_mid         = (int16_t)cfg.t_mid;
    const int *cs = &cfg.cm_s0, *ch = &cfg.cm_h0;
    for (int i = 0; i < 8; i++) {
        r->cm_s[i] = (int8_t)cs[i];
        r->cm_h[i] = (int8_t)ch[i];
    }
    r->film_wb_on = (int8_t)(film_wb_on ? 1 : 0);
    r->wb_ab      = (int8_t)wb_shift_ab;
    r->wb_gm      = (int8_t)wb_shift_gm;
    r->organic_iq = (int8_t)gx9_organic_iq;
    r->split_hi   = (int8_t)gx9_split_hi;
    r->split_sh   = (int8_t)gx9_split_sh;
    r->split_str  = (int8_t)gx9_split_str;
    r->jpeg_hq    = (int8_t)gx9_jpeg_hq;
    g_rcp_file.magic = GX9_RCP_MAGIC;
    g_rcp_file.valid[slot] = 1u;
    g_rcp_file.bw_filter[slot] = (uint8_t)((gx9_bw_filter >= 0 && gx9_bw_filter <= 4) ? gx9_bw_filter : 0);
    p_file_write("A:\\GX9RCP.BIN", &g_rcp_file, sizeof(g_rcp_file));
    gx9_recipe_idx = 7 + slot;
    gx9_ext_save();
    menu_toast(tr(slot == 0
        ? "\xe5\xb7\xb2\xe4\xbf\x9d\xe5\xad\x98\xe8\x87\xaa\xe5\xae\x9a\xe4\xb9\x89\xe9\x85\x8d\xe6\x96\xb9 1"
        : "\xe5\xb7\xb2\xe4\xbf\x9d\xe5\xad\x98\xe8\x87\xaa\xe5\xae\x9a\xe4\xb9\x89\xe9\x85\x8d\xe6\x96\xb9 2"), 1800);
}

static void gx9_boot_apply(void)
{
    feat_apply_look();
    feat_apply_rec_limit();
    if (cfg.ecm) feat_apply_ecm();
    if (cfg.sscan) feat_apply_sscan();
    if ((cfg.open_gate || cfg.c24 || cfg.br4k) && !p_recording()) feat_apply_video();
    gx9_br4k_poll();
    gx9_brfhd_poll();
    g9_ae_apply(0);
    g9_afscope_apply(0);
    if (cfg.g9_night_lcd || cfg.g9_night_evf) g9_night_apply(0);
    feat_grain_changed();
    gx9_osd_clean_apply();
    g_mix_hash = 0u;
    if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
    else { g_mix_ready = 0u; }
    publish_isp_mbox(g_isp_hook_enabled);
}

void gx9_boot_save_default(void)
{
    gx9_boot_snap_t snap;
    memset(&snap, 0, sizeof(snap));
    snap.magic      = GX9_BOOT_MAGIC;
    snap.nova_cfg   = cfg;
    snap.film_wb_on = film_wb_on ? 1 : 0;
    snap.wb_ab      = wb_shift_ab;
    snap.wb_gm      = wb_shift_gm;
    gx9_ext_fill_struct(&snap.ext_cfg);
    snap.ext_cfg.boot_mode = 1;
    p_file_write("A:\\GX9BOOT.BIN", &snap, sizeof(snap));
    gx9_boot_mode = 1;
    gx9_ext_save();
    menu_toast(tr("\xe5\xb7\xb2\xe4\xbf\x9d\xe5\xad\x98\xe4\xb8\xba\xe5\xbc\x80\xe6\x9c\xba\xe9\xbb\x98\xe8\xae\xa4\xe7\x8a\xb6\xe6\x80\x81"), 1800); /* 已保存为开机默认状态 */
}

void gx9_boot_restore_default(int show_toast)
{
    gx9_boot_snap_t snap;
    memset(&snap, 0, sizeof(snap));
    int n = p_file_read("A:\\GX9BOOT.BIN", &snap, sizeof(snap));
    if (n < (int)(sizeof(snap) - 16u) || snap.magic != GX9_BOOT_MAGIC) {
        if (show_toast) menu_toast(tr("\xe5\xb0\x9a\xe6\x9c\xaa\xe4\xbf\x9d\xe5\xad\x98\xe5\xbc\x80\xe6\x9c\xba\xe9\xbb\x98\xe8\xae\xa4\xe7\x8a\xb6\xe6\x80\x81"), 1800); /* 尚未保存开机默认状态 */
        return;
    }
    cfg = snap.nova_cfg;
    cfg.live = 1;
    if (cfg.c24 > 1) cfg.c24 = 1;
    if (cfg.cinelike < 0 || cfg.cinelike > 2) cfg.cinelike = 0;
    ui_lut_strength = cfg.look_strength;
    if (cfg.lang != 1) cfg.lang = 0;
    if (cfg.look > look_count()) cfg.look = 0;
    if (cfg.lut > n_luts) cfg.lut = 0;
    if (!show_toast) cfg.br4k = 0;
    film_wb_on  = snap.film_wb_on ? 1 : 0;
    wb_shift_ab = snap.wb_ab;
    wb_shift_gm = snap.wb_gm;
    gx9_ext_apply_struct(&snap.ext_cfg);
    if (!show_toast) gx9_boot_mode = 1;
    gx9_screen_lock = 0;
    gx9_awb_lock = 0;
    g_awb_latched = 0;
    gx9_boot_apply();
    if (show_toast) menu_toast(tr("\xe5\xb7\xb2\xe6\x81\xa2\xe5\xa4\x8d\xe5\xbc\x80\xe6\x9c\xba\xe9\xbb\x98\xe8\xae\xa4\xe7\x8a\xb6\xe6\x80\x81"), 1800); /* 已恢复开机默认状态 */
}

static int gx9_split_active(void)
{
    return (gx9_split_str > 0 && (gx9_split_hi > 0 || gx9_split_sh > 0));
}

static void gx9_apply_bw_split_lut9(uint8_t lut[2187], int has_base)
{
    if (!has_base) {
        for (int iy = 0; iy < 9; iy++) {
            int yv = (iy == 8) ? 63 : iy * 8;
            for (int icb = 0; icb < 9; icb++) {
                int cbv = (icb == 8) ? 63 : icb * 8;
                for (int icr = 0; icr < 9; icr++) {
                    int crv = (icr == 8) ? 63 : icr * 8;
                    int idx = ((iy * 9 + icb) * 9 + icr) * 3;
                    lut[idx] = (uint8_t)yv; lut[idx + 1] = (uint8_t)cbv; lut[idx + 2] = (uint8_t)crv;
                }
            }
        }
    }
    static const int8_t st_cb[7] = { 0, -7,  7, -3, -3,  8,  4 };
    static const int8_t st_cr[7] = { 0,  7, -5, -6,  8, -2,  7 };
    static const uint8_t bwf_r[5] = { 77, 115, 166, 212,  46 };
    static const uint8_t bwf_g[5] = { 150, 125,  82,  40, 184 };
    static const uint8_t bwf_b[5] = { 29,  16,   8,   4,  26 };
    int bwf  = (gx9_bw_filter >= 1 && gx9_bw_filter <= 4) ? gx9_bw_filter : 0;
    int sp_on = gx9_split_active();
    int sh_i = (gx9_split_sh >= 0 && gx9_split_sh <= 6) ? gx9_split_sh : 0;
    int hi_i = (gx9_split_hi >= 0 && gx9_split_hi <= 6) ? gx9_split_hi : 0;
    int sp_s = (gx9_split_str < 0) ? 0 : (gx9_split_str > 100 ? 100 : gx9_split_str);
    for (int i = 0; i < 729; i++) {
        int idx = i * 3;
        int yv = lut[idx], cb = (int)lut[idx + 1] - 32, cr = (int)lut[idx + 2] - 32;
        int ncb = cb, ncr = cr;
        if (bwf > 0) {
            int r = yv * 256 + 359 * cr;
            int g = yv * 256 - 88 * cb - 183 * cr;
            int b = yv * 256 + 454 * cb;
            if (r < 0) r = 0; else if (r > 16128) r = 16128;
            if (g < 0) g = 0; else if (g > 16128) g = 16128;
            if (b < 0) b = 0; else if (b > 16128) b = 16128;
            yv = (r * (int)bwf_r[bwf] + g * (int)bwf_g[bwf] + b * (int)bwf_b[bwf] + 32768) >> 16;
            int d = yv - 32;
            yv = yv + (d * (32 - (d < 0 ? -d : d))) / (cfg.lmonod ? 112 : 176);
            if (yv < 0) yv = 0; if (yv > 63) yv = 63;
            lut[idx] = (uint8_t)yv;
            ncb = 0; ncr = 0;
        }
        if (sp_on && yv > 0 && yv < 63) {
            int dcb = 0, dcr = 0;
            if (sh_i > 0 && yv < 36) {
                int w = (yv <= 16) ? (yv * 16) : ((36 - yv) * 12);
                if (w > 256) w = 256;
                dcb += (st_cb[sh_i] * w * sp_s) / 25600;
                dcr += (st_cr[sh_i] * w * sp_s) / 25600;
            }
            if (hi_i > 0 && yv > 27) {
                int w = (yv >= 47) ? ((63 - yv) * 16) : ((yv - 27) * 12);
                if (w > 256) w = 256;
                dcb += (st_cb[hi_i] * w * sp_s) / 25600;
                dcr += (st_cr[hi_i] * w * sp_s) / 25600;
            }
            ncb += dcb;
            ncr += dcr;
        }
        ncb += 32; ncr += 32;
        if (ncb < 0) ncb = 0; if (ncb > 63) ncb = 63;
        if (ncr < 0) ncr = 0; if (ncr > 63) ncr = 63;
        lut[idx + 1] = (uint8_t)ncb;
        lut[idx + 2] = (uint8_t)ncr;
    }
}

static int gx9_mix_or_lmonod_active(void)
{
    if (cfg.lmonod || gx9_bw_filter > 0 || gx9_split_active()) return 1;
    const int *p = &cfg.cm_s0;
    for (int i = 0; i < 16; i++) if (p[i]) return 1;
    return 0;
}

/* Fast integer sector index 0..7 from (cb, cr) in -32..+31:
 * 0=Red, 1=Orange, 2=Yellow, 3=Green, 4=Cyan, 5=Blue, 6=Violet, 7=Magenta */
static int ycbcr_to_band8(int cb, int cr)
{
    /* Approximate hue angle via octants of (cr, -cb) */
    int ax = cr < 0 ? -cr : cr;
    int ay = cb < 0 ? -cb : cb;
    if (cr >= 0 && cb <= 0) return (ax >= ay) ? 0 : 1; /* Red / Orange */
    if (cr <  0 && cb <= 0) return (ay >= ax) ? 2 : 3; /* Yellow / Green */
    if (cr <  0 && cb >  0) return (ax >= ay) ? 4 : 5; /* Cyan / Blue */
    return (ay >= ax) ? 6 : 7;                         /* Violet / Magenta */
}

extern int ui_lut_strength;
static void gx9_rebuild_mix_lut_if_needed(void)
{
    uint32_t h = (uint32_t)cfg.lmonod ^ (g_isp_seq << 3) ^ ((uint32_t)cfg.look << 12) ^ ((uint32_t)cfg.lut << 20);
    h = h * 33u ^ ((uint32_t)(cfg.look_strength & 0xff) << 16) ^ ((uint32_t)(ui_lut_strength & 0xff) << 8) ^ (uint32_t)(cfg.film_var & 0xff);
    h = h * 33u ^ ((uint32_t)gx9_split_hi << 16) ^ ((uint32_t)gx9_split_sh << 8) ^ (uint32_t)gx9_split_str ^ ((uint32_t)gx9_bw_filter << 24);
    const int *ms = &cfg.cm_s0, *mh = &cfg.cm_h0;
    int any_cm = 0;
    for (int i = 0; i < 8; i++) {
        h = h * 33u ^ (uint32_t)(ms[i] + 128) ^ ((uint32_t)(mh[i] + 128) << 8);
        if (ms[i] != 0 || mh[i] != 0) any_cm = 1;
    }
    if (h == g_mix_hash) return;

    static uint8_t lut[2187]; /* static: NEVER allocate 2.2 KB on GX9 ISP task stack! */
    if (!feat_hw_table(lut)) {
        for (int iy = 0; iy < 9; iy++) {
            int yv = (iy == 8) ? 63 : iy * 8;
            for (int icb = 0; icb < 9; icb++) {
                int cbv = (icb == 8) ? 63 : icb * 8;
                for (int icr = 0; icr < 9; icr++) {
                    int crv = (icr == 8) ? 63 : icr * 8;
                    int idx = ((iy * 9 + icb) * 9 + icr) * 3;
                    lut[idx] = (uint8_t)yv; lut[idx + 1] = (uint8_t)cbv; lut[idx + 2] = (uint8_t)crv;
                }
            }
        }
    }

    static const int8_t  st_cb[7]    = { 0, -7,  7, -3, -3,  8,  4 };
    static const int8_t  st_cr[7]    = { 0,  7, -5, -6,  8, -2,  7 };
    static const uint8_t bwf_r[5]    = { 77, 115, 166, 212,  46 };
    static const uint8_t bwf_g[5]    = { 150, 125,  82,  40, 184 };
    static const uint8_t bwf_b[5]    = { 29,  16,   8,   4,  26 };
    /* Perceptual HSV hue band centers * 16 (0..5760 = 0..360 deg): R=0, O=30, Y=60, G=120, C=180, B=240, V=275, M=320 */
    static const int16_t h_ctr16[8]  = { 0, 480, 960, 1920, 2880, 3840, 4400, 5120 };

    int sp_on = gx9_split_active();
    int sh_i = (gx9_split_sh >= 0 && gx9_split_sh <= 6) ? gx9_split_sh : 0;
    int hi_i = (gx9_split_hi >= 0 && gx9_split_hi <= 6) ? gx9_split_hi : 0;
    int sp_s = (gx9_split_str < 0) ? 0 : (gx9_split_str > 100 ? 100 : gx9_split_str);
    int bwf  = (gx9_bw_filter >= 1 && gx9_bw_filter <= 4) ? gx9_bw_filter : 0;

    for (int i = 0; i < 729; i++) {
        int idx = i * 3;
        int yv = lut[idx], cb = (int)lut[idx + 1] - 32, cr = (int)lut[idx + 2] - 32;
        int ncb = cb, ncr = cr;
        if (bwf > 0) {
            int r = yv * 256 + 359 * cr;
            int g = yv * 256 - 88 * cb - 183 * cr;
            int b = yv * 256 + 454 * cb;
            if (r < 0) r = 0; else if (r > 16128) r = 16128;
            if (g < 0) g = 0; else if (g > 16128) g = 16128;
            if (b < 0) b = 0; else if (b > 16128) b = 16128;
            yv = (r * (int)bwf_r[bwf] + g * (int)bwf_g[bwf] + b * (int)bwf_b[bwf] + 32768) >> 16;
            int d = yv - 32;
            yv = yv + (d * (32 - (d < 0 ? -d : d))) / (cfg.lmonod ? 112 : 176);
            if (yv < 0) yv = 0; if (yv > 63) yv = 63;
            lut[idx] = (uint8_t)yv;
            ncb = 0; ncr = 0;
        } else {
            int lm_str = cfg.lmonod ? ((cfg.look > 0) ? cfg.look_strength : 100) : 0;
            if (lm_str < 0) lm_str = 0; else if (lm_str > 100) lm_str = 100;
            if (any_cm && lm_str < 100 && (cb | cr) != 0) {
                /* Pure-integer 6-bit BT.601 YCbCr -> 8-bit RGB -> smooth 8-band HSV -> tapered gamut-delta 6-bit YCbCr */
                int y8  = (yv >= 63) ? 255 : (yv * 4);
                int cb8 = cb * 4;
                int cr8 = cr * 4;
                int ru = y8 + ((359 * cr8 + 128) >> 8);
                int gu = y8 - ((88 * cb8 + 183 * cr8 + 128) >> 8);
                int bu = y8 + ((454 * cb8 + 128) >> 8);
                int r = ru < 0 ? 0 : (ru > 255 ? 255 : ru);
                int g = gu < 0 ? 0 : (gu > 255 ? 255 : gu);
                int b = bu < 0 ? 0 : (bu > 255 ? 255 : bu);

                int cmax = r > g ? (r > b ? r : b) : (g > b ? g : b);
                int cmin = r < g ? (r < b ? r : b) : (g < b ? g : b);
                int delta = cmax - cmin;
                if (delta >= 4 && cmax >= 4) {
                    int hue16;
                    if (cmax == r) {
                        hue16 = (960 * (g - b)) / delta;
                        if (hue16 < 0) hue16 += 5760;
                    } else if (cmax == g) {
                        hue16 = 1920 + (960 * (b - r)) / delta;
                    } else {
                        hue16 = 3840 + (960 * (r - g)) / delta;
                    }

                    int b0 = 7, b1 = 0, h0 = 5120, h1 = 5760;
                    for (int k = 0; k < 8; k++) {
                        int j = (k + 1) & 7;
                        int lo = h_ctr16[k];
                        int hi = (j == 0) ? 5760 : h_ctr16[j];
                        if (hue16 >= lo && hue16 <= hi) {
                            b0 = k; b1 = j; h0 = lo; h1 = hi;
                            break;
                        }
                    }
                    int span = h1 - h0;
                    int ds = ms[b0] + ((ms[b1] - ms[b0]) * (hue16 - h0)) / span;
                    int dh_raw = mh[b0] + ((mh[b1] - mh[b0]) * (hue16 - h0)) / span;
                    int dh16 = dh_raw * 40; /* -24..+24 -> -60..+60 deg (*16 = -960..+960) */

                    if (ds != 0 || dh16 != 0) {
                        int sat_mul = 100 + ds;
                        if (sat_mul < 0) sat_mul = 0;
                        if (sat_mul > 200) sat_mul = 200;
                        int sat_q8 = (delta * 256) / cmax;
                        sat_q8 = (sat_q8 * sat_mul + 50) / 100;
                        if (sat_q8 < 0) sat_q8 = 0;
                        if (sat_q8 > 256) sat_q8 = 256;

                        int nh = hue16 + dh16;
                        while (nh < 0) nh += 5760;
                        while (nh >= 5760) nh -= 5760;

                        int c = (cmax * sat_q8 + 128) >> 8;
                        int m = cmax - c;
                        int af = (nh % 1920) - 960;
                        if (af < 0) af = -af;
                        int x = (c * (960 - af) + 480) / 960;
                        int sec = nh / 960;
                        int nr = 0, ng = 0, nb = 0;
                        if (sec == 0)      { nr = c; ng = x; nb = 0; }
                        else if (sec == 1) { nr = x; ng = c; nb = 0; }
                        else if (sec == 2) { nr = 0; ng = c; nb = x; }
                        else if (sec == 3) { nr = 0; ng = x; nb = c; }
                        else if (sec == 4) { nr = x; ng = 0; nb = c; }
                        else               { nr = c; ng = 0; nb = x; }
                        nr += m; ng += m; nb += m;

                        /* Tapered cube.c gamut-delta preserves out-of-gamut YCbCr cell corners continuously at +-1..+-24 */
                        int adh = dh16 < 0 ? -dh16 : dh16;
                        int ex_w = (adh >= 960) ? 0 : (960 - adh);
                        int ex_mul = ((sat_mul < 100 ? sat_mul : 100) * ex_w) / 960;
                        nr += ((ru - r) * ex_mul) / 100;
                        ng += ((gu - g) * ex_mul) / 100;
                        nb += ((bu - b) * ex_mul) / 100;

                        int ny8  = (77 * nr + 150 * ng + 29 * nb + 128) >> 8;
                        int ncb8 = (-43 * nr - 85 * ng + 128 * nb + 128) >> 8;
                        int ncr8 = (128 * nr - 107 * ng - 21 * nb + 128) >> 8;
                        yv = (ny8 + 2) >> 2;
                        if (yv < 0) yv = 0; else if (yv > 63) yv = 63;
                        lut[idx] = (uint8_t)yv;
                        ncb = ((ncb8 + 130) >> 2) - 32;
                        ncr = ((ncr8 + 130) >> 2) - 32;
                    }
                }
            }
            if (cfg.lmonod) {
                int d = yv - 32;
                int dy = (d * (32 - (d < 0 ? -d : d))) / 128;
                yv = yv + (dy * lm_str) / 100;
                if (yv < 0) yv = 0; if (yv > 63) yv = 63;
                lut[idx] = (uint8_t)yv;
                ncb = (ncb * (100 - lm_str)) / 100;
                ncr = (ncr * (100 - lm_str)) / 100;
            }
        }
        /* Hardware Split Toning: smooth shadow/highlight tint, tapering to 0 at pure black/white */
        if (sp_on && yv > 0 && yv < 63) {
            int dcb = 0, dcr = 0;
            if (sh_i > 0 && yv < 36) {
                int w = (yv <= 16) ? (yv * 16) : ((36 - yv) * 12); /* 0..256 */
                if (w > 256) w = 256;
                dcb += (st_cb[sh_i] * w * sp_s) / 25600;
                dcr += (st_cr[sh_i] * w * sp_s) / 25600;
            }
            if (hi_i > 0 && yv > 28) {
                int w = (yv >= 48) ? ((63 - yv) * 17) : ((yv - 28) * 12); /* 0..256 */
                if (w > 256) w = 256;
                dcb += (st_cb[hi_i] * w * sp_s) / 25600;
                dcr += (st_cr[hi_i] * w * sp_s) / 25600;
            }
            ncb += dcb;
            ncr += dcr;
        }
        ncb += 32; ncr += 32;
        if (ncb < 0) ncb = 0; if (ncb > 63) ncb = 63;
        if (ncr < 0) ncr = 0; if (ncr > 63) ncr = 63;
        lut[idx + 1] = (uint8_t)ncb;
        lut[idx + 2] = (uint8_t)ncr;
    }

    /* Pack into inactive ping-pong slot FIRST, fence with DMB ISH, then publish new slot & serial atomically! */
    uint8_t next_slot = (uint8_t)(g_mix_slot ^ 1u);
    lut3d_pack(g_mix_packed[next_slot], lut);
    __asm__ volatile ("dmb ish" ::: "memory");
    g_mix_hash = h;
    g_mix_slot = next_slot;
    g_mix_serial++;
    __asm__ volatile ("dmb ish" ::: "memory");
}

static void gx9_organic_iq_edit(u8 *img, int lv)
{
    /* Verified from GX9 0x0403E9DC..0x0403EAA8 & 0x041C8B92:
     * +0x99a..+0x9a8: ALL 8 x u16 detail/edge sharpening bands (relative scaling!)
     * +0x85c & +0x1462: u8 NR level & post-stage copy (0 = NR off).
     * Previously writing absolute 96/72/48 to only 4 of 8 bands was near/above stock!
     * Now scales all 8 bands down to 50% (Light) / 20% (Cinema) / 0% (True Zero Sharpening + NR=0). */
    static const uint8_t pct_tbl[4] = { 100u, 50u, 20u, 0u };
    static const uint8_t nr_tbl[4]  = { 3u,   1u,  0u,  0u };
    if (lv <= 0 || lv > 3) return;
    uint32_t pct = pct_tbl[lv];
    uint8_t  nr  = nr_tbl[lv];
    volatile uint16_t *sp = (volatile uint16_t *)(img + 0x99au);
    for (int i = 0; i < 8; i++) {
        uint32_t cur = sp[i];
        sp[i] = (pct == 0u) ? 0u : (uint16_t)((cur * pct) / 100u);
    }
    *(volatile uint16_t *)(img + 0x85cu) = (uint16_t)nr;
    *(volatile uint8_t *)(img + 0x1462u) = nr;
}

static uint8_t *gx9_ip_push_hook(uint32_t type, uint32_t idx)
{
    uint8_t *image = GX9_IP_GET(type, idx);
    volatile uint32_t *dbg = (volatile uint32_t *)(NOVA_IO_MBOX_PA + 52u);
    dbg[0]++;
    dbg[1] = (uint32_t)(unsigned long)image;
    dbg[2] |= (1u << (type & 31u));
    /* CRITICAL real-HW guard: GX9_IP_GET(type >= 2) dispatches to playback/thumbnail/postproc
     * subsystems whose structs are NOT 0x210C-byte Venus Live View/Still IP images!
     * Writing +0x1462/+0x14e4 into type >= 2 corrupts playback->LV transition and locks PMIC! */
    uint32_t img_pa = (uint32_t)(unsigned long)image;
    if (type <= 1u && img_pa >= 0x05000000u && img_pa < 0x1E000000u && (img_pa & 3u) == 0u) {
        if (g_ab_bypass) {
            lut3d_disable(image);
            wb_scale3(image, 100, 100, 100);
        } else {
            /* One-click AWB Colour-Temperature Lock: latch live 4-ch WB gains [B, Gb, Gr, R]
             * and inject BEFORE feat_ip_edit() so any NOVA film WB shift still composes on top! */
            if (gx9_awb_lock) {
                uint16_t *wb_src = (uint16_t *)(image + 0x4cu);
                uint16_t *wb_dst = (uint16_t *)(image + 0x10u);
                if (!g_awb_latched) {
                    if (wb_src[0] >= 128u && wb_src[0] <= 8192u && wb_src[3] >= 128u && wb_src[3] <= 8192u) {
                        for (int k = 0; k < 4; k++) g_awb_wb[k] = wb_src[k];
                        g_awb_latched = 1u;
                    } else if (wb_dst[0] >= 128u && wb_dst[0] <= 8192u && wb_dst[3] >= 128u && wb_dst[3] <= 8192u) {
                        for (int k = 0; k < 4; k++) g_awb_wb[k] = wb_dst[k];
                        g_awb_latched = 1u;
                    }
                }
                if (g_awb_latched) {
                    for (int k = 0; k < 4; k++) {
                        wb_src[k] = g_awb_wb[k];
                        wb_dst[k] = g_awb_wb[k];
                    }
                }
            }
            extern int feat_lut_active_now(void);
            int feat_lut = (g_isp_on && feat_lut_active_now()) ? 1 : 0;
            if (g_isp_on) {
                feat_ip_edit(image, type);
                if (feat_lut) g_custom_lut_clear = 16u;
            }
            /* Apply GX9 ROM Cinelike D (0x044CB564, flat high-DR) or Cinelike V (0x044CB4BC, cinema contrast) */
            if (cfg.cinelike > 0 && !cfg.look && !tone_active()) {
                const u8 *crec = (cfg.cinelike == 2) ? (const u8 *)0x044CB4BCu : (const u8 *)0x044CB564u;
                int csat = (cfg.cinelike == 2) ? 96 : 88;
                tone_install(image, crec);
                if (!cfg.look_sat) chroma_install(image, csat);
            }
            /* Texture (video/live detail & NR reduction): ONLY for cfg.texture, never for film grain! */
            int tx = gx9_effective_grain_level(cfg.texture);
            if (tx > 0 && gx9_organic_iq == 0) {
                mg_grain_edit(image, type, tx);
            }
            /* Organic IQ (anti-digital sharpening/NR): softens harsh digital edge halos & removes NR smearing */
            if (gx9_organic_iq > 0) {
                gx9_organic_iq_edit(image, gx9_organic_iq);
            }
            if (g_mix_ready && gx9_mix_or_lmonod_active()) {
                lut3d_apply_packed(image, g_mix_packed[g_mix_slot & 1u], g_mix_serial);
                lut3d_set_flags(image, 7u);
                g_custom_lut_clear = 16u;
            } else if (!feat_lut && g_custom_lut_clear > 0u) {
                lut3d_disable(image);
                g_custom_lut_clear--;
            }
        }
    }
    return image;
}

typedef void (*gx9_touch_dispatch_fn)(const uint16_t *ev);
typedef void (*gx9_evm_free_fn)(const void *ev);
#define GX9_TOUCH_DISPATCH ((gx9_touch_dispatch_fn)0x0427FEABu)
#define GX9_EVM_FREE       ((gx9_evm_free_fn)0x0426BEFBu)

volatile uint32_t        g_tp_q[64];
volatile uint8_t         g_tp_head = 0, g_tp_tail = 0;
static volatile uint8_t  g_gx9_touch_hooked = 0;
volatile uint8_t         g_tp_fw_down = 0, g_tp_nova_hold = 0;
static uint32_t          g_tp_last_move = 0;
volatile uint32_t        g_tp_evm_freed = 0;

void gx9_touch_dispatch_hook(const uint16_t *ev)
{
    uint32_t epa = (uint32_t)(unsigned long)ev;
    int ev_ok = (epa >= 0x04000000u && epa < 0x1E000000u && (epa & 1u) == 0u);
    uint16_t x  = ev_ok ? ev[0] : 0u;
    uint16_t y  = ev_ok ? ev[1] : 0u;
    uint16_t st = ev_ok ? ev[4] : 0u; /* 1=press, 2=release, 3=move */

    volatile uint32_t *dbg = (volatile uint32_t *)(NOVA_IO_MBOX_PA + 64u);
    dbg[0]++;
    dbg[2] = ((uint32_t)(st & 0xffu) << 24) | ((uint32_t)(x & 0xfffu) << 12) | (uint32_t)(y & 0xfffu);

    int mine = menu_is_open();
    int fl_open = (!mine && gx9_float_is_open());
    int own = mine || fl_open;
    if (!mine && gx9_screen_lock) {
        g_tp_fw_down = 0u;
        g_tp_nova_hold = 0u;
        g_tp_last_move = 0u;
        if (ev_ok) {
            GX9_EVM_FREE(ev);
            g_tp_evm_freed++;
            dbg[3] = g_tp_evm_freed;
        }
        return;
    }

    /* A brand-new press (st == 1) while NOVA owns touch proves any earlier camera touch
     * already ended (e.g. release lost during LVF eye-sensor cut-off), clearing stale latch. */
    if (own && st == 1u) {
        g_tp_fw_down = 0u;
    }

    if (g_tp_fw_down || (!own && !g_tp_nova_hold)) {
        g_tp_fw_down = (st == 1u || st == 3u) ? 1u : 0u;
        g_tp_last_move = 0u;
        GX9_TOUCH_DISPATCH(ev); /* Stock 0x0427FEAA calls 0x0426BEFA(ev) internally */
        return;
    }

    /* Swallowed by NOVA: MUST return ev block to RTOS EVM Pool 0x44 via 0x0426BEFA(ev)! */
    if (ev_ok) {
        GX9_EVM_FREE(ev);
        g_tp_evm_freed++;
        dbg[3] = g_tp_evm_freed;
    }

    dbg[1]++;
    if (own && (st == 1u || st == 2u || st == 3u)) {
        int nx, ny = (int)y;
        if (mine) {
            nx = (int)x + ((int)x >> 3);
            if (nx < 0) nx = 0;
            if (nx >= SCR_W) nx = SCR_W - 1;
        } else {
            nx = ((int)x * 27) / 20;
            if (nx < 0) nx = 0;
            if (nx >= (int)GX9_OSD_W) nx = (int)GX9_OSD_W - 1;
        }
        if (ny < 0) ny = 0;
        if (ny >= SCR_H) ny = SCR_H - 1;
        uint32_t packed = ((uint32_t)(st & 3u) << 24) |
                          ((uint32_t)(nx & 0xfff) << 12) |
                          (uint32_t)(ny & 0xfff);
        if (st != 3u || packed != g_tp_last_move) {
            uint8_t used = (uint8_t)((g_tp_head - g_tp_tail) & 63u);
            /* Reserve 63rd slot for press/release (st != 3) so burst st==3 moves during
             * SD/LUT stalls can never drop finger-release (st == 2) — 100% SMP race-free. */
            uint8_t limit = (st == 3u) ? 62u : 63u;
            if (used < limit) {
                g_tp_q[g_tp_head] = packed;
                __asm__ volatile ("dmb ish" ::: "memory");
                g_tp_head = (uint8_t)((g_tp_head + 1u) & 63u);
                g_tp_last_move = (st == 3u) ? packed : 0u;
            }
        }
    } else if (own && g_tp_nova_hold) {
        uint32_t rel_xy = g_tp_last_move & 0x00ffffffu;
        uint8_t used = (uint8_t)((g_tp_head - g_tp_tail) & 63u);
        if (used < 63u) {
            g_tp_q[g_tp_head] = (2u << 24) | rel_xy;
            __asm__ volatile ("dmb ish" ::: "memory");
            g_tp_head = (uint8_t)((g_tp_head + 1u) & 63u);
        }
        g_tp_last_move = 0u;
    } else {
        g_tp_last_move = 0u;
    }
    g_tp_nova_hold = (st == 1u || st == 3u) ? 1u : 0u;
}

/* Real-HW GX9 Hardware JPEG Quantization Table Hook (0x0408C344 -> 0x04095ECC)
 * Scales Q-tables for full-res still JPEGs (width >= 1600 && height >= 1200) to unlock
 * Super-Fine 95% / 98% near-lossless encoding while leaving EXIF thumbnails untouched! */
typedef void (*gx9_jpeg_qtbl_fn)(uint32_t *desc);
#define GX9_JPEG_QTBL_SET ((gx9_jpeg_qtbl_fn)0x04095ECDu)
volatile uint32_t g_jpeg_hq_hits = 0;
static uint8_t    g_hq_qt[3][64];

static void gx9_scale_qt64(uint8_t dst[64], const uint8_t *src, uint32_t pct)
{
    for (int i = 0; i < 64; i++) {
        uint32_t v = ((uint32_t)src[i] * pct + 50u) / 100u;
        if (v < 1u) v = 1u;
        if (v > 255u) v = 255u;
        dst[i] = (uint8_t)v;
    }
}

static void gx9_jpeg_qtbl_hook(uint32_t *desc)
{
    uint32_t dpa = (uint32_t)(unsigned long)desc;
    if (dpa >= 0x04000000u && dpa < 0x1E000000u && (dpa & 3u) == 0u) {
        uint32_t cbase = desc[0] ? 0x7C074000u : 0x7C064000u;
        uint16_t w = *(volatile uint16_t *)(cbase + 0x34u);
        uint16_t h = *(volatile uint16_t *)(cbase + 0x36u);
        if (w >= 1600u && h >= 1200u) {
            g_still_jpeg_cnt++;
            if (gx9_jpeg_hq > 0) {
                uint32_t pct = (gx9_jpeg_hq == 1) ? 50u : 25u;
                uint32_t loc[6];
                for (int i = 0; i < 6; i++) loc[i] = desc[i];
                const uint8_t *def_base = (desc[1] == 1u) ? (const uint8_t *)0x04334C98u
                                                          : (const uint8_t *)0x04334D98u;
                for (int t = 0; t < 3; t++) {
                    uint32_t p = loc[2 + t];
                    const uint8_t *src = (p >= 0x03E80000u && p < 0x1E000000u)
                                         ? (const uint8_t *)(unsigned long)p
                                         : (def_base + (uint32_t)t * 64u);
                    gx9_scale_qt64(g_hq_qt[t], src, pct);
                    loc[2 + t] = (uint32_t)(unsigned long)g_hq_qt[t];
                }
                g_jpeg_hq_hits++;
                GX9_JPEG_QTBL_SET(loc);
                return;
            }
        }
    }
    GX9_JPEG_QTBL_SET(desc);
}

/* Real-HW GX9 Highlight-Weighted Metering / ETTR (reads Venus 128-bin HW histogram @ 0x7C056800) */
#define GX9_HW_HIST_PA 0x7C056800u
volatile int32_t  g_hl_delta = 0;     /* active highlight-protection EC delta in 1/3 EV steps (0..-4) */
static uint8_t    g_hl_calm_cnt = 0;

static void gx9_hl_poll(void)
{
    int lv = gx9_hl_protect;
    if (lv <= 0 || lv > 3 || !p_plain_shooting()) {
        g_hl_delta = 0;
        g_hl_calm_cnt = 0;
        return;
    }
    const volatile uint16_t *hb = (const volatile uint16_t *)GX9_HW_HIST_PA;
    uint32_t total = 0, clip = 0, hi = 0;
    for (int i = 0; i < 128; i++) {
        uint32_t v = hb[i];
        if (v > 64u) v = 64u;
        total += v;
        if (i >= 114) hi += v;
        if (i >= 122) clip += v;
    }
    if (total < 16u) return; /* histogram inactive or dark/capped lens */
    static const int32_t  max_neg[4] = { 0, -2, -3, -4 }; /* -0.67 / -1.0 / -1.33 EV */
    static const uint32_t clip_pc[4] = { 100u, 4u, 2u, 1u };
    static const uint32_t rel_pc[4]  = { 0u,   3u, 2u, 1u };
    if (clip * 100u >= total * clip_pc[lv]) {
        if (g_hl_delta > max_neg[lv]) g_hl_delta--;
        g_hl_calm_cnt = 0;
    } else if (hi * 100u <= total * rel_pc[lv]) {
        if (g_hl_delta < 0 && ++g_hl_calm_cnt >= 3u) {
            g_hl_delta++;
            g_hl_calm_cnt = 0;
        }
    } else {
        g_hl_calm_cnt = 0;
    }
}

/* Real-HW GX9 Exposure Offset Adjust (+-1 EV per metering mode) + Highlight-Weighted ETTR
 * via AE packer hook (0x04225C1E -> 0x04224E90):
 * ae_ctx[0x30] = EC index (0..30, 15 = 0 EV, 1/3 EV steps), ae_ctx[0x31] = metering mode (0=Multi, 1=Centre, 2=Spot). */
typedef void (*gx9_ae_pack_fn)(uint8_t *ae_ctx, void *src);
#define GX9_AE_PACK ((gx9_ae_pack_fn)0x04224E91u)

static void gx9_ae_pack_hook(uint8_t *ae_ctx, void *src)
{
    GX9_AE_PACK(ae_ctx, src);
    uint32_t apa = (uint32_t)(unsigned long)ae_ctx;
    if (apa < 0x05000000u || apa >= 0x1E000000u) return;
    uint8_t m = ae_ctx[0x31];
    int eo = (m == 0u) ? cfg.g9_eo_multi :
             (m == 1u) ? cfg.g9_eo_centre :
             (m == 2u) ? cfg.g9_eo_spot : 0;
    int delta = (eo != 0) ? ((eo > 0) ? ((eo + 1) / 2) : ((eo - 1) / 2)) : 0; /* 1/6 EV -> 1/3 EV */
    int hl = (int)g_hl_delta;
    if (hl < 0 && (GX9_MODE != 0x12u || (*(volatile uint8_t *)GX9_ISO_IDX_PA <= 1u))) {
        delta += hl;
    }
    if (delta != 0) {
        int ec = (int)ae_ctx[0x30] + delta;
        if (ec < 0) ec = 0;
        if (ec > 30) ec = 30;
        ae_ctx[0x30] = (uint8_t)ec;
    }
}

void install_real_hw_osd_hooks(void)
{
    gx9_hook_bl(0x0405F24Au, (void *)gx9_avio_commit_hook,    0xf020u, 0xfdf7u);
    gx9_hook_bl(0x0405F3BAu, (void *)gx9_avio_commit_hook,    0xf020u, 0xfd3fu);
    gx9_hook_bl(0x0405F970u, (void *)gx9_avio_commit_hook,    0xf020u, 0xfa64u);
    gx9_hook_bl(0x0405FB24u, (void *)gx9_avio_commit_hook,    0xf020u, 0xf98au);
    gx9_hook_bl(0x0405F744u, (void *)gx9_avio_zoom_hook,      0xf020u, 0xfc0fu);
    gx9_hook_bl(0x0405FB16u, (void *)gx9_avio_zoom_hook,      0xf020u, 0xfa26u);
    gx9_hook_bl(0x0403EE84u, (void *)gx9_ip_push_hook,        0xf011u, 0xfb72u);
    gx9_hook_bl(0x04225C1Eu, (void *)gx9_ae_pack_hook,        0xf7ffu, 0xf937u);
    gx9_hook_bl(0x0408C344u, (void *)gx9_jpeg_qtbl_hook,      0xf009u, 0xfdc2u);
    if (gx9_hook_bl(0x03F6D3E8u, (void *)gx9_touch_dispatch_hook, 0xf312u, 0xfd5fu)) {
        g_gx9_touch_hooked = 1u;
    }
#ifdef GX9_ND_TEST
    gx9_nd_install();
#endif
    gx9_steady_1b_install();
}

static void render_and_flip(void)
{
    g_fb_idx ^= 1u;
    uint32_t target_pa = g_fb_idx ? NOVA_FB1_PA : NOVA_FB0_PA;
    g_nova_cur_fb_pa = target_pa;
    uint32_t *fb = (uint32_t *)target_pa;

    /* Clear nova_hud_pa BEFORE rendering into shared 0x0ED20000 scratch buffer
     * so AVIO display task never blends stale menu pixels on menu_close() transition! */
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    g_hud_active_slot = 0u;
    g_last_hud_hash = 0u;
    io->nova_hud_pa = 0u;
    g_hud_need_full_clear[0] = 1u;
    g_hud_need_full_clear[1] = 1u;
    if (g_hud_fb1_touched) {
        dcache_clean_inval_range(HUD_CACHED_1, GX9_OSD_W * GX9_OSD_H * 4u);
        g_hud_fb1_touched = 0u;
    }
    __asm__ volatile ("dsb sy" ::: "memory");

    /* Single full-frame pass into cached alias 0x0ED20000 (L1+L2 cached!)
     * instead of uncached 0x1ED20000 -> ~30-50x faster on real GX9 Cortex-A7! */
    u32 *full = (u32 *)HUD_CACHED_0;
    g_band(full, 0, SCR_H);
    menu_draw();

    for (uint32_t y = 0; y < SCR_H; y++) {
        uint32_t *dst = fb + y * GX9_OSD_STRIDE;
        const u32 *src = full + y * SCR_W;
        /* Full-screen 5:6 horizontal scale (720 -> 864, 144 groups) with ARGB->RGBA */
        for (uint32_t g = 0; g < 144u; g++) {
            u32 c0 = src[0], c1 = src[1], c2 = src[2], c3 = src[3], c4 = src[4];
            src += 5;
            u32 p0 = (c0 << 8) | (c0 >> 24);
            u32 p1 = (c1 << 8) | (c1 >> 24);
            u32 p2 = (c2 << 8) | (c2 >> 24);
            u32 p3 = (c3 << 8) | (c3 >> 24);
            u32 p4 = (c4 << 8) | (c4 >> 24);
            dst[0] = p0; dst[1] = p1; dst[2] = p2;
            dst[3] = p2; dst[4] = p3; dst[5] = p4;
            dst += 6;
        }
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    io->nova_osd_pa = target_pa;
}

#ifdef GX9_IS_TEST
#include "gx9_is_trace.inc"
#endif

/* ---- NOVA Entry Points ---- */

extern void gx9_usb_route_wifi_suspend(void);

static void gx9_encode_direct_bl(uint32_t callsite, uint32_t target_fn, uint8_t out[4])
{
    int32_t off = (int32_t)(target_fn & ~1u) - (int32_t)(callsite + 4u);
    uint32_t s  = ((uint32_t)off >> 24) & 1u;
    uint32_t i1 = ((uint32_t)off >> 23) & 1u;
    uint32_t i2 = ((uint32_t)off >> 22) & 1u;
    uint16_t h1 = (uint16_t)(0xf000u | (s << 10) | (((uint32_t)off >> 12) & 0x3ffu));
    uint16_t h2 = (uint16_t)(0xd000u | (((~(i1 ^ s)) & 1u) << 13) |
                             (((~(i2 ^ s)) & 1u) << 11) | (((uint32_t)off >> 1) & 0x7ffu));
    out[0] = (uint8_t)h1; out[1] = (uint8_t)(h1 >> 8);
    out[2] = (uint8_t)h2; out[3] = (uint8_t)(h2 >> 8);
}

static int gx9_decode_direct_bl(uint32_t callsite, uint32_t *target_out)
{
    const volatile uint16_t *p = (const volatile uint16_t *)(uintptr_t)callsite;
    uint16_t h1 = p[0], h2 = p[1];
    if ((h1 & 0xf800u) != 0xf000u || (h2 & 0xd000u) != 0xd000u) return 0;
    uint32_t s  = (h1 >> 10) & 1u;
    uint32_t j1 = (h2 >> 13) & 1u;
    uint32_t j2 = (h2 >> 11) & 1u;
    uint32_t i1 = (~(j1 ^ s)) & 1u;
    uint32_t i2 = (~(j2 ^ s)) & 1u;
    uint32_t u  = (s << 24) | (i1 << 23) | (i2 << 22) |
                  (((uint32_t)(h1 & 0x3ffu)) << 12) | (((uint32_t)(h2 & 0x7ffu)) << 1);
    int32_t disp = s ? (int32_t)(u | 0xfe000000u) : (int32_t)u;
    *target_out = (uint32_t)((int32_t)(callsite + 4u) + disp);
    return 1;
}

static void gx9_hook_direct_bl(uint32_t callsite, uint32_t target_fn, uint16_t exp_h1, uint16_t exp_h2)
{
    const volatile uint16_t *p = (const volatile uint16_t *)(uintptr_t)callsite;
    if (p[0] != exp_h1 || p[1] != exp_h2) return;
    uint8_t bbuf[4];
    gx9_encode_direct_bl(callsite, target_fn, bbuf);
    p_code_patch(callsite, bbuf, 4u);
}

static void gx9_wifi_prepare_suspend(void)
{
    /* Pure lock-free RAM cleanup (< 32 B stack, ZERO RTOS / SD filesystem calls!) */
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if ((g_night_on || g_vlog_mtx_on
#ifdef GX9_ND_TEST
         || g_nd_mtx_on
#endif
        ) && g_night_have_orig) {
        g_night_on = 0u;
        g_vlog_mtx_on = 0u;
#ifdef GX9_ND_TEST
        g_nd_mtx_on = 0u;
#endif
        gx9_mtx_write_table(1);
        gx9_night_sat_update();
    }
    g9_afscope_remove();
    gx9_usb_route_wifi_suspend();
    g_float_open = 0u;
    g_hud_active_slot = 0u;
    io->nova_hud_pa = 0u;
    io->nova_osd_pa = 0u;
    io->nova_owns_touch = 0u;
    io->night_mode = 0u;
    publish_isp_mbox(0);
}

static uint32_t gx9_redirect_stub_ncrs_range(uint32_t base, uint32_t end)
{
    uint32_t patched = 0u;
    for (uint32_t p = base; p + 12u <= end; p += 2u) {
        volatile uint16_t *hw = (volatile uint16_t *)(uintptr_t)p;
        /* Match movw rX, #0x7fe0 (0xF647, 0x70E0 | (rd << 8)) */
        if (hw[0] == 0xF647u && (hw[1] & 0xF0FFu) == 0x70E0u) {
            uint16_t rd_bits = hw[1] & 0x0F00u;
            for (uint32_t q = 2u; q <= 5u && (p + q * 2u + 4u) <= end; q++) {
                /* Match paired movt rX, #0x1151 (0xF2C1, 0x1051 | (rd << 8)) or already-patched #0x1476 */
                if (hw[q] == 0xF2C1u && hw[q + 1u] == (uint16_t)(0x1051u | rd_bits)) {
                    hw[0]      = 0xF641u;                        /* movw rX, #0x1ff0 */
                    hw[1]      = (uint16_t)(0x70F0u | rd_bits);
                    hw[q]      = 0xF2C1u;                        /* movt rX, #0x1476 */
                    hw[q + 1u] = (uint16_t)(0x4076u | rd_bits);
                    uint32_t c0 = p & ~31u;
                    uint32_t c1 = (p + q * 2u + 4u + 31u) & ~31u;
                    for (uint32_t ca = c0; ca < c1; ca += 32u) {
                        __asm__ volatile ("mcr p15, 0, %0, c7, c11, 1" :: "r"(ca) : "memory"); /* DCCMVAU */
                    }
                    patched++;
                    break;
                }
            }
        }
    }
    return patched;
}

static uint32_t gx9_redirect_stub_ncrs(void)
{
    /* Ensure 0x04761FE0..0x04761FFF carries zero dirty cache lines before uncached 0x14761FF0 use */
    uint32_t tail_cl = 0x04761FE0u;
    __asm__ volatile ("mcr p15, 0, %0, c7, c14, 1" :: "r"(tail_cl) : "memory"); /* DCCIMVAC */
    __asm__ volatile ("dsb sy" ::: "memory");

    /* Evacuate cold-boot "NCRS"/"NGX9" out of Core-3's 0x11517FE0 into 0x14761FF0 immediately */
    volatile uint32_t *old_ncrs  = (volatile uint32_t *)0x11517FE0u;
    volatile uint32_t *safe_ncrs = (volatile uint32_t *)WFGD_NCRS_SAFE_PA;
    if (old_ncrs[0] == 0x4E435253u && old_ncrs[1] == 0x3958474Eu) {
        safe_ncrs[0] = 0x4E435253u;
        safe_ncrs[1] = 0x3958474Eu;
        old_ncrs[0]  = 0u;
        old_ncrs[1]  = 0u;
        __asm__ volatile ("dsb sy" ::: "memory");
    }

    uint32_t n = 0u;
    n += gx9_redirect_stub_ncrs_range(0x04762000u, 0x047623D8u);
    n += gx9_redirect_stub_ncrs_range(0x04760000u, 0x047601F0u);
    if (n > 0u) {
        __asm__ volatile ("dsb ish" ::: "memory");
        __asm__ volatile ("mcr p15, 0, %0, c7, c1, 0" :: "r"(0u) : "memory"); /* ICIALLUIS */
        __asm__ volatile ("mcr p15, 0, %0, c7, c5, 0" :: "r"(0u) : "memory"); /* ICIALLU */
        __asm__ volatile ("mcr p15, 0, %0, c7, c1, 6" :: "r"(0u) : "memory"); /* BPIALLIS */
        __asm__ volatile ("mcr p15, 0, %0, c7, c5, 6" :: "r"(0u) : "memory"); /* BPIALL */
        __asm__ volatile ("dsb sy\n\tisb" ::: "memory");
    }
    return n;
}

static int gx9_wifi_guard_install(void)
{
    volatile wfgd_ctrl_t *wg = (volatile wfgd_ctrl_t *)WFGD_BASE_ADDR;
    int was_resuming = 0;
    uint32_t ncrs_patched = gx9_redirect_stub_ncrs();

    if (wg->magic != WFGD_MAGIC || wg->version != WFGD_VERSION) {
        int had_wfgd = (wg->magic == WFGD_MAGIC) ? 1 : 0;
        uint32_t orig_tgt = 0u;
        if (had_wfgd) {
            was_resuming = (wg->is_resuming != 0u) ? 1 : 0;
            orig_tgt = wg->orig_key_target;
        } else {
            if (!gx9_decode_direct_bl(0x041B5C12u, &orig_tgt)) return 0;
        }
        if (orig_tgt < 0x04760000u || orig_tgt >= 0x04763000u) return 0;
        if (orig_tgt >= WFGD_BASE_ADDR && orig_tgt < 0x04762000u) return 0;
        if (sizeof(g_wifi_guard_blob) > (WFGD_END_LIMIT - WFGD_BASE_ADDR)) return 0;

        memcpy((void *)WFGD_BASE_ADDR, g_wifi_guard_blob, sizeof(g_wifi_guard_blob));
        wg->orig_key_target   = orig_tgt | 1u;
        wg->nova_prepare_fn   = ((uint32_t)(uintptr_t)gx9_wifi_prepare_suspend) | 1u;
        wg->stub_ncrs_patched = ncrs_patched;

        for (uint32_t p = WFGD_BASE_ADDR & ~31u; p < WFGD_BASE_ADDR + sizeof(g_wifi_guard_blob); p += 32u) {
            __asm__ volatile ("mcr p15, 0, %0, c7, c11, 1" :: "r"(p) : "memory"); /* DCCMVAU */
        }
        __asm__ volatile ("dsb ish" ::: "memory");
        __asm__ volatile ("mcr p15, 0, %0, c7, c1, 0" :: "r"(0u) : "memory"); /* ICIALLUIS */
        __asm__ volatile ("mcr p15, 0, %0, c7, c5, 0" :: "r"(0u) : "memory"); /* ICIALLU */
        __asm__ volatile ("mcr p15, 0, %0, c7, c1, 6" :: "r"(0u) : "memory"); /* BPIALLIS */
        __asm__ volatile ("mcr p15, 0, %0, c7, c5, 6" :: "r"(0u) : "memory"); /* BPIALL */
        __asm__ volatile ("dsb sy\n\tisb" ::: "memory");

        uint8_t key_bl[4];
        gx9_encode_direct_bl(0x041B5C12u, wg->key_super_fn, key_bl);
        p_code_patch(0x041B5C12u, key_bl, 4u);
    } else {
        was_resuming = (wg->is_resuming != 0u) ? 1 : 0;
        wg->is_resuming   = 0u;
        wg->patch_cnt     = 0u;
        wg->suspended     = 0u;
        wg->seen_busy     = 0u;
        wg->wait_ticks    = 0u;
        wg->c3_wait_ticks = 0u;
        wg->idle_ticks    = 0u;
        if (ncrs_patched > 0u) wg->stub_ncrs_patched += ncrs_patched;
        wg->nova_prepare_fn = ((uint32_t)(uintptr_t)gx9_wifi_prepare_suspend) | 1u;
        __asm__ volatile ("dsb ish" ::: "memory");
    }

    /* Hook single Wi-Fi driver open (0x0417A8CC -> 0x0412D264 -> WifiDrv_Start),
     * ALL 3 NetMW Wi-Fi init callers (-> 0x0412F96E), and single Core-3 Linux loader (-> 0x0420045C) */
    gx9_hook_direct_bl(0x0417A8CCu, wg->drv_open_hook_fn,   0xf7b2u, 0xfccau);
    gx9_hook_direct_bl(0x0417AB1Au, wg->net_init_hook_fn,   0xf7b4u, 0xff28u);
    gx9_hook_direct_bl(0x0417D44Au, wg->net_init_hook_fn,   0xf7b2u, 0xfa90u);
    gx9_hook_direct_bl(0x0417D50Cu, wg->net_init_hook_fn,   0xf7b2u, 0xfa2fu);
    gx9_hook_direct_bl(0x04200500u, wg->core3_boot_hook_fn, 0xf7ffu, 0xffacu);
    return was_resuming;
}

void nova_init(void)
{
    g_qemu_host_mode = (*(volatile const uint32_t *)NOVA_QEMU_IO_MBOX_PA == NOVA_IO_MAGIC) ? 1u : 0u;
    int was_resuming = gx9_wifi_guard_install();
    g_now_ms = 1000u;
    g_saved_osd_ptr = GX9_OSD_FRONT_PTR;
    g_fb_idx = 0;
    g_prev_keys = 0;
    g_fn_cooldown = 0;
    g_tick_cnt = 0;
    g_was_open = 0;
    g_need_redraw = 0;
    g_last_tp_seq = 0;
    g_tp_was_down = 0;

    /* 1. Preload A:\NOVAZH.BIN (Chinese UI) & A:\NOVALUTS.BIN (87 Film LUTs) into RAM */
    preload_sd_packs();

    /* 2. Initialize real NOVA-CN engine (also loads A:\NOVA.CFG if present!) */
    install_real_hw_osd_hooks();
    g_init(g_band_buf);
    feat_init();
    gx9_ext_load();
    pages_init();
    i18n_init();
    pages_lang_names();
    can_lease(1);

    /* Apply fixed boot snapshot if enabled, otherwise restore saved NOVA/extension state */
    if (gx9_boot_mode == 1) gx9_boot_restore_default(0);
    else gx9_boot_apply();

    /* Open NOVA Home screen immediately on boot and flip OSD! */
    if (!was_resuming) {
        menu_open();
        g_was_open = 1;
        g_need_redraw = 1;
        render_and_flip();
    }
}

void nova_tick(uint32_t *key_status)
{
#ifdef GX9_IS_TEST
    gx9_is_sample();
#endif
    g_tick_cnt++;
    g_now_ms += 10u;
    if (g_fn_cooldown > 0u) g_fn_cooldown--;
    if (g_shutter_flash_ticks > 0u) g_shutter_flash_ticks--;
    if (p_plain_shooting()) {
        if (g_plain_stable_ticks < 1000u) g_plain_stable_ticks++;
    } else {
        g_plain_stable_ticks = 0u;
        gx9_steady_1a_withdraw();
#ifdef GX9_ND_TEST
        /* The stock menu stops HUD refreshes. Withdraw the last live-view plane. */
        if (g_prev_nd_frames && g_hud_active_slot) {
            volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
            g_hud_active_slot = 0u;
            io->nova_hud_pa = 0u;
            io->nova_hud_seq = ++g_hud_seq;
            g_nd_clear_commits = 8u;
            g_prev_nd_frames = 0;
        }
#endif
    }

    uint32_t cur_ptr = GX9_OSD_FRONT_PTR;
    if (cur_ptr != 0u && cur_ptr != NOVA_FB0_PA && cur_ptr != NOVA_FB1_PA) {
        g_saved_osd_ptr = cur_ptr;
    }

    uint32_t keys = key_status ? *key_status : 0u;
    uint32_t rising = keys & ~g_prev_keys;
    g_prev_keys = keys;

    /* Silent shutter visual edge flash (~80 ms on S2 press or full-res JPEG encode) */
    if (g_still_jpeg_cnt != g_still_jpeg_seen) {
        g_still_jpeg_seen = g_still_jpeg_cnt;
        if (gx9_shutter_flash > 0 && !menu_is_open() && !p_recording()) {
            g_shutter_flash_ticks = 8u;
        }
    }
    if (gx9_shutter_flash > 0 && !menu_is_open() && !p_recording() &&
        p_plain_shooting() && (rising & 0x00000002u) && !gx9_steady_1b_is_waiting()) {
        g_shutter_flash_ticks = 8u;
    }

    /* Press F (Fn = 0x4000) to open/close NOVA, or hold cfg.open_combo key (~0.6s) */
    static uint16_t g_hold_cnt = 0;
    int eff_combo = cfg.open_combo;
    if ((eff_combo == 1 && gx9_ab_mode == 1) || (eff_combo == 2 && gx9_ab_mode == 2)) {
        eff_combo = 0; /* fall back to Hold MENU so Hold DISP./Fn1 is dedicated to A/B */
    }
    uint32_t combo_bit = (eff_combo == 1) ? K_DISP :
                         (eff_combo == 2) ? K_FN1  : K_MENU;
    if (!menu_is_open() && !gx9_float_is_open() && (keys & combo_bit) && g_fn_cooldown == 0u) {
        if (++g_hold_cnt == 60u) {
            g_fn_cooldown = 35u;
            if (gx9_screen_lock) {
                gx9_screen_lock = 0;
                feat_note(tr("\xe9\x98\xb2\xe8\xaf\xaf\xe8\xa7\xa6\xe9\x94\x81\xe5\xb1\x8f\xe5\xb7\xb2\xe8\xa7\xa3\xe9\x99\xa4"), 2000); /* 防误触锁屏已解除 */
                if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
            } else {
                menu_open();
                g_need_redraw = 1u;
            }
        }
    } else {
        g_hold_cnt = 0u;
    }
    /* QEMU convenience hotkey ('F' = 0x4000): ONLY active inside QEMU (NTCH mailbox present).
     * On real GX9 hardware, 0x4000 is physical Fn3 — leave it 100% untouched for stock camera use! */
    volatile nova_io_mbox_t *io_emu = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (io_emu->magic == NOVA_IO_MAGIC) {
        if ((rising & GX9_KEY_FN) && g_fn_cooldown == 0u) {
            g_fn_cooldown = 30u;
            if (menu_is_open()) {
                menu_close();
            } else if (gx9_screen_lock) {
                gx9_screen_lock = 0;
                feat_note(tr("\xe9\x98\xb2\xe8\xaf\xaf\xe8\xa7\xa6\xe9\x94\x81\xe5\xb1\x8f\xe5\xb7\xb2\xe8\xa7\xa3\xe9\x99\xa4"), 2000);
                if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
            } else {
                menu_open();
                g_need_redraw = 1u;
            }
        }
        if (key_status && (keys & GX9_KEY_FN)) {
            *key_status &= ~GX9_KEY_FN;
        }
    }

    int is_open = menu_is_open();

    static uint32_t g_menu_close_swallow = 0u;
    g_menu_close_swallow &= keys;
    if (g_menu_close_swallow) {
        if (key_status) *key_status &= ~g_menu_close_swallow;
        keys &= ~g_menu_close_swallow;
        rising &= ~g_menu_close_swallow;
    }

    /* Anti-mistouch tripod screen lock: swallow all non-shutter/non-movie buttons & dials */
    if (!is_open && gx9_screen_lock) {
        if (key_status) *key_status &= (0x00000001u | 0x00000002u | 0x00002000u);
        *(volatile uint32_t *)0x05ECAC90u = 0u;
    }

    /* Before/After original comparison: short press replays native DISP./Fn1; hold >=0.28s bypasses look */
    static uint16_t g_ab_hold_cnt = 0;
    static uint8_t  g_ab_tap_ticks = 0;
    static uint32_t g_ab_tap_bit = 0;
    uint8_t want_ab = 0u;
    uint32_t ab_bit = (gx9_ab_mode == 1) ? K_DISP :
                      (gx9_ab_mode == 2) ? K_FN1  : 0u;
    if (!is_open && !gx9_screen_lock && !gx9_float_is_open() && p_plain_shooting() && ab_bit != 0u) {
        if (keys & ab_bit) {
            g_ab_tap_ticks = 0u;
            if (key_status) *key_status &= ~ab_bit;
            if (g_ab_hold_cnt < 1000u) g_ab_hold_cnt++;
            if (g_ab_hold_cnt >= 28u) {
                want_ab = 1u;
            }
        } else {
            if (g_ab_hold_cnt > 0u && g_ab_hold_cnt < 28u) {
                /* Short press (<0.28s): replay clean 60ms tap so native DISP./Fn1 function works! */
                g_ab_tap_bit = ab_bit;
                g_ab_tap_ticks = 6u;
            }
            g_ab_hold_cnt = 0u;
            if (g_ab_tap_ticks > 0u) {
                if (key_status) *key_status |= g_ab_tap_bit;
                g_ab_tap_ticks--;
            }
        }
    } else {
        g_ab_hold_cnt = 0u;
        g_ab_tap_ticks = 0u;
    }
    if (!gx9_float_is_open() && want_ab != g_ab_bypass) {
        g_ab_bypass = want_ab;
        publish_isp_mbox(g_isp_hook_enabled);
        int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level());
        if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0);
        else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off();
        if (!is_open && g_plain_stable_ticks >= 25u) update_closed_hud(1);
    }

    /* Live-view Smoked-Glass Quick Film/LUT Floating Card (hold AF/AE LOCK) */
    static uint8_t  g_float_prev_open = 0;
    static uint32_t g_float_prev_hash = 0;
    if (!is_open) {
        gx9_float_tick(key_status);
    }
#ifdef GX9_ND_TEST
    if (gx9_nd_preview() != g_nd_mtx_on) g9_night_poll();
    gx9_nd_progress_tick();
    if (g_nd_incomplete && !is_open && p_plain_shooting()) {
        g_nd_incomplete = 0;
        menu_toast("ND 合成未完成", 2200);
    }
#endif

    /* Phase 2: Drain real-HW native touchscreen events intercepted at 0x03F6D3E8 */
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (g_gx9_touch_hooked) {
        io->nova_owns_touch = 0u; /* Let QEMU pass clicks through real GX9 I2C2 touch HW! */
        while (g_tp_tail != g_tp_head) {
            uint32_t ev = g_tp_q[g_tp_tail];
            __asm__ volatile ("dmb ish" ::: "memory");
            g_tp_tail = (uint8_t)((g_tp_tail + 1u) & 63u);
            int st = (int)((ev >> 24) & 3u);
            int nx = (int)((ev >> 12) & 0xfffu);
            int ny = (int)(ev & 0xfffu);
            if (is_open) {
                menu_touch(nx, ny, st);
                g_need_redraw = 1u;
            } else if (gx9_float_is_open()) {
                gx9_float_touch(nx, ny, st);
            }
        }
    } else {
        /* Fallback: QEMU mailbox touch forwarding */
        int fl_own = (!is_open && gx9_float_is_open());
        io->nova_owns_touch = (is_open || fl_own) ? 1u : 0u;
        if ((is_open || fl_own) && io->magic == NOVA_IO_MAGIC && io->tp_seq != g_last_tp_seq) {
            g_last_tp_seq = io->tp_seq;
            uint8_t down = io->tp_down;
            int st = 0;
            if (down && !g_tp_was_down) st = 1;
            else if (!down && g_tp_was_down) st = 2;
            else if (down && g_tp_was_down) st = 3;
            g_tp_was_down = down;
            if (st != 0) {
                if (is_open) {
                    int nx = ((int)io->tp_x * 5) / 6;
                    int ny = (int)io->tp_y;
                    if (nx < 0) nx = 0;
                    if (nx >= SCR_W) nx = SCR_W - 1;
                    if (ny < 0) ny = 0;
                    if (ny >= SCR_H) ny = SCR_H - 1;
                    menu_touch(nx, ny, st);
                    g_need_redraw = 1u;
                } else {
                    int nx = (int)io->tp_x;
                    int ny = (int)io->tp_y;
                    if (nx < 0) nx = 0;
                    if (nx >= (int)GX9_OSD_W) nx = (int)GX9_OSD_W - 1;
                    if (ny < 0) ny = 0;
                    if (ny >= SCR_H) ny = SCR_H - 1;
                    gx9_float_touch(nx, ny, st);
                }
            }
        }
    }

    if (is_open) {
        uint32_t nk = rising & (K_UP | K_DOWN | K_LEFT | K_RIGHT |
                                K_MENU | K_FN2 | K_PLAY | K_DISP);
        if (nk) {
            menu_key(nk, keys);
            g_need_redraw = 1u;
        }
        if (key_status) {
            *key_status &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT |
                             K_MENU | K_FN2 | K_PLAY | K_DISP | GX9_KEY_FN);
        }
        *(volatile uint32_t *)0x05ECAC90u = 0u;
    }

    menu_tick(g_now_ms);
    feat_tick(g_now_ms, is_open);
    is_open = menu_is_open();

    if (g_was_open && !is_open) {
        g_menu_close_swallow = keys & (K_UP | K_DOWN | K_LEFT | K_RIGHT |
                                       K_MENU | K_FN2 | K_PLAY | K_DISP | GX9_KEY_FN);
        if (g_menu_close_swallow && key_status) {
            *key_status &= ~g_menu_close_swallow;
        }
        volatile nova_io_mbox_t *io2 = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
        io2->nova_osd_pa = 0u;
        g_was_open = 0;
        if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
        else {
            g_hud_active_slot = 0u;
            g_last_hud_hash = 0u;
            io2->nova_hud_pa = 0u;
        }
        return;
    }
    g_was_open = (uint8_t)is_open;

    if (!is_open) {
        uint8_t  fl_now  = (uint8_t)gx9_float_is_open();
        uint32_t fl_hash = fl_now ? gx9_float_state_hash() : 0u;
        if (fl_now != g_float_prev_open || (fl_now && fl_hash != g_float_prev_hash)) {
            g_float_prev_open = fl_now;
            g_float_prev_hash = fl_hash;
            if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
            else { g_mix_ready = 0u; }
            { int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level()); if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0); else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off(); }
            if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
        }
        if (gx9_steady_1a_poll(keys, is_open) && g_plain_stable_ticks >= 25u) {
            update_closed_hud(1);
        }
        if ((g_tick_cnt % 15u) == 0u) {
            if (g_plain_stable_ticks >= 25u) update_closed_hud(0);
            if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
            else { g_mix_ready = 0u; }
            { int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level()); if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0); else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off(); }
            g9_night_poll();
            ecm_poll();
            gx9_hl_poll();
            gx9_osd_clean_poll();
            gx9_og_poll();
            gx9_br4k_poll();
            gx9_brfhd_poll();
            gx9_vq_poll();
        }
        return;
    }
    if ((g_tick_cnt % 15u) == 0u) {
        if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
        else { g_mix_ready = 0u; }
        { int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level()); if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0); else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off(); }
        g9_night_poll();
        ecm_poll();
        gx9_og_poll();
        gx9_br4k_poll();
        gx9_brfhd_poll();
        gx9_vq_poll();
    }

    int anim = menu_animating() && ((g_tick_cnt % 10u) == 0u);
    if (g_need_redraw || anim) {
        if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
        else { g_mix_ready = 0u; }
        { int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level()); if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0); else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off(); }
        render_and_flip();
        g_need_redraw = 0;
    }
}
