/* gx9_steady_1a.inc — Mode 1A V4.1 (Half-Press Stability HUD) + Mode 1B (Gyro Valley Shutter).
 *
 * Mode 1A:
 *   Lumix-Native Two-Stage Right-Angled Semi-Transparent Meter in Left Black Pillarbox
 *   (24x136 @ x=12..36, y=172..308, completely outside GX9 4:3 border x=46..47).
 *   Lower box (稳定区): White segmented bar. Upper box (超出不稳区): Yellow / Red.
 *   Zero VFP/float, zero gfx.o calls, zero IBIS/APU writes.
 *
 * Mode 1B (波谷快门):
 *   Unified hook at 0x041B5C2C (bl 0x041B5150, Task 0x08) — the single exclusive S2
 *   convergence point for both fast=0 (10ms) and fast=1 (async GPIO 0xE001).
 *   Temporarily masks S2 while preserving S1 AF/AE lock:
 *       *raw_ptr = (orig_ks & ~2u) | 1u;
 *       0x041B5150(out_ptr, raw_ptr, fast);
 *       *raw_ptr = orig_ks;
 *   Wait is strictly bounded (<= 300 ms standard / smart, <= 120 ms short-gate) using
 *   hardware 1.6875 MHz timer 0x7F020024 + redundant 10 ms tick counter. Release-Cancels
 *   cleanly (0 phantom shots after finger lift). Zero IBIS/APU writes, zero VFP.
 */
#ifndef GX9_STEADY_1A_INC
#define GX9_STEADY_1A_INC

enum {
    ST1A_X = 12,
    ST1A_Y = 172,
    ST1A_W = 24,
    ST1A_H = 136,
    ST1A_LOW_MAX_H = 53,
    ST1A_UP_MAX_H  = 53,
    ST1A_BAR_MAX_H = 106,
    ST1A_GREEN = 0, /* Stable White (lower box only) */
    ST1A_AMBER = 1, /* Exceeded Yellow (upper box) */
    ST1A_RED   = 2, /* Shake Red (upper box) */
    ST1A_STALL_TICKS = 168750u /* 100 ms @ 1.6875 MHz */
};

enum {
    ST1B_IDLE  = 0,
    ST1B_WAIT  = 1,
    ST1B_FIRED = 2
};

enum {
    ST1B_REASON_NONE        = 0,
    ST1B_REASON_PASSTHROUGH = 1,
    ST1B_REASON_VALLEY      = 2,
    ST1B_REASON_TIMEOUT     = 3,
    ST1B_REASON_CANCEL      = 4,
    ST1B_REASON_ABORT       = 5
};

typedef void (*gx9_fw_key_pack_fn)(uint32_t *out_ptr, uint32_t *raw_ptr, uint32_t fast);
#define GX9_FW_KEY_PACK ((gx9_fw_key_pack_fn)0x041B5151u)

typedef struct {
    uint32_t clk;
    uint32_t raw_q4;
    uint32_t ema_q4;
    uint32_t state;
} gx9_st1a_hist_t;

typedef struct {
    uint32_t magic;          /* 0x31415354u "ST1A" */
    uint32_t struct_ver;     /* 4 */
    uint8_t  mode;           /* 0=off, 1=standard, 2=sensitive, 3=relaxed */
    uint8_t  visible;
    uint8_t  state;          /* 0=white/stable, 1=yellow/exceeded, 2=red/shake */
    uint8_t  manual_lens;
    uint16_t focal_x2;
    uint8_t  is_mode;
    uint8_t  last_cursor;
    uint32_t raw_q4;
    uint32_t ema_q4;
    uint32_t bar_px;
    uint32_t min_ema_q4;
    uint32_t max_ema_q4;
    uint32_t slot_updates;
    uint32_t hud_redraws;
    uint32_t s1_sessions;
    uint32_t torn_cnt;
    uint32_t zero_bias_cnt;
    uint32_t stall_cnt;
    gx9_st1a_hist_t hist[32];
    uint32_t hist_wr;
} gx9_steady_1a_diag_t;

typedef struct {
    uint32_t magic;            /* 0x31425354u "ST1B" */
    uint32_t struct_ver;       /* 1 */
    uint8_t  hook_installed;
    uint8_t  mode;             /* 0=off, 1=standard(300ms), 2=smart-slow, 3=short(120ms) */
    uint8_t  state;            /* 0=IDLE, 1=WAIT, 2=FIRED */
    uint8_t  last_reason;      /* ST1B_REASON_* */
    uint32_t s2_intercepts;
    uint32_t valley_fires;
    uint32_t timeout_fires;
    uint32_t passthrough_fires;
    uint32_t early_cancels;
    uint32_t press_raw_q4;
    uint32_t fire_raw_q4;
    uint32_t valley_thr_q4;
    uint32_t last_wait_ticks;
    uint32_t last_wait_ms;
} gx9_steady_1b_diag_t;

volatile int gx9_steady_1a_mode = 1; /* default: standard */
volatile int gx9_steady_1b_mode = 2; /* default: smart slow-shutter (0ms in bright light, valley in slow SS) */
volatile uint8_t g_steady_clear_commits = 0u;
volatile gx9_steady_1a_diag_t gx9_steady_1a_diag = { 0x31415354u, 4u, 1u };
volatile gx9_steady_1b_diag_t gx9_steady_1b_diag = { 0x31425354u, 2u, 0u, 2u };

/* Shared read-only gyro telemetry state (Task 0x08 single-threaded) */
static uint8_t  g_st1a_has_slot = 0u;
static uint8_t  g_st1a_last_cur = 0xFFu;
static uint8_t  g_st1a_gyro_valid = 0u;
static uint8_t  g_st1a_last_decel = 0u;
static uint32_t g_st1a_last_clk = 0u;
static uint32_t g_st1a_slot_seq = 0u;
static uint32_t g_st1a_fx2_eff = 50u;
static uint32_t g_st1a_s1_min_raw_q4 = 128u;
static uint32_t g_st1a_prev_vhash = 0u;

/* Mode 1B valley-shutter state (Task 0x08 single-threaded) */
static uint8_t  g_1b_state = ST1B_IDLE;
static uint8_t  g_1b_prev_s1 = 0u;
static uint8_t  g_1b_prev_s2 = 0u;
static uint8_t  g_1b_s1_has_settle = 0u;
static uint8_t  g_1b_s1_settled = 0u;
static uint32_t g_1b_s1_start_clk = 0u;
static uint32_t g_1b_s1_start_tick = 0u;
static uint32_t g_1b_press_clk = 0u;
static uint32_t g_1b_press_tick = 0u;
static uint32_t g_1b_press_slot_seq = 0u;
static uint32_t g_1b_valley_thr_q4 = 144u;

static inline uint32_t st1a_rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a)
{
    return (r << 24) | (g << 16) | (b << 8) | a;
}

static void st1a_rect(uint32_t *fb, int rx, int ry, int rw, int rh, uint32_t col)
{
    int x0 = rx < 0 ? 0 : rx;
    int y0 = ry < 0 ? 0 : ry;
    int x1 = rx + rw;
    int y1 = ry + rh;
    if (x1 > ST1A_W) x1 = ST1A_W;
    if (y1 > ST1A_H) y1 = ST1A_H;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = fb + (uint32_t)(ST1A_Y + y) * GX9_OSD_W + ST1A_X;
        for (int x = x0; x < x1; x++) row[x] = col;
    }
}

static void st1a_box_frame(uint32_t *fb, int rx, int ry, int rw, int rh, uint32_t col)
{
    st1a_rect(fb, rx, ry, rw, 1, col);
    st1a_rect(fb, rx, ry + rh - 1, rw, 1, col);
    st1a_rect(fb, rx, ry, 1, rh, col);
    st1a_rect(fb, rx + rw - 1, ry, 1, rh, col);
}

static uint32_t st1a_isqrt_u32(uint32_t n)
{
    uint32_t x = n;
    uint32_t c = 0u;
    uint32_t d = 1u << 30;
    while (d > x) d >>= 2;
    while (d != 0u) {
        if (x >= c + d) {
            x -= c + d;
            c = (c >> 1) + d;
        } else {
            c >>= 1;
        }
        d >>= 2;
    }
    return c;
}

static void st1a_thresholds(int mode, uint32_t *g2a, uint32_t *a2g,
                            uint32_t *a2r, uint32_t *r2a, uint32_t *max_q4)
{
    if (mode == 2) {          /* 灵敏 */
        *g2a = 240u; *a2g = 176u; *a2r = 544u; *r2a = 432u; *max_q4 = 800u;
    } else if (mode == 3) {   /* 柔和 */
        *g2a = 544u; *a2g = 400u; *a2r = 1200u; *r2a = 960u; *max_q4 = 1760u;
    } else {                  /* 标准 */
        *g2a = 384u; *a2g = 288u; *a2r = 880u; *r2a = 704u; *max_q4 = 1280u;
    }
}

static uint8_t st1a_classify_nom(uint32_t ema_q4, int mode)
{
    uint32_t nom_ga = (mode == 2) ? 208u : (mode == 3) ? 480u : 336u;
    uint32_t nom_ar = (mode == 2) ? 480u : (mode == 3) ? 1080u : 784u;
    if (ema_q4 >= nom_ar) return ST1A_RED;
    if (ema_q4 >= nom_ga) return ST1A_AMBER;
    return ST1A_GREEN;
}

static uint8_t st1a_classify_schmitt(uint8_t cur_st, uint32_t ema_q4, int mode)
{
    uint32_t g2a, a2g, a2r, r2a, max_q4;
    st1a_thresholds(mode, &g2a, &a2g, &a2r, &r2a, &max_q4);
    if (cur_st == ST1A_GREEN) {
        if (ema_q4 >= a2r) return ST1A_RED;
        if (ema_q4 >= g2a) return ST1A_AMBER;
        return ST1A_GREEN;
    }
    if (cur_st == ST1A_AMBER) {
        if (ema_q4 >= a2r) return ST1A_RED;
        if (ema_q4 <= a2g) return ST1A_GREEN;
        return ST1A_AMBER;
    }
    if (ema_q4 <= a2g) return ST1A_GREEN;
    if (ema_q4 <= r2a) return ST1A_AMBER;
    return ST1A_RED;
}

static int16_t st1b_smart_tv_gate(uint32_t fx2_eff)
{
    /* fx2_eff == 35mm-equivalent focal length in mm (2 * M43 mm).
     * True IBIS-assisted handheld slow-shutter boundary (1/30s wide .. 1/125s tele);
     * faster shutter speeds (>= 1/50s..1/60s on standard lens) pass through in 0 ms! */
    if (fx2_eff <= 36u)  return 1320; /* <= ~1/30 s  (wide <= 18mm M43) */
    if (fx2_eff <= 75u)  return 1410; /* <= ~1/40 s  (standard 19..37mm M43) */
    if (fx2_eff <= 150u) return 1660; /* <= ~1/80 s  (short tele 38..75mm M43) */
    return 1830;                      /* <= ~1/125 s (tele > 75mm M43) */
}

static int st1b_env_ok(void)
{
    if (menu_is_open() || gx9_float_is_open() || p_recording() || !p_plain_shooting()) return 0;
    if (*(volatile const uint8_t *)0x06138220u != 0u) return 0; /* MEXP active */
    if (gx9_nd_choice != 0 || g_nd_frames != 0u) return 0;      /* Sim-ND active */
    return 1;
}

int gx9_steady_1b_is_waiting(void)
{
    return (g_1b_state == ST1B_WAIT) ? 1 : 0;
}

static uint32_t st1a_compute_vhash(void)
{
    if (!gx9_steady_1a_diag.visible) return 0u;
    uint32_t armed = (g_1b_state == ST1B_WAIT) ? 1u : 0u;
    return 0xA4000000u ^
           (armed << 20) ^
           ((uint32_t)gx9_steady_1a_diag.state << 16) ^
           ((uint32_t)gx9_steady_1a_diag.bar_px << 8) ^
           ((uint32_t)gx9_steady_1a_diag.manual_lens << 4) ^
           ((uint32_t)gx9_steady_1a_diag.mode);
}

int gx9_steady_1a_visible(void)
{
    return gx9_steady_1a_diag.visible ? 1 : 0;
}

uint32_t gx9_steady_1a_hash(void)
{
    return st1a_compute_vhash();
}

static void st1a_reset_gyro_session(void)
{
    g_st1a_has_slot = 0u;
    g_st1a_last_cur = 0xFFu;
    g_st1a_gyro_valid = 0u;
}

void gx9_steady_1a_withdraw(void)
{
    /* HUD-only withdraw: NEVER reset shared gyro ring state here, so turning 1A OFF
     * or hiding HUD after 1B fires cannot corrupt 1B slot tracking or stall detection! */
    if (gx9_steady_1a_diag.visible) {
        gx9_steady_1a_diag.visible = 0u;
        g_steady_clear_commits = 8u;
    }
    g_st1a_prev_vhash = 0u;
}

void gx9_steady_1a_cycle(void)
{
    int m = gx9_steady_1a_mode;
    if (m == 1) m = 3;      /* 标准 -> 柔和 */
    else if (m == 3) m = 2; /* 柔和 -> 灵敏 */
    else if (m == 2) m = 0; /* 灵敏 -> 关闭 */
    else m = 1;             /* 关闭 -> 标准 */
    gx9_steady_1a_mode = m;
    gx9_steady_1a_diag.mode = (uint8_t)m;
    gx9_steady_1a_withdraw();
    gx9_ext_save();
    if (m == 1) menu_toast(tr("半按手抖提示：标准"), 1600);
    else if (m == 3) menu_toast(tr("半按手抖提示：柔和"), 1600);
    else if (m == 2) menu_toast(tr("半按手抖提示：灵敏"), 1600);
    else menu_toast(tr("半按手抖提示：关闭"), 1600);
}

const char *gx9_steady_1a_info(void)
{
    int m = gx9_steady_1a_mode;
    if (m == 1) return tr("标准");
    if (m == 3) return tr("柔和");
    if (m == 2) return tr("灵敏");
    return tr("关闭");
}

void gx9_steady_1b_cycle(void)
{
    if (!gx9_steady_1b_diag.hook_installed) {
        gx9_steady_1b_mode = 0;
        gx9_steady_1b_diag.mode = 0u;
        menu_toast(tr("波谷快门不可用"), 1600);
        return;
    }
    int m = gx9_steady_1b_mode;
    if (m == 2) m = 1;      /* 智能慢门 -> 常开 300ms */
    else if (m == 1) m = 3; /* 常开 300ms -> 短门控 */
    else if (m == 3) m = 0; /* 短门控 -> 关闭 */
    else m = 2;             /* 关闭 -> 智能慢门 */
    gx9_steady_1b_mode = m;
    gx9_steady_1b_diag.mode = (uint8_t)m;
    g_1b_state = ST1B_IDLE;
    gx9_steady_1b_diag.state = ST1B_IDLE;
    gx9_ext_save();
    if (m == 2) menu_toast(tr("波谷快门：智能慢门"), 1600);
    else if (m == 1) menu_toast(tr("波谷快门：常开 (300ms)"), 1600);
    else if (m == 3) menu_toast(tr("波谷快门：短门控 (120ms)"), 1600);
    else menu_toast(tr("波谷快门：关闭"), 1600);
}

const char *gx9_steady_1b_info(void)
{
    int m = gx9_steady_1b_mode;
    if (m == 2) return tr("智能慢门");
    if (m == 1) return tr("常开 300ms");
    if (m == 3) return tr("短门控");
    return tr("关闭");
}

void gx9_steady_reset_defaults(void)
{
    gx9_steady_1a_mode = 1;
    gx9_steady_1a_diag.mode = 1u;
    gx9_steady_1a_withdraw();
    st1a_reset_gyro_session();
    gx9_steady_1b_mode = gx9_steady_1b_diag.hook_installed ? 2 : 0;
    gx9_steady_1b_diag.mode = (uint8_t)gx9_steady_1b_mode;
    g_1b_state = ST1B_IDLE;
    gx9_steady_1b_diag.state = ST1B_IDLE;
}

#define GX9_STEADY_CFG_TAG 0x53540000u /* "ST" validity tag in gx9_ext_cfg_t.reserved0 */

int32_t gx9_steady_pack_cfg(void)
{
    uint32_t m1a = (gx9_steady_1a_mode >= 0 && gx9_steady_1a_mode <= 3) ? (uint32_t)gx9_steady_1a_mode : 1u;
    uint32_t m1b = (gx9_steady_1b_mode >= 0 && gx9_steady_1b_mode <= 3) ? (uint32_t)gx9_steady_1b_mode : 2u;
    return (int32_t)(GX9_STEADY_CFG_TAG | (m1b << 8) | m1a);
}

void gx9_steady_unpack_cfg(int32_t packed)
{
    uint32_t u = (uint32_t)packed;
    if ((u & 0xFFFF0000u) != GX9_STEADY_CFG_TAG) {
        gx9_steady_1a_mode = 1;
        gx9_steady_1b_mode = gx9_steady_1b_diag.hook_installed ? 2 : 0;
    } else {
        int m1a = (int)(u & 0xFFu);
        int m1b = (int)((u >> 8) & 0xFFu);
        gx9_steady_1a_mode = (m1a >= 0 && m1a <= 3) ? m1a : 1;
        gx9_steady_1b_mode = (gx9_steady_1b_diag.hook_installed && m1b >= 0 && m1b <= 3) ? m1b : 0;
    }
    gx9_steady_1a_diag.mode = (uint8_t)gx9_steady_1a_mode;
    gx9_steady_1b_diag.mode = (uint8_t)gx9_steady_1b_mode;
    gx9_steady_1a_withdraw();
    g_1b_state = ST1B_IDLE;
    gx9_steady_1b_diag.state = ST1B_IDLE;
}


/* Idempotent pure read-only gyro ring sampler shared by Mode 1A and Mode 1B.
 * Returns: 1 = new valid slot consumed, 0 = same slot (still fresh), -1 = stalled/invalid. */
static int st1a_sample_gyro_ring(uint32_t now_clk, int is_s1_only)
{
    uint8_t cur = *(volatile const uint8_t *)0x05FA2E5Du;
    gx9_steady_1a_diag.is_mode = *(volatile const uint8_t *)0x06352E24u;
    if (cur >= 30u) {
        g_st1a_gyro_valid = 0u;
        return -1;
    }

    if (g_st1a_has_slot && cur == g_st1a_last_cur) {
        uint32_t dt = g_st1a_last_clk - now_clk; /* 32-bit down-counter wrap-safe */
        if (dt > ST1A_STALL_TICKS) {
            if (g_st1a_gyro_valid) {
                g_st1a_gyro_valid = 0u;
                gx9_steady_1a_diag.stall_cnt++;
            }
            return -1;
        }
        return 0;
    }

    uint32_t slot = cur ? (uint32_t)(cur - 1u) : 29u;
    volatile const int16_t *src = (volatile const int16_t *)0x05FA2E60u + slot * 19u;
    int16_t r[19];
    for (uint32_t i = 0u; i < 19u; i++) r[i] = src[i];
    if (*(volatile const uint8_t *)0x05FA2E5Du != cur) {
        gx9_steady_1a_diag.torn_cnt++;
        return 0;
    }
    if (((uint16_t)r[12] | (uint16_t)r[13] | (uint16_t)r[14]) == 0u) {
        gx9_steady_1a_diag.zero_bias_cnt++;
        return 0;
    }

    uint16_t fx2 = *(volatile const uint16_t *)0x063501B4u;
    uint32_t fx2_eff;
    uint8_t manual = 0u;
    if (fx2 == 0u) {
        manual = 1u;
        fx2_eff = 50u; /* 25 mm fallback for manual/unmounted lenses */
    } else {
        fx2_eff = (uint32_t)fx2;
        if (fx2_eff < 8u) fx2_eff = 8u;
        if (fx2_eff > 1200u) fx2_eff = 1200u;
    }
    g_st1a_fx2_eff = fx2_eff;
    gx9_steady_1a_diag.focal_x2 = fx2;
    gx9_steady_1a_diag.manual_lens = manual;

    int32_t bx = (int32_t)r[12];
    int32_t by = (int32_t)r[13];
    int32_t br = (int32_t)r[14];
    uint32_t sub_q4[4];
    for (uint32_t k = 0u; k < 4u; k++) {
        int32_t dx = (int32_t)r[k] - bx;
        int32_t dy = (int32_t)r[4u + k] - by;
        int32_t dr = (int32_t)r[8u + k] - br;
        int32_t px = (dx * (int32_t)fx2_eff * 16) / 70;
        int32_t py = (dy * (int32_t)fx2_eff * 16) / 70;
        int32_t pr = (dr * 346) / 70;
        uint32_t sq = (uint32_t)(px * px) + (uint32_t)(py * py) + (uint32_t)(pr * pr);
        sub_q4[k] = st1a_isqrt_u32(sq);
    }
    uint32_t raw_q4 = (sub_q4[0] + sub_q4[1] + sub_q4[2] + sub_q4[3] + 2u) >> 2;
    uint32_t first2 = (sub_q4[0] + sub_q4[1] + 1u) >> 1;
    uint32_t last2  = (sub_q4[2] + sub_q4[3] + 1u) >> 1;
    g_st1a_last_decel = (last2 * 20u <= first2 * 21u) ? 1u : 0u;

    int mode1a = gx9_steady_1a_mode;
    if (mode1a == 0) mode1a = 1; /* keep valid classification even when 1A HUD is off */

    uint32_t ema_q4;
    uint8_t st;
    if (!g_st1a_has_slot) {
        ema_q4 = raw_q4;
        st = st1a_classify_nom(ema_q4, mode1a);
        gx9_steady_1a_diag.s1_sessions++;
        gx9_steady_1a_diag.min_ema_q4 = ema_q4;
        gx9_steady_1a_diag.max_ema_q4 = ema_q4;
        g_st1a_s1_min_raw_q4 = raw_q4;
    } else {
        uint32_t prev_ema = gx9_steady_1a_diag.ema_q4;
        if (mode1a == 2) {
            if (raw_q4 > prev_ema) ema_q4 = (prev_ema * 5u + raw_q4 * 3u + 4u) >> 3;
            else                   ema_q4 = (prev_ema * 13u + raw_q4 * 3u + 8u) >> 4;
        } else {
            if (raw_q4 > prev_ema) ema_q4 = (prev_ema * 3u + raw_q4 + 2u) >> 2;
            else                   ema_q4 = (prev_ema * 7u + raw_q4 + 4u) >> 3;
        }
        st = st1a_classify_schmitt(gx9_steady_1a_diag.state, ema_q4, mode1a);
        if (ema_q4 < gx9_steady_1a_diag.min_ema_q4) gx9_steady_1a_diag.min_ema_q4 = ema_q4;
        if (ema_q4 > gx9_steady_1a_diag.max_ema_q4) gx9_steady_1a_diag.max_ema_q4 = ema_q4;
        if (is_s1_only && raw_q4 < g_st1a_s1_min_raw_q4) g_st1a_s1_min_raw_q4 = raw_q4;
    }

    uint32_t g2a, a2g, a2r, r2a, max_q4;
    st1a_thresholds(mode1a, &g2a, &a2g, &a2r, &r2a, &max_q4);

    uint32_t bar;
    if (st == ST1A_GREEN) {
        uint32_t low = (ema_q4 * 52u + (g2a >> 1)) / g2a;
        low = (low + 1u) & ~1u;
        if (low < 6u) low = 6u;
        if (low > 52u) low = 52u;
        bar = low;
    } else if (st == ST1A_AMBER) {
        uint32_t excess = (ema_q4 > a2g) ? (ema_q4 - a2g) : 0u;
        uint32_t span = (a2r > a2g) ? (a2r - a2g) : 1u;
        uint32_t up = 6u + (excess * 22u + (span >> 1)) / span;
        up = (up + 1u) & ~1u;
        if (up < 6u) up = 6u;
        if (up > 28u) up = 28u;
        bar = (uint32_t)ST1A_LOW_MAX_H + up;
    } else {
        uint32_t excess = (ema_q4 > r2a) ? (ema_q4 - r2a) : 0u;
        uint32_t span = (max_q4 > r2a) ? (max_q4 - r2a) : 1u;
        uint32_t up = 30u + (excess * 23u + (span >> 1)) / span;
        up = (up + 1u) & ~1u;
        if (up < 30u) up = 30u;
        if (up > (uint32_t)ST1A_UP_MAX_H) up = (uint32_t)ST1A_UP_MAX_H;
        bar = (uint32_t)ST1A_LOW_MAX_H + up;
    }

    g_st1a_has_slot = 1u;
    g_st1a_last_cur = cur;
    g_st1a_last_clk = now_clk;
    g_st1a_gyro_valid = 1u;
    g_st1a_slot_seq++;

    gx9_steady_1a_diag.state = st;
    gx9_steady_1a_diag.last_cursor = cur;
    gx9_steady_1a_diag.raw_q4 = raw_q4;
    gx9_steady_1a_diag.ema_q4 = ema_q4;
    gx9_steady_1a_diag.bar_px = bar;
    gx9_steady_1a_diag.slot_updates++;

    uint32_t wi = gx9_steady_1a_diag.hist_wr & 31u;
    gx9_steady_1a_diag.hist[wi].clk = now_clk;
    gx9_steady_1a_diag.hist[wi].raw_q4 = raw_q4;
    gx9_steady_1a_diag.hist[wi].ema_q4 = ema_q4;
    gx9_steady_1a_diag.hist[wi].state = st;
    gx9_steady_1a_diag.hist_wr++;
    return 1;
}

/* Unified Mode 1B hook installed at 0x041B5C2C (bl 0x041B5150).
 * Runs exclusively in Task 0x08 for both fast=0 (10ms) and fast=1 (async GPIO 0xE001). */
void gx9_steady_1b_key_hook(uint32_t *out_ptr, uint32_t *raw_ptr, uint32_t fast)
{
    if ((uintptr_t)raw_ptr != 0x062191A8u) {
        GX9_FW_KEY_PACK(out_ptr, raw_ptr, fast);
        return;
    }

    volatile uint32_t *ks = (volatile uint32_t *)raw_ptr;
    uint32_t orig_ks = *ks;
    uint32_t s1_phys = orig_ks & 1u;
    uint32_t s2_phys = (orig_ks >> 1) & 1u;

    int timer_ok = (*(volatile const uint32_t *)0x05ECA9F4u == 0x7F020020u);
    uint32_t now_clk = timer_ok ? *(volatile const uint32_t *)0x7F020024u : 0u;
    int env_ok = st1b_env_ok();
    int mode = gx9_steady_1b_mode;
    gx9_steady_1b_diag.mode = (uint8_t)mode;

    /* Track pre-press S1 settle timestamp (for unfocused-mash detection) */
    if (s1_phys && !g_1b_prev_s1 && !s2_phys) {
        g_1b_s1_has_settle = 1u;
        g_1b_s1_settled = 0u;
        g_1b_s1_start_clk = now_clk;
        g_1b_s1_start_tick = g_tick_cnt;
    } else if (!s1_phys && !s2_phys) {
        g_1b_s1_has_settle = 0u;
        g_1b_s1_settled = 0u;
        st1a_reset_gyro_session();
    }
    if (g_1b_s1_has_settle && !g_1b_s1_settled) {
        uint32_t s1_dt = timer_ok ? (g_1b_s1_start_clk - now_clk) : 0u;
        uint32_t s1_ticks = g_tick_cnt - g_1b_s1_start_tick;
        if (s1_dt >= 84375u || s1_ticks >= 5u) g_1b_s1_settled = 1u; /* >= 50 ms */
    }

    if (g_1b_prev_s2 && !s2_phys && s1_phys) {
        /* Returning from S2 exposure hold directly back to S1 half-press: force fresh slot
         * read without incrementing s1_sessions even if 30-slot cursor wrapped modulo 30! */
        g_st1a_last_cur = 0xFFu;
        g_st1a_last_clk = now_clk;
    }

    /* Refresh read-only gyro telemetry ONLY during S1 half-press or active 1B wait/arming
     * (stop sampling once ST1B_FIRED while S2 remains held so hist/sessions stay clean) */
    int want_sample = (mode != 0 || gx9_steady_1a_mode != 0) && timer_ok && env_ok &&
                      ((s1_phys && !s2_phys) || (s2_phys && g_1b_state != ST1B_FIRED));
    if (want_sample) {
        st1a_sample_gyro_ring(now_clk, (s1_phys && !s2_phys) ? 1 : 0);
    }

    uint32_t suppress_s2 = 0u;

    if (!s2_phys) {
        if (g_1b_state == ST1B_WAIT) {
            /* Physical S2 released before trigger -> Release-Cancels (0 phantom shots) */
            uint32_t dt = timer_ok ? (g_1b_press_clk - now_clk) : 0u;
            gx9_steady_1b_diag.early_cancels++;
            gx9_steady_1b_diag.last_reason = ST1B_REASON_CANCEL;
            gx9_steady_1b_diag.last_wait_ticks = dt;
            gx9_steady_1b_diag.last_wait_ms = dt / 1688u;
        }
        g_1b_state = ST1B_IDLE;
        suppress_s2 = 0u;
    } else {
        if (g_1b_state == ST1B_IDLE) {
            int s1_settled = (int)g_1b_s1_settled;
            int tv_fast_bypass = 0;
            if (mode == 2) {
                /* 智能慢门: bypass in 0 ms when shutter speed is faster than focal safe speed */
                if ((int16_t)GX9_TV_CUR > st1b_smart_tv_gate(g_st1a_fx2_eff)) {
                    tv_fast_bypass = 1;
                }
            }
            if (mode == 0 || !timer_ok || !g_st1a_gyro_valid || !env_ok || !s1_settled || tv_fast_bypass) {
                g_1b_state = ST1B_FIRED;
                gx9_steady_1b_diag.passthrough_fires++;
                gx9_steady_1b_diag.last_reason = ST1B_REASON_PASSTHROUGH;
                gx9_steady_1b_diag.last_wait_ticks = 0u;
                gx9_steady_1b_diag.last_wait_ms = 0u;
                suppress_s2 = 0u;
            } else {
                /* Focal-normalized physical pixel-velocity threshold (LOTO P35 = 90 q4 = 5.625) */
                uint32_t thr = 90u;
                g_1b_state = ST1B_WAIT;
                g_1b_press_clk = now_clk;
                g_1b_press_tick = g_tick_cnt;
                g_1b_press_slot_seq = g_st1a_slot_seq;
                g_1b_valley_thr_q4 = thr;
                gx9_steady_1b_diag.s2_intercepts++;
                gx9_steady_1b_diag.press_raw_q4 = gx9_steady_1a_diag.raw_q4;
                gx9_steady_1b_diag.valley_thr_q4 = thr;
                suppress_s2 = 1u;
            }
        }

        if (g_1b_state == ST1B_WAIT) {
            if (!timer_ok || !g_st1a_gyro_valid || !env_ok) {
                g_1b_state = ST1B_FIRED;
                gx9_steady_1b_diag.last_reason = ST1B_REASON_ABORT;
                gx9_steady_1b_diag.last_wait_ticks = 0u;
                gx9_steady_1b_diag.last_wait_ms = 0u;
                suppress_s2 = 0u;
            } else {
                uint32_t dt_ticks = g_1b_press_clk - now_clk; /* 32-bit down-counter wrap-safe */
                uint32_t dt_10ms  = g_tick_cnt - g_1b_press_tick;
                uint32_t max_ticks = (mode == 3) ? 202500u : 506250u; /* 120 ms / 300 ms */
                uint32_t max_10ms  = (mode == 3) ? 13u : 31u;
                uint32_t min_ticks = (mode == 3) ? 81000u : 135000u;  /* 48 ms short / 80 ms press-shock clearance */
                uint32_t raw = gx9_steady_1a_diag.raw_q4;
                uint32_t eff_thr = (dt_ticks < 337500u) ? 90u : 108u; /* 90 q4 (<200ms) -> 108 q4 (200..300ms) */
                int has_post_slot = (g_st1a_slot_seq != g_1b_press_slot_seq);
                int valley_hit = 0;

                if (has_post_slot && dt_ticks >= min_ticks) {
                    if (raw <= eff_thr && (g_st1a_last_decel || dt_ticks >= 270000u)) {
                        valley_hit = 1;
                    }
                }

                if (valley_hit) {
                    g_1b_state = ST1B_FIRED;
                    gx9_steady_1b_diag.valley_fires++;
                    gx9_steady_1b_diag.fire_raw_q4 = raw;
                    gx9_steady_1b_diag.valley_thr_q4 = eff_thr;
                    gx9_steady_1b_diag.last_wait_ticks = dt_ticks;
                    gx9_steady_1b_diag.last_wait_ms = dt_ticks / 1688u;
                    gx9_steady_1b_diag.last_reason = ST1B_REASON_VALLEY;
                    suppress_s2 = 0u;
                } else if (dt_ticks >= max_ticks || dt_10ms >= max_10ms) {
                    g_1b_state = ST1B_FIRED;
                    gx9_steady_1b_diag.timeout_fires++;
                    gx9_steady_1b_diag.fire_raw_q4 = raw;
                    gx9_steady_1b_diag.valley_thr_q4 = eff_thr;
                    gx9_steady_1b_diag.last_wait_ticks = dt_ticks;
                    gx9_steady_1b_diag.last_wait_ms = dt_ticks / 1688u;
                    gx9_steady_1b_diag.last_reason = ST1B_REASON_TIMEOUT;
                    suppress_s2 = 0u;
                } else {
                    suppress_s2 = 1u;
                }
            }
        } else {
            suppress_s2 = 0u;
        }
    }

    g_1b_prev_s1 = (uint8_t)s1_phys;
    g_1b_prev_s2 = (uint8_t)s2_phys;
    gx9_steady_1b_diag.state = g_1b_state;

    if (suppress_s2) {
        /* Keep S1=1 locked even if S1 leaf bounces while S2 is physically held */
        *ks = (orig_ks & ~2u) | 1u;
    }
    GX9_FW_KEY_PACK(out_ptr, raw_ptr, fast);
    *ks = orig_ks; /* Always restore immediately so firmware debouncers stay 100% intact */
}

void gx9_steady_1b_install(void)
{
    int ok = gx9_hook_bl(0x041B5C2Cu, (void *)gx9_steady_1b_key_hook, 0xf7ffu, 0xfa90u);
    gx9_steady_1b_diag.hook_installed = (uint8_t)(ok ? 1u : 0u);
    if (!ok) {
        gx9_steady_1b_mode = 0;
        gx9_steady_1b_diag.mode = 0u;
    }
}

/* Returns 1 when update_closed_hud(1) should run now. */
int gx9_steady_1a_poll(uint32_t keys, int is_open)
{
    int mode = gx9_steady_1a_mode;
    gx9_steady_1a_diag.mode = (uint8_t)mode;

    int want_hud = (mode != 0) && !is_open && !gx9_float_is_open() && !gx9_screen_lock &&
                   !p_recording() && p_plain_shooting() &&
                   (*(volatile const uint32_t *)0x05ECA9F4u == 0x7F020020u) &&
                   (((keys & 3u) == 1u) || (g_1b_state == ST1B_WAIT));
    if (!want_hud) {
        int was_vis = gx9_steady_1a_diag.visible ? 1 : 0;
        gx9_steady_1a_withdraw();
        if ((keys & 3u) == 0u || !p_plain_shooting()) {
            st1a_reset_gyro_session();
        }
        return was_vis;
    }

    uint32_t now_clk = *(volatile const uint32_t *)0x7F020024u;
    int sres = st1a_sample_gyro_ring(now_clk, ((keys & 3u) == 1u) ? 1 : 0);
    if (sres < 0 || !g_st1a_gyro_valid) {
        if (gx9_steady_1a_diag.visible) {
            gx9_steady_1a_diag.visible = 0u;
            g_steady_clear_commits = 8u;
            g_st1a_prev_vhash = 0u;
            return 1;
        }
        return 0;
    }

    gx9_steady_1a_diag.visible = 1u;
    uint32_t vh = st1a_compute_vhash();
    if (vh != g_st1a_prev_vhash) {
        g_st1a_prev_vhash = vh;
        gx9_steady_1a_diag.hud_redraws++;
        return 1;
    }
    return 0;
}

void gx9_steady_1a_render_to_hud(uint32_t *fb)
{
    if (!gx9_steady_1a_diag.visible) return;
    uint8_t st = gx9_steady_1a_diag.state;
    uint32_t bar = gx9_steady_1a_diag.bar_px;
    int armed_1b = (g_1b_state == ST1B_WAIT);
    if (bar > (uint32_t)ST1A_BAR_MAX_H) bar = (uint32_t)ST1A_BAR_MAX_H;

    uint32_t low_h = (bar <= (uint32_t)ST1A_LOW_MAX_H) ? bar : (uint32_t)ST1A_LOW_MAX_H;
    uint32_t up_h  = (st == ST1A_GREEN || bar <= (uint32_t)ST1A_LOW_MAX_H)
                         ? 0u : (bar - (uint32_t)ST1A_LOW_MAX_H);
    if (up_h > (uint32_t)ST1A_UP_MAX_H) up_h = (uint32_t)ST1A_UP_MAX_H;

    /* Native Lumix GX9 right-angled semi-transparent palette (all alpha <= 192) */
    uint32_t c_outline = st1a_rgba(8,   10,  12,  128);
    uint32_t c_inside  = st1a_rgba(14,  16,  20,  112);
    uint32_t c_w_frame = st1a_rgba(228, 234, 240, 172);
    uint32_t c_w_tick  = armed_1b ? st1a_rgba(56,  228, 112, 192)
                                  : st1a_rgba(238, 242, 246, 176);
    uint32_t c_w_bar   = (st == ST1A_GREEN) ? st1a_rgba(238, 242, 246, 182)
                                            : st1a_rgba(226, 232, 238, 168);
    uint32_t c_up_frm  = (st == ST1A_GREEN) ? st1a_rgba(156, 162, 170, 136) :
                         (st == ST1A_AMBER) ? st1a_rgba(255, 210, 28,  184) :
                                              st1a_rgba(238, 48,  38,  190);
    uint32_t c_up_bar  = (st == ST1A_AMBER) ? st1a_rgba(255, 210, 28,  186) :
                                              st1a_rgba(238, 48,  38,  192);
    uint32_t c_cap     = armed_1b           ? st1a_rgba(56,  228, 112, 192) :
                         (st == ST1A_GREEN) ? st1a_rgba(238, 242, 246, 180) :
                         (st == ST1A_AMBER) ? st1a_rgba(255, 210, 28,  188) :
                                              st1a_rgba(238, 48,  38,  192);
    uint32_t c_mid_tk  = st1a_rgba(180, 186, 194, 140);

    st1a_rect(fb, 0, 0, ST1A_W, ST1A_H, 0u);

    /* 1. Top Lumix right-angled terminal cap (8x4 @ rx=8..15, ry=2..5; Green when 1B seeking valley) */
    st1a_rect(fb, 7, 1, 10, 6, c_outline);
    if (gx9_steady_1a_diag.manual_lens) {
        st1a_rect(fb, 8,  2, 3, 4, c_cap);
        st1a_rect(fb, 13, 2, 3, 4, c_cap);
    } else {
        st1a_rect(fb, 8, 2, 8, 4, c_cap);
    }

    /* 2. Upper Right-Angled Box — 超出不稳区 (rx=4..19, ry=8..68, 16x61) */
    st1a_rect(fb, 3, 7, 18, 63, c_outline);
    st1a_rect(fb, 5, 9, 14, 59, c_inside);
    st1a_box_frame(fb, 4, 8, 16, 61, c_up_frm);
    st1a_rect(fb, 0,  36, 3, 4, c_outline);
    st1a_rect(fb, 21, 36, 3, 4, c_outline);
    st1a_rect(fb, 1,  37, 2, 2, c_mid_tk);
    st1a_rect(fb, 21, 37, 2, 2, c_mid_tk);

    /* 3. Two-Stage Horizontal Limit Ticks (rx=0..3 & rx=20..23 @ ry=71..72) */
    st1a_rect(fb, 0,  70, 4, 4, c_outline);
    st1a_rect(fb, 20, 70, 4, 4, c_outline);
    st1a_rect(fb, 0,  71, 4, 2, c_w_tick);
    st1a_rect(fb, 20, 71, 4, 2, c_w_tick);

    /* 4. Lower Right-Angled Box — 稳定区 (rx=4..19, ry=74..132, 16x59) */
    st1a_rect(fb, 3, 73, 18, 61, c_outline);
    st1a_rect(fb, 5, 75, 14, 57, c_inside);
    st1a_box_frame(fb, 4, 74, 16, 59, c_w_frame);

    /* 5. Lower White Segmented Right-Angled Bar */
    for (uint32_t k = 0u; k < low_h; k++) {
        if ((k % 6u) == 5u) continue;
        st1a_rect(fb, 7, 129 - (int)k, 10, 1, c_w_bar);
    }

    /* 6. Upper Yellow/Red Segmented Right-Angled Bar */
    for (uint32_t k = 0u; k < up_h; k++) {
        if ((k % 6u) == 5u) continue;
        st1a_rect(fb, 7, 65 - (int)k, 10, 1, c_up_bar);
    }
}

#endif /* GX9_STEADY_1A_INC */
