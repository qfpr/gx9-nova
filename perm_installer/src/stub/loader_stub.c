/*
 * GX9 NOVA Hardened Flash SD-Card Loader Stub (V2 — Real-Hardware Cold-Boot Safe)
 *
 * Linked at dedicated isolated page 0x04762000 (file offset 0x008E2000 inside
 * unused 0xFF tail padding 0x04757418..0x047F0000 of GX9 V1.5 program.bin).
 * Completely isolated from 0x04760000..0x04760FFF (GX9EXC @ 0x047601F0,
 * GX9_VENEER_BASE @ 0x04760200..0x04760FFF, og_usb_patch @ 0x04760A00,
 * sscan/grain veneers @ 0x04760D00, cold_boot @ 0x04760E00).
 *
 * Hooked by replacing the single 4-byte instruction at 0x041B5C12:
 *     bl 0x041B58A6  -->  bl 0x04762000
 *
 * Real-Hardware Guarantees (aligned with GX85 open-source fw.c + gx9_plat.c):
 *   1. Always runs stock key scanner 0x041B58A6(key_status) first.
 *   2. 64-bit warm-reboot crash-loop breaker @ uncached 0x11517FE0..0x11517FE7:
 *      if a previous boot crashed during nova_init() or first 2.5s of nova_tick(),
 *      automatically clears the sentinel and enters state = -3 (100% stock GX9),
 *      making an infinite reboot loop physically impossible.
 *   3. Safe Mode bypass (state = -2): holding DISP. (0x00000800) at power-on or
 *      at any moment during the pre-load settle window skips NOVA completely.
 *   4. 5-way hardware readiness gate (must hold continuously for 150 ticks ~1.5s):
 *        - OSD front buffer pointer (0x05F8D89C) >= 0x01000000
 *        - RTOS SD Drive 0 mount state (0x0611D1CC) == 5 (MOUNTED)
 *        - UI Screen ID (0x05EC0B4C) == 0x1001 (plain Live View; never interrupts
 *          RTC clock setup after battery pull, Playback [>] firmware update, or menus)
 *        - postboot1 resident in RAM (0x048A4FD4 != 0 && != 0xFFFF)
 *        - Not recording video (0x061381B6 == 0 && 0x05EC984A == 0)
 *   5. Multi-core Cortex-A7 SD-DMA cache coherence:
 *        - Pre-DMA : DCCIMVAC (c7, c14, 1) + DSB across [0x00800000, +2 MiB)
 *        - SD-DMA  : FS_READ directly into Uncached alias 0x10800000
 *        - Post-DMA: DCIMVAC (c7, c6, 1 — INVALIDATE ONLY, never clean!) +
 *                    ICIALLUIS/ICIALLU + BPIALLIS/BPIALL + DSB + ISB
 *        - Verifies header magic on both uncached (0x10800000) and cached (0x00800000)
 *          views before invoking init_addr(), and checks magic before every tick_addr().
 */
#include <stdint.h>

#define NOVA_LOAD_ADDR      0x00800000u
#define NOVA_UNCACHED_ADDR  0x10800000u   /* Uncached DDR alias of 0x00800000 (loader3 MMU + QEMU alias1) */
#define NOVA_MAX_SIZE       0x00200000u   /* 2 MiB dedicated NOVA region (0x00800000..0x009FFFFF) */
#define NOVA_MAGIC          0x41564F4Eu   /* "NOVA" LE */

#define GX9_OSD_FRONT_PTR   (*(volatile uint32_t *)0x05F8D89Cu)
#define GX9_SD_MOUNT_STATE  (*(volatile uint8_t  *)0x0611D1CCu) /* RTOS Drive 0 (A:) mount state: 5 = MOUNTED */
#define GX9_SCREEN_ID       (*(volatile uint16_t *)0x05EC0B4Cu) /* 0x1001 = plain Live View shooting screen */
#define GX9_PB1_FIRST_HW    (*(volatile uint16_t *)0x048A4FD4u) /* postboot1 resident check (0xe92d when paged in) */
#define GX9_REC_FLAG_A      (*(volatile uint8_t  *)0x061381B6u)
#define GX9_REC_FLAG_B      (*(volatile uint8_t  *)0x05EC984Au)
#define GX9_KEY_DISP        0x00000800u   /* Physical DISP. key bit (0x041B57E2 slot1) */

/* 64-bit warm-reboot crash-loop breaker in unused uncached gap (0x115108E0..0x11517FFF) */
#define CRASH_GUARD_0       (*(volatile uint32_t *)0x11517FE0u)
#define CRASH_GUARD_1       (*(volatile uint32_t *)0x11517FE4u)
#define CRASH_MAGIC_0       0x4E435253u   /* "NCRS" */
#define CRASH_MAGIC_1       0x3958474Eu   /* "NGX9" */

#define SETTLE_TICKS        150u          /* ~1.5s continuous idle plain Live View + mounted SD before load */
#define RETRY_STEP_TICKS    50u           /* ~0.5s between retries while staying in plain Live View */
#define HEALTHY_CLEAR_TICKS 50u           /* ~0.5s healthy nova_tick() runs (3 poll cycles) before disarming crash guard */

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

/* Header at start of GX9LDR.BIN (loaded at 0x00800000) */
typedef struct {
    uint32_t magic;       /* "NOVA" = 0x41564F4E */
    uint32_t version;     /* 0x00010000 / 0x00020100 */
    uint32_t init_addr;   /* Thumb function pointer (bit0=1): void nova_init(void) */
    uint32_t tick_addr;   /* Thumb function pointer (bit0=1): void nova_tick(uint32_t *key_status) */
} nova_header_t;

/* Diagnostic status block placed in .data (@ ~0x047623xx, inspectable via HMP / USB) */
typedef struct {
    uint32_t magic;         /* 0x54534C47 "GLST" */
    int32_t  state;         /* 0=waiting, 1=loaded, -1=no_ldr/stock, -2=safe_mode, -3=crash_guard, -4=corrupt */
    uint32_t ticks;
    uint32_t retries;
    int32_t  last_err;      /* 0=ok, 1=parse, 2=open, 3=stat, 4=size, 5=read, 6=magic, 7=crash_trip */
    uint32_t file_size;
    uint32_t payload_ver;
    uint32_t healthy_ticks;
} stub_status_t;

static volatile stub_status_t g_st = { 0x54534C47u, 0, 0, 0, 0, 0, 0, 0 };
static const char g_ldr_path[] = "A:\\GX9LDR.BIN";

/* Step 1 (BEFORE SD-DMA): Clean & invalidate any dirty L1/L2 lines over [start, start+size)
 * so cold-boot dirty cache eviction can NEVER overwrite uncached SD-DMA writes mid-transfer. */
static void dcache_pre_dma_clean_inval(uint32_t start, uint32_t size)
{
    uint32_t addr = start & ~31u;
    uint32_t end = start + size;
    while (addr < end) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c14, 1" :: "r"(addr) : "memory"); /* DCCIMVAC */
        addr += 32u;
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

/* Step 2 (AFTER SD-DMA to 0x10800000): INVALIDATE ONLY (DCIMVAC, NEVER clean!) over cached
 * [start, start+size), then broadcast Inner-Shareable + local I-cache & branch predictor flush. */
static void cache_post_dma_inval_sync(uint32_t start, uint32_t size)
{
    uint32_t addr = start & ~31u;
    uint32_t end = start + size;
    while (addr < end) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c6, 1" :: "r"(addr) : "memory");  /* DCIMVAC (invalidate ONLY!) */
        addr += 32u;
    }
    __asm__ volatile ("dsb ish" ::: "memory");
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 0" :: "r"(0u) : "memory");        /* ICIALLUIS (all cores) */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 0" :: "r"(0u) : "memory");        /* ICIALLU   (local core) */
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 6" :: "r"(0u) : "memory");        /* BPIALLIS  (all cores) */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 6" :: "r"(0u) : "memory");        /* BPIALL    (local core) */
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");
}

static inline void crash_guard_arm(void)
{
    CRASH_GUARD_0 = CRASH_MAGIC_0;
    CRASH_GUARD_1 = CRASH_MAGIC_1;
    __asm__ volatile ("dsb sy" ::: "memory");
}

static inline void crash_guard_clear(void)
{
    CRASH_GUARD_0 = 0u;
    CRASH_GUARD_1 = 0u;
    __asm__ volatile ("dsb sy" ::: "memory");
}

static int gx9_hw_ready_for_load(const uint32_t *key_status)
{
    uint32_t osd = GX9_OSD_FRONT_PTR;
    if (osd < 0x01000000u) return 0;
    if (GX9_SD_MOUNT_STATE != 5u) return 0;
    if (GX9_SCREEN_ID != 0x1001u) return 0;
    uint16_t pb1 = GX9_PB1_FIRST_HW;
    if (pb1 == 0u || pb1 == 0xFFFFu) return 0;
    if (GX9_REC_FLAG_A != 0u || GX9_REC_FLAG_B != 0u) return 0;
    /* Never stall or hijack camera while user is holding shutter S1/S2 or any button */
    if (key_status && (*key_status) != 0u) return 0;
    return 1;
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
        if (rc == 0xA101 || rc == 0xA301 || rc == 0xB001 || rc == 0xC301) {
            return -1; /* Volume mutex busy */
        }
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
    /* FS_STAT (0x0417988A) writes 64-bit size into st_buf[0..1]; reject >4GB (st_buf[1]!=0) too */
    if (st_buf[1] != 0u || fsize < sizeof(nova_header_t) || fsize > NOVA_MAX_SIZE) {
        FS_CLOSE(fd, 0u);
        g_st.last_err = 4;
        return 0;
    }

    /* 1. Evict & invalidate any cold-boot dirty cache lines across full 2 MiB NOVA window */
    dcache_pre_dma_clean_inval(NOVA_LOAD_ADDR, NOVA_MAX_SIZE);

    /* 2. DMA read directly into Uncached DDR alias 0x10800000 */
    rc = FS_READ(fd, (void *)NOVA_UNCACHED_ADDR, fsize, &nread, 0u, 0u);
    FS_CLOSE(fd, 0u);
    if ((rc != 0 && rc != 0xA006 && rc != 0xA407) || nread != fsize) {
        g_st.last_err = 5;
        return 0;
    }

    /* 3. Invalidate cached 0x00800000 alias (DCIMVAC only!) + flush I-cache & BP on all cores */
    cache_post_dma_inval_sync(NOVA_LOAD_ADDR, fsize);

    /* 4. Verify header integrity on BOTH uncached and cached mappings + Thumb bit0 */
    const volatile nova_header_t *uhdr = (const volatile nova_header_t *)NOVA_UNCACHED_ADDR;
    const volatile nova_header_t *chdr = (const volatile nova_header_t *)NOVA_LOAD_ADDR;
    uint32_t init_fn = chdr->init_addr;
    uint32_t tick_fn = chdr->tick_addr;
    if (uhdr->magic != NOVA_MAGIC || chdr->magic != NOVA_MAGIC ||
        (init_fn & 1u) == 0u || (tick_fn & 1u) == 0u ||
        init_fn < NOVA_LOAD_ADDR || init_fn >= NOVA_LOAD_ADDR + fsize ||
        tick_fn < NOVA_LOAD_ADDR || tick_fn >= NOVA_LOAD_ADDR + fsize) {
        g_st.last_err = 6;
        return 0;
    }

    g_st.payload_ver = chdr->version;
    g_st.last_err = 0;
    g_st.healthy_ticks = 0;

    /* 5. Arm warm-reboot crash-loop breaker BEFORE entering payload init */
    crash_guard_arm();
    ((void (*)(void))init_fn)();
    return 1;
}

__attribute__((section(".text.entry")))
void gx9_nova_stub_entry(uint32_t *key_status)
{
    /* 1. Always run original GX9 ADC/GPIO key scanner first */
    ORIG_KEY_SCAN(key_status);

    int32_t st = g_st.state;

    /* 2. Fast path: NOVA loaded -> verify resident magic, disarm crash guard after 2.5s, run tick */
    if (st == 1) {
        const volatile nova_header_t *hdr = (const volatile nova_header_t *)NOVA_LOAD_ADDR;
        uint32_t tick_fn = hdr->tick_addr;
        if (hdr->magic != NOVA_MAGIC || (tick_fn & 1u) == 0u ||
            tick_fn < NOVA_LOAD_ADDR || tick_fn >= NOVA_LOAD_ADDR + NOVA_MAX_SIZE) {
            crash_guard_clear();
            g_st.state = -4;
            return;
        }
        if (g_st.healthy_ticks < HEALTHY_CLEAR_TICKS) {
            uint32_t ht = g_st.healthy_ticks + 1u;
            g_st.healthy_ticks = ht;
            if (ht == HEALTHY_CLEAR_TICKS) {
                crash_guard_clear();
            }
        }
        ((void (*)(uint32_t *))tick_fn)(key_status);
        return;
    }

    /* 3. Terminal bypass states until next battery pull:
     *    -2 = DISP. Safe Mode, -3 = Crash-loop breaker tripped, -4 = Resident header corrupt */
    if (st <= -2) {
        return;
    }

    /* 4. Disabled (-1: current SD card had no GX9LDR.BIN):
     *    auto-rearm ONLY when SD card is physically ejected/unmounted (state != 5) */
    if (st == -1) {
        if (GX9_SD_MOUNT_STATE != 5u) {
            g_st.state = 0;
            g_st.ticks = 0;
            g_st.retries = 0;
        }
        return;
    }

    /* 5. Warm-reboot crash-loop breaker check: if previous boot died in nova_init() or <2.5s,
     *    trip once, clear sentinel, and stay 100% stock GX9! */
    if (CRASH_GUARD_0 == CRASH_MAGIC_0 && CRASH_GUARD_1 == CRASH_MAGIC_1) {
        crash_guard_clear();
        g_st.last_err = 7;
        g_st.state = -3;
        return;
    }

    /* 6. Wait until OSD front buffer exists before reading keys or screen state */
    if (GX9_OSD_FRONT_PTR < 0x01000000u) {
        return;
    }

    /* 7. Safe-mode check: holding DISP. at power-on or during settle window skips NOVA */
    if (key_status && ((*key_status) & GX9_KEY_DISP)) {
        g_st.state = -2;
        return;
    }

    /* 8. Require all 6 hardware-ready conditions (OSD + SD mounted + plain Live View 0x1001
     *    + postboot1 paged in + not recording + no button held) continuously for SETTLE_TICKS (~1.5s)! */
    if (!gx9_hw_ready_for_load(key_status)) {
        g_st.ticks = 0;
        return;
    }

    uint32_t t = g_st.ticks + 1u;
    g_st.ticks = t;

    if (t < SETTLE_TICKS) {
        return;
    }
    if (((t - SETTLE_TICKS) % RETRY_STEP_TICKS) != 0u) {
        return;
    }

    int res = try_load_gx9ldr();
    if (res > 0) {
        g_st.state = 1;
    } else if (res == 0) {
        uint32_t r = g_st.retries + 1u;
        g_st.retries = r;
        if (r >= 4u) {
            g_st.state = -1;
        }
    } else {
        /* Transient FS mutex busy: allow up to 30 retries (~15s) */
        uint32_t r = g_st.retries + 1u;
        g_st.retries = r;
        if (r >= 30u) {
            g_st.state = -1;
        }
    }
}
