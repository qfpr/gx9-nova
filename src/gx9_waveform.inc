/*
 * gx9_waveform.inc — Draggable Lumix-Native Semi-Transparent Luminance Waveform (v1.0.2C)
 *
 * Visual, Touch & Architectural Design:
 *   - Default lower-right right-angled semi-transparent monitor (158x92 @ x=658..815, y=314..405),
 *     aligned pixel-for-pixel with Panasonic GX9's native bottom-right OSD slot (2px RGB(100,100,100)
 *     border when idle, Panasonic Amber-Yellow RGB(255,192,0) border when touched/dragged, clean
 *     smoked-black rgba(0,0,0,162) backdrop).
 *   - Stock-Histogram-identical visibility & touch dragging:
 *       * Automatically matches GX9's [DISP.] OSD modes (visible on Normal OSD 0x03 & Level+OSD 0x10;
 *         auto-hidden on Clean LV 0x00, Clean+Level 0x0E, DSLR Control Panel 0x0D, Monitor Off 0x11,
 *         Q.Menu, Touch Fn Drawer, Playback, and Menus).
 *       * In EVF (LVF) mode, renders inside the viewfinder while releasing rear-LCD touch so
 *         Panasonic Touchpad AF works 100% unobstructed.
 *       * Press & drag anywhere inside the waveform window on LCD to reposition smoothly across
 *         Live View (clamped to x=24..658, y=48..326; swallows touch so Touch-AF never fires).
 *       * While yellow selection border is lit (~1.5s after touch), pressing [DISP.] snaps back to
 *         default lower-right (658, 314) just like stock GX9 histogram; double-tapping also resets.
 *       * Non-destructive 2-slot High-DDR save-under Plane-6 compositor (0x1B6A0000) drives full
 *         12.5 fps waveform & 60+ fps drag on real hardware (even when stock OSD idles at 1 Hz)
 *         while preserving stock AF boxes and Level Gauge pixel-for-pixel underneath.
 *   - Zero VFP/NEON instructions (-mfloat-abi=soft, 100% integer math), zero DMA bank-window
 *     register writes (0x7C1502B0 untouched), zero Core-3 Linux DDR overlap.
 */
#ifndef GX9_WAVEFORM_INC
#define GX9_WAVEFORM_INC

/* 2-slot 158x92 RGBA8888 save-under cache in unused High-DDR gap (0x1B698000..0x1B7CFFFF):
 * 2 * 158 * 92 * 4 = 116,288 B @ 0x1B6A0000..0x1B6BC63F (0 B added to GX9LDR.BIN!) */
#define WF_SAVE_UNDER_PA 0x1B6A0000u

enum {
    WF_DEF_X = 658,
    WF_DEF_Y = 314,
    WF_W     = 158,
    WF_H     = 92,
    WF_MIN_X = 24,   /* clears left Steady-1A pillarbox bar (x=12..36) */
    WF_MAX_X = 658,  /* 658 + 158 = 816: never overlaps right [Creative / < / Fn] touch strip */
    WF_MIN_Y = 48,   /* clears top shooting badges (y=0..46) */
    WF_MAX_Y = 326,  /* 326 + 92 = 418: clears bottom exposure bar (y=420..476) */
    WF_PX    = 7,    /* inner trace x offset: dx = 7..150 (144 = 3 * 48 columns) */
    WF_PW    = 144,
    WF_PY    = 6,    /* inner trace y offset: dy = 6..85  (80 IRE rows: 6=100%, 85=0%) */
    WF_PH    = 80
};

int gx9_waveform_on = 0;
int gx9_wf_x = WF_DEF_X;
int gx9_wf_y = WF_DEF_Y;

/* Per-HUD ping-pong slot snapshot so Core-1 AVIO blend never tears against Core-0 drag updates */
uint8_t  g_wf_slot_on[2] = { 0u, 0u };
uint16_t g_wf_slot_x[2]  = { WF_DEF_X, WF_DEF_X };
uint16_t g_wf_slot_y[2]  = { WF_DEF_Y, WF_DEF_Y };

typedef struct {
    uint32_t pa;
    uint32_t sig_tl;
    uint32_t sig_br;
    uint16_t x;
    uint16_t y;
    uint16_t stride;
    uint8_t  valid;
    uint8_t  age;
} gx9_wf_su_t;

static gx9_wf_su_t      g_wf_su[2];
static volatile uint8_t g_wf_p6_lock = 0u;

static uint8_t  g_wf_visible = 0u;
static uint8_t  g_wf_bins_ready = 0u;
static uint8_t  g_wf_tick_div = 0u;
static uint32_t g_wf_vhash = 0u;
static uint32_t g_wf_lut_sig = 0u;
static uint8_t  g_wf_lut257[257];

/* Touch-drag & Panasonic yellow-border selection state (SMP-safe RTOS touch -> 100Hz UI latch) */
static volatile uint8_t  g_wf_touch_down = 0u;
static volatile uint8_t  g_wf_pos_req = 0u;
static volatile int16_t  g_wf_req_x = WF_DEF_X;
static volatile int16_t  g_wf_req_y = WF_DEF_Y;
static volatile uint8_t  g_wf_touch_dirty = 0u;
static volatile uint8_t  g_wf_save_req = 0u;
static volatile uint16_t g_wf_sel_ticks = 0u;
static volatile uint8_t  g_wf_tap_ticks = 0u;
static uint16_t          g_wf_hold_wdog = 0u;
static uint8_t           g_wf_disp_swallow = 0u;
static int16_t           g_wf_drag_dx = 0;
static int16_t           g_wf_drag_dy = 0;
static int16_t           g_wf_press_x = 0;
static int16_t           g_wf_press_y = 0;
static int16_t           g_wf_pre_drag_x = WF_DEF_X;
static int16_t           g_wf_pre_drag_y = WF_DEF_Y;
static volatile uint8_t  g_wf_post_drag_ticks = 0u;
static uint8_t           g_wf_prev_evf = 0u;
static uint8_t           g_wf_moved = 0u;

/* Latched live Venus Display Pipe (type == 0) 28-segment tone curve from gx9_ip_push_hook */
static volatile uint8_t  g_wf_hw_valid = 0u;
static volatile uint32_t g_wf_hw_sig = 0u;
static uint8_t           g_wf_hw_nibs[28];
static uint8_t           g_wf_hw_incs[28];

/* Static .bss scratch buffers (4-bit packed bins = 5,760 B, fits cleanly in Cortex-A7 L1 D-cache!) */
static uint8_t  g_wf_ygrid[36][48];
static uint8_t  g_wf_bins[WF_PW][WF_PH / 2];
static uint8_t  g_wf_lut9_tmp[2187];

extern int look_curve_y(int look, int x);
extern int feat_film_is_lut(int look);
extern int feat_hw_table(unsigned char *dst2187);
extern int lut9_luma_q4(const unsigned char *t, int y);
extern int gx9_natmenu_is_open(void);
extern int gx9_natmenu_owns_osd(void);

static inline uint32_t wf_rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a)
{
    return (r << 24) | (g << 16) | (b << 8) | a;
}

static inline int wf_clamp_i(int v, int lo, int hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline int wf_norm_x(int x)
{
    return wf_clamp_i(x, WF_MIN_X, WF_MAX_X) & ~1;
}

static inline int wf_norm_y(int y)
{
    return wf_clamp_i(y, WF_MIN_Y, WF_MAX_Y);
}

/* Verified against Panasonic GX9's official Shooting OSD master visibility helpers
 * (0x048A82D4 + 0x048A8330 + 0x048E3318 in postboot1.bin):
 *   - 0x06138514 == 0 immediately detects full-screen DSLR Control Panel (d4 = 0x0D).
 *   - 0x07FD8216 != 0 detects Monitor / Display Off suppression (0x048E3318).
 *   - 0x07FD8226 (g_disp_mode) across ALL Custom Menu (直方图 / 曝光表 / 显示屏信息显示) states:
 *       0x00       = LCD Clean Live View (no OSD)                        -> HIDDEN
 *       0x01       = Normal Live View + OSD (Stock Histogram OFF)        -> VISIBLE
 *       0x02       = Live View + OSD + Exposure Meter / Info variant     -> VISIBLE
 *       0x03       = Normal Live View + OSD (Stock Histogram ON)         -> VISIBLE
 *       0x04       = Clean Live View variant (no OSD)                    -> HIDDEN
 *       0x05       = EVF / Black-Border Monitor Info. Disp. + OSD        -> VISIBLE
 *       0x06       = EVF / LVF Clean Live View (no OSD)                  -> HIDDEN
 *       0x07..0x0C = OSD-enabled Live View combinations                  -> VISIBLE
 *       0x0D       = DSLR Control Panel (控制面板)                        -> HIDDEN
 *       0x0E       = Clean Live View + Level Gauge (no OSD)              -> HIDDEN
 *       0x0F       = Live View + OSD + Level Gauge (Stock Histogram OFF) -> VISIBLE
 *       0x10       = Live View + OSD + Level Gauge (Stock Histogram ON)  -> VISIBLE
 *       >= 0x11    = Monitor OFF (0x11 显示屏关闭) / uninitialized        -> HIDDEN */
static int gx9_wf_disp_allows_osd(void)
{
    if (*(volatile uint8_t *)0x06138514u == 0u) return 0;

    /* Check postboot1 GUI state once postboot1 (0x048C2E68 push.w prologue) is mapped */
    if (*(volatile uint16_t *)0x048C2E68u == 0xE92Du) {
        const volatile uint8_t *gs = (const volatile uint8_t *)0x07FD3CA0u;
        if (gs[0] != 0u || gs[1] != 0u || gs[2] != 0u ||
            *(const volatile uint16_t *)(gs + 4u) != 0u ||
            gs[0x47] == 1u || gs[0x48] == 1u || gs[0x531] == 1u) {
            return 0;
        }
        uint16_t sub = *(const volatile uint16_t *)(gs + 8u);
        if (sub == 0x10D8u || (sub != 0x001Eu && (sub < 0x1000u || sub >= 0x2000u))) {
            return 0;
        }
        if (*(volatile uint8_t *)0x07FD8216u != 0u) {
            return 0;
        }
        uint8_t dm = *(volatile uint8_t *)0x07FD8226u;
        if (dm == 0x00u || dm == 0x04u || dm == 0x06u ||
            dm == 0x0Du || dm == 0x0Eu || dm >= 0x11u) {
            return 0;
        }
    }
    return 1;
}

/* True ONLY when built-in EVF (LVF) is actively displaying (rear LCD dark / Touchpad-AF active).
 * Assembly-verified across program.bin (0x0405F290 / 0x0405F850 / 0x041B3790) & postboot1.bin (0x04800004 / 0x048E0CD8):
 *   - 0x05EC4158: avio_plane_notice_lcdevf(lcdevf) (0=LCD/HDMI, 1=EVF)
 *   - 0x05EC4168: AVIO_PLANE_SetOsdDisplaySource ch0 lcdevf target (0=LCD, 1=EVF)
 *   - 0x05EC4650: avio_ext_get_status active display output (0=LCD, 1=EVF, 2=HDMI)
 *   - 0x05F8D8A8: ch0 Plane-6 active canvas width (864 on LCD vs 1280 on EVF!)
 *   - postboot1 (when mapped): gs[0x3C]==1 (is_lvf), [0x07E5BEE0]==1 (osd_target), [0x07DF53F4] in {1, 12} */
static __attribute__((noinline)) int gx9_wf_evf_active(void)
{
    if (*(volatile uint32_t *)0x05EC4158u == 1u) return 1;
    if (*(volatile uint32_t *)0x05EC4168u == 1u) return 1;
    if (*(volatile uint32_t *)0x05EC4650u == 1u) return 1;
    if (*(volatile uint32_t *)0x05F8D898u == 6u &&
        *(volatile uint32_t *)0x05F8D8A8u >= 1024u) {
        return 1;
    }
    if (*(volatile uint16_t *)0x048C2E68u == 0xE92Du) {
        if (*(volatile uint8_t *)(0x07FD3CA0u + 0x3Cu) == 1u) return 1;
        if (*(volatile uint8_t *)0x07E5BEE0u == 1u) return 1;
        uint32_t m = *(volatile uint32_t *)0x07DF53F4u;
        if (m == 1u || m == 12u) return 1;
    }
    return 0;
}

static inline int gx9_wf_is_stock_osd_pa(uint32_t pa)
{
    if (pa < 0x10000000u || pa >= 0x1E000000u || (pa & 3u) != 0u) return 0;
    if (pa == NOVA_FB0_PA || pa == NOVA_FB1_PA ||
        pa == NOVA_HUD_PA || pa == (HUD_CACHED_1 | 0x10000000u)) {
        return 0;
    }
    return 1;
}

/* Extract progressive Plane-6 framebuffer stride (in pixels) and active canvas (cw x ch)
 * from a 0x44-byte AVIO Plane-6 descriptor (live commit arg or cached 0x05F8D890 / 0x05F8D9A0). */
static __attribute__((noinline)) void gx9_wf_geom_from_desc(const uint32_t *desc,
                                                            uint32_t *out_stride, int *out_cw, int *out_ch)
{
    uint32_t s64 = GX9_OSD_STRIDE >> 4;
    int cw = (int)GX9_OSD_W;
    int ch = (int)GX9_OSD_H;
    if (desc) {
        uint32_t ds = desc[5];
        uint32_t dw = desc[6];
        uint32_t dh = desc[7];
        if (desc[0] == 1u && desc[4] != 0u && desc[4] != desc[3] && ds >= 80u) {
            /* Interlaced field descriptor on ch1 (1080i HDMI): convert back to progressive frame */
            ds >>= 1;
            dh <<= 1;
        }
        if (ds >= 40u && ds <= 160u) s64 = ds;
        if (dw >= 640u && dw <= 2048u && dh >= 360u && dh <= 1200u) {
            cw = (int)dw;
            ch = (int)dh;
        }
    }
    if ((!desc || desc[0] == 0u) &&
        cw == (int)GX9_OSD_W && ch == (int)GX9_OSD_H && gx9_wf_evf_active()) {
        uint32_t d0_w = *(volatile uint32_t *)0x05F8D8A8u;
        uint32_t d0_h = *(volatile uint32_t *)0x05F8D8ACu;
        if (d0_w >= 960u && d0_w <= 2048u && d0_h >= 360u && d0_h <= 1200u) {
            cw = (int)d0_w;
            ch = (int)d0_h;
        } else {
            cw = 1280;
            ch = 720;
        }
    }
    uint32_t stride_px = s64 * 16u;
    if ((int)stride_px < cw) stride_px = (uint32_t)((cw + 15) & ~15);
    *out_stride = stride_px;
    *out_cw = cw;
    *out_ch = ch;
}

/* Map LCD 864x480 waveform anchor (src_wx, src_wy) onto target Plane-6 canvas (cw x ch):
 *   - Rear LCD (864x480): 1:1 identity (default 658, 314).
 *   - Built-in 16:9 LVF (1280x720, 4:3 frame @ x=160..1120): maps x=[24..658] -> [168..954] and
 *     y=[48..326] -> [76..544] so default (658, 314) lands cleanly at lower-right (954, 524)
 *     inside the 4:3 frame (8px left of x=1120 border, 32px above bottom exposure bar).
 *   - Other HDMI canvases (1920x1080 / 720x576 / 720x480): proportional free-space mapping. */
static inline void gx9_wf_map_pos(int src_wx, int src_wy, int cw, int ch,
                                  int *out_wx, int *out_wy)
{
    int wx = wf_norm_x(src_wx);
    int wy = wf_norm_y(src_wy);
    if (cw == (int)GX9_OSD_W && ch == (int)GX9_OSD_H) {
        *out_wx = wx;
        *out_wy = wy;
        return;
    }
    if (cw == 1280 && ch == 720) {
        const int span_sx = WF_MAX_X - WF_MIN_X; /* 634 */
        const int span_sy = WF_MAX_Y - WF_MIN_Y; /* 278 */
        int dx = 168 + ((wx - WF_MIN_X) * (954 - 168) + span_sx / 2) / span_sx;
        int dy =  76 + ((wy - WF_MIN_Y) * (544 -  76) + span_sy / 2) / span_sy;
        *out_wx = wf_clamp_i(dx, 0, cw - WF_W) & ~1;
        *out_wy = wf_clamp_i(dy, 0, ch - WF_H);
        return;
    }
    if (cw > WF_W && ch > WF_H) {
        const int denom_x = (int)GX9_OSD_W - WF_W; /* 706 */
        const int denom_y = (int)GX9_OSD_H - WF_H; /* 388 */
        int dx = (wx * (cw - WF_W) + denom_x / 2) / denom_x;
        int dy = (wy * (ch - WF_H) + denom_y / 2) / denom_y;
        *out_wx = wf_clamp_i(dx, 0, cw - WF_W) & ~1;
        *out_wy = wf_clamp_i(dy, 0, ch - WF_H);
        return;
    }
    *out_wx = 0;
    *out_wy = 0;
}

void gx9_waveform_latch_hud_slot(uint32_t slot_idx, int wf_on)
{
    uint32_t idx = slot_idx & 1u;
    g_wf_slot_on[idx] = wf_on ? 1u : 0u;
    g_wf_slot_x[idx]  = (uint16_t)wf_norm_x(gx9_wf_x);
    g_wf_slot_y[idx]  = (uint16_t)wf_norm_y(gx9_wf_y);
}

/* SMP-locked non-destructive 2-slot save-under Plane-6 compositor (resolution- & stride-aware):
 *   - Restores exact original stock OSD pixels (AF box, Level Gauge) using s->stride when waveform
 *     moves, switches LCD<->LVF canvas, or hides, ONLY if osd_pa still carries our corner sentinels.
 *   - Reads rendered 158x92 waveform from hud_cached at (src_wx, src_wy) (stride 864) and stamps it
 *     onto osd_pa at mapped target canvas coordinates (dst_wx, dst_wy) (stride dst_stride). */
void gx9_waveform_sync_plane6_desc(uint32_t osd_pa, const uint32_t *desc,
                                   const uint32_t *hud_cached,
                                   int wf_on, int src_wx, int src_wy)
{
    if (!gx9_wf_is_stock_osd_pa(osd_pa)) return;

    uint32_t dst_stride = GX9_OSD_STRIDE;
    int cw = (int)GX9_OSD_W, ch = (int)GX9_OSD_H;
    gx9_wf_geom_from_desc(desc, &dst_stride, &cw, &ch);

    int dst_wx = 0, dst_wy = 0;
    if (wf_on && hud_cached) {
        gx9_wf_map_pos(src_wx, src_wy, cw, ch, &dst_wx, &dst_wy);
    }

    while (__sync_lock_test_and_set(&g_wf_p6_lock, 1u)) {
        __asm__ volatile ("nop");
    }

    uint32_t *db = (uint32_t *)(unsigned long)osd_pa;
    uint32_t *su_base = (uint32_t *)(unsigned long)WF_SAVE_UNDER_PA;
    int match = -1;
    for (int k = 0; k < 2; k++) {
        if (g_wf_su[k].valid && g_wf_su[k].pa == osd_pa) {
            match = k;
            break;
        }
    }

    if (match >= 0) {
        gx9_wf_su_t *s = &g_wf_su[match];
        uint32_t s_st = (s->stride >= 640u && s->stride <= 2560u) ? (uint32_t)s->stride : GX9_OSD_STRIDE;
        uint32_t cur_tl = db[(uint32_t)(s->y + 2u) * s_st + (uint32_t)(s->x + 2u)];
        uint32_t cur_br = db[(uint32_t)(s->y + WF_H - 3u) * s_st + (uint32_t)(s->x + WF_W - 3u)];
        if (cur_tl != s->sig_tl || cur_br != s->sig_br) {
            /* Stock firmware freshly re-rendered osd_pa: discard stale save-under without touching db! */
            s->valid = 0u;
            match = -1;
        } else if (!wf_on || !hud_cached ||
                   (int)s->x != dst_wx || (int)s->y != dst_wy || s_st != dst_stride) {
            /* Reused buffer moved, switched LCD<->LVF, or withdrew: restore exact underlying stock pixels! */
            const uint32_t *sp = su_base + (uint32_t)match * (uint32_t)(WF_W * WF_H);
            for (uint32_t dy = 0; dy < (uint32_t)WF_H; dy++) {
                memcpy(db + (uint32_t)(s->y + dy) * s_st + (uint32_t)s->x,
                       sp + dy * (uint32_t)WF_W,
                       (uint32_t)WF_W * 4u);
            }
            s->valid = 0u;
            match = -1;
        }
    }

    if (wf_on && hud_cached &&
        src_wx >= 0 && src_wx + WF_W <= (int)GX9_OSD_W &&
        src_wy >= 0 && src_wy + WF_H <= (int)GX9_OSD_H &&
        dst_wx >= 0 && dst_wx + WF_W <= cw &&
        dst_wy >= 0 && dst_wy + WF_H <= ch) {
        if (match < 0) {
            int slot = (!g_wf_su[0].valid) ? 0 :
                       (!g_wf_su[1].valid) ? 1 :
                       (g_wf_su[0].age >= g_wf_su[1].age ? 0 : 1);
            uint32_t *dp = su_base + (uint32_t)slot * (uint32_t)(WF_W * WF_H);
            for (uint32_t dy = 0; dy < (uint32_t)WF_H; dy++) {
                memcpy(dp + dy * (uint32_t)WF_W,
                       db + ((uint32_t)dst_wy + dy) * dst_stride + (uint32_t)dst_wx,
                       (uint32_t)WF_W * 4u);
            }
            g_wf_su[slot].pa     = osd_pa;
            g_wf_su[slot].x      = (uint16_t)dst_wx;
            g_wf_su[slot].y      = (uint16_t)dst_wy;
            g_wf_su[slot].stride = (uint16_t)dst_stride;
            g_wf_su[slot].valid  = 1u;
            g_wf_su[slot].age    = 0u;
            g_wf_su[slot ^ 1].age++;
            match = slot;
        }

        for (uint32_t dy = 0; dy < (uint32_t)WF_H; dy++) {
            memcpy(db + ((uint32_t)dst_wy + dy) * dst_stride + (uint32_t)dst_wx,
                   hud_cached + ((uint32_t)src_wy + dy) * GX9_OSD_W + (uint32_t)src_wx,
                   (uint32_t)WF_W * 4u);
        }
        g_wf_su[match].sig_tl = db[(uint32_t)(dst_wy + 2) * dst_stride + (uint32_t)(dst_wx + 2)];
        g_wf_su[match].sig_br = db[(uint32_t)(dst_wy + WF_H - 3) * dst_stride + (uint32_t)(dst_wx + WF_W - 3)];
    }

    __asm__ volatile ("dsb sy" ::: "memory");
    __sync_lock_release(&g_wf_p6_lock);
}

void gx9_waveform_sync_plane6(uint32_t osd_pa, const uint32_t *hud_cached,
                              int wf_on, int wx, int wy)
{
    const uint32_t *d = (*(volatile uint32_t *)0x05EC4650u == 2u)
                      ? (const uint32_t *)0x05F8D9A0u
                      : (const uint32_t *)0x05F8D890u;
    gx9_waveform_sync_plane6_desc(osd_pa, d, hud_cached, wf_on, wx, wy);
}

/* Direct real-hardware front Plane-6 push: keeps waveform live at 12.5 fps and touch-drag at
 * 60+ fps even when stock GX9 firmware only commits Plane 6 at 1.0 Hz in steady Live View!
 * Note: Built-in LCD and Built-in LVF both run on ch0 (0x05F8D890, 864x480 vs 1280x720);
 * ch1 (0x05F8D9A0) is External HDMI (0x05EC4650 == 2). Never push to a stale inactive channel! */
void gx9_waveform_push_front_hw(uint32_t active_slot)
{
    if (gx9_is_qemu_host()) return;
    if (gx9_natmenu_is_open() || gx9_natmenu_owns_osd()) return;

    const uint32_t *hud = 0;
    int wf_on = 0, wx = 0, wy = 0;
    if (active_slot >= 1u && active_slot <= 2u) {
        uint32_t idx = active_slot - 1u;
        hud   = (const uint32_t *)(unsigned long)(idx ? HUD_CACHED_1 : HUD_CACHED_0);
        wf_on = (int)g_wf_slot_on[idx];
        wx    = (int)g_wf_slot_x[idx];
        wy    = (int)g_wf_slot_y[idx];
    }

    uint32_t ext_out = *(volatile uint32_t *)0x05EC4650u;
    const uint32_t *d0 = (const uint32_t *)0x05F8D890u;
    const uint32_t *d1 = (const uint32_t *)0x05F8D9A0u;
    if (ext_out == 2u && d1[2] == 6u && gx9_wf_is_stock_osd_pa(d1[3])) {
        gx9_waveform_sync_plane6_desc(d1[3], d1, hud, wf_on, wx, wy);
    } else if (d0[2] == 6u && gx9_wf_is_stock_osd_pa(d0[3])) {
        gx9_waveform_sync_plane6_desc(d0[3], d0, hud, wf_on, wx, wy);
    }
}

void gx9_waveform_set_pos(int x, int y)
{
    int nx = wf_norm_x(x);
    int ny = wf_norm_y(y);
    gx9_wf_x = nx;
    gx9_wf_y = ny;
    g_wf_req_x = (int16_t)nx;
    g_wf_req_y = (int16_t)ny;
    g_wf_pre_drag_x = (int16_t)nx;
    g_wf_pre_drag_y = (int16_t)ny;
    g_wf_pos_req = 0u;
    g_wf_post_drag_ticks = 0u;
}

void gx9_waveform_reset_pos(void)
{
    g_wf_touch_down = 0u;
    g_wf_post_drag_ticks = 0u;
    g_wf_sel_ticks = 0u;
    g_wf_tap_ticks = 0u;
    gx9_waveform_set_pos(WF_DEF_X, WF_DEF_Y);
}

void gx9_waveform_cancel_touch(void)
{
    g_wf_touch_down = 0u;
    g_wf_pos_req = 0u;
    g_wf_post_drag_ticks = 0u;
    g_wf_sel_ticks = 0u;
    g_wf_tap_ticks = 0u;
    g_wf_disp_swallow = 0u;
}

int gx9_waveform_is_dragging(void)
{
    return g_wf_touch_down ? 1 : 0;
}

int gx9_waveform_take_save_req(void)
{
    if (!g_wf_save_req || g_wf_touch_down || g_wf_post_drag_ticks > 0u) return 0;
    g_wf_save_req = 0u;
    return 1;
}

/* Called from gx9_touch_dispatch_hook on Live View when no menu/floating-card/lock is active.
 * Returns 1 when touch is consumed by the waveform (caller frees EVM block & blocks Touch-AF). */
int gx9_waveform_on_touch(int x864, int y480, uint16_t st)
{
    if (!g_wf_visible || !gx9_waveform_on ||
        gx9_natmenu_is_open() || gx9_natmenu_owns_osd() ||
        !p_plain_shooting() || !gx9_wf_disp_allows_osd() || gx9_wf_evf_active()) {
        g_wf_touch_down = 0u;
        return 0;
    }

    if (!g_wf_touch_down) {
        if (st != 1u) return 0;
        /* Match waveform box (+4px ergonomic finger padding, strictly left of x=816 touch tabs) */
        int hit = (x864 < 816 &&
                   x864 >= gx9_wf_x - 4 && x864 < gx9_wf_x + WF_W + 4 &&
                   y480 >= gx9_wf_y - 4 && y480 < gx9_wf_y + WF_H + 4);
        if (!hit) {
            if (g_wf_sel_ticks > 0u) {
                g_wf_sel_ticks = 0u;
                g_wf_tap_ticks = 0u;
                g_wf_touch_dirty = 1u;
            }
            return 0;
        }
        if (g_wf_post_drag_ticks == 0u) {
            g_wf_pre_drag_x = (int16_t)gx9_wf_x;
            g_wf_pre_drag_y = (int16_t)gx9_wf_y;
        }
        g_wf_touch_down = 1u;
        g_wf_hold_wdog = 0u;
        g_wf_drag_dx = (int16_t)(x864 - gx9_wf_x);
        g_wf_drag_dy = (int16_t)(y480 - gx9_wf_y);
        g_wf_press_x = (int16_t)x864;
        g_wf_press_y = (int16_t)y480;
        g_wf_moved = 0u;
        g_wf_sel_ticks = 150u;
        g_wf_touch_dirty = 1u;
        return 1;
    }

    g_wf_hold_wdog = 0u;
    if (st == 3u || st == 1u) {
        int dx_p = x864 - (int)g_wf_press_x;
        int dy_p = y480 - (int)g_wf_press_y;
        if (dx_p > 5 || dx_p < -5 || dy_p > 5 || dy_p < -5) {
            g_wf_moved = 1u;
        }
        int nx = wf_norm_x(x864 - (int)g_wf_drag_dx);
        int ny = wf_norm_y(y480 - (int)g_wf_drag_dy);
        g_wf_req_x = (int16_t)nx;
        g_wf_req_y = (int16_t)ny;
        __asm__ volatile ("dmb ish" ::: "memory");
        g_wf_pos_req = 1u;
        g_wf_sel_ticks = 150u;
        g_wf_touch_dirty = 1u;
        return 1;
    }

    /* st == 2 (release) or other touch-end event */
    g_wf_touch_down = 0u;
    g_wf_sel_ticks = 150u;
    if (!g_wf_moved) {
        if (g_wf_tap_ticks > 0u) {
            /* Double-tap snaps back to default lower-right slot (658, 314) */
            g_wf_tap_ticks = 0u;
            g_wf_req_x = (int16_t)WF_DEF_X;
            g_wf_req_y = (int16_t)WF_DEF_Y;
            __asm__ volatile ("dmb ish" ::: "memory");
            g_wf_pos_req = 1u;
            g_wf_post_drag_ticks = 65u;
        } else {
            g_wf_tap_ticks = 38u; /* 380 ms double-tap window */
        }
    } else {
        g_wf_tap_ticks = 0u;
        g_wf_post_drag_ticks = 65u; /* 650 ms pre-EVF nose/cheek swipe rollback guard before saving */
    }
    g_wf_touch_dirty = 1u;
    return 1;
}

/* Stock GX9 Histogram behavior: pressing [DISP.] while yellow selection border is lit
 * resets waveform position to default lower-right (658, 314) without cycling DISP. screen! */
void gx9_waveform_filter_keys(uint32_t *key_status, uint32_t *p_keys, uint32_t *p_rising)
{
    if (g_wf_disp_swallow) {
        if ((*p_keys & K_DISP) == 0u) {
            g_wf_disp_swallow = 0u;
        } else {
            if (key_status) *key_status &= ~K_DISP;
            *p_keys &= ~K_DISP;
            *p_rising &= ~K_DISP;
        }
        return;
    }
    if (g_wf_visible && g_wf_sel_ticks > 0u && (*p_rising & K_DISP)) {
        g_wf_disp_swallow = 1u;
        if (key_status) *key_status &= ~K_DISP;
        *p_keys &= ~K_DISP;
        *p_rising &= ~K_DISP;
        g_wf_touch_down = 0u;
        g_wf_post_drag_ticks = 0u;
        g_wf_tap_ticks = 0u;
        g_wf_sel_ticks = 45u;
        g_wf_pre_drag_x = (int16_t)WF_DEF_X;
        g_wf_pre_drag_y = (int16_t)WF_DEF_Y;
        g_wf_req_x = (int16_t)WF_DEF_X;
        g_wf_req_y = (int16_t)WF_DEF_Y;
        __asm__ volatile ("dmb ish" ::: "memory");
        g_wf_pos_req = 1u;
        g_wf_save_req = 1u;
        g_wf_touch_dirty = 1u;
    }
}

/* Called at the end of gx9_ip_push_hook(type == 0) after stock + NOVA edits are applied */
static void gx9_wf_on_ip_push(const uint8_t *image)
{
    if (!image) return;
    uint16_t en1 = *(const volatile uint16_t *)(image + 0x60u);
    if (en1 == 0u) return;

    uint32_t x_sum = 0u;
    uint32_t y_sum = 0u;
    uint32_t sig = 2166136261u;
    uint8_t nibs[28];
    uint8_t incs[28];

    for (int i = 0; i < 28; i++) {
        uint16_t wn = *(const volatile uint16_t *)(image + 0x6Cu + (uint32_t)(2 * i)) & 15u;
        uint16_t dy = *(const volatile uint16_t *)(image + 0xA4u + (uint32_t)(2 * i)) & 0xFFu;
        nibs[i] = (uint8_t)wn;
        incs[i] = (uint8_t)dy;
        x_sum += (1u << wn);
        y_sum += (uint32_t)dy;
        sig = (sig ^ wn) * 16777619u;
        sig = (sig ^ dy) * 16777619u;
    }

    if (x_sum < 4096u || x_sum > 65536u || y_sum < 32u || y_sum > 1024u) {
        return;
    }
    if (!g_wf_hw_valid || sig != g_wf_hw_sig) {
        for (int i = 0; i < 28; i++) {
            g_wf_hw_nibs[i] = nibs[i];
            g_wf_hw_incs[i] = incs[i];
        }
        __asm__ volatile ("dmb ish" ::: "memory");
        g_wf_hw_sig = sig;
        g_wf_hw_valid = 1u;
    }
}

static int gx9_wf_eval_hw_knots(int x_q14)
{
    if (x_q14 <= 0) return 0;
    int kx0 = 0;
    int ky0 = 0;
    for (int i = 0; i < 28; i++) {
        int dx = 1 << (g_wf_hw_nibs[i] & 15u);
        int dy = (int)g_wf_hw_incs[i] * 32;
        int kx1 = kx0 + dx;
        int ky1 = ky0 + dy;
        if (x_q14 <= kx1) {
            return ky0 + ((ky1 - ky0) * (x_q14 - kx0)) / dx;
        }
        kx0 = kx1;
        ky0 = ky1;
    }
    return ky0;
}

static void gx9_wf_rebuild_lut_if_needed(int nd_frames)
{
    uint32_t sig = 0x57463235u;
    sig = sig * 33u ^ (uint32_t)g_wf_hw_valid;
    sig = sig * 33u ^ g_wf_hw_sig;
    sig = sig * 33u ^ (uint32_t)g_ab_bypass;
    sig = sig * 33u ^ (uint32_t)(cfg.look & 0xFF);
    sig = sig * 33u ^ (uint32_t)(cfg.lut & 0xFF);
    sig = sig * 33u ^ (uint32_t)(cfg.look_strength & 0xFF);
    sig = sig * 33u ^ (uint32_t)(cfg.cinelike & 0x0F);
    sig = sig * 33u ^ (uint32_t)(cfg.lmonod & 0x0F);
    sig = sig * 33u ^ (uint32_t)(cfg.t_contrast & 0xFF);
    sig = sig * 33u ^ (uint32_t)(cfg.t_shadows & 0xFF);
    sig = sig * 33u ^ (uint32_t)(cfg.t_highlights & 0xFF);
    sig = sig * 33u ^ (uint32_t)(cfg.t_black & 0xFF);
    sig = sig * 33u ^ (uint32_t)(cfg.t_white & 0xFF);
    sig = sig * 33u ^ (uint32_t)(cfg.t_mid & 0xFF);
    sig = sig * 33u ^ (uint32_t)(nd_frames & 0x0F);
    sig = sig * 33u ^ (uint32_t)(*(volatile uint8_t *)0x06138152u);

    if (sig == g_wf_lut_sig) return;
    g_wf_lut_sig = sig;

    int eff_look = g_ab_bypass ? -1 : cfg.look;
    int nova_curve_on = (!g_ab_bypass && (eff_look > 0 || tone_active() || cfg.cinelike > 0)) ? 1 : 0;
    int has_3d = (!g_ab_bypass && cfg.lut > 0 && feat_hw_table(g_wf_lut9_tmp)) ? 1 : 0;
    int use_hw = (g_wf_hw_valid && !nova_curve_on) ? 1 : 0;

    for (int i = 0; i <= 256; i++) {
        int x_q14 = i * 64;
        if (nd_frames >= 2) {
            static const uint16_t nd_q8[9] = { 256u, 256u, 136u, 118u, 100u, 86u, 82u, 77u, 73u };
            uint32_t sc = (nd_frames <= 8) ? nd_q8[nd_frames] : 73u;
            x_q14 = (int)(((uint32_t)x_q14 * sc + 128u) >> 8);
        }
        int y_q14 = use_hw ? gx9_wf_eval_hw_knots(x_q14) : look_curve_y(eff_look, x_q14);
        int y8 = (y_q14 + 32) >> 6;
        y8 = wf_clamp_i(y8, 0, 255);
        if (has_3d) {
            y8 = (lut9_luma_q4(g_wf_lut9_tmp, y8) + 8) >> 4;
            y8 = wf_clamp_i(y8, 0, 255);
        }
        g_wf_lut257[i] = (uint8_t)y8;
    }
}

int gx9_waveform_visible(void)
{
    return g_wf_visible ? 1 : 0;
}

uint32_t gx9_waveform_hash(void)
{
    if (!g_wf_visible) return 0u;
    uint32_t sel = (!g_wf_prev_evf && (g_wf_touch_down || g_wf_sel_ticks > 0u)) ? 1u : 0u;
    uint32_t h = g_wf_vhash ^ ((uint32_t)(gx9_wf_x & 0x7FF) << 11) ^
                 ((uint32_t)(gx9_wf_y & 0x3FF) << 22) ^
                 ((uint32_t)(g_wf_prev_evf & 1u) << 1) ^ sel;
    return h ? h : 1u;
}

void gx9_waveform_withdraw(void)
{
    g_wf_touch_down = 0u;
    g_wf_post_drag_ticks = 0u;
    g_wf_sel_ticks = 0u;
    g_wf_tap_ticks = 0u;
    g_wf_disp_swallow = 0u;
    g_wf_visible = 0u;
    g_wf_vhash = 0u;
    g_wf_slot_on[0] = 0u;
    g_wf_slot_on[1] = 0u;
}

static inline void wf_plot_hit(uint8_t *col_bins, int bin, uint8_t weight)
{
    if ((unsigned)bin >= (unsigned)WF_PH) return;
    int idx = bin >> 1;
    int sh  = (bin & 1) << 2;
    uint32_t b = col_bins[idx];
    uint32_t v = ((b >> sh) & 15u) + (uint32_t)weight;
    if (v > 15u) v = 15u;
    col_bins[idx] = (uint8_t)((b & ~(15u << sh)) | (v << sh));
}

/* Sample live 48x36 Venus ISP spatial grid & handle instant 100 Hz touch-drag repositioning */
int gx9_waveform_poll(int is_menu_open)
{
    int want = (gx9_waveform_on != 0) && !is_menu_open &&
               !gx9_natmenu_is_open() && !gx9_natmenu_owns_osd() &&
               (g_plain_stable_ticks >= 25u) &&
               p_plain_shooting() && gx9_wf_disp_allows_osd();
    if (!want) {
        int was = g_wf_visible ? 1 : 0;
        gx9_waveform_withdraw();
        g_wf_tick_div = 0u;
        return was;
    }

    int ui_changed = 0;
    int evf_now = gx9_wf_evf_active() ? 1 : 0;
    if ((uint8_t)evf_now != g_wf_prev_evf) {
        g_wf_prev_evf = (uint8_t)evf_now;
        ui_changed = 1;
    }

    /* Rangefinder EVF nose/cheek guard:
     * If eye sensor activates EVF mid-drag OR within 650 ms of a rear-LCD touch drag,
     * immediately roll back to pre-drag LCD coordinates and clear yellow touch highlight! */
    if (evf_now) {
        if (g_wf_touch_down || g_wf_post_drag_ticks > 0u) {
            gx9_waveform_set_pos((int)g_wf_pre_drag_x, (int)g_wf_pre_drag_y);
            g_wf_touch_down = 0u;
            g_wf_hold_wdog = 0u;
            g_wf_sel_ticks = 0u;
            g_wf_tap_ticks = 0u;
            g_wf_save_req = 0u;
            ui_changed = 1;
        } else if (g_wf_sel_ticks > 0u) {
            g_wf_sel_ticks = 0u;
            g_wf_tap_ticks = 0u;
            ui_changed = 1;
        }
    } else if (!g_wf_touch_down && g_wf_post_drag_ticks > 0u) {
        g_wf_post_drag_ticks--;
        if (g_wf_post_drag_ticks == 0u) {
            g_wf_pre_drag_x = (int16_t)gx9_wf_x;
            g_wf_pre_drag_y = (int16_t)gx9_wf_y;
            g_wf_save_req = 1u;
        }
    }

    /* Watchdog auto-release if touch-end was eaten by mode switch */
    if (g_wf_touch_down) {
        if (++g_wf_hold_wdog > 300u) {
            g_wf_touch_down = 0u;
            g_wf_hold_wdog = 0u;
            g_wf_save_req = 1u;
            ui_changed = 1;
        }
    } else {
        g_wf_hold_wdog = 0u;
        if (g_wf_sel_ticks > 0u) {
            g_wf_sel_ticks--;
            if (g_wf_sel_ticks == 0u) ui_changed = 1;
        }
    }
    if (g_wf_tap_ticks > 0u) {
        g_wf_tap_ticks--;
    }

    /* Apply pending touch-drag coordinates immediately at 100 Hz! */
    if (g_wf_pos_req) {
        int rx = (int)g_wf_req_x;
        int ry = (int)g_wf_req_y;
        g_wf_pos_req = 0u;
        int nx = wf_norm_x(rx);
        int ny = wf_norm_y(ry);
        if (nx != gx9_wf_x || ny != gx9_wf_y) {
            gx9_wf_x = nx;
            gx9_wf_y = ny;
            ui_changed = 1;
        }
    }
    if (g_wf_touch_dirty) {
        g_wf_touch_dirty = 0u;
        ui_changed = 1;
    }

    /* Refresh bins immediately on first reveal, then every 8 ticks (~12.5 fps);
     * during rapid touch-drag between 8-tick intervals, redraw existing bins at 100 Hz! */
    if (g_wf_visible && g_wf_bins_ready) {
        g_wf_tick_div++;
        if (g_wf_tick_div < 8u) {
            return ui_changed;
        }
    }
    g_wf_tick_div = 0u;

    uint32_t base = *(volatile uint32_t *)(0x05EC5F70u + 0x08u);
    if (base < 0x05000000u || base >= 0x0FD00000u || (base & 3u) != 0u) {
        return ui_changed;
    }
    if (*(volatile uint16_t *)(base + 0x0874u) != 0x06C0u ||
        *(volatile uint16_t *)(base + 0x0876u) != 0x0030u ||
        *(volatile uint16_t *)(base + 0x0878u) != 0x0024u) {
        return ui_changed;
    }

#ifdef GX9_ND_TEST
    int nd_frames = gx9_nd_preview();
#else
    int nd_frames = 0;
#endif
    gx9_wf_rebuild_lut_if_needed(nd_frames);

    const volatile uint16_t *p_y = (const volatile uint16_t *)(base + 0x0880u);
    const volatile uint16_t *p_r = (const volatile uint16_t *)(base + 0x1600u);
    const volatile uint16_t *p_g = (const volatile uint16_t *)(base + 0x2380u);
    const volatile uint16_t *p_b = (const volatile uint16_t *)(base + 0x3100u);

    int bwf = (!g_ab_bypass && gx9_bw_filter >= 1 && gx9_bw_filter <= 4) ? gx9_bw_filter : 0;
    static const uint16_t bw_w[5][3] = {
        { 306u, 601u, 117u },
        { 430u, 543u,  51u },
        { 563u, 410u,  51u },
        { 737u, 236u,  51u },
        { 154u, 768u, 102u },
    };

    for (int zy = 0; zy < 36; zy++) {
        int row_off = zy * 48;
        for (int zx = 0; zx < 48; zx++) {
            uint32_t y_lin;
            if (bwf > 0) {
                uint32_t r = p_r[row_off + zx];
                uint32_t g = p_g[row_off + zx];
                uint32_t b = p_b[row_off + zx];
                y_lin = (bw_w[bwf][0] * r + bw_w[bwf][1] * g + bw_w[bwf][2] * b) >> 10;
            } else {
                y_lin = p_y[row_off + zx];
            }
            uint32_t q14 = (y_lin * 65u) >> 6;
            if (q14 >= 16384u) {
                g_wf_ygrid[zy][zx] = g_wf_lut257[256];
            } else {
                uint32_t idx = q14 >> 6;
                uint32_t frac = q14 & 63u;
                uint32_t v0 = g_wf_lut257[idx];
                uint32_t v1 = g_wf_lut257[idx + 1u];
                g_wf_ygrid[zy][zx] = (uint8_t)((v0 * (64u - frac) + v1 * frac + 32u) >> 6);
            }
        }
    }

    uint16_t asp = *(volatile uint16_t *)0x06138470u;
    int cx0 = 0, cx1 = 47, cy0 = 0, cy1 = 35;
    if (asp == 0x0200u) {
        cy0 = 2; cy1 = 33;
    } else if (asp == 0x0300u) {
        cy0 = 4; cy1 = 31;
    } else if (asp == 0x0400u) {
        cx0 = 6; cx1 = 41;
    }
    int cspan_q8 = (cx1 - cx0) << 8;

    memset(g_wf_bins, 0, sizeof(g_wf_bins));

    for (int col = 0; col < WF_PW; col++) {
        int pos_q8 = (cx0 << 8) + (col * cspan_q8) / (WF_PW - 1);
        int zx0 = pos_q8 >> 8;
        int wx  = pos_q8 & 0xFF;
        int zx1 = (zx0 < cx1) ? (zx0 + 1) : cx1;
        uint8_t *cb = g_wf_bins[col];

        int prev_y8 = -1;
        for (int zy = cy0; zy <= cy1; zy++) {
            int ya = (int)g_wf_ygrid[zy][zx0];
            int yb = (int)g_wf_ygrid[zy][zx1];
            int y8 = (ya * (256 - wx) + yb * wx + 128) >> 8;

            if (prev_y8 < 0) {
                int bin_q4 = (y8 * (WF_PH - 1) * 16 + 127) / 255;
                int bin = bin_q4 >> 4;
                wf_plot_hit(cb, bin, 2u);
            } else {
                for (int s = 1; s <= 4; s++) {
                    int ys = (prev_y8 * (4 - s) + y8 * s + 2) >> 2;
                    int bin_q4 = (ys * (WF_PH - 1) * 16 + 127) / 255;
                    int bin = bin_q4 >> 4;
                    int rem = bin_q4 & 15;
                    wf_plot_hit(cb, bin, (s == 4) ? 2u : 1u);
                    if (rem >= 12) {
                        wf_plot_hit(cb, bin + 1, 1u);
                    } else if (rem <= 3 && bin > 0) {
                        wf_plot_hit(cb, bin - 1, 1u);
                    }
                }
            }
            prev_y8 = y8;
        }
    }

    uint32_t h = 0x811C9DC5u;
    const uint32_t *wp = (const uint32_t *)g_wf_bins;
    for (unsigned i = 0; i < sizeof(g_wf_bins) / 4u; i++) {
        h = (h ^ wp[i]) * 16777619u;
    }
    if (h == 0u) h = 1u;

    int changed = (ui_changed || !g_wf_visible || h != g_wf_vhash) ? 1 : 0;
    g_wf_visible = 1u;
    g_wf_bins_ready = 1u;
    g_wf_vhash = h;
    return changed;
}

void gx9_waveform_render_to_hud(uint32_t *fb)
{
    if (!g_wf_visible || !fb) return;

    int wx0 = wf_norm_x(gx9_wf_x);
    int wy0 = wf_norm_y(gx9_wf_y);
    int selected = (!gx9_wf_evf_active() && (g_wf_touch_down || g_wf_sel_ticks > 0u)) ? 1 : 0;

    /* Authentic Panasonic GX9 Stock Histogram Frame & Active-Drag Palette:
     *   - Idle:   2px right-angled RGB(100,100,100) gray border
     *   - Active: 2px right-angled Panasonic Amber-Yellow RGB(255,192,0) border while touched/dragged
     *   - Glass:  Clean smoked-black semi-transparent backdrop rgba(0,0,0,162) */
    const uint32_t c_border = selected ? wf_rgba(255, 192, 0, 245) : wf_rgba(100, 100, 100, 218);
    const uint32_t c_glass  = wf_rgba(0,   0,   0,   162);
    const uint32_t c_grid   = wf_rgba(78,  78,  78,  176);
    const uint32_t c_tick   = selected ? wf_rgba(255, 214, 72, 235) : wf_rgba(196, 196, 196, 210);

    static const uint32_t k_phosphor[9] = {
        0u,
        (116u << 24) | (116u << 16) | (116u << 8) | 194u,
        (160u << 24) | (160u << 16) | (160u << 8) | 209u,
        (190u << 24) | (190u << 16) | (190u << 8) | 221u,
        (213u << 24) | (213u << 16) | (213u << 8) | 232u,
        (230u << 24) | (230u << 16) | (230u << 8) | 241u,
        (243u << 24) | (243u << 16) | (243u << 8) | 248u,
        (251u << 24) | (251u << 16) | (251u << 8) | 252u,
        (255u << 24) | (255u << 16) | (255u << 8) | 255u,
    };

    for (int dy = 0; dy < WF_H; dy++) {
        uint32_t *row = fb + (uint32_t)(wy0 + dy) * GX9_OSD_W + (uint32_t)wx0;
        if (dy <= 1 || dy >= WF_H - 2) {
            for (int dx = 0; dx < WF_W; dx++) row[dx] = c_border;
        } else {
            row[0] = c_border;
            row[1] = c_border;
            for (int dx = 2; dx < WF_W - 2; dx++) row[dx] = c_glass;
            row[WF_W - 2] = c_border;
            row[WF_W - 1] = c_border;
        }
    }

    static const uint8_t k_ire_dy[5] = {
        WF_PY + 0,
        WF_PY + 20,
        WF_PY + (WF_PH / 2),
        WF_PY + 60,
        WF_PY + (WF_PH - 1),
    };
    for (int g = 0; g < 5; g++) {
        uint32_t *row = fb + (uint32_t)(wy0 + k_ire_dy[g]) * GX9_OSD_W + (uint32_t)wx0;
        row[2] = c_tick;
        row[3] = c_tick;
        row[4] = c_tick;
        row[WF_W - 5] = c_tick;
        row[WF_W - 4] = c_tick;
        row[WF_W - 3] = c_tick;
        int step = (g == 0 || g == 2 || g == 4) ? 4 : 6;
        for (int dx = WF_PX; dx < WF_PX + WF_PW; dx += step) {
            row[dx] = c_grid;
        }
    }

    for (int col = 0; col < WF_PW; col++) {
        const uint8_t *cb = g_wf_bins[col];
        int dx = WF_PX + col;
        for (int idx = 0; idx < WF_PH / 2; idx++) {
            uint8_t pair = cb[idx];
            if (pair == 0u) continue;
            uint8_t w0 = pair & 15u;
            if (w0 != 0u) {
                int dy0 = WF_PY + (WF_PH - 1 - (idx << 1));
                fb[(uint32_t)(wy0 + dy0) * GX9_OSD_W + (uint32_t)(wx0 + dx)] =
                    k_phosphor[(w0 >= 8u) ? 8u : w0];
            }
            uint8_t w1 = pair >> 4;
            if (w1 != 0u) {
                int dy1 = WF_PY + (WF_PH - 1 - ((idx << 1) + 1));
                fb[(uint32_t)(wy0 + dy1) * GX9_OSD_W + (uint32_t)(wx0 + dx)] =
                    k_phosphor[(w1 >= 8u) ? 8u : w1];
            }
        }
    }
}

#endif /* GX9_WAVEFORM_INC */
