#ifndef GX9_WIFI_GUARD_SHARED_H
#define GX9_WIFI_GUARD_SHARED_H

#include <stdint.h>

/*
 * Isolated RAM resident slot in unused 0xFF tail padding of program.bin:
 *   0x04760000..0x047601FF : V1 loader_stub / V2 8B STUB_JUMP_V2
 *   0x04760200..0x04760DFF : NOVA runtime Thumb-2 BL veneers
 *   0x04760E00..0x04760EFF : V2 cold_boot.bin (one-shot touch bootstrap)
 *   0x04761000..0x04761FEF : Standalone Wi-Fi / BT / Core-3 Guard (WFGD)  <-- HERE
 *   0x04761FF0..0x04761FFF : Redirected uncached NCRS sentinel (0x14761FF0, 0 Core-3 overlap!)
 *   0x04762000..0x04762FFF : V2 loader_stub_perm.bin (1,016 B, GLST @ 0x047623D8)
 *
 * Completely outside Core-3 Linux physical DDR (0x00200000..0x03DFFFFF / 0x90200000..0x93DFFFFF).
 */
#define WFGD_BASE_ADDR       0x04761000u
#define WFGD_END_LIMIT       0x04761FE0u
#define WFGD_NCRS_SAFE_PA    0x14761FF0u
#define WFGD_MAGIC           0x57464744u /* "WFGD" LE */
#define WFGD_VERSION         0x00010007u
#define WFGD_MAX_PATCHES     128u

/* Live bitmask in wfgd_ctrl_t.wifi_flags (+0x44) reporting active wireless / sleep / poweroff state */
#define WFGD_WF_NET_STATE      0x01u /* *(u32 *)0x05EC2DA4 != 0 */
#define WFGD_WF_TOP_STATE      0x02u /* *(u32 *)0x05EC7098 in {2 non-play, 7, 8, 9, 10} (Wi-Fi / Sleep / BT Remote Wakeup) */
#define WFGD_WF_AP_LATCH       0x04u /* *(u32 *)0x05F76674 != 0 (cleared by 0x0412D32A teardown) */
#define WFGD_WF_NETMW_SESS     0x08u /* *(u32 *)0x05EC2DB4 != 0 (cleared by 0x0412F6DE stop) */
#define WFGD_WF_PB5_DRV_RUN    0x10u /* WifiDrv_IsRunning @ 0x04213556 -> *(u32 *)0x089B44F8 != 0 */
#define WFGD_WF_PB5_TEARDOWN   0x20u /* *(u32 *)0x089B44F0 != 0 (Core-3 stop callback in flight) */
#define WFGD_WF_POWEROFF       0x40u /* *(u32 *)0x05EC70CC != 0 (soft power-off / dram_sleep request) */

typedef struct {
    uint32_t addr;
    uint16_t len;
    uint16_t pad;
    uint8_t  orig[8];
} wfgd_patch_t;

typedef struct {
    uint32_t magic;              /* +0x00: 0x57464744 "WFGD" */
    uint32_t version;            /* +0x04: 0x00010005 */
    uint32_t key_super_fn;       /* +0x08: Thumb ptr -> wfgd_key_super */
    uint32_t net_init_hook_fn;   /* +0x0C: Thumb ptr -> wfgd_net_init_hook (0x0412F96E) */
    uint32_t core3_boot_hook_fn; /* +0x10: Thumb ptr -> wfgd_core3_boot_hook (0x0420045C) */
    uint32_t record_patch_fn;    /* +0x14: Thumb ptr -> wfgd_record_patch */
    uint32_t orig_key_target;    /* +0x18: Thumb ptr -> 0x04762001 (V2 perm) or 0x04760001 (V2 RAM/V1) */
    uint32_t nova_prepare_fn;    /* +0x1C: Thumb ptr -> gx9_wifi_prepare_suspend */
    uint32_t suspended;          /* +0x20: 1 while NOVA unhooked for Wi-Fi / Remote Wakeup / Core-3 boot */
    uint32_t in_transition;      /* +0x24: atomic SMP / reentrancy spinlock */
    uint32_t seen_busy;          /* +0x28: 1 once any wireless/sleep flag or Core-3 boot observed */
    uint32_t wait_ticks;         /* +0x2C: 10 ms ticks spent in suspended state */
    uint32_t idle_ticks;         /* +0x30: continuous clean Live-View ticks after Wi-Fi==0 & Core-3 ready */
    uint32_t suspend_cnt;        /* +0x34: total suspend transitions */
    uint32_t resume_cnt;         /* +0x38: total hot-reload triggers */
    uint32_t is_resuming;        /* +0x3C: 1 during hot reload, cleared by nova_init */
    uint32_t patch_cnt;          /* +0x40: count of recorded stock program.bin sites */
    uint32_t wifi_flags;         /* +0x44: live WFGD_WF_* bitmask */
    uint32_t drv_open_hook_fn;   /* +0x48: Thumb ptr -> wfgd_drv_open_hook (0x0412D264 -> WifiDrv_Start) */
    uint32_t c3_wait_ticks;      /* +0x4C: post-wf==0 ticks waiting for Core-3 Linux ready (ebeb=1/1/x/4) */
    uint32_t core3_state;        /* +0x50: live packed ebeb74 | (ebeb78<<4) | (ebeb7c<<8) | (ebeb80<<16) */
    uint32_t stub_ncrs_patched;  /* +0x54: count of 0x11517FE0 -> 0x14761FF0 sites redirected in loader_stub */
    wfgd_patch_t patches[WFGD_MAX_PATCHES]; /* +0x58..+0x857: 128 * 16 = 2048 B */
} wfgd_ctrl_t;

#endif
