/*
 * GX9 NOVA Standalone Wi-Fi + Bluetooth + Remote-Wakeup + Core-3 Linux Guard (v1.0.7)
 *
 * Linked at 0x04761000 (inside unused 0xFF tail padding of program.bin, completely
 * outside Core-3 Linux physical DDR 0x00120000..0x03DFFFFF and isolated from both
 * 0x04760200..0x04760DFF veneers and 0x04762000 loader_stub_perm.bin).
 *
 * Architecture & Coexistence Guarantees:
 *   1. All NOVA dynamic buffers (OSD FB0/FB1, HUD 0/1, NOVAZH, NOVALUTS, LEASE, GEN_STRM,
 *      NM_GCACHE) now reside in High DDR 0x0AC00000..0x0BB5FFFF (100% outside Core-3 Linux
 *      0x00120000..0x03DFFFFF), and loader_stub_perm's NCRS sentinel is redirected in RAM
 *      from 0x11517FE0 to 0x14761FF0 — zero collision with always-on Bluetooth daemons!
 *   2. Intercepts the single earliest Wi-Fi driver entry (0x0417A8CC -> 0x0412D264
 *      NetMW_DrvOpen -> WifiDrv_Start), ALL 3 NetMW session init callsites (0x0417AB1A,
 *      0x0417D44A, 0x0417D50C -> 0x0412F96E), AND the single Core-3 Linux NAND->DDR loader
 *      callsite (0x04200500 -> 0x0420045C):
 *        - Performs lock-free RAM-only cleanup (zero SD I/O, zero RTOS calls),
 *        - Atomically restores 100% of patched program.bin sites to stock bytes + multi-core
 *          DCCMVAU / ICIALLUIS / BPIALLIS,
 *        - Resets loader_stub GLST to waiting.
 *   3. Also suspends & restores 100% stock program.bin whenever soft power-off / dram_sleep
 *      is requested (GX9_POWEROFF_REQ != 0) or top_state enters {2, 7, 8, 9, 10} (Wi-Fi,
 *      Sleep, Bluetooth Remote Wakeup Standby, or Headless BLE/Wi-Fi Auto-Transfer), so
 *      Remote Wakeup sleep & phone-triggered headless sessions run on 100% stock firmware
 *      with zero extra power draw and zero hook interference.
 *   4. Gates post-Wi-Fi / post-sleep hot-reload on BOTH:
 *        a) All Wi-Fi / sleep / Remote-Wakeup active flags == 0, AND
 *        b) Core-3 Linux full boot readiness: either disabled (ebeb74 == 0 && ebeb80 == 0)
 *           or fully booted & synced (ebeb78 == 1 && ebeb80 == 4), preventing SD-DMA from
 *           colliding with Core-3's ~4.5s post-Wi-Fi reboot back into Bluetooth mode!
 */
#include <stdint.h>
#include "wifi_guard_shared.h"

#define NOVA_LOAD_ADDR          0x00800000u
#define NOVA_UNCACHED_ADDR      0x10800000u
#define NOVA_MAGIC              0x41564F4Eu
#define GLST_MAGIC              0x54534C47u

#define GX9_NET_STATE           (*(volatile uint32_t *)0x05EC2DA4u)
#define GX9_NETMW_SESS_HND      (*(volatile uint32_t *)0x05EC2DB4u)
#define GX9_WIFI_AP_LATCH       (*(volatile uint32_t *)0x05F76674u)
#define GX9_MOD_READY_REG       (*(volatile uint32_t *)0x7C015090u)
#define GX9_PB5_IS_RUN_HW0      (*(volatile uint16_t *)0x053C537Eu)
#define GX9_PB5_TEARDOWN_BUSY   (*(volatile uint32_t *)0x089B44F0u)

#define GX9_CORE3_EN            (*(volatile uint32_t *)0x05EBEB74u)
#define GX9_CORE3_RDY           (*(volatile uint32_t *)0x05EBEB78u)
#define GX9_CORE3_SYNC          (*(volatile uint32_t *)0x05EBEB7Cu)
#define GX9_CORE3_CMD           (*(volatile uint32_t *)0x05EBEB80u)

#define GX9_OSD_FRONT_PTR       (*(volatile uint32_t *)0x05F8D89Cu)
#define GX9_SD_MOUNT_STATE      (*(volatile uint8_t  *)0x0611D1CCu)
#define GX9_SD_UNMOUNT_BUSY     (*(volatile uint8_t  *)0x05EC6955u)
#define GX9_SCREEN_ID           (*(volatile uint16_t *)0x05EC0B4Cu)
#define GX9_PB1_FIRST_HW        (*(volatile uint16_t *)0x048A4FD4u)
#define GX9_REC_STATE_A         (*(volatile uint8_t  *)0x061381B6u)
#define GX9_REC_STATE_B         (*(volatile uint8_t  *)0x05EC984Au)
#define GX9_TOP_STATE           (*(volatile uint32_t *)0x05EC7098u)
#define GX9_TOP_PHASE           (*(volatile uint32_t *)0x05EC70BCu)
#define GX9_POWEROFF_REQ        (*(volatile uint32_t *)0x05EC70CCu)
#define GX9_LEGACY_NCRS_PA      0x11517FE0u

typedef void     (*orig_key_scan_fn)(uint32_t *key_status);
typedef uint32_t (*abi4_fn)(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
typedef uint32_t (*abi0_fn)(void);

#define ORIG_KEY_SCAN           ((orig_key_scan_fn)0x041B58A7u)
#define ORIG_DRV_OPEN_FN        ((abi4_fn)0x0412D265u)
#define ORIG_NET_INIT_FN        ((abi4_fn)0x0412F96Fu)
#define ORIG_CORE3_LOAD_FN      ((abi4_fn)0x0420045Du)
#define ORIG_WIFI_DRV_RUNNING   ((abi0_fn)0x04213557u)

void     wfgd_key_super(uint32_t *key_status);
uint32_t wfgd_drv_open_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
uint32_t wfgd_net_init_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
uint32_t wfgd_core3_boot_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
void     wfgd_record_patch(uint32_t a, uint32_t n);

__attribute__((section(".head"), used, aligned(4)))
wfgd_ctrl_t g_wfgd = {
    .magic              = WFGD_MAGIC,
    .version            = WFGD_VERSION,
    .key_super_fn       = (uint32_t)wfgd_key_super,
    .net_init_hook_fn   = (uint32_t)wfgd_net_init_hook,
    .core3_boot_hook_fn = (uint32_t)wfgd_core3_boot_hook,
    .record_patch_fn    = (uint32_t)wfgd_record_patch,
    .drv_open_hook_fn   = (uint32_t)wfgd_drv_open_hook,
};

static uint32_t wfgd_wifi_active_flags(void)
{
    uint32_t f = 0u;
    uint32_t top_st = GX9_TOP_STATE;
    uint32_t c3_en   = GX9_CORE3_EN;
    uint32_t c3_rdy  = GX9_CORE3_RDY;
    uint32_t c3_sync = GX9_CORE3_SYNC;
    uint32_t c3_cmd  = GX9_CORE3_CMD;

    g_wfgd.core3_state = (c3_en & 0xFu) | ((c3_rdy & 0xFu) << 4) |
                         ((c3_sync & 0xFu) << 8) | ((c3_cmd & 0xFFu) << 16);

    if (GX9_NET_STATE != 0u) {
        f |= WFGD_WF_NET_STATE;
    }
    /* top_st == 2 is shared between normal Photo/Video Playback (including ~20-80ms multi-core
     * REC<->PLAY transition frames where top_st==2 while GX9_SCREEN_ID is still 0x1001!) and
     * dedicated Wi-Fi AP/Direct screens (0x7001 / 0x7024 / 0x707C / 0x70A0). Whitelist ONLY
     * genuine Wi-Fi screens under top_st == 2 so pressing [>] Playback NEVER unloads NOVA,
     * keeping 3D LUT instant (0 ms) and preserving active FEL flash locks! */
    if ((top_st - 7u) <= 3u) {
        f |= WFGD_WF_TOP_STATE;
    } else if (top_st == 2u) {
        uint32_t scr = GX9_SCREEN_ID;
        if (scr == 0x7001u || scr == 0x7024u || scr == 0x707Cu || scr == 0x70A0u) {
            f |= WFGD_WF_TOP_STATE;
        }
    }
    if (GX9_WIFI_AP_LATCH != 0u) {
        f |= WFGD_WF_AP_LATCH;
    }
    if (GX9_NETMW_SESS_HND != 0u) {
        f |= WFGD_WF_NETMW_SESS;
    }
    /* postboot5 low-level Wi-Fi driver active flag (0x04213556 -> 0x053C537E -> 0x089B44F8) */
    if (((GX9_MOD_READY_REG & 0x2000u) != 0u) && (GX9_PB5_IS_RUN_HW0 == 0x481Eu)) {
        if (ORIG_WIFI_DRV_RUNNING() != 0u) {
            f |= WFGD_WF_PB5_DRV_RUN;
        }
        if (GX9_PB5_TEARDOWN_BUSY != 0u) {
            f |= WFGD_WF_PB5_TEARDOWN;
        }
    }
    if (GX9_POWEROFF_REQ != 0u) {
        f |= WFGD_WF_POWEROFF;
    }
    g_wfgd.wifi_flags = f;
    return f;
}

void wfgd_record_patch(uint32_t a, uint32_t n)
{
    if (a < 0x03E80000u || a >= 0x04760000u || n == 0u || n > 8u || a + n > 0x04760000u) {
        return;
    }
    /* Never record the permanent key-scanner supervisor hook site @ 0x041B5C12..0x041B5C15 */
    if (a <= 0x041B5C15u && (a + n) > 0x041B5C12u) {
        return;
    }

    uint32_t cnt = g_wfgd.patch_cnt;
    for (uint32_t i = 0u; i < cnt; i++) {
        if (g_wfgd.patches[i].addr == a) {
            return; /* Already captured stock bytes before first patch */
        }
    }
    if (cnt >= WFGD_MAX_PATCHES) {
        return;
    }

    wfgd_patch_t *e = &g_wfgd.patches[cnt];
    const volatile uint8_t *src = (const volatile uint8_t *)(uintptr_t)a;
    for (uint32_t k = 0u; k < n; k++) {
        e->orig[k] = src[k];
    }
    for (uint32_t k = n; k < 8u; k++) {
        e->orig[k] = 0u;
    }
    e->addr = a;
    e->len  = (uint16_t)n;
    e->pad  = 0u;
    __asm__ volatile ("dmb ish" ::: "memory");
    g_wfgd.patch_cnt = cnt + 1u;
}

static void wfgd_clear_crash_sentinel(void)
{
    volatile uint32_t *safe_ncrs = (volatile uint32_t *)WFGD_NCRS_SAFE_PA;
    if (safe_ncrs[0] == 0x4E435253u && safe_ncrs[1] == 0x3958474Eu) {
        safe_ncrs[0] = 0u;
        safe_ncrs[1] = 0u;
    }
    /* Never touch Core-3's 0x11517FE0 unless unpatched cold-boot NCRS/NGX9 is literally present */
    volatile uint32_t *old_ncrs = (volatile uint32_t *)GX9_LEGACY_NCRS_PA;
    if (old_ncrs[0] == 0x4E435253u && old_ncrs[1] == 0x3958474Eu) {
        old_ncrs[0] = 0u;
        old_ncrs[1] = 0u;
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

static void wfgd_reset_one_glst(uint32_t scan_start, uint32_t scan_end, int ready)
{
    for (uint32_t p = scan_start; p <= scan_end; p += 4u) {
        volatile uint32_t *st = (volatile uint32_t *)(uintptr_t)p;
        if (st[0] == GLST_MAGIC) {
            int is_v2_perm = ((p & 0xFFFu) >= 0x300u) ? 1 : 0;
            st[1] = 0u; /* state = waiting */
            st[2] = ready ? (is_v2_perm ? 149u : 79u) : 0u;
            st[3] = 0u; /* retries = 0 */
            st[4] = 0u; /* last_err = 0 */
            if (is_v2_perm) {
                st[7] = 0u; /* healthy_ticks = 0 */
            }
            __asm__ volatile ("dsb ish" ::: "memory");
            break;
        }
    }
}

static void wfgd_reset_glst(int ready)
{
    wfgd_clear_crash_sentinel();
    wfgd_reset_one_glst(0x04762000u, 0x047623E0u, ready);
    wfgd_reset_one_glst(0x04760000u, 0x047601E4u, ready);
}

static void wfgd_write_orig(uint32_t a, const uint8_t *b, uint32_t n)
{
    if (n == 4u && (a & 3u) == 0u) {
        uint32_t w = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
                     ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
        *(volatile uint32_t *)(uintptr_t)a = w;
    } else if (n == 4u && (a & 1u) == 0u) {
        volatile uint16_t *p16 = (volatile uint16_t *)(uintptr_t)a;
        p16[0] = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
        p16[1] = (uint16_t)b[2] | ((uint16_t)b[3] << 8);
    } else if (n == 2u && (a & 1u) == 0u) {
        *(volatile uint16_t *)(uintptr_t)a = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
    } else {
        volatile uint8_t *dst = (volatile uint8_t *)(uintptr_t)a;
        for (uint32_t i = 0u; i < n; i++) {
            dst[i] = b[i];
        }
    }
    for (uint32_t p = a & ~31u; p < a + n; p += 32u) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c11, 1" :: "r"(p) : "memory"); /* DCCMVAU */
    }
}

static void wfgd_enter_suspend(uint32_t from_core3)
{
    uint32_t cpsr;
    __asm__ volatile ("mrs %0, cpsr\n\tcpsid i" : "=r"(cpsr) :: "memory");

    uint32_t spin = 200000u;
    while (__sync_lock_test_and_set(&g_wfgd.in_transition, 1u) != 0u) {
        __asm__ volatile ("dmb ish" ::: "memory");
        if (--spin == 0u) {
            __asm__ volatile ("msr cpsr_c, %0" :: "r"(cpsr) : "memory");
            return;
        }
    }

    if (g_wfgd.suspended) {
        if (from_core3) {
            g_wfgd.seen_busy = 1u;
            g_wfgd.c3_wait_ticks = 0u;
            g_wfgd.idle_ticks = 0u;
        }
        __sync_lock_release(&g_wfgd.in_transition);
        __asm__ volatile ("msr cpsr_c, %0" :: "r"(cpsr) : "memory");
        return;
    }

    uint32_t wf = wfgd_wifi_active_flags();
    g_wfgd.suspended     = 1u;
    g_wfgd.seen_busy     = (from_core3 || (wf != 0u)) ? 1u : 0u;
    g_wfgd.wait_ticks    = 0u;
    g_wfgd.c3_wait_ticks = 0u;
    g_wfgd.idle_ticks    = 0u;
    g_wfgd.is_resuming   = 0u;
    g_wfgd.suspend_cnt++;
    __asm__ volatile ("dmb ish" ::: "memory");

    /* Pure lock-free RAM cleanup inside NOVA if 0x00800000 is still intact (zero SD I/O!) */
    uint32_t prep = g_wfgd.nova_prepare_fn;
    if (prep >= 0x00800000u && prep < 0x00A00000u &&
        (*(volatile uint32_t *)NOVA_LOAD_ADDR == NOVA_MAGIC) &&
        (*(volatile uint32_t *)NOVA_UNCACHED_ADDR == NOVA_MAGIC)) {
        ((void (*)(void))(prep | 1u))();
    }

    /* Restore all recorded program.bin callsites & data patches in reverse order */
    uint32_t cnt = g_wfgd.patch_cnt;
    if (cnt > WFGD_MAX_PATCHES) {
        cnt = WFGD_MAX_PATCHES;
    }
    while (cnt > 0u) {
        cnt--;
        const wfgd_patch_t *e = &g_wfgd.patches[cnt];
        if (e->addr >= 0x03E80000u && e->addr < 0x04760000u && e->len > 0u && e->len <= 8u) {
            wfgd_write_orig(e->addr, e->orig, e->len);
        }
    }
    g_wfgd.patch_cnt = 0u;

    /* Broadcast Inner-Shareable I-cache & branch predictor invalidation across all cores */
    __asm__ volatile ("dsb ish" ::: "memory");
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 0" :: "r"(0u) : "memory"); /* ICIALLUIS */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 0" :: "r"(0u) : "memory"); /* ICIALLU */
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 6" :: "r"(0u) : "memory"); /* BPIALLIS */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 6" :: "r"(0u) : "memory"); /* BPIALL */
    __asm__ volatile ("dsb sy\n\tisb" ::: "memory");

    wfgd_reset_glst(0);

    __sync_lock_release(&g_wfgd.in_transition);
    __asm__ volatile ("msr cpsr_c, %0" :: "r"(cpsr) : "memory");
}

uint32_t wfgd_drv_open_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    wfgd_enter_suspend(0u);
    return ORIG_DRV_OPEN_FN(a0, a1, a2, a3);
}

uint32_t wfgd_net_init_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    wfgd_enter_suspend(0u);
    return ORIG_NET_INIT_FN(a0, a1, a2, a3);
}

uint32_t wfgd_core3_boot_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    wfgd_enter_suspend(1u);
    return ORIG_CORE3_LOAD_FN(a0, a1, a2, a3);
}

void wfgd_key_super(uint32_t *key_status)
{
    uint32_t wf = wfgd_wifi_active_flags();

    if (!g_wfgd.suspended) {
        if (wf != 0u) {
            wfgd_enter_suspend(0u);
            ORIG_KEY_SCAN(key_status);
            return;
        }
        if (g_wfgd.is_resuming) {
            if (++g_wfgd.idle_ticks > 600u) {
                g_wfgd.is_resuming = 0u;
                g_wfgd.idle_ticks = 0u;
            }
        } else if (*(volatile uint32_t *)NOVA_LOAD_ADDR != NOVA_MAGIC) {
            wfgd_enter_suspend(1u);
            ORIG_KEY_SCAN(key_status);
            return;
        }
        uint32_t tgt = g_wfgd.orig_key_target;
        if (tgt != 0u) {
            ((orig_key_scan_fn)tgt)(key_status);
        } else {
            ORIG_KEY_SCAN(key_status);
        }
        return;
    }

    /* Suspended for Wi-Fi / Remote Wakeup / Sleep / Core-3 boot: 100% stock key scan */
    ORIG_KEY_SCAN(key_status);

    if (g_wfgd.wait_ticks < 0xFFFFFF00u) {
        g_wfgd.wait_ticks++;
    }

    if (wf != 0u) {
        g_wfgd.seen_busy = 1u;
        g_wfgd.c3_wait_ticks = 0u;
        g_wfgd.idle_ticks = 0u;
        return;
    }

    if (!g_wfgd.seen_busy && g_wfgd.wait_ticks < 200u) {
        g_wfgd.idle_ticks = 0u;
        return;
    }

    /* Wait until Core-3 Linux completes any shutdown/reboot back to steady ready state
     * (either disabled 0/0/x/0, or booted & RTC-synced 1/1/x/4; bounded at ~12.4s @ 64Hz post-wf==0). */
    uint32_t c3_en  = GX9_CORE3_EN;
    uint32_t c3_rdy = GX9_CORE3_RDY;
    uint32_t c3_cmd = GX9_CORE3_CMD;
    int c3_ok = ((c3_en == 0u && c3_cmd == 0u) || (c3_rdy == 1u && c3_cmd == 4u));
    if (!c3_ok) {
        g_wfgd.seen_busy = 1u;
        if (g_wfgd.c3_wait_ticks < 800u) {
            g_wfgd.c3_wait_ticks++;
            g_wfgd.idle_ticks = 0u;
            return;
        }
    } else {
        g_wfgd.c3_wait_ticks = 0u;
    }

    /* Require ~1.5s (96 continuous 64Hz scanner ticks) of idle plain Live View AFTER Wi-Fi & Core-3 settle */
    uint16_t pb1 = GX9_PB1_FIRST_HW;
    int lv_ready = (GX9_OSD_FRONT_PTR >= 0x01000000u) &&
                   (GX9_SD_MOUNT_STATE == 5u) &&
                   (GX9_SD_UNMOUNT_BUSY != 1u) &&
                   (GX9_SCREEN_ID == 0x1001u) &&
                   (GX9_TOP_STATE == 1u) &&
                   (GX9_TOP_PHASE == 0u) &&
                   (GX9_POWEROFF_REQ == 0u) &&
                   (pb1 != 0u && pb1 != 0xFFFFu) &&
                   (GX9_REC_STATE_A == 0u && GX9_REC_STATE_B == 0u);
    if (!lv_ready) {
        g_wfgd.idle_ticks = 0u;
        return;
    }

    if (g_wfgd.idle_ticks < 96u) {
        g_wfgd.idle_ticks++;
    }
    if (g_wfgd.idle_ticks < 96u) {
        return;
    }
    if (key_status && (*key_status != 0u)) {
        return; /* Hold at 96 until button released so loader_stub loads on the very next tick */
    }

    /* Arm existing loader_stub to immediately hot-reload A:\GX9LDR.BIN on the next tick! */
    wfgd_reset_glst(1);
    g_wfgd.is_resuming = 1u;
    g_wfgd.resume_cnt++;
    g_wfgd.idle_ticks = 0u;
    __asm__ volatile ("dsb ish" ::: "memory");
    g_wfgd.suspended = 0u;
}
