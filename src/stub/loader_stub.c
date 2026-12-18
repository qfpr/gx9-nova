/*
 * GX9 NOVA Minimal Flash SD-Card Loader Stub
 *
 * Linked at 0x04760000 (inside unused 0xFF tail padding of program.bin).
 * Hooked by replacing the single 4-byte instruction at 0x041B5C12:
 *     bl 0x041B58A6  -->  bl 0x04760000
 *
 * Behavior (identical to NOVA's two-stage Flash-hook + SD-RAM-payload model):
 *   1. Always calls the original key scanner 0x041B58A6(key_status) first.
 *   2. Once OSD front buffer (0x05F8D89C) is live and boot settles (~60 ticks):
 *      - If DISP. (0x00000080) is held -> Safe Mode bypass (100% stock).
 *      - Calls GX9's native program.bin SD filesystem APIs to read
 *        "A:\\GX9LDR.BIN" into RAM @ 0x04770000 (max 448 KiB).
 *      - Verifies header magic "NOVA" (0x41564F4E), flushes D/I caches,
 *        and invokes nova_init().
 *      - If missing/invalid after retries -> permanently disables itself
 *        (100% stock GX9 firmware with zero overhead).
 *   3. Once loaded, invokes nova_tick(key_status) on every scanner tick.
 */
#include <stdint.h>

#define NOVA_LOAD_ADDR    0x00800000u
#define NOVA_MAX_SIZE     0x00200000u   /* 2 MiB cached DDR (0x00800000..0x009FFFFF, completely outside 0x07..0x0F image/playback pool!) */
#define NOVA_MAGIC        0x41564F4Eu   /* "NOVA" LE */

#define GX9_OSD_FRONT_PTR (*(volatile uint32_t *)0x05F8D89Cu)
#define GX9_KEY_DISP      0x00000800u   /* Firmware DISP. bit (0x041B57E2 slot1) */

/* Native GX9 V1.5 program.bin functions (Thumb addresses: bit0 = 1) */
typedef void (*orig_key_scan_fn)(uint32_t *key_status);
typedef int  (*fs_parse_path_fn)(const char *path, uint32_t *drive_id,
                                 const char **rel_path, uint32_t *flags);
typedef int  (*fs_open_fn)(uint32_t drive_id, uint32_t *fd_out,
                           const char *rel_path, uint32_t mode,
                           uint32_t flags, uint32_t zero);
typedef int  (*fs_stat_fn)(uint32_t fd, uint32_t *stat_buf);
typedef int  (*fs_read_fn)(uint32_t fd, void *buf, uint32_t len,
                           uint32_t *read_out, uint32_t z1, uint32_t z2);
typedef int  (*fs_close_fn)(uint32_t fd, uint32_t zero);

#define ORIG_KEY_SCAN   ((orig_key_scan_fn)0x041B58A7u)
#define FS_PARSE_PATH   ((fs_parse_path_fn)0x040EBB49u)
#define FS_OPEN         ((fs_open_fn)0x04178701u)
#define FS_STAT         ((fs_stat_fn)0x0417988Bu)
#define FS_READ         ((fs_read_fn)0x04178929u)
#define FS_CLOSE        ((fs_close_fn)0x04178837u)

/* Header at start of GX9LDR.BIN (offset 0x00 at 0x04770000) */
typedef struct {
    uint32_t magic;       /* "NOVA" = 0x41564F4E */
    uint32_t version;     /* 0x00010000 */
    uint32_t init_addr;   /* Thumb function pointer (bit0=1): void nova_init(void) */
    uint32_t tick_addr;   /* Thumb function pointer (bit0=1): void nova_tick(uint32_t *key_status) */
} nova_header_t;

/* Diagnostic status block placed in .data (inspectable in QEMU RAM @ ~0x04760300) */
typedef struct {
    uint32_t magic;       /* 0x54534C47 "GLST" */
    int32_t  state;       /* 0=waiting, 1=loaded, -1=disabled/stock, -2=safe_mode */
    uint32_t ticks;
    uint32_t retries;
    int32_t  last_err;    /* 0=ok, 1=parse, 2=open, 3=stat, 4=size, 5=read, 6=magic */
    uint32_t file_size;
    uint32_t payload_ver;
} stub_status_t;

static volatile stub_status_t g_st = { 0x54534C47u, 0, 0, 0, 0, 0, 0 };
static const char g_ldr_path[] = "A:\\GX9LDR.BIN";

static void cache_sync_range(uint32_t start, uint32_t size)
{
    uint32_t addr = start & ~31u;
    uint32_t end = start + size;
    while (addr < end) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c14, 1" :: "r"(addr) : "memory"); /* DCCIMVAC */
        addr += 32u;
    }
    __asm__ volatile ("dsb ish" ::: "memory");
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 0" :: "r"(0u) : "memory");  /* ICIALLUIS (all cores!) */
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 6" :: "r"(0u) : "memory");  /* BPIALLIS */
    __asm__ volatile ("dsb ish\n\tisb" ::: "memory");
}

static int try_load_gx9ldr(void)
{
    uint32_t drive_id = 0;
    const char *rel_path = 0;
    uint32_t flags = 0;
    uint32_t fd = 0;
    uint32_t st_buf[4] = { 0, 0, 0, 0 };
    uint32_t nread = 0;
    int rc;

    rc = FS_PARSE_PATH(g_ldr_path, &drive_id, &rel_path, &flags);
    if (rc != 0) {
        g_st.last_err = 1;
        return 0;
    }

    rc = FS_OPEN(drive_id, &fd, rel_path, 0u, 2u, 0u);
    if (rc != 0) {
        g_st.last_err = 2;
        return 0;
    }

    rc = FS_STAT(fd, st_buf);
    if (rc != 0) {
        FS_CLOSE(fd, 0u);
        g_st.last_err = 3;
        return 0;
    }

    uint32_t fsize = st_buf[0];
    g_st.file_size = fsize;
    if (fsize < sizeof(nova_header_t) || fsize > NOVA_MAX_SIZE) {
        FS_CLOSE(fd, 0u);
        g_st.last_err = 4;
        return 0;
    }

    rc = FS_READ(fd, (void *)NOVA_LOAD_ADDR, fsize, &nread, 0u, 0u);
    FS_CLOSE(fd, 0u);
    if ((rc != 0 && rc != 0xA006 && rc != 0xA407) || nread != fsize) {
        g_st.last_err = 5;
        return 0;
    }

    cache_sync_range(NOVA_LOAD_ADDR, fsize);

    const nova_header_t *hdr = (const nova_header_t *)NOVA_LOAD_ADDR;
    if (hdr->magic != NOVA_MAGIC ||
        hdr->init_addr < NOVA_LOAD_ADDR || hdr->init_addr >= NOVA_LOAD_ADDR + NOVA_MAX_SIZE ||
        hdr->tick_addr < NOVA_LOAD_ADDR || hdr->tick_addr >= NOVA_LOAD_ADDR + NOVA_MAX_SIZE) {
        g_st.last_err = 6;
        return 0;
    }

    g_st.payload_ver = hdr->version;
    g_st.last_err = 0;
    ((void (*)(void))hdr->init_addr)();
    return 1;
}

__attribute__((section(".text.entry")))
void gx9_nova_stub_entry(uint32_t *key_status)
{
    /* 1. Always run original GX9 ADC/GPIO key scanner first */
    ORIG_KEY_SCAN(key_status);

    /* 2. Fast path: already loaded -> invoke SD-card payload tick */
    if (g_st.state == 1) {
        const nova_header_t *hdr = (const nova_header_t *)NOVA_LOAD_ADDR;
        ((void (*)(uint32_t *))hdr->tick_addr)(key_status);
        return;
    }

    /* 3. Disabled or Safe-Mode bypass -> 100% stock GX9 behavior */
    if (g_st.state < 0) {
        return;
    }

    /* 4. Wait until OSD front buffer is initialized (system + UI booted) */
    if (GX9_OSD_FRONT_PTR == 0u) {
        return;
    }

    uint32_t t = ++g_st.ticks;

    /* Safe-mode check: holding DISP. during boot skips NOVA */
    if (key_status && ((*key_status) & GX9_KEY_DISP)) {
        g_st.state = -2;
        return;
    }

    /* Wait ~80 ticks (~0.8s after OSD live) for SD card mount, then retry up to 6 times */
    if (t < 80u) {
        return;
    }
    if (((t - 80u) % 50u) != 0u) {
        return;
    }

    if (try_load_gx9ldr()) {
        g_st.state = 1;
    } else {
        g_st.retries++;
        if (g_st.retries >= 6u) {
            g_st.state = -1;
        }
    }
}
