/* gx9_timer.inc - Cable-Free Bulb Exposure Timer (10s..5m) & Intervalometer.
 * Included directly inside nova/gx9_plat.c right before update_closed_hud().
 *
 * Uses GX9's 100-Hz key-scan hook (key_status bits 0x01=S1, 0x02=S2) so it
 * NEVER touches image/JPEG DMA pipelines and works 100% safely in volatile RAM. */

#ifndef GX9_TIMER_INC
#define GX9_TIMER_INC

int gx9_timer_mode  = 0; /* 0=Off, 1=Bulb timer, 2=Intervalometer */
int gx9_timer_bulb  = 2; /* 0..8 -> 10s,20s,30s,45s,60s,90s,2m,3m,5m */
int gx9_timer_intv  = 1; /* 0..5 -> 3s,5s,10s,15s,30s,60s */
int gx9_timer_shots = 2; /* 0..6 -> 5,10,20,30,60,100,Unlimited */
int gx9_timer_delay = 0; /* 0..2 -> 2s,5s,10s */

enum {
    TMR_IDLE        = 0,
    TMR_START_DELAY = 1,
    TMR_PRE_FOCUS   = 2,
    TMR_BULB_HOLD   = 3,
    TMR_SHOT_FIRE   = 4,
    TMR_INTV_WAIT   = 5,
};

static uint8_t  g_tmr_state = TMR_IDLE;
static uint8_t  g_tmr_run_mode = 0;      /* 1=Bulb, 2=Interval */
static uint32_t g_tmr_ticks_left = 0;
static uint32_t g_tmr_ticks_total = 0;
static uint16_t g_tmr_shot_cur = 0;
static uint16_t g_tmr_shot_max = 0;      /* 0 = unlimited */
static uint32_t g_tmr_intv_ticks = 0;
static uint32_t g_tmr_swallow_fn2 = 0;
static uint8_t  g_tmr_wait_menu_rel = 0;

static uint32_t tmr_bulb_sec(void)
{
    static const uint16_t tbl[9] = { 10, 20, 30, 45, 60, 90, 120, 180, 300 };
    int idx = (gx9_timer_bulb >= 0 && gx9_timer_bulb <= 8) ? gx9_timer_bulb : 2;
    return (uint32_t)tbl[idx];
}

static uint32_t tmr_intv_sec(void)
{
    static const uint16_t tbl[6] = { 3, 5, 10, 15, 30, 60 };
    int idx = (gx9_timer_intv >= 0 && gx9_timer_intv <= 5) ? gx9_timer_intv : 1;
    return (uint32_t)tbl[idx];
}

static uint16_t tmr_shots_target(void)
{
    static const uint16_t tbl[7] = { 5, 10, 20, 30, 60, 100, 0 };
    int idx = (gx9_timer_shots >= 0 && gx9_timer_shots <= 6) ? gx9_timer_shots : 2;
    return tbl[idx];
}

static uint32_t tmr_delay_sec(void)
{
    static const uint8_t tbl[3] = { 2, 5, 10 };
    int idx = (gx9_timer_delay >= 0 && gx9_timer_delay <= 2) ? gx9_timer_delay : 0;
    return (uint32_t)tbl[idx];
}

static int gx9_timer_is_active(void)
{
    return g_tmr_state != TMR_IDLE;
}

static void gx9_timer_stop(int notify)
{
    if (g_tmr_state == TMR_IDLE) return;
    g_tmr_state = TMR_IDLE;
    g_tmr_ticks_left = 0;
    if (notify == 1) {
        feat_note(cfg.lang == 1 ? "Timer stopped"
                                : "\xe5\xae\x9a\xe6\x97\xb6\xe6\x8b\x8d\xe6\x91\x84\xe5\xb7\xb2\xe5\x81\x9c\xe6\xad\xa2", 1800); /* 定时拍摄已停止 */
    } else if (notify == 2) {
        feat_note(cfg.lang == 1 ? "Timer finished"
                                : "\xe5\xae\x9a\xe6\x97\xb6\xe6\x8b\x8d\xe6\x91\x84\xe5\xb7\xb2\xe5\xae\x8c\xe6\x88\x90", 2000); /* 定时拍摄已完成 */
    }
}

void gx9_timer_start_act(void)
{
    if (g_tmr_state != TMR_IDLE) {
        gx9_timer_stop(1);
        return;
    }
    if (gx9_timer_mode < 1 || gx9_timer_mode > 2) {
        gx9_timer_mode = 1; /* default to Bulb timer if user taps Start directly */
    }
    gx9_ext_save();
    g_tmr_run_mode    = (uint8_t)gx9_timer_mode;
    g_tmr_shot_cur    = 0;
    g_tmr_shot_max    = (g_tmr_run_mode == 2) ? tmr_shots_target() : 1u;
    g_tmr_intv_ticks  = tmr_intv_sec() * 100u;
    g_tmr_ticks_total   = tmr_delay_sec() * 100u;
    g_tmr_ticks_left    = g_tmr_ticks_total;
    g_tmr_wait_menu_rel = 1u;
    g_tmr_state         = TMR_START_DELAY;
    menu_close();
}

static int tmr_app(char *dst, int pos, int cap, const char *s)
{
    while (*s && pos + 1 < cap) dst[pos++] = *s++;
    dst[pos] = '\0';
    return pos;
}

static int tmr_app_int(char *dst, int pos, int cap, uint32_t v)
{
    char tmp[12];
    int n = 0;
    if (v == 0u) tmp[n++] = '0';
    else {
        while (v > 0u && n < 11) {
            tmp[n++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }
    while (n > 0 && pos + 1 < cap) dst[pos++] = tmp[--n];
    dst[pos] = '\0';
    return pos;
}

static void tmr_fmt_mmss(char dst[6], uint32_t sec)
{
    uint32_t m = sec / 60u;
    uint32_t s = sec % 60u;
    if (m > 99u) m = 99u;
    dst[0] = (char)('0' + (m / 10u));
    dst[1] = (char)('0' + (m % 10u));
    dst[2] = ':';
    dst[3] = (char)('0' + (s / 10u));
    dst[4] = (char)('0' + (s % 10u));
    dst[5] = '\0';
}

const char *gx9_timer_info_text(void)
{
    static char b[32];
    int p = 0;
    b[0] = '\0';
    if (g_tmr_state != TMR_IDLE) {
        tmr_app(b, 0, sizeof(b), cfg.lang == 1 ? "Running" : "\xe8\xbf\x90\xe8\xa1\x8c\xe4\xb8\xad");
        return b;
    }
    if (gx9_timer_mode == 1) {
        uint32_t s = tmr_bulb_sec();
        p = tmr_app(b, p, sizeof(b), cfg.lang == 1 ? "Bulb " : "B\xe9\x97\xa8 ");
        if (s >= 60u && (s % 60u) == 0u) {
            p = tmr_app_int(b, p, sizeof(b), s / 60u);
            tmr_app(b, p, sizeof(b), "m");
        } else {
            p = tmr_app_int(b, p, sizeof(b), s);
            tmr_app(b, p, sizeof(b), "s");
        }
    } else if (gx9_timer_mode == 2) {
        uint16_t cnt = tmr_shots_target();
        p = tmr_app_int(b, p, sizeof(b), tmr_intv_sec());
        p = tmr_app(b, p, sizeof(b), "s");
        if (cnt > 0u) {
            p = tmr_app(b, p, sizeof(b), " x");
            tmr_app_int(b, p, sizeof(b), cnt);
        }
    } else {
        tmr_app(b, 0, sizeof(b), cfg.lang == 1 ? "Off" : "\xe5\x85\xb3\xe9\x97\xad");
    }
    return b;
}

static void gx9_timer_chip_text(char *out, int n)
{
    uint32_t rem_s = (g_tmr_ticks_left + 99u) / 100u;
    char mmss[6];
    tmr_fmt_mmss(mmss, rem_s);
    int en = (cfg.lang == 1);
    int p = 0;
    out[0] = '\0';
    if (g_tmr_state == TMR_START_DELAY) {
        p = tmr_app(out, p, n, en ? "DELAY " : "\xe5\x80\x92\xe8\xae\xa1\xe6\x97\xb6 ");
        p = tmr_app(out, p, n, mmss);
        tmr_app(out, p, n, en ? " | Fn2" : " | Fn2\xe5\x81\x9c");
    } else if (g_tmr_state == TMR_BULB_HOLD) {
        p = tmr_app(out, p, n, en ? "BULB " : "B\xe9\x97\xa8 ");
        p = tmr_app(out, p, n, mmss);
        tmr_app(out, p, n, en ? " | Fn2" : " | Fn2\xe5\x81\x9c");
    } else if (g_tmr_state == TMR_INTV_WAIT) {
        p = tmr_app(out, p, n, en ? "INTV " : "\xe9\x97\xb4\xe9\x9a\x94 ");
        if (g_tmr_shot_max > 0u) {
            p = tmr_app_int(out, p, n, g_tmr_shot_cur);
            p = tmr_app(out, p, n, "/");
            p = tmr_app_int(out, p, n, g_tmr_shot_max);
        } else {
            p = tmr_app(out, p, n, "#");
            p = tmr_app_int(out, p, n, g_tmr_shot_cur);
        }
        p = tmr_app(out, p, n, " ");
        tmr_app(out, p, n, mmss);
    } else {
        if (g_tmr_run_mode == 2) {
            p = tmr_app(out, p, n, en ? "SHOT #" : "\xe6\x8b\x8d\xe6\x91\x84 #");
            p = tmr_app_int(out, p, n, (uint32_t)(g_tmr_shot_cur + 1u));
            tmr_app(out, p, n, en ? " | Fn2" : " | Fn2\xe5\x81\x9c");
        } else {
            tmr_app(out, p, n, en ? "BULB | Fn2" : "B\xe9\x97\xa8 | Fn2\xe5\x81\x9c");
        }
    }
}

static void gx9_timer_tick(uint32_t *key_status)
{
    uint32_t keys = key_status ? *key_status : 0u;
    if (g_tmr_swallow_fn2) {
        if (keys & K_FN2) {
            if (key_status) *key_status &= ~K_FN2;
        } else {
            g_tmr_swallow_fn2 = 0u;
        }
    }
    if (g_tmr_state == TMR_IDLE) return;

    /* Swallow the SET/MENU key still held down from clicking "Start now" inside the menu */
    if (g_tmr_wait_menu_rel) {
        if (keys & K_MENU) {
            if (key_status) *key_status &= ~K_MENU;
            keys &= ~K_MENU;
        } else {
            g_tmr_wait_menu_rel = 0u;
        }
    }

    /* Abort immediately on Fn2 / MENU / Playback / Record or if camera leaves shooting mode */
    if (menu_is_open() || p_recording() || (keys & (K_FN2 | K_MENU | K_PLAY | K_MOVIE))) {
        if (keys & K_FN2) {
            g_tmr_swallow_fn2 = 1u;
            if (key_status) *key_status &= ~K_FN2;
        }
        gx9_timer_stop(1);
        return;
    }

    switch (g_tmr_state) {
    case TMR_START_DELAY:
        if (g_tmr_ticks_left > 0u) {
            g_tmr_ticks_left--;
        } else {
            g_tmr_state = TMR_PRE_FOCUS;
            g_tmr_ticks_left = 15u; /* 150 ms S1 half-press */
        }
        break;

    case TMR_PRE_FOCUS:
        if (key_status) *key_status |= K_HALF;
        if (g_tmr_ticks_left > 0u) {
            g_tmr_ticks_left--;
        } else if (g_tmr_run_mode == 1) {
            g_tmr_state = TMR_BULB_HOLD;
            g_tmr_ticks_total = tmr_bulb_sec() * 100u;
            g_tmr_ticks_left  = g_tmr_ticks_total;
        } else {
            g_tmr_state = TMR_SHOT_FIRE;
            g_tmr_ticks_left = 25u; /* 250 ms S1+S2 shutter press */
        }
        break;

    case TMR_BULB_HOLD:
        if (key_status) *key_status |= (K_HALF | 0x00000002u);
        if (g_tmr_ticks_left > 0u) {
            g_tmr_ticks_left--;
        } else {
            /* Release shutter cleanly */
            gx9_timer_stop(2);
        }
        break;

    case TMR_SHOT_FIRE:
        if (key_status) *key_status |= (K_HALF | 0x00000002u);
        if (g_tmr_ticks_left > 0u) {
            g_tmr_ticks_left--;
        } else {
            g_tmr_shot_cur++;
            if (g_tmr_shot_max > 0u && g_tmr_shot_cur >= g_tmr_shot_max) {
                gx9_timer_stop(2);
            } else {
                g_tmr_state = TMR_INTV_WAIT;
                uint32_t wait_t = (g_tmr_intv_ticks > 40u) ? (g_tmr_intv_ticks - 40u) : 100u;
                g_tmr_ticks_total = wait_t;
                g_tmr_ticks_left  = wait_t;
            }
        }
        break;

    case TMR_INTV_WAIT:
        if (g_tmr_ticks_left > 0u) {
            g_tmr_ticks_left--;
        } else {
            g_tmr_state = TMR_PRE_FOCUS;
            g_tmr_ticks_left = 15u;
        }
        break;

    default:
        g_tmr_state = TMR_IDLE;
        break;
    }
}

#endif /* GX9_TIMER_INC */
