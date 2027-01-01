#!/usr/bin/env python3
"""Isolated builder for GX9 NOVA 1.0.5A (Ricoh GR-Style Snap Focus + Live DOF Range on top of 1.0.4A).

- Strictly isolated in _build/gx9_v105a/ without touching 1.0.4A, nova/gx9_plat.c,
  nova/gx9_natmenu.inc, nova-zh-cn/, or any protected baseline.
- Adds:
    1. Closed-Loop M43 Snap Focus (关 / 超焦距 / 1.0m / 1.5m / 2.0m / 2.5m / 5.0m / 无穷远)
       using Panasonic's authentic MF-mode motor unlock/drive/relock protocol:
         0x0411C760(0x0B, 0x0410BB3B, 0) [G+0xC30=1 unlock MF ring] ->
         0x0410B658(0x1F) [G+0x410=target_pos, M43 wire 0x03/0x23] ->
         closed-loop *(uint16_t*)0x0621A2BE * 5 (mm) refine ->
         0x0411C760(0x0B, 0x0410BB3B, 0) [G+0xC30=2 relock MF ring].
    2. Zero-New-Hook Virtual MF Shutter Release: overrides buf+0x2A (AFS/AFC/MF ADC)
       to factory EEPROM MF_cal (*(uint16_t*)0x03F191B8 = 0x0200 -> lever_bits=2 -> MF!)
       verified in closed loop against *(uint8_t*)0x0613B8DB == 3 & G+0x6A0 == 3.
    3. Live Aperture Tracking via verified GX9_AV_CUR (*(int16_t*)0x061381FA) + 10 ms instant
       Native Stock-Style [SNAP] Badge & Live DOF Range update in 100% pure integer math (0 VFP).
    4. Backward-compatible persistence in A:\\GX9NM.CFG (s.waveform_enc upper nibble).
"""
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import build_gx9_v104a as b104

OUT = ROOT / "_build/gx9_v105a"
OBJ_OUT = OUT / "obj"
VERSION = "1.0.5A"
RELEASE_104A_SHA256 = "f4053d24680a6b9373ef50d7db033c1cbf3c5a07ddd571231ed1658c7217ff60"


def make_snap_focus_inc() -> str:
    return r'''#ifndef GX9_SNAP_FOCUS_INC
#define GX9_SNAP_FOCUS_INC

#include <stdint.h>

/*
 * GX9 NOVA 1.0.5A — Ricoh GR-Style Snap Focus + Auto-Hyperfocal + Live DOF Range
 *
 * 100% pure integer math (ZERO VFP/NEON hardware float instructions).
 * Zero new firmware code hooks:
 *   - Motor drive: native thread-safe M43 SPI enqueue 0x0411C7CA(0x22)
 *   - Zero-lag AF bypass: virtual MF override on buf+0x2A inside existing 0x041B5C12 hook
 *   - Closed-loop accuracy: lens factory-calibrated live distance *(u16*)0x0621A2BE * 5 (mm)
 */

#define GX9_SNAP_OFF      0
#define GX9_SNAP_HYPER    1
#define GX9_SNAP_1M0      2
#define GX9_SNAP_1M5      3
#define GX9_SNAP_2M0      4
#define GX9_SNAP_2M5      5
#define GX9_SNAP_5M0      6
#define GX9_SNAP_INF      7

#define GX9_SNAP_ST_IDLE   0u
#define GX9_SNAP_ST_SEEK   1u
#define GX9_SNAP_ST_LOCKED 2u
#define GX9_SNAP_ST_NOLENS 3u

#ifndef GX9_SNAP_UNITTEST
#define GX9_SNAP_FCB8_PA         0x0634FCB8u
#define GX9_SNAP_FTASK_PA        0x05F641A8u
#define GX9_SNAP_TELEM_PA        0x0621A2B8u
#define GX9_SNAP_LCTX_PA         0x0621A1A8u
#define GX9_SNAP_LIVE_AV_PA      0x061381FAu  /* Verified GX9_AV_CUR (APEX Av * 256) */
#define GX9_SNAP_UI_FMODE_PA     0x0613B8DBu  /* Verified UI focus mode: 3=MF, 4=AFS, 5=AFC, 6=AFF */
#define GX9_SNAP_LEVER_AFS_CAL   0x03F191B6u  /* Factory EEPROM AFS ADC (0x0000 -> lever_bits=0 -> AFS/AFF) */
#define GX9_SNAP_LEVER_MF_CAL    0x03F191B8u  /* Factory EEPROM MF  ADC (0x0200 -> lever_bits=2 -> MF!) */
#define GX9_SNAP_FOCUS_CMD_FN    ((void (*)(uint32_t))0x0410B659u)
#define GX9_SNAP_SPI_ENQ3_FN     ((int  (*)(uint32_t, uint32_t, uint32_t))0x0411C761u)
#define GX9_SNAP_MF_CB_ADDR      0x0410BB3Bu
#endif

typedef struct {
    uint8_t  mode;
    uint8_t  state;
    uint8_t  zoom_idx;
    uint8_t  mf_forced;
    uint16_t focal_x2;
    uint16_t fnum_x10;
    uint16_t mfd_mm;
    uint16_t phys_lever_adc;
    int16_t  inf_pos;
    int16_t  mfd_pos;
    int16_t  cur_pos;
    int16_t  target_pos;
    uint32_t target_mm;
    uint32_t meas_mm;
    uint32_t hyp_mm;
    uint32_t near_mm;
    uint32_t far_mm;       /* 0xFFFFFFFFu = INF */
    uint32_t drive_cnt;
    uint8_t  refine_cnt;
    uint8_t  ui_fmode;     /* Live 0x0613B8DB: 3=MF, 4=AFS, 5=AFC, 6=AFF */
    uint8_t  motor_busy;
    uint8_t  reedge_cnt;
} gx9_snap_diag_t;

int gx9_snap_mode = GX9_SNAP_OFF;
volatile gx9_snap_diag_t gx9_snap_diag;

static uint8_t  g_snap_need_seek       = 0u;
static uint8_t  g_snap_was_plain       = 0u;
static uint8_t  g_snap_motor_phase     = 0u;  /* 0=idle, 1=wait_start, 2=wait_stop, 3=post_settle, 4=wait_0b_unlock */
static uint8_t  g_snap_phase_ticks     = 0u;
static uint8_t  g_snap_av_debounce     = 0u;
static uint8_t  g_snap_last_mode       = 0u;
static uint8_t  g_snap_last_zoom       = 0xFFu;
static uint8_t  g_snap_shutter_latch   = 0u;
static uint8_t  g_snap_we_forced_mf    = 0u;
static uint8_t  g_snap_mf_unlocked     = 0u;
static uint8_t  g_snap_mf_retry_ticks  = 0u;
static uint8_t  g_snap_reedge_ticks    = 0u;
static uint8_t  g_snap_hud_dirty       = 0u;
static uint16_t g_snap_last_focal_x2   = 0u;
static int16_t  g_snap_last_av         = 0;
static int16_t  g_snap_pending_av      = 0;
static int16_t  g_snap_locked_pos      = 0;
static int16_t  g_snap_queued_pos      = 0;
static uint32_t g_snap_cal_k_pmm       = 0u;  /* calibrated |pos - inf| * meas_mm for current zoom */
static uint32_t g_snap_prev_hud_hash   = 0u;
static uint8_t  g_snap_cal_zoom        = 0xFFu;
static uint16_t g_snap_cal_lens_id     = 0u;

/* Standard 1/3-EV APEX Av (1/256 EV, 0 = F1.0, 512 = F2.0, 703 = F2.5, 1536 = F8.0) -> F-number * 10 */
static const uint16_t k_snap_fnum_x10[28] = {
    10u, 11u, 12u, 14u, 16u, 18u, 20u, 22u, 25u, 28u, 32u, 35u, 40u, 45u,
    50u, 56u, 63u, 71u, 80u, 90u, 100u, 110u, 130u, 140u, 160u, 180u, 200u, 220u
};

static uint16_t gx9_snap_av_to_fnum_x10(int16_t av)
{
    if (av <= 0) return 28u; /* safe fallback F2.8 if lens & AE both unavailable */
    int32_t idx = ((int32_t)av * 3 + 128) >> 8;
    if (idx < 0) idx = 0;
    if (idx > 27) idx = 27;
    return k_snap_fnum_x10[idx];
}

static int16_t gx9_snap_read_live_av(void)
{
    int16_t av = *(const volatile int16_t *)GX9_SNAP_LIVE_AV_PA;
    if (av <= 0 || av > 2560) {
        /* Fallback to mounted lens wide-open min_av at G+0xAC6 (e.g. 703 = F2.5) */
        av = *(const volatile int16_t *)(GX9_SNAP_FCB8_PA + 0xAC6u);
    }
    return av;
}

static int gx9_snap_is_motor_busy(void)
{
    uint16_t spi_fl = *(const volatile uint16_t *)(GX9_SNAP_FTASK_PA + 0x702u);
    uint8_t  tel_b0 = *(const volatile uint8_t  *)(GX9_SNAP_TELEM_PA + 0x00u);
    uint32_t c30    = *(const volatile uint32_t *)(GX9_SNAP_FCB8_PA  + 0xC30u);
    /* Verified from 0x0410BBB2..0x0410BBC2 & live USB in MF mode:
     *   - Bit 9 of +0x702 = focus SPI cmd in flight (0x0410B658..0x0410B646)
     *   - Bit 1 of 0x0621A2B8 = M43 lens stepping motor moving (0x0418346A)
     *   - G+0xC30 != 0 = 0x0B MF-ring unlock/relock SPI cmd in flight
     * Note: Bit 7 (0x80) of 0x0621A2B8 is MF-ring active flag, NOT motor busy! */
    return ((spi_fl & 0x0200u) != 0u || (tel_b0 & 0x02u) != 0u || c30 != 0u) ? 1 : 0;
}

static int gx9_snap_is_mf_ring_locked(void)
{
    /* 0x04183460: Bit 7 of 0x0621A2B8 == 1 when lens MCU is in manual focus-ring mode */
    return ((*(const volatile uint8_t *)(GX9_SNAP_TELEM_PA + 0x00u)) & 0x80u) ? 1 : 0;
}

static int gx9_snap_read_lens(uint16_t *out_lens_id, uint16_t *out_fx2, uint8_t *out_zidx,
                              int16_t *out_cur, int16_t *out_inf, int16_t *out_mfd,
                              uint16_t *out_mfd_mm, uint16_t *out_raw_d5)
{
    uintptr_t g = GX9_SNAP_FCB8_PA;
    uint16_t fx2 = *(const volatile uint16_t *)(g + 0x4FCu);
    uint16_t lid = *(const volatile uint16_t *)(g + 0x500u);
    int16_t  cur = *(const volatile int16_t  *)(g + 0x4F6u);

    uintptr_t t = GX9_SNAP_TELEM_PA;
    uint8_t  zidx   = *(const volatile uint8_t  *)(t + 0x04u);
    uint16_t raw_d5 = *(const volatile uint16_t *)(t + 0x06u);
    int16_t  inf    = *(const volatile int16_t  *)(t + 0x10u);
    int16_t  mfd    = *(const volatile int16_t  *)(t + 0x1Cu);

    uint16_t mfd_mm = 250u; /* safe default 0.25 m if tbl_24 unavailable */
    uintptr_t tbl24 = (uintptr_t)(*(const volatile uint32_t *)(GX9_SNAP_LCTX_PA + 0x24u));
    if (tbl24 >= 0x03E80000u && tbl24 < 0x1E000000u && (tbl24 & 1u) == 0u) {
        uint16_t v = *(const volatile uint16_t *)(tbl24 + (uintptr_t)zidx * 2u);
        if (v >= 50u && v <= 5000u) mfd_mm = v;
    }

    if (out_lens_id) *out_lens_id = lid;
    if (out_fx2)     *out_fx2     = fx2;
    if (out_zidx)    *out_zidx    = zidx;
    if (out_cur)     *out_cur     = cur;
    if (out_inf)     *out_inf     = inf;
    if (out_mfd)     *out_mfd     = mfd;
    if (out_mfd_mm)  *out_mfd_mm  = mfd_mm;
    if (out_raw_d5)  *out_raw_d5  = raw_d5;

    return (fx2 > 0u && inf != mfd) ? 1 : 0;
}

/* Pure-integer Hyperfocal distance in mm (M43 CoC c = 0.015 mm = 3/200 mm):
 *   H_mm = (fx2^2 * 500) / (3 * fnum_x10) + fx2 / 2 */
static uint32_t gx9_snap_calc_hyperfocal_mm(uint16_t fx2, uint16_t fnum_x10)
{
    if (fx2 == 0u || fnum_x10 == 0u) return 2000u;
    uint32_t num = (uint32_t)fx2 * (uint32_t)fx2 * 500u;
    uint32_t den = 3u * (uint32_t)fnum_x10;
    uint32_t h = (num + (den >> 1)) / den + ((uint32_t)fx2 >> 1);
    if (h < 250u) h = 250u;
    if (h > 50000u) h = 50000u;
    return h;
}

/* Pure-integer Near & Far DOF bounds in mm (0xFFFFFFFFu = INF); 32-bit udiv only (no __aeabi_uldivmod) */
static void gx9_snap_calc_dof(uint32_t h_mm, uint32_t s_mm, uint32_t *out_near_mm, uint32_t *out_far_mm)
{
    if (s_mm == 0xFFFFFFFFu || s_mm >= 50000u) {
        *out_near_mm = h_mm;
        *out_far_mm  = 0xFFFFFFFFu;
        return;
    }
    /* Compute in cm (max 5000 * 5000 * 10 = 2.5e8 << UINT32_MAX) -> 100% 32-bit hardware udiv */
    uint32_t hc = (h_mm + 5u) / 10u;
    uint32_t sc = (s_mm + 5u) / 10u;
    uint32_t hs10 = hc * sc * 10u;
    uint32_t d_add = hc + sc;
    *out_near_mm = (d_add > 0u) ? ((hs10 + (d_add >> 1)) / d_add) : s_mm;
    if (sc >= hc) {
        *out_far_mm = 0xFFFFFFFFu;
    } else {
        uint32_t d_sub = hc - sc;
        uint32_t far_v = (hs10 + (d_sub >> 1)) / d_sub;
        *out_far_mm = (far_v >= 50000u) ? 0xFFFFFFFFu : far_v;
    }
}

static uint32_t gx9_snap_mode_target_mm(int mode, uint32_t hyp_mm)
{
    switch (mode) {
        case GX9_SNAP_HYPER: return hyp_mm;
        case GX9_SNAP_1M0:   return 1000u;
        case GX9_SNAP_1M5:   return 1500u;
        case GX9_SNAP_2M0:   return 2000u;
        case GX9_SNAP_2M5:   return 2500u;
        case GX9_SNAP_5M0:   return 5000u;
        case GX9_SNAP_INF:   return 0xFFFFFFFFu;
        default:             return 0u;
    }
}

static int16_t gx9_snap_clamp_pos(int32_t pos, int16_t inf_pos, int16_t mfd_pos)
{
    int32_t lo = (inf_pos < mfd_pos) ? (int32_t)inf_pos : (int32_t)mfd_pos;
    int32_t hi = (inf_pos > mfd_pos) ? (int32_t)inf_pos : (int32_t)mfd_pos;
    if (pos < lo) pos = lo;
    if (pos > hi) pos = hi;
    return (int16_t)pos;
}

static int16_t gx9_snap_estimate_pos(uint32_t target_mm, int16_t inf_pos, int16_t mfd_pos, uint16_t mfd_mm)
{
    if (target_mm == 0xFFFFFFFFu || target_mm >= 50000u) return inf_pos;
    if (target_mm <= (uint32_t)mfd_mm) return mfd_pos;
    int32_t span = (int32_t)mfd_pos - (int32_t)inf_pos;
    int32_t sign = (span >= 0) ? 1 : -1;
    int32_t delta;
    if (g_snap_cal_k_pmm > 0u) {
        delta = sign * (int32_t)((g_snap_cal_k_pmm + (target_mm >> 1)) / target_mm);
    } else {
        /* 0.7x initial scale accounts for M43 near-end cam steepness; closed-loop refines to exact mm */
        int32_t num = span * (int32_t)mfd_mm;
        int32_t den = (int32_t)target_mm;
        delta = (num / den) * 7 / 10;
    }
    return gx9_snap_clamp_pos((int32_t)inf_pos + delta, inf_pos, mfd_pos);
}

static uint32_t gx9_snap_hud_hash(void);

static void gx9_snap_note_hud_check(void)
{
    uint32_t h = gx9_snap_hud_hash();
    if (h != g_snap_prev_hud_hash) {
        g_snap_prev_hud_hash = h;
        g_snap_hud_dirty = 1u;
    }
}

int gx9_snap_take_hud_dirty(void)
{
    if (g_snap_hud_dirty) {
        g_snap_hud_dirty = 0u;
        return 1;
    }
    return 0;
}

static void gx9_snap_send_mf_0b(uint32_t c30_mode)
{
    /* Authentic Panasonic MF motor unlock (c30=1) / relock (c30=2) from 0x0410BC2C & 0x0410BC6C */
    *(volatile uint32_t *)(GX9_SNAP_FCB8_PA + 0xC30u) = c30_mode;
#ifdef GX9_SNAP_UNITTEST
    gx9_snap_ut_spi_hook(0x0Bu, (int16_t)c30_mode, 0u);
#else
    (void)GX9_SNAP_SPI_ENQ3_FN(0x0Bu, GX9_SNAP_MF_CB_ADDR, 0u);
#endif
}

static void gx9_snap_fire_1f_now(int16_t pos)
{
    /* Universal M43 fast absolute focus command (0x0410B836..0x0410B86A -> 0x0410B658(0x1F)):
     * Automatically dispatches M43 wire opcode 0x03 (<0x121A lenses e.g. powereye 14mm/F2.5)
     * or 0x23 (>=0x121A Panasonic/Leica lenses) via 0x0411CA28 with 0x0410B647 callback. */
    uintptr_t g = GX9_SNAP_FCB8_PA;
    *(volatile uint8_t  *)(g + 0x416u) = 0u;
    *(volatile int16_t  *)(g + 0x410u) = pos;
    *(volatile uint16_t *)(g + 0xC46u) = 0u;
#ifdef GX9_SNAP_UNITTEST
    gx9_snap_ut_spi_hook(0x1Fu, pos, 0u);
#else
    GX9_SNAP_FOCUS_CMD_FN(0x1Fu);
#endif
    gx9_snap_diag.target_pos = pos;
    gx9_snap_diag.drive_cnt++;
}

static void gx9_snap_start_motor_move(int16_t pos)
{
    g_snap_queued_pos = pos;
    if (gx9_snap_is_mf_ring_locked()) {
        /* Unlock lens MF-ring hold (0x80 -> 0x00) before sending 0x1F, matching 0x0410BB80..0x0410BC3A */
        g_snap_mf_unlocked = 1u;
        gx9_snap_send_mf_0b(1u);
        g_snap_motor_phase = 4u;
        g_snap_phase_ticks = 0u;
    } else {
        gx9_snap_fire_1f_now(pos);
        g_snap_motor_phase = 1u;
        g_snap_phase_ticks = 0u;
    }
}

static void gx9_snap_relock_mf_if_needed(void)
{
    if (g_snap_mf_unlocked) {
        g_snap_mf_unlocked = 0u;
        if (!gx9_snap_is_mf_ring_locked()) {
            gx9_snap_send_mf_0b(2u);
        }
    }
}

void gx9_snap_request_seek(void)
{
    g_snap_need_seek   = 1u;
    g_snap_motor_phase = 0u;
    g_snap_phase_ticks = 0u;
    gx9_snap_diag.refine_cnt = 0u;
}

void gx9_snap_reset(void)
{
    gx9_snap_relock_mf_if_needed();
    gx9_snap_mode          = GX9_SNAP_OFF;
    g_snap_need_seek       = 0u;
    g_snap_motor_phase     = 0u;
    g_snap_phase_ticks     = 0u;
    g_snap_av_debounce     = 0u;
    g_snap_last_mode       = 0u;
    g_snap_shutter_latch   = 0u;
    g_snap_mf_retry_ticks  = 0u;
    g_snap_reedge_ticks    = 0u;
    gx9_snap_diag.mode      = 0u;
    gx9_snap_diag.state     = GX9_SNAP_ST_IDLE;
    gx9_snap_diag.mf_forced = 0u;
    gx9_snap_note_hud_check();
}

void gx9_snap_tick(uint32_t *key_status, int plain_shooting, int menu_open, int recording, uint32_t plain_stable_ticks)
{
    int mode = gx9_snap_mode;
    if (mode < 0 || mode > GX9_SNAP_INF) {
        mode = GX9_SNAP_OFF;
        gx9_snap_mode = GX9_SNAP_OFF;
    }
    uint8_t ui_fmode  = *(const volatile uint8_t *)GX9_SNAP_UI_FMODE_PA;         /* 3 == MF */
    uint8_t ftask_mod = *(const volatile uint8_t *)(GX9_SNAP_FCB8_PA + 0x6A0u);  /* 3 == MF */
    int     in_mf_now = (ui_fmode == 3u && ftask_mod == 3u) ? 1 : 0;
    uint8_t busy_now  = (uint8_t)gx9_snap_is_motor_busy();

    gx9_snap_diag.mode       = (uint8_t)mode;
    gx9_snap_diag.ui_fmode   = ui_fmode;
    gx9_snap_diag.motor_busy = busy_now;
    gx9_snap_diag.mf_forced  = 0u;

    uint32_t keys = key_status ? *key_status : 0u;
    if ((keys & 0x03u) == 0u) {
        g_snap_shutter_latch = 0u;
    }

    int live_ready = (plain_shooting && !menu_open && !recording && plain_stable_ticks >= 20u);

    if (mode == GX9_SNAP_OFF) {
        gx9_snap_relock_mf_if_needed();
        gx9_snap_diag.state   = GX9_SNAP_ST_IDLE;
        g_snap_last_mode      = 0u;
        g_snap_need_seek      = 0u;
        g_snap_motor_phase    = 0u;
        g_snap_phase_ticks    = 0u;
        g_snap_shutter_latch  = 0u;
        g_snap_was_plain      = (uint8_t)((plain_shooting && !menu_open) ? 1u : 0u);

        /* Cleanly restore physical AFS/AFC lever if a menu transition swallowed the falling edge */
        if (g_snap_we_forced_mf && key_status && live_ready) {
            volatile uint16_t *lever_adc = (volatile uint16_t *)((uint8_t *)key_status + 0x2Au);
            uint16_t phys = *lever_adc;
            uint16_t mf_cal = *(const volatile uint16_t *)GX9_SNAP_LEVER_MF_CAL;
            int32_t dmf = (int32_t)phys - (int32_t)mf_cal;
            if (dmf < 0) dmf = -dmf;
            if (dmf <= 0x3A || ui_fmode != 3u) {
                /* Physical lever is actually on MF, or camera already restored AFS/AFC! */
                g_snap_we_forced_mf   = 0u;
                g_snap_mf_retry_ticks = 0u;
                g_snap_reedge_ticks   = 0u;
            } else if (g_snap_reedge_ticks > 0u) {
                *lever_adc = mf_cal;
                g_snap_reedge_ticks--;
            } else if (++g_snap_mf_retry_ticks >= 15u) {
                g_snap_mf_retry_ticks = 0u;
                g_snap_reedge_ticks   = 3u;
            }
        }
        gx9_snap_note_hud_check();
        return;
    }

    uint16_t lid = 0u, fx2 = 0u, mfd_mm = 250u, raw_d5 = 0xFFFFu;
    uint8_t  zidx = 0u;
    int16_t  cur = 0, inf = 0, mfd = 0;
    int lens_ok = gx9_snap_read_lens(&lid, &fx2, &zidx, &cur, &inf, &mfd, &mfd_mm, &raw_d5);

    int16_t  live_av  = gx9_snap_read_live_av();
    uint16_t fnum_x10 = gx9_snap_av_to_fnum_x10(live_av);
    uint32_t hyp_mm   = gx9_snap_calc_hyperfocal_mm(fx2, fnum_x10);
    uint32_t tgt_mm   = gx9_snap_mode_target_mm(mode, hyp_mm);
    uint32_t near_mm = 0u, far_mm = 0xFFFFFFFFu;
    gx9_snap_calc_dof(hyp_mm, tgt_mm, &near_mm, &far_mm);

    gx9_snap_diag.zoom_idx  = zidx;
    gx9_snap_diag.focal_x2  = fx2;
    gx9_snap_diag.fnum_x10  = fnum_x10;
    gx9_snap_diag.mfd_mm    = mfd_mm;
    gx9_snap_diag.inf_pos   = inf;
    gx9_snap_diag.mfd_pos   = mfd;
    gx9_snap_diag.cur_pos   = cur;
    gx9_snap_diag.target_mm = tgt_mm;
    gx9_snap_diag.meas_mm   = (raw_d5 > 0u && raw_d5 != 0xFFFFu) ? ((uint32_t)raw_d5 * 5u) : 0xFFFFFFFFu;
    gx9_snap_diag.hyp_mm    = hyp_mm;
    gx9_snap_diag.near_mm   = near_mm;
    gx9_snap_diag.far_mm    = far_mm;

    if (!lens_ok) {
        gx9_snap_relock_mf_if_needed();
        gx9_snap_diag.state   = GX9_SNAP_ST_NOLENS;
        g_snap_need_seek      = 0u;
        g_snap_motor_phase    = 0u;
        g_snap_shutter_latch  = 0u;
        g_snap_mf_retry_ticks = 0u;
        g_snap_reedge_ticks   = 0u;
        /* Reset cached lens/zoom so re-mounting even the exact same lens immediately triggers seek & clears NOLENS! */
        g_snap_last_zoom      = 0xFFu;
        g_snap_last_focal_x2  = 0u;
        g_snap_cal_k_pmm      = 0u;
        g_snap_was_plain      = (uint8_t)((plain_shooting && !menu_open) ? 1u : 0u);
        gx9_snap_note_hud_check();
        return;
    }

    /* Reset per-zoom calibration cache if lens or zoom changed */
    if (lid != g_snap_cal_lens_id || zidx != g_snap_cal_zoom) {
        g_snap_cal_k_pmm   = 0u;
        g_snap_cal_lens_id = lid;
        g_snap_cal_zoom    = zidx;
    }

    /* Seed hyperbolic calibration k = |cur - inf| * meas_mm opportunistically in finite non-asymptotic range */
    if (g_snap_cal_k_pmm == 0u && raw_d5 > 0u && raw_d5 != 0xFFFFu) {
        uint32_t seed_mm = (uint32_t)raw_d5 * 5u;
        int32_t span0 = (int32_t)mfd - (int32_t)inf;
        int32_t sign0 = (span0 >= 0) ? 1 : -1;
        int32_t off0  = ((int32_t)cur - (int32_t)inf) * sign0;
        if (off0 >= 8 && off0 <= 32767 && seed_mm >= 100u && seed_mm <= 30000u) {
            g_snap_cal_k_pmm = (uint32_t)off0 * seed_mm;
        }
    }

    /* Hardware-calibrated Virtual MF override (0x03F191B8 = 0x0200 -> lever_bits=2 -> MF!):
     * Hold mf_cal continuously whenever an electronic M43 lens is mounted (matching a physical MF lever)
     * so entering/exiting Playback [▶], Stock Menu, Q.MENU, or ✨ Menu never bounces back to AFS! */
    int hold_mf = !recording || g_snap_shutter_latch || (g_snap_we_forced_mf && ui_fmode == 3u);
    if (key_status && hold_mf) {
        volatile uint16_t *lever_adc = (volatile uint16_t *)((uint8_t *)key_status + 0x2Au);
        gx9_snap_diag.phys_lever_adc = *lever_adc;
        uint16_t mf_cal  = *(const volatile uint16_t *)GX9_SNAP_LEVER_MF_CAL;
        uint16_t afs_cal = *(const volatile uint16_t *)GX9_SNAP_LEVER_AFS_CAL;
        if (mf_cal == afs_cal) {
            mf_cal  = 0x0200u;
            afs_cal = 0x0000u;
        }
        if ((keys & 0x03u) != 0u && ui_fmode == 3u) {
            g_snap_shutter_latch = 1u;
        }
        if (g_snap_reedge_ticks > 0u && (keys & 0x03u) == 0u) {
            *lever_adc = afs_cal;
            g_snap_reedge_ticks--;
        } else {
            *lever_adc = mf_cal;
            g_snap_we_forced_mf     = 1u;
            gx9_snap_diag.mf_forced = 1u;
            if (live_ready && ui_fmode != 3u && (keys & 0x03u) == 0u) {
                if (++g_snap_mf_retry_ticks >= 35u) {
                    g_snap_mf_retry_ticks = 0u;
                    g_snap_reedge_ticks   = 3u;
                    gx9_snap_diag.reedge_cnt++;
                }
            } else {
                g_snap_mf_retry_ticks = 0u;
            }
        }
    } else {
        g_snap_mf_retry_ticks = 0u;
        g_snap_reedge_ticks   = 0u;
    }

    /* Detect triggers that require re-seeking the lens motor */
    int plain_now = (plain_shooting && !menu_open && !recording) ? 1 : 0;
    if ((uint8_t)mode != g_snap_last_mode) {
        g_snap_last_mode = (uint8_t)mode;
        gx9_snap_request_seek();
    }
    if (plain_now && !g_snap_was_plain) {
        gx9_snap_request_seek();
    }
    g_snap_was_plain = (uint8_t)plain_now;

    if (zidx != g_snap_last_zoom || fx2 != g_snap_last_focal_x2) {
        g_snap_last_zoom     = zidx;
        g_snap_last_focal_x2 = fx2;
        gx9_snap_request_seek();
    }

    if (mode == GX9_SNAP_HYPER) {
        int32_t dav = (int32_t)live_av - (int32_t)g_snap_last_av;
        if (dav < 0) dav = -dav;
        if (dav >= 64) {
            if (live_av != g_snap_pending_av) {
                g_snap_pending_av  = live_av;
                g_snap_av_debounce = 15u; /* 150 ms aperture dial debounce before motor seek */
            }
        }
        if (g_snap_av_debounce > 0u) {
            if (--g_snap_av_debounce == 0u) {
                g_snap_last_av = live_av;
                gx9_snap_request_seek();
            }
        }
    } else {
        g_snap_last_av     = live_av;
        g_snap_av_debounce = 0u;
    }

    /* Never issue focus motor commands until both UI (0x0613B8DB==3) and Focus Task (G+0x6A0==3)
     * are confirmed in MF inside settled Live View and shutter S1/S2 is not pressed! */
    if (!live_ready || !in_mf_now || (keys & 0x03u) != 0u) {
        gx9_snap_note_hud_check();
        return;
    }

    /* Hardware-gated motor unlock / drive / settle / closed-loop state machine */
    if (g_snap_motor_phase != 0u) {
        g_snap_phase_ticks++;
        if (g_snap_motor_phase == 4u) {
            /* Phase 4: Wait for 0x0B (G+0xC30=1) to clear G+0xC30 & lens MF-ring bit 7 (0x80 -> 0x00) */
            uint32_t c30 = *(const volatile uint32_t *)(GX9_SNAP_FCB8_PA + 0xC30u);
            if ((c30 != 0u || gx9_snap_is_mf_ring_locked()) && g_snap_phase_ticks < 15u) {
                gx9_snap_note_hud_check();
                return;
            }
            gx9_snap_fire_1f_now(g_snap_queued_pos);
            g_snap_motor_phase = 1u;
            g_snap_phase_ticks = 0u;
            gx9_snap_note_hud_check();
            return;
        }
        if (g_snap_motor_phase == 1u) {
            /* Phase 1: Wait 30 ms for SPI task to transmit 0x1F to lens MCU */
            if (g_snap_phase_ticks >= 3u) {
                g_snap_motor_phase = 2u;
                g_snap_phase_ticks = 0u;
            }
            gx9_snap_note_hud_check();
            return;
        }
        if (g_snap_motor_phase == 2u) {
            /* Phase 2: Wait for both SPI-in-flight (+0x702 bit 9) and motor-moving (0x0621A2B8 bit 1) to clear */
            if (busy_now && g_snap_phase_ticks < 60u) {
                gx9_snap_note_hud_check();
                return;
            }
            g_snap_motor_phase = 3u;
            g_snap_phase_ticks = 0u;
            gx9_snap_note_hud_check();
            return;
        }
        /* Phase 3: Wait 20 ms (1+ VD frame) after motor stops so 0x0621A2BE & cur_pos telemetry are fresh */
        if (g_snap_phase_ticks < 2u) {
            gx9_snap_note_hud_check();
            return;
        }
        g_snap_motor_phase = 0u;
        g_snap_phase_ticks = 0u;

        /* Closed-loop verification using lens factory distance (0x0621A2BE * 5 mm) */
        if (tgt_mm == 0xFFFFFFFFu) {
            g_snap_locked_pos   = cur;
            gx9_snap_diag.state = GX9_SNAP_ST_LOCKED;
            gx9_snap_relock_mf_if_needed();
            gx9_snap_note_hud_check();
            return;
        }

        int32_t span = (int32_t)mfd - (int32_t)inf;
        int32_t sign = (span >= 0) ? 1 : -1;
        int32_t off  = ((int32_t)cur - (int32_t)inf) * sign;

        if (raw_d5 > 0u && raw_d5 != 0xFFFFu) {
            uint32_t meas_mm = (uint32_t)raw_d5 * 5u;
            if (off >= 6 && off <= 32767 && meas_mm >= 100u && meas_mm <= 30000u) {
                g_snap_cal_k_pmm = (uint32_t)off * meas_mm;
            }
            int32_t err_mm = (int32_t)meas_mm - (int32_t)tgt_mm;
            if (err_mm < 0) err_mm = -err_mm;
            if ((uint32_t)err_mm * 100u > tgt_mm * 3u && gx9_snap_diag.refine_cnt < 3u && g_snap_cal_k_pmm > 0u) {
                int32_t want_off = (int32_t)((g_snap_cal_k_pmm + (tgt_mm >> 1)) / tgt_mm);
                int16_t next_pos = gx9_snap_clamp_pos((int32_t)inf + sign * want_off, inf, mfd);
                int32_t step = (int32_t)next_pos - (int32_t)cur;
                if (step < 0) step = -step;
                if (step >= 1) {
                    gx9_snap_diag.refine_cnt++;
                    gx9_snap_diag.state = GX9_SNAP_ST_SEEK;
                    gx9_snap_start_motor_move(next_pos);
                    gx9_snap_note_hud_check();
                    return;
                }
            }
        } else if (raw_d5 == 0xFFFFu && g_snap_cal_k_pmm == 0u && tgt_mm <= 2500u && gx9_snap_diag.refine_cnt < 2u) {
            /* Uncalibrated near/mid target landed in lens INF zone -> nudge closer to sample finite distance */
            int32_t nudge = (off > 4) ? (off >> 2) : 4;
            int16_t next_pos = gx9_snap_clamp_pos((int32_t)cur + sign * nudge, inf, mfd);
            if (next_pos != cur) {
                gx9_snap_diag.refine_cnt++;
                gx9_snap_diag.state = GX9_SNAP_ST_SEEK;
                gx9_snap_start_motor_move(next_pos);
                gx9_snap_note_hud_check();
                return;
            }
        }

        g_snap_locked_pos   = cur;
        gx9_snap_diag.state = GX9_SNAP_ST_LOCKED;
        gx9_snap_relock_mf_if_needed();
        gx9_snap_note_hud_check();
        return;
    }

    /* Re-seek if requested or if lens focus drifted while idle */
    if (!g_snap_need_seek && gx9_snap_diag.state == GX9_SNAP_ST_LOCKED) {
        int32_t drift = (int32_t)cur - (int32_t)g_snap_locked_pos;
        if (drift < 0) drift = -drift;
        if (drift >= 5) gx9_snap_request_seek();
    }

    if (g_snap_need_seek && !busy_now) {
        g_snap_need_seek = 0u;
        gx9_snap_diag.refine_cnt = 0u;
        int16_t est = gx9_snap_estimate_pos(tgt_mm, inf, mfd, mfd_mm);
        int32_t diff = (int32_t)est - (int32_t)cur;
        if (diff < 0) diff = -diff;
        if (diff <= 1 && gx9_snap_diag.state == GX9_SNAP_ST_LOCKED &&
            (tgt_mm == 0xFFFFFFFFu || (raw_d5 > 0u && raw_d5 != 0xFFFFu))) {
            g_snap_locked_pos   = cur;
            gx9_snap_diag.state = GX9_SNAP_ST_LOCKED;
            gx9_snap_relock_mf_if_needed();
        } else {
            gx9_snap_diag.state = GX9_SNAP_ST_SEEK;
            gx9_snap_start_motor_move(est);
        }
    }
    gx9_snap_note_hud_check();
}

/* Format mm as compact ASCII meters: e.g. 840 -> "0.8", 1647 -> "1.6", 12300 -> "12", 0xFFFFFFFF -> "INF" */
static char *gx9_snap_fmt_m(char *p, uint32_t mm, int add_unit)
{
    if (mm == 0xFFFFFFFFu || mm >= 50000u) {
        *p++ = 'I'; *p++ = 'N'; *p++ = 'F';
        return p;
    }
    uint32_t dm = (mm + 50u) / 100u; /* decimeters (0.1 m) */
    if (dm >= 100u) {
        uint32_t m = (dm + 5u) / 10u;
        if (m >= 10u) *p++ = (char)('0' + (m / 10u) % 10u);
        *p++ = (char)('0' + (m % 10u));
    } else {
        *p++ = (char)('0' + (dm / 10u) % 10u);
        *p++ = '.';
        *p++ = (char)('0' + (dm % 10u));
    }
    if (add_unit) *p++ = 'm';
    return p;
}

/* Format compact ASCII HUD readout beside [SNAP] box:
 * e.g. "H1.6m 0.8-INF", "2.0m 0.9-INF", "1.0m 0.6-2.5m", "INF 1.6-INF", "NO LENS" */
static void gx9_snap_format_hud(char *out, int out_sz)
{
    if (!out || out_sz < 16) return;
    out[0] = 0;
    if (gx9_snap_mode <= GX9_SNAP_OFF) return;
    if (gx9_snap_diag.state == GX9_SNAP_ST_NOLENS) {
        const char *s = "NO LENS";
        int i = 0; while (s[i] && i + 1 < out_sz) { out[i] = s[i]; i++; }
        out[i] = 0;
        return;
    }
    char *p = out;
    if (gx9_snap_mode == GX9_SNAP_HYPER) {
        *p++ = 'H';
        p = gx9_snap_fmt_m(p, gx9_snap_diag.hyp_mm, 1);
    } else if (gx9_snap_mode == GX9_SNAP_INF) {
        p = gx9_snap_fmt_m(p, 0xFFFFFFFFu, 0);
    } else {
        p = gx9_snap_fmt_m(p, gx9_snap_diag.target_mm, 1);
    }
    *p++ = ' ';
    p = gx9_snap_fmt_m(p, gx9_snap_diag.near_mm, 0);
    *p++ = '-';
    p = gx9_snap_fmt_m(p, gx9_snap_diag.far_mm, (gx9_snap_diag.far_mm < 50000u) ? 1 : 0);
    *p = 0;
}

static uint32_t gx9_snap_hud_hash(void)
{
    if (gx9_snap_mode <= GX9_SNAP_OFF) return 0u;
    uint32_t h = ((uint32_t)gx9_snap_mode << 24) |
                 ((uint32_t)gx9_snap_diag.state << 20) |
                 ((uint32_t)((gx9_snap_diag.near_mm + 50u) / 100u) << 10) |
                 ((gx9_snap_diag.far_mm >= 50000u) ? 0x3FFu : (((gx9_snap_diag.far_mm + 50u) / 100u) & 0x3FFu));
    if (gx9_snap_mode == GX9_SNAP_HYPER) {
        h ^= (((gx9_snap_diag.hyp_mm + 50u) / 100u) << 14);
    }
    return h;
}

#endif /* GX9_SNAP_FOCUS_INC */
'''


def patch_pages_for_105a(s: str) -> str:
    old_decl = 'static void gx9_flash_ui_changed(item *it) { (void)it; gx9_natmenu_note_flash_cfg_changed(); }\n'
    new_decl = (
        old_decl
        + 'extern int gx9_snap_mode;\n'
        + 'extern void gx9_natmenu_note_snap_changed(void);\n'
        + 'static const char *const GX9_SNAP_MODES[] = {"关", "超焦距", "1.0m", "1.5m", "2.0m", "2.5m", "5.0m", "无穷远"};\n'
        + 'static void gx9_snap_ui_changed(item *it) { (void)it; gx9_natmenu_note_snap_changed(); }\n'
    )
    assert old_decl in s, "pages.c: missing gx9_flash_ui_changed anchor"
    s = s.replace(old_decl, new_decl, 1)

    old_item = ' {"闪光曝光锁", IT_CHOICE, FL_NEW, IC_SHUTTER_SPEED, &gx9_fel_mode, GX9_FEL_MODES, 3, 0,0,0,0, gx9_flash_ui_changed, 0, "短按 AF/AE LOCK 锁定 TTL 闪光功率，无预闪触发", 0},'
    new_item = (
        old_item + '\n'
        + ' {"快拍对焦", IT_CHOICE, FL_NEW, IC_CENTER_FOCUS_STRONG, &gx9_snap_mode, GX9_SNAP_MODES, 8, 0,0,0,0, gx9_snap_ui_changed, 0, "固定距离或超焦距锁焦，无延迟直拍不对焦", 0},'
    )
    assert old_item in s, "pages.c: missing FEL menu item anchor"
    s = s.replace(old_item, new_item, 1)
    return s


def patch_natmenu_for_105a(s: str) -> str:
    # 1. Version string 1.0.2D-X -> 1.0.5A
    assert '"V1.0.2D-X"' in s and '"Ver.1.0.2D-X"' in s
    s = s.replace('"V1.0.2D-X"', f'"V{VERSION}"', 1).replace('"Ver.1.0.2D-X"', f'"Ver.{VERSION}"', 1)
    old_nm_sd = "    if (*(volatile uint8_t *)0x0611D1CCu != 5u) return; /* RTOS SD Drive 0 must be mounted */"
    new_nm_sd = "    extern int gx9_sd_bg_safe_now(int is_write);\n    if (!gx9_sd_bg_safe_now(1)) return; /* 1.0.4A Unified SD Safe-Window Gate */"
    assert old_nm_sd in s
    s = s.replace(old_nm_sd, new_nm_sd, 1)

    # 2. Extern declarations & change notifier
    old_ext = "extern int              gx9_fel_mode;"
    new_ext = (
        old_ext + "\n"
        + "extern int              gx9_snap_mode;\n"
        + "extern void             gx9_snap_request_seek(void);\n"
        + "extern void             gx9_snap_reset(void);\n"
        + "static uint8_t          g_nm_boot_snap_mode   = 0u;"
    )
    assert old_ext in s
    s = s.replace(old_ext, new_ext, 1)

    # 3. Save gx9_snap_mode in upper nibble of s.waveform_enc & boot default in bits 1..3 of s.last_on_nova
    #    (100% backward-compatible with 1.0.4A GX9NM.CFG where upper bits were 0!)
    old_last_save = "    s.last_on_nova = g_nm_last_on_nova ? 1u : 0u;"
    new_last_save = "    s.last_on_nova = (uint8_t)((g_nm_last_on_nova ? 1u : 0u) | ((g_nm_boot_snap_mode & 7u) << 1));"
    assert old_last_save in s, "natmenu: missing s.last_on_nova save anchor"
    s = s.replace(old_last_save, new_last_save, 1)

    old_wf_save = "    s.waveform_enc = gx9_waveform_on ? 2u : 1u;"
    new_wf_save = "    s.waveform_enc = (uint8_t)((gx9_waveform_on ? 2u : 1u) | ((uint8_t)(nm_clamp(gx9_snap_mode, 0, 7) & 7) << 4));"
    assert old_wf_save in s
    s = s.replace(old_wf_save, new_wf_save, 1)

    # 4. Load gx9_snap_mode & g_nm_boot_snap_mode cleanly in nm_state_load (both boot_mode==0 and boot_mode==1!)
    old_last_load = "        g_nm_last_on_nova = s.last_on_nova ? 1u : 0u;"
    new_last_load = (
        "        g_nm_last_on_nova   = (s.last_on_nova & 1u) ? 1u : 0u;\n"
        "        g_nm_boot_snap_mode = (uint8_t)((s.last_on_nova >> 1) & 7u);"
    )
    assert old_last_load in s, "natmenu: missing s.last_on_nova load anchor"
    s = s.replace(old_last_load, new_last_load, 1)

    old_wf_load1 = "            if (s.waveform_enc == 1u || s.waveform_enc == 2u) {\n                gx9_waveform_on = (s.waveform_enc == 2u) ? 1 : 0;"
    new_wf_load1 = (
        "            uint8_t wf_lo = (uint8_t)(s.waveform_enc & 0x0Fu);\n"
        "            uint8_t snap_hi = (uint8_t)((s.waveform_enc >> 4) & 7u);\n"
        "            gx9_snap_mode = nm_clamp((int)snap_hi, 0, 7);\n"
        "            if (gx9_snap_mode > 0) gx9_snap_request_seek();\n"
        "            if (wf_lo == 1u || wf_lo == 2u) {\n"
        "                gx9_waveform_on = (wf_lo == 2u) ? 1 : 0;"
    )
    assert old_wf_load1 in s, "natmenu: missing waveform_enc load anchor"
    s = s.replace(old_wf_load1, new_wf_load1, 1)

    old_boot_else = "            if (g_nm_boot_wf_enc == 1u || g_nm_boot_wf_enc == 2u) {\n                gx9_waveform_on = (g_nm_boot_wf_enc == 2u) ? 1 : 0;\n            }"
    new_boot_else = (
        old_boot_else + "\n"
        "            gx9_snap_mode = nm_clamp((int)g_nm_boot_snap_mode, 0, 7);\n"
        "            if (gx9_snap_mode > 0) gx9_snap_request_seek();"
    )
    assert old_boot_else in s, "natmenu: missing boot_mode==1 load anchor"
    s = s.replace(old_boot_else, new_boot_else, 1)

    # 5. Reset gx9_snap_mode specifically inside gx9_natmenu_on_reset() (NOT nm_state_load!)
    old_rst = "    gx9_flash_fel_unlock(1);\n    gx9_flash_fel_on_mode_changed();\n#endif"
    new_rst = "    gx9_flash_fel_unlock(1);\n    gx9_flash_fel_on_mode_changed();\n#endif\n    gx9_snap_reset();\n    g_nm_boot_snap_mode   = 0u;"
    assert s.count(old_rst) == 1, f"natmenu: expected unique gx9_natmenu_on_reset anchor, got {s.count(old_rst)}"
    s = s.replace(old_rst, new_rst, 1)

    # 5b. Sync gx9_snap_mode in gx9_natmenu_on_boot_save_default / restore_default & Category 3 summary
    old_bsave = "    g_nm_boot_wf_enc = gx9_waveform_on ? 2u : 1u;"
    new_bsave = "    g_nm_boot_wf_enc = gx9_waveform_on ? 2u : 1u;\n    g_nm_boot_snap_mode = (uint8_t)nm_clamp(gx9_snap_mode, 0, 7);"
    assert old_bsave in s, "natmenu: missing gx9_natmenu_on_boot_save_default anchor"
    s = s.replace(old_bsave, new_bsave, 1)

    old_brest = "    if (g_nm_boot_wf_enc == 1u || g_nm_boot_wf_enc == 2u) {\n        gx9_waveform_on = (g_nm_boot_wf_enc == 2u) ? 1 : 0;\n        if (!gx9_waveform_on) gx9_waveform_withdraw();\n    }"
    new_brest = (
        old_brest + "\n"
        "    gx9_snap_mode = nm_clamp((int)g_nm_boot_snap_mode, 0, 7);\n"
        "    if (gx9_snap_mode > 0) gx9_snap_request_seek();"
    )
    assert old_brest in s, "natmenu: missing gx9_natmenu_on_boot_restore_default anchor"
    s = s.replace(old_brest, new_brest, 1)

    old_cat3_sum = '    case 3: /* 曝光与数字 ND */\n        if (gx9_nd_choice > 0) {'
    new_cat3_sum = (
        '    case 3: /* 曝光与数字 ND */\n'
        '        if (gx9_snap_mode > 0) {\n'
        '            static const char *const sms[] = { "OFF", "SNAP H", "SNAP 1m", "SNAP 1.5m", "SNAP 2m", "SNAP 2.5m", "SNAP 5m", "SNAP INF" };\n'
        '            strcpy(out, sms[nm_clamp(gx9_snap_mode, 0, 7)]);\n'
        '        } else if (gx9_nd_choice > 0) {'
    )
    assert old_cat3_sum in s, "natmenu: missing case 3 summary anchor"
    s = s.replace(old_cat3_sum, new_cat3_sum, 1)

    # 6. Add gx9_natmenu_note_snap_changed() using nm_mark_pos_dirty() so nm_idle_lv_save_tick()
    #    reliably flushes A:\GX9NM.CFG after menu closes (never blocked by menu-open SD safe gate!)
    old_fn = "void gx9_natmenu_note_flash_cfg_changed(void)\n{"
    idx = s.find(old_fn)
    assert idx != -1, "natmenu: missing gx9_natmenu_note_flash_cfg_changed"
    end_brace = s.find("\n}\n", idx)
    assert end_brace != -1
    snap_fn = (
        "\n\nvoid gx9_natmenu_note_snap_changed(void)\n"
        "{\n"
        "    gx9_snap_mode = nm_clamp(gx9_snap_mode, 0, 7);\n"
        "    if (gx9_snap_mode > 0) gx9_snap_request_seek();\n"
        "    nm_mark_pos_dirty();\n"
        "    g_need_redraw = 1u;\n"
        "}\n"
    )
    s = s[:end_brace + 3] + snap_fn + s[end_brace + 3:]

    # 7. Expose "快拍对焦" at the VERY TOP of Native Stock Menu category 3 ("曝光与快门", Page 1 Row 0!)
    old_cat3 = '            "Exposure comp. in M", "高光保护", "数字 ND", "ND 对齐", "波谷快门",'
    new_cat3 = '            "快拍对焦", "Exposure comp. in M", "高光保护", "数字 ND", "ND 对齐", "波谷快门",'
    assert old_cat3 in s, "natmenu: missing k_cat3 anchor"
    s = s.replace(old_cat3, new_cat3, 1)
    return s


def patch_waveform_for_105a(s: str) -> str:
    # 1. Expand TL_SU_H 50 -> 104 (LCD y=48..151, EVF y=68..171) and place 2-slot TL_SAVE_UNDER_PA
    #    (2 * 284 * 104 * 4 = 236,288 B = 0x39B00 B) in verified free High-DDR gap 0x1BA30000..0x1BA69AFF
    #    (above NOVA_FB1_PA 0x1B7D0000..0x1BA27FFF, >985 KiB below 0x1BB60000); keep TR_SAVE_UNDER_PA @ 0x1B79A000.
    old_su = (
        "#define TL_SAVE_UNDER_PA 0x1B79A000u\n"
        "#define TR_SAVE_UNDER_PA 0x1B7B6000u\n"
        "enum {\n"
        "    TL_SU_X = 116, TL_SU_Y = 48, TL_SU_W = 284, TL_SU_H = 50,\n"
        "    TR_SU_X = 716, TR_SU_Y = 36, TR_SU_W = 140, TR_SU_H = 30\n"
        "};"
    )
    new_su = (
        "#define TR_SAVE_UNDER_PA 0x1B79A000u\n"
        "#define TL_SAVE_UNDER_PA 0x1BA30000u\n"
        "enum {\n"
        "    TL_SU_X = 116, TL_SU_Y = 48, TL_SU_W = 284, TL_SU_H = 104,\n"
        "    TR_SU_X = 716, TR_SU_Y = 36, TR_SU_W = 140, TR_SU_H = 30,\n"
        "    TL_MODE_OFF       = 0,\n"
        "    TL_MODE_SNAP_HIDE = 1, /* Snap Focus active: cleanly erase redundant stock [PEAK] L/H */\n"
        "    TL_MODE_SHIFT_R1  = 2, /* Physical MF + 1-line badge: shift stock [PEAK] L/H below Row 1 */\n"
        "    TL_MODE_SHIFT_R2  = 3  /* Physical MF + 2-line LUT/Film: shift stock [PEAK] L/H below Row 2 (y=99) */\n"
        "};"
    )
    assert old_su in s, "waveform: missing TL_SU_H anchor"
    s = s.replace(old_su, new_su, 1)

    # 2. Preserve full tl_on mode (0..3) in g_tl_slot_on[idx]
    old_latch = "    g_tl_slot_on[idx] = tl_on ? 1u : 0u;"
    new_latch = "    g_tl_slot_on[idx] = (uint8_t)((tl_on >= 0 && tl_on <= 3) ? tl_on : (tl_on ? 1 : 0));"
    assert old_latch in s, "waveform: missing gx9_status_latch_hud_slot anchor"
    s = s.replace(old_latch, new_latch, 1)

    # 3. Dedicated Top-Left Save-Under compositor with smart MF [PEAK] L/H erase (Snap Focus) & relocation (Physical MF)
    old_sync = """void gx9_hud_sync_plane6_overlays(uint32_t osd_pa, const uint32_t *desc, const uint32_t *hud_cached,
                                  int wf_on, int wx, int wy, int fl_on, int tl_on, int tr_on)
{
    /* Phase 1: Restore any withdrawn layer(s) FIRST */
    if (!wf_on) gx9_waveform_sync_plane6_desc(osd_pa, desc, 0, 0, 0, 0);
    if (!fl_on) gx9_float_sync_plane6_desc(osd_pa, desc, 0, 0);
    if (!tl_on) gx9_rect_su_sync(osd_pa, desc, 0, 0, g_tl_su, TL_SAVE_UNDER_PA, TL_SU_X, TL_SU_Y, TL_SU_W, TL_SU_H, 170, 68);
    if (!tr_on) gx9_rect_su_sync(osd_pa, desc, 0, 0, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 972, 54);
    /* Phase 2: Capture clean stock OSD & stamp active layer(s) SECOND */
    if (wf_on)  gx9_waveform_sync_plane6_desc(osd_pa, desc, hud_cached, wf_on, wx, wy);
    if (fl_on)  gx9_float_sync_plane6_desc(osd_pa, desc, hud_cached, fl_on);
    if (tl_on)  gx9_rect_su_sync(osd_pa, desc, hud_cached, 1, g_tl_su, TL_SAVE_UNDER_PA, TL_SU_X, TL_SU_Y, TL_SU_W, TL_SU_H, 170, 68);
    if (tr_on)  gx9_rect_su_sync(osd_pa, desc, hud_cached, 1, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 972, 54);
}"""
    new_sync = """static void gx9_tl_su_sync(uint32_t osd_pa, const uint32_t *desc, const uint32_t *hud_cached,
                           int tl_mode, int stamp_hud)
{
    if (!gx9_wf_is_stock_osd_pa(osd_pa)) return;

    uint32_t dst_stride = GX9_OSD_STRIDE;
    int cw = (int)GX9_OSD_W, ch = (int)GX9_OSD_H;
    gx9_wf_geom_from_desc(desc, &dst_stride, &cw, &ch);

    const int rw = TL_SU_W, rh = TL_SU_H;
    int is_evf = (cw == 1280 && ch == 720) ? 1 : 0;
    int dst_x = is_evf ? 170 : TL_SU_X;
    int dst_y = is_evf ? 68  : TL_SU_Y;
    int in_mf = (*(const volatile uint8_t *)0x0613B8DBu == 3u) ? 1 : 0;

    int on = (tl_mode > 0) ? 1 : 0;
    if (!is_evf && (cw < TL_SU_X + rw || ch < TL_SU_Y + rh)) on = 0;
    if (stamp_hud && !hud_cached) on = 0;
    /* On QEMU host (stamp_hud == 0), pvc02v blends hud_cached separately; only touch Plane 6 when MF [PEAK] erase/shift is active */
    if (!stamp_hud && !in_mf) on = 0;

    uint32_t peak_w  = is_evf ? 178u : 120u; /* LCD x=116..235 (70px left of stock [E] @ x>=305) */
    uint32_t peak_y0 = is_evf ? 22u  : 12u;  /* LCD y=60..97 (encloses stock [PEAK] L/H y=65..94) */
    uint32_t peak_y1 = is_evf ? 77u  : 50u;
    uint32_t peak_shift = 0u;
    int erase_peak = 0;
    if (on && in_mf) {
        erase_peak = 1;
        if (tl_mode == TL_MODE_SHIFT_R2) {
            peak_shift = is_evf ? 26u : 34u; /* LCD y=65->99 (cleanly beneath 2-line LUT/Film name) */
        } else if (tl_mode == TL_MODE_SHIFT_R1) {
            peak_shift = is_evf ? 4u  : 12u; /* LCD y=65->77 (cleanly beneath 1-line Row 1 tag) */
        }
    }

    while (__sync_lock_test_and_set(&g_wf_p6_lock, 1u)) {
        __asm__ volatile ("nop");
    }

    uint32_t *db = (uint32_t *)(unsigned long)osd_pa;
    uint32_t *su_base = (uint32_t *)(unsigned long)TL_SAVE_UNDER_PA;
    int match = -1;
    for (int k = 0; k < 2; k++) {
        if (g_tl_su[k].valid && g_tl_su[k].pa == osd_pa) {
            match = k;
            break;
        }
    }

    if (match >= 0) {
        gx9_wf_su_t *s = &g_tl_su[match];
        uint32_t s_st = (s->stride >= 640u && s->stride <= 2560u) ? (uint32_t)s->stride : GX9_OSD_STRIDE;
        uint32_t cur_h = gx9_rect_fnv_db(db, s_st, (uint32_t)s->x, (uint32_t)s->y, (uint32_t)rw, (uint32_t)rh);
        if (cur_h != s->sig_tl) {
            s->valid = 0u;
            match = -1;
        } else if (!on || (int)s->x != dst_x || (int)s->y != dst_y || s_st != dst_stride) {
            const uint32_t *sp = su_base + (uint32_t)match * (uint32_t)(rw * rh);
            for (uint32_t dy = 0; dy < (uint32_t)rh; dy++) {
                memcpy(db + (uint32_t)(s->y + dy) * s_st + (uint32_t)s->x,
                       sp + dy * (uint32_t)rw,
                       (uint32_t)rw * 4u);
            }
            s->valid = 0u;
            match = -1;
        }
    }

    if (on && (!stamp_hud || hud_cached) &&
        dst_x >= 0 && dst_x + rw <= cw &&
        dst_y >= 0 && dst_y + rh <= ch) {
        if (match < 0) {
            int slot = (!g_tl_su[0].valid) ? 0 :
                       (!g_tl_su[1].valid) ? 1 :
                       (g_tl_su[0].age >= g_tl_su[1].age ? 0 : 1);
            uint32_t *dp = su_base + (uint32_t)slot * (uint32_t)(rw * rh);
            for (uint32_t dy = 0; dy < (uint32_t)rh; dy++) {
                memcpy(dp + dy * (uint32_t)rw,
                       db + ((uint32_t)dst_y + dy) * dst_stride + (uint32_t)dst_x,
                       (uint32_t)rw * 4u);
            }
            g_tl_su[slot].pa     = osd_pa;
            g_tl_su[slot].x      = (uint16_t)dst_x;
            g_tl_su[slot].y      = (uint16_t)dst_y;
            g_tl_su[slot].stride = (uint16_t)dst_stride;
            g_tl_su[slot].valid  = 1u;
            g_tl_su[slot].age    = 0u;
            g_tl_su[slot ^ 1].age++;
            match = slot;
        }

        const uint32_t *sp_base = su_base + (uint32_t)match * (uint32_t)(rw * rh);
        for (uint32_t dy = 0; dy < (uint32_t)rh; dy++) {
            uint32_t *dst_row = db + ((uint32_t)dst_y + dy) * dst_stride + (uint32_t)dst_x;
            const uint32_t *src_row = (stamp_hud && hud_cached)
                ? (hud_cached + ((uint32_t)TL_SU_Y + dy) * GX9_OSD_W + (uint32_t)TL_SU_X)
                : (const uint32_t *)0;
            const uint32_t *sp_row  = sp_base + dy * (uint32_t)rw;
            int in_orig_y  = (erase_peak && dy >= peak_y0 && dy < peak_y1);
            int in_shift_y = (peak_shift > 0u && dy >= peak_y0 + peak_shift && dy < peak_y1 + peak_shift);
            const uint32_t *sp_shift_row = in_shift_y ? (sp_base + (dy - peak_shift) * (uint32_t)rw) : (const uint32_t *)0;
            for (uint32_t dx = 0; dx < (uint32_t)rw; dx++) {
                uint32_t bg_px = (in_orig_y && dx < peak_w) ? 0u : sp_row[dx];
                if (in_shift_y && dx < peak_w) {
                    uint32_t moved = sp_shift_row[dx];
                    if (moved != 0u) bg_px = moved;
                }
                uint32_t px = src_row ? src_row[dx] : 0u;
                dst_row[dx] = px ? px : bg_px;
            }
        }
        g_tl_su[match].sig_tl = gx9_rect_fnv_db(db, dst_stride, (uint32_t)dst_x, (uint32_t)dst_y, (uint32_t)rw, (uint32_t)rh);
    }

    __asm__ volatile ("dsb sy" ::: "memory");
    __sync_lock_release(&g_wf_p6_lock);
}

void gx9_tl_peak_sync_qemu(uint32_t osd_pa, const uint32_t *desc, int tl_mode)
{
    gx9_tl_su_sync(osd_pa, desc, (const uint32_t *)0, tl_mode, 0);
}

void gx9_hud_sync_plane6_overlays(uint32_t osd_pa, const uint32_t *desc, const uint32_t *hud_cached,
                                  int wf_on, int wx, int wy, int fl_on, int tl_on, int tr_on)
{
    /* Phase 1: Restore any withdrawn layer(s) FIRST */
    if (!wf_on) gx9_waveform_sync_plane6_desc(osd_pa, desc, 0, 0, 0, 0);
    if (!fl_on) gx9_float_sync_plane6_desc(osd_pa, desc, 0, 0);
    if (!tl_on) gx9_tl_su_sync(osd_pa, desc, 0, 0, 1);
    if (!tr_on) gx9_rect_su_sync(osd_pa, desc, 0, 0, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 972, 54);
    /* Phase 2: Capture clean stock OSD & stamp active layer(s) SECOND */
    if (wf_on)  gx9_waveform_sync_plane6_desc(osd_pa, desc, hud_cached, wf_on, wx, wy);
    if (fl_on)  gx9_float_sync_plane6_desc(osd_pa, desc, hud_cached, fl_on);
    if (tl_on)  gx9_tl_su_sync(osd_pa, desc, hud_cached, tl_on, 1);
    if (tr_on)  gx9_rect_su_sync(osd_pa, desc, hud_cached, 1, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 972, 54);
}"""
    assert old_sync in s, "waveform: missing gx9_hud_sync_plane6_overlays anchor"
    s = s.replace(old_sync, new_sync, 1)

    # 4. Also sync QEMU Plane 6 [PEAK] erase/relocate when gx9_waveform_push_front_hw fires
    old_qemu_ret = """void gx9_waveform_push_front_hw(uint32_t active_slot)
{
    if (gx9_is_qemu_host()) return;"""
    new_qemu_ret = """void gx9_waveform_push_front_hw(uint32_t active_slot)
{
    if (gx9_is_qemu_host()) {
        if (gx9_natmenu_is_open() || gx9_natmenu_owns_osd()) return;
        int q_tl = (active_slot >= 1u && active_slot <= 2u) ? (int)g_tl_slot_on[active_slot - 1u] : 0;
        const uint32_t *qd0 = (const uint32_t *)0x05F8D890u;
        if (qd0[2] == 6u && gx9_wf_is_stock_osd_pa(qd0[3])) {
            gx9_tl_peak_sync_qemu(qd0[3], qd0, q_tl);
        }
        return;
    }"""
    assert old_qemu_ret in s, "waveform: missing gx9_waveform_push_front_hw QEMU guard"
    return s.replace(old_qemu_ret, new_qemu_ret, 1)


def patch_hud_badges_for_105a(s: str) -> str:
    old_end = """            tl_on = 1;
        }
    }

    /* Top-right battery % / voltage directly beneath stock battery icon (no dark capsule pill) */"""
    new_end = """            tl_on = 1;
        }
        /* Native stock [SNAP] badge + distance + live DOF range (Row 3 @ y=99 when LUT/Film active, else y=51) */
        if (disp_ok && gx9_snap_mode > 0) {
            int snap_x = 119;
            int snap_y = (primary_layout != 0) ? 99 : 51;
            u32 snap_col = (gx9_snap_diag.state == GX9_SNAP_ST_NOLENS) ? HUD_COL_RED :
                           (gx9_snap_diag.state == GX9_SNAP_ST_LOCKED) ? HUD_COL_AMBER : HUD_COL_WHITE;
            hud_draw_stock_box_tag(fb_rgba, snap_x, snap_y, 46, 21, "SNAP", snap_col);
            char slbl[28];
            gx9_snap_format_hud(slbl, (int)sizeof(slbl));
            if (slbl[0]) {
                hud_draw_outlined_text(fb_rgba, snap_x + 50, snap_y - 1, 218, 23,
                                       &F_SM, 2, 17, slbl, snap_col, 212, 0);
            }
            tl_on = 1;
        }
        if (tl_on) {
            if (gx9_snap_mode > 0) {
                tl_on = TL_MODE_SNAP_HIDE; /* Option 2: hide redundant stock [PEAK] L/H during Snap Focus */
            } else if (primary_layout == 2) {
                tl_on = TL_MODE_SHIFT_R2;  /* Option 2: shift stock [PEAK] L/H below LUT/Film name in physical MF */
            } else {
                tl_on = TL_MODE_SHIFT_R1;  /* Option 2: nudge stock [PEAK] L/H below 1-line Row 1 tag in physical MF */
            }
        }
    }

    /* Top-right battery % / voltage directly beneath stock battery icon (no dark capsule pill) */"""
    assert old_end in s, "hud_badges: missing [FEL] end anchor"
    return s.replace(old_end, new_end, 1)


def patch_plat_for_105a(s: str) -> str:
    # 1. Include gx9_snap_focus.inc right after gx9_flash.inc
    old_inc = '#include "gx9_flash.inc"'
    new_inc = '#include "gx9_flash.inc"\n#include "gx9_snap_focus.inc"'
    assert old_inc in s, "plat.c: missing gx9_flash.inc anchor"
    s = s.replace(old_inc, new_inc, 1)

    # 2. Include gx9_snap_mode in has_any & HUD hash in update_closed_hud()
    old_has = "int has_any = fl_open || look_badge_on || (chip_kind != 0) || (batt_on != 0 && disp_ok_now) || (gkind != 0) ||"
    new_has = "int has_any = fl_open || look_badge_on || (gx9_snap_mode > 0 && disp_ok_now) || (chip_kind != 0) || (batt_on != 0 && disp_ok_now) || (gkind != 0) ||"
    assert old_has in s, "plat.c: missing has_any anchor"
    s = s.replace(old_has, new_has, 1)

    old_hash = "((uint32_t)cfg.hud << 25) ^ ((uint32_t)fl_open << 26);"
    new_hash = "((uint32_t)cfg.hud << 25) ^ ((uint32_t)fl_open << 26) ^ ((uint32_t)(*(const volatile uint8_t *)GX9_SNAP_UI_FMODE_PA == 3u) << 27) ^ gx9_snap_hud_hash();"
    assert old_hash in s, "plat.c: missing hud hash anchor"
    s = s.replace(old_hash, new_hash, 1)

    # 2b. On QEMU host (io->magic == NOVA_IO_MAGIC), also sync Plane 6 [PEAK] erase/shift on AVIO commit
    old_avio_qemu = """                    if (g_hud_active_slot != 0u && io->nova_hud_pa != 0u &&
                        g_plain_stable_ticks >= 25u && (desc[3] & 3u) == 0u) {
                        gx9_hud_blend_onto_osd(desc[3], desc);
                    } else {
                        gx9_hud_sync_plane6_overlays(desc[3], desc, 0, 0, 0, 0, 0, 0, 0);
                    }
                }"""
    new_avio_qemu = old_avio_qemu + """ else {
                    uint32_t qslot = g_hud_active_slot;
                    int q_tl = (qslot >= 1u && qslot <= 2u && io->nova_hud_pa != 0u && g_plain_stable_ticks >= 25u)
                        ? (int)g_tl_slot_on[qslot - 1u] : 0;
                    if ((desc[3] & 3u) == 0u) {
                        gx9_tl_peak_sync_qemu(desc[3], desc, q_tl);
                    }
                }"""
    assert old_avio_qemu in s, "plat.c: missing gx9_avio_commit_hook QEMU branch anchor"
    s = s.replace(old_avio_qemu, new_avio_qemu, 1)

    # 2c. Ensure EVF fast_flip_hook & zoom_hook withdraw ALL 4 Save-Under layers (not just waveform) on dual-buffered EVF
    for old_wonly, new_all4 in [
        ("gx9_waveform_sync_plane6_desc(desc[3], desc, 0, 0, 0, 0);", "gx9_hud_sync_plane6_overlays(desc[3], desc, 0, 0, 0, 0, 0, 0, 0);"),
        ("gx9_waveform_sync_plane6_desc(desc[5], d1_zm, 0, 0, 0, 0);", "gx9_hud_sync_plane6_overlays(desc[5], d1_zm, 0, 0, 0, 0, 0, 0, 0);"),
        ("gx9_waveform_sync_plane6_desc(pkt[2], d1_ff, 0, 0, 0, 0);", "gx9_hud_sync_plane6_overlays(pkt[2], d1_ff, 0, 0, 0, 0, 0, 0, 0);"),
    ]:
        assert old_wonly in s, f"plat.c: missing EVF/zoom withdraw anchor {old_wonly}"
        s = s.replace(old_wonly, new_all4, 1)

    # 3. Call gx9_snap_tick() inside nova_tick(key_status) (gated against ✨ Native Menu too!)
    #    and immediately refresh HUD within 10 ms whenever aperture / DOF / lock state changes!
    old_tick = "    uint32_t cur_ptr = GX9_OSD_FRONT_PTR;"
    new_tick = (
        "    gx9_snap_tick(key_status, p_plain_shooting(), menu_is_open() || gx9_natmenu_is_open() || gx9_natmenu_owns_osd(), p_recording(), g_plain_stable_ticks);\n"
        "    uint32_t cur_ptr = GX9_OSD_FRONT_PTR;"
    )
    assert old_tick in s, "plat.c: missing nova_tick anchor"
    s = s.replace(old_tick, new_tick, 1)

    old_fl_poll = "        if (gx9_flash_poll(keys, is_open) && g_plain_stable_ticks >= 25u) {\n            update_closed_hud(1);\n        }"
    new_fl_poll = (
        old_fl_poll + "\n"
        "        if (gx9_snap_take_hud_dirty() && g_plain_stable_ticks >= 25u) {\n"
        "            update_closed_hud(1);\n"
        "        }"
    )
    assert old_fl_poll in s, "plat.c: missing gx9_flash_poll HUD anchor"
    s = s.replace(old_fl_poll, new_fl_poll, 1)
    return s


def verify_all_baselines() -> None:
    b104.verify_protected_baselines()
    p104 = ROOT / "_build/gx9_nova/releases/1.0.4A/GX9LDR.BIN"
    if p104.exists():
        got = hashlib.sha256(p104.read_bytes()).hexdigest()
        assert got == RELEASE_104A_SHA256, f"PROTECTED 1.0.4A RELEASE MODIFIED: {got}"


def main() -> None:
    verify_all_baselines()
    OBJ_OUT.mkdir(parents=True, exist_ok=True)
    print(f"[build_gx9_v105a] Building isolated GX9 NOVA {VERSION} -> {OUT}")

    # Generate 1.0.4A base transformed sources, then layer 1.0.5A Snap Focus cleanly on top
    natmenu_src = patch_natmenu_for_105a((ROOT / "nova/gx9_natmenu.inc").read_text(encoding="utf-8"))
    float_src = b104.make_float_card_nat_source()
    wf_src = patch_waveform_for_105a(b104.make_waveform_nat_source())
    badges_src = patch_hud_badges_for_105a(b104.make_native_hud_badges_source())
    flash_src = b104.make_flash_nat_source()
    snap_src = make_snap_focus_inc()
    pages_src = patch_pages_for_105a(b104.make_pages_nat_source())
    plat_src = patch_plat_for_105a(b104.make_plat_nat_source())
    feat_src = b104.make_feat_nat_source()
    ui_stubs_src = b104.make_ui_stubs_source()

    (OBJ_OUT / "gx9_natmenu.inc").write_text(natmenu_src, encoding="utf-8")
    (OBJ_OUT / "gx9_float_card_nat.inc").write_text(float_src, encoding="utf-8")
    (OBJ_OUT / "gx9_waveform.inc").write_text(wf_src, encoding="utf-8")
    (OBJ_OUT / "gx9_native_hud_badges.inc").write_text(badges_src, encoding="utf-8")
    (OBJ_OUT / "gx9_flash.inc").write_text(flash_src, encoding="utf-8")
    snap_inc = OBJ_OUT / "gx9_snap_focus.inc"
    snap_inc.write_text(snap_src, encoding="utf-8")

    inc_text = "\n".join([
        natmenu_src, float_src, wf_src, badges_src, flash_src,
        snap_src, pages_src, plat_src, feat_src, ui_stubs_src,
    ])

    feat_h = OBJ_OUT / "feat.h"
    plat_c = OBJ_OUT / "gx9_plat_nat.c"
    cnh_c = OBJ_OUT / "cn_hooks_nat.c"
    cn_c = OBJ_OUT / "cn_nat.c"
    i18n_c = OBJ_OUT / "i18n_renamed_nat.c"
    lut3d_c = OBJ_OUT / "lut3d_nat.c"
    lutc_c = OBJ_OUT / "lutc_nat.c"
    cube_c = OBJ_OUT / "cube_nat.c"
    gfx_c = OBJ_OUT / "gfx_nat.c"
    feat_c = OBJ_OUT / "feat_nat.c"
    pages_c = OBJ_OUT / "pages_nat.c"
    assets_c = OBJ_OUT / "assets_nat.c"
    ui_stubs_c = OBJ_OUT / "ui_stubs_nat.c"
    stubs_c = OBJ_OUT / "stubs_nat.c"
    natmenu_inc = OBJ_OUT / "gx9_natmenu.inc"
    wf_inc = OBJ_OUT / "gx9_waveform.inc"
    hud_badges_inc = OBJ_OUT / "gx9_native_hud_badges.inc"

    feat_h.write_text(b104.make_feat_h_nat_source(), encoding="utf-8")
    plat_c.write_text(plat_src, encoding="utf-8")
    cnh_c.write_text(b104.make_cn_hooks_nat_source(inc_text), encoding="utf-8")
    cn_c.write_text(b104.make_cn_nat_source(), encoding="utf-8")
    i18n_c.write_text(b104.make_i18n_renamed_nat_source(), encoding="utf-8")
    lut3d_c.write_text(b104.make_lut3d_nat_source(), encoding="utf-8")
    lutc_c.write_text(b104.make_lutc_nat_source(), encoding="utf-8")
    cube_c.write_text(b104.make_cube_nat_source(), encoding="utf-8")
    gfx_c.write_text(b104.make_gfx_nat_source(), encoding="utf-8")
    feat_c.write_text(feat_src, encoding="utf-8")
    pages_c.write_text(pages_src, encoding="utf-8")
    assets_c.write_text(b104.make_slim_assets_source(), encoding="utf-8")
    ui_stubs_c.write_text(ui_stubs_src, encoding="utf-8")
    stubs_c.write_text(b104.make_stubs_nat_source(), encoding="utf-8")

    # Safety Gate: 0 Latin-1 mojibake (0 missing CJK glyphs already verified by make_cn_hooks_nat_source!)
    mojibake_hits = []
    for gen_p in (pages_c, feat_c, plat_c, natmenu_inc, wf_inc, hud_badges_inc, snap_inc):
        for ln_no, line in enumerate(gen_p.read_text(encoding="utf-8").splitlines(), 1):
            if '"' in line:
                bad = [ch for ch in line if 0x00C0 <= ord(ch) <= 0x00FF]
                if bad:
                    mojibake_hits.append(f"{gen_p.name}:{ln_no} ({bad[:4]!r})")
    assert not mojibake_hits, f"FATAL: Latin-1 mojibake leaked: {mojibake_hits[:10]}"
    print("  [Safety Gate] Verified 0 missing CJK glyphs & 0 Latin-1 mojibake across all generated sources")

    cflags = [
        "clang", "-target", "armv7-none-eabi", "-mcpu=cortex-a7", "-mthumb", "-O2",
        "-mfloat-abi=soft",
        "-ffreestanding", "-nostdlib", "-fno-builtin", "-fno-stack-protector",
        "-fno-jump-tables", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
        "-w", "-DCUBE_HOST", "-DCN_HOST", "-DNOVA_NO_S9", "-DGX9_ND_TEST", "-DGX9_FLASH_ENH",
        "-I", str(OBJ_OUT),
        "-I", str(ROOT / "nova"),
        "-I", str(ROOT / "nova/inc"),
        "-I", str(b104.NOVA_DEV / "cn/src"),
        "-I", str(b104.NOVA_DEV / "src"),
    ]

    # Build standalone Wi-Fi / Core-3 Guard @ 0x04761000
    wfgd_o = OBJ_OUT / "wifi_guard.o"
    wfgd_bin = OBJ_OUT / "wifi_guard.bin"
    b104.compile_soft_checked(cflags, ROOT / "nova/stub/wifi_guard.c", wfgd_o, ["-Oz"])
    subprocess.run(
        [sys.executable, str(ROOT / "nova/link_flat.py"), "0x04761000", str(wfgd_bin), str(wfgd_o)],
        stdout=subprocess.DEVNULL,
        check=True,
    )
    wfgd_bytes = wfgd_bin.read_bytes()
    assert 64 <= len(wfgd_bytes) <= 3584
    wfgd_rows = [",".join(f"0x{x:02x}u" for x in wfgd_bytes[i:i + 16]) for i in range(0, len(wfgd_bytes), 16)]
    (OBJ_OUT / "wifi_guard_blob.h").write_text(
        f"/* Auto-generated from wifi_guard.bin ({len(wfgd_bytes)} bytes @ 0x04761000) */\n"
        f"static const uint8_t g_wifi_guard_blob[{len(wfgd_bytes)}] = {{\n    "
        + ",\n    ".join(wfgd_rows)
        + "\n};\n",
        encoding="utf-8",
    )

    modules = [
        ("gx9_plat", plat_c, [
            "-Dp_plain_shooting=real_p_plain_shooting",
            "-Dp_file_write=real_p_file_write",
            "-Dp_file_remove=real_p_file_remove",
        ]),
        ("gfx", gfx_c, []),
        ("ui_stubs", ui_stubs_c, []),
        ("pages", pages_c, ["-Os"]),
        ("feat", feat_c, []),
        ("looks", b104.NOVA_DEV / "src/looks.c", []),
        ("assets", assets_c, []),
        ("lut3d", lut3d_c, []),
        ("cube", cube_c, ["-O2"]),
        ("filmdb", b104.NOVA_DEV / "src/filmdb.c", ["-Os"]),
        ("lutc", lutc_c, []),
        ("g9menu", b104.NOVA_DEV / "src/g9menu.c", ["-Os", "-Dg9p_tick=real_g9p_tick"]),
        ("cn", cn_c, []),
        ("cn_hooks", cnh_c, []),
        ("i18n_renamed", i18n_c, ["-Os"]),
        ("stubs", stubs_c, []),
        ("gx9_usb_route_r3", ROOT / "nova/gx9_usb_route_r3.c", []),
    ]

    link_objs = []
    for name, src_path, extra_flags in modules:
        dst_o = OBJ_OUT / f"{name}.o"
        b104.compile_soft_checked(cflags, src_path, dst_o, extra_flags)
        link_objs.append(str(dst_o))
    print(f"  [Safety Gate] Verified 0 VFP/NEON instructions across all {len(modules)} compiled modules")

    out_ldr = OUT / "GX9LDR.BIN"
    map_file = OBJ_OUT / "nova.map"
    disk_sz, bss_start, bss_end = b104.link_flat_strip_bss(link_objs, 0x00800000, out_ldr, map_file)

    ldr_bytes = out_ldr.read_bytes()
    assert len(ldr_bytes) == disk_sz
    assert bss_end <= 0x009F0000, f"GX9LDR.BIN RAM end {bss_end:#x} exceeds 0x009F0000!"
    sha = hashlib.sha256(ldr_bytes).hexdigest()
    print(f"  [Slim Gate] GX9LDR.BIN disk={len(ldr_bytes):,} B (stripped {bss_end - bss_start:,} B .bss: {bss_start:#x}..{bss_end:#x})")

    # Build isolated 0x04762000 loader stub + program_natmenu.bin + clean NAND + virtual SD card
    stub_o = OBJ_OUT / "loader_stub_2000.o"
    stub_bin = OBJ_OUT / "loader_stub_2000.bin"
    b104.compile_soft_checked(cflags, ROOT / "nova/stub/loader_stub.c", stub_o)
    subprocess.run(
        [sys.executable, str(ROOT / "nova/link_flat.py"), "0x04762000", str(stub_bin), str(stub_o)],
        stdout=subprocess.DEVNULL,
        check=True,
    )
    stub_bytes = stub_bin.read_bytes()
    assert len(stub_bytes) <= 0x2000

    prog_base = 0x03E80000
    hook_addr = 0x041B5C12
    stub_addr = 0x04762000
    hook_off = hook_addr - prog_base
    stub_off = stub_addr - prog_base
    disp = stub_addr - (hook_addr + 4)
    u = disp & 0x1FFFFFF
    s_bit = (u >> 24) & 1
    i1 = (u >> 23) & 1
    i2 = (u >> 22) & 1
    j1 = (1 - i1) ^ s_bit
    j2 = (1 - i2) ^ s_bit
    bl_bytes = struct.pack(
        "<HH",
        0xF000 | (s_bit << 10) | ((u >> 12) & 0x3FF),
        0xD000 | (j1 << 13) | (j2 << 11) | ((u >> 1) & 0x7FF),
    )

    in_prog = ROOT / "_build/gx9_full/program.bin"
    out_prog = OUT / "program_natmenu.bin"
    prog_buf = bytearray(in_prog.read_bytes())
    assert bytes(prog_buf[hook_off:hook_off + 4]) == bytes.fromhex("fff748fe")
    prog_buf[hook_off:hook_off + 4] = bl_bytes
    prog_buf[stub_off:stub_off + len(stub_bytes)] = stub_bytes
    out_prog.write_bytes(prog_buf)

    in_flash = ROOT / "_build/gx9_flash_full.bin"
    clean_flash = OUT / "gx9_flash_natmenu_clean.bin"
    run_flash = OUT / "gx9_flash_natmenu_run.bin"
    shutil.copyfile(in_flash, clean_flash)

    def patch_nand_bytes(flash_p: Path, p_off: int, payload: bytes) -> None:
        with flash_p.open("r+b") as f:
            pos = 0
            while pos < len(payload):
                cur = p_off + pos
                page_idx = (0x80000 // 2048) + (cur // 2048)
                in_page = cur % 2048
                take = min(len(payload) - pos, 2048 - in_page)
                f.seek(page_idx * 2112 + in_page)
                f.write(payload[pos:pos + take])
                pos += take

    patch_nand_bytes(clean_flash, hook_off, bl_bytes)
    patch_nand_bytes(clean_flash, stub_off, stub_bytes)
    shutil.copyfile(clean_flash, run_flash)

    out_sd = OUT / "gx9_sdcard_natmenu.img"
    tmp_sd = OUT / "gx9_sdcard_natmenu.img.tmp"
    src_sd = ROOT / "_build/gx9_sdcard.img"  # always fresh contiguous FAT16 image!
    subprocess.run([
        sys.executable, str(ROOT / "nova/mk_nova_sdcard.py"),
        str(src_sd),
        str(tmp_sd),
        str(out_ldr),
        str(b104.BASE_NOVA / "NOVAZH.BIN"),
        str(b104.BASE_NOVA / "NOVALUTS.BIN"),
    ], check=True)
    tmp_sd.replace(out_sd)

    verify_all_baselines()
    print(f"[OK] Built {out_ldr} ({len(ldr_bytes):,} bytes, sha256={sha})")
    print(f"[OK] Built {out_prog} & {clean_flash}")
    print(f"[OK] Built {out_sd}")


if __name__ == "__main__":
    main()
