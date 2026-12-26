/* gx9_float_card.inc - Live-View Smoked-Glass Quick Film/LUT Floating Card.
 * Included directly inside nova/gx9_plat.c right before update_closed_hud(). */

#ifndef GX9_FLOAT_CARD_INC
#define GX9_FLOAT_CARD_INC

int gx9_quick_card = 1;
volatile uint8_t g_float_clear_commits = 0;

#define FL_X            24
#define FL_Y            56
#define FL_W            286
#define FL_H            356
#define FL_BAND_H       48
#define FL_TAB_Y        8
#define FL_TAB_H        30
#define FL_LIST_Y       44
#define FL_ROW_H        36
#define FL_VIS_ROWS     7
#define FL_BAR_Y        300
#define FL_BAR_H        50
#define FL_HOLD_TICKS   40u
#define FL_REP_DELAY    42u
#define FL_REP_INTV     16u
#define FL_SAVE_TICKS   120u

static void update_closed_hud(int force);
static void gx9_ext_save(void);
void gx9_recipe_apply_live(void);
void gx9_on_lut_selected(void);
extern uint8_t g_gx9_live_switch;

static uint8_t  g_float_open = 0;
static uint8_t  g_float_tab = 0;       /* 0 = Recipes, 1 = Films, 2 = Live LUT */
static int      g_float_sel = 0;
static int      g_float_scroll = 0;
static uint8_t  g_float_wait_afae_rel = 0;
static uint16_t g_afae_hold_cnt = 0;
static uint8_t  g_afae_tap_ticks = 0;
static uint32_t g_float_prev_keys = 0;
static uint32_t g_float_swallow_mask = 0;
static int8_t   g_float_ud_dir = 0;
static uint16_t g_float_ud_cnt = 0;
static uint8_t  g_float_dirty = 0;
static uint16_t g_float_save_ticks = 0;
static uint8_t  g_float_drag_bar = 0;

static int fl_clamp(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static const char *fl_recipe_label(int idx)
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
    if (idx < 0 || idx > 8) idx = 0;
    return names[idx];
}

static int fl_tab_count(int tab)
{
    if (tab == 0) return 9; /* Off + 8 recipes */
    if (tab == 1) return 1 + look_count();
    return 1 + (n_luts > 0 ? n_luts : 0);
}

static int fl_active_idx(int tab)
{
    if (tab == 0) return fl_clamp(gx9_recipe_idx, 0, 8);
    if (gx9_recipe_idx > 0) return 0; /* Recipe active -> Films & Live LUT show Off */
    if (tab == 1) return fl_clamp(cfg.look, 0, look_count());
    if (cfg.look > 0 && feat_vlog_companion(cfg.look) >= 0) return 0;
    return fl_clamp(cfg.lut, 0, n_luts > 0 ? n_luts : 0);
}

static const char *fl_item_label(int tab, int idx)
{
    if (idx == 0) return "\xe5\x85\xb3\xe9\x97\xad"; /* 关闭 */
    if (tab == 0) return fl_recipe_label(idx);
    if (tab == 1) {
        if (idx >= 1 && idx <= look_count()) return look_get(idx)->name;
        return "";
    }
    if (idx >= 1 && idx <= n_luts) return lut_name[idx - 1];
    return "";
}

static void fl_sync_scroll(int cnt)
{
    if (cnt <= FL_VIS_ROWS) {
        g_float_scroll = 0;
        return;
    }
    if (g_float_sel < g_float_scroll) g_float_scroll = g_float_sel;
    if (g_float_sel >= g_float_scroll + FL_VIS_ROWS) {
        g_float_scroll = g_float_sel - FL_VIS_ROWS + 1;
    }
    int max_sc = cnt - FL_VIS_ROWS;
    if (g_float_scroll > max_sc) g_float_scroll = max_sc;
    if (g_float_scroll < 0) g_float_scroll = 0;
}

static void fl_select_tab(int tab)
{
    g_float_tab = (uint8_t)fl_clamp(tab, 0, 2);
    int cnt = fl_tab_count(g_float_tab);
    g_float_sel = fl_clamp(fl_active_idx(g_float_tab), 0, cnt - 1);
    g_float_scroll = 0;
    if (cnt > FL_VIS_ROWS && g_float_sel >= FL_VIS_ROWS) {
        g_float_scroll = g_float_sel - (FL_VIS_ROWS / 2);
    }
    fl_sync_scroll(cnt);
}

static void fl_apply_item(int tab, int idx)
{
    g_gx9_live_switch = 1u;
    if (tab == 0) {
        gx9_recipe_idx = fl_clamp(idx, 0, 8);
        gx9_recipe_apply_live();
    } else if (tab == 1) {
        int lk = fl_clamp(idx, 0, look_count());
        feat_film_loading();
        cfg.look = lk;
        feat_apply_look();
    } else {
        int lt = fl_clamp(idx, 0, n_luts > 0 ? n_luts : 0);
        if (lt == 0 && gx9_recipe_idx != 0 && cfg.lut != 0) {
            gx9_on_lut_selected();
        }
        feat_lut_select(lt);
    }
    g_gx9_live_switch = 0u;
    g_float_dirty = 1;
    g_float_save_ticks = FL_SAVE_TICKS;
}

static void fl_set_strength(int val)
{
    int v = fl_clamp(val, 0, 100);
    if (g_float_tab == 2) {
        if (ui_lut_strength != v || (cfg.look == 0 && cfg.look_strength != v)) {
            ui_lut_strength = v;
            if (cfg.look == 0) cfg.look_strength = v;
            if (cfg.lut) feat_apply_engine();
            g_float_dirty = 1;
            g_float_save_ticks = FL_SAVE_TICKS;
        }
    } else {
        if (cfg.look_strength != v) {
            cfg.look_strength = v;
            if (cfg.lut == 0) ui_lut_strength = v;
            feat_apply_look();
            g_float_dirty = 1;
            g_float_save_ticks = FL_SAVE_TICKS;
        }
    }
}

static void fl_flush_save(void)
{
    if (!g_float_dirty) return;
    g_float_dirty = 0;
    g_float_save_ticks = 0;
    gx9_ext_save();
    feat_save();
}

static void fl_close(void)
{
    if (!g_float_open) return;
    g_float_open = 0;
    g_float_clear_commits = 8u;
    g_float_ud_dir = 0;
    g_float_ud_cnt = 0;
    g_float_drag_bar = 0;
    g_float_wait_afae_rel = 0;
    if (g_ab_bypass) {
        g_ab_bypass = 0;
        publish_isp_mbox(g_isp_hook_enabled);
        int gl = gx9_effective_grain_level(feat_grain_level());
        if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0);
        else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off();
    }
    fl_flush_save();
    if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
}

static void fl_move_sel(int delta)
{
    int cnt = fl_tab_count(g_float_tab);
    if (cnt <= 0) return;
    int next = fl_clamp(g_float_sel + delta, 0, cnt - 1);
    if (next == g_float_sel) return;
    g_float_sel = next;
    fl_sync_scroll(cnt);
    fl_apply_item(g_float_tab, g_float_sel);
}

int gx9_float_is_open(void)
{
    return g_float_open ? 1 : 0;
}

uint32_t gx9_float_state_hash(void)
{
    if (!g_float_open) return 0u;
    int str = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
    uint32_t h = 0x9e3779b9u;
    h = h * 33u ^ (uint32_t)g_float_tab;
    h = h * 33u ^ (uint32_t)g_float_sel;
    h = h * 33u ^ (uint32_t)g_float_scroll;
    h = h * 33u ^ (uint32_t)str;
    h = h * 33u ^ (uint32_t)g_ab_bypass;
    h = h * 33u ^ (uint32_t)gx9_recipe_idx;
    h = h * 33u ^ (uint32_t)cfg.look;
    h = h * 33u ^ (uint32_t)cfg.lut;
    h = h * 33u ^ (uint32_t)look_count();
    h = h * 33u ^ (uint32_t)n_luts;
    h = h * 33u ^ i18n_generation();
    return h ? h : 1u;
}

static void fl_fmt_pct(char *dst, int val)
{
    char num[8];
    fmt_int(num, fl_clamp(val, 0, 100));
    dst[0] = '\0';
    s_cat(dst, num);
    s_cat(dst, "%");
}

void gx9_float_render_to_hud(uint32_t *fb_rgba, uint16_t *bx0, uint16_t *bx1, uint16_t *by0, uint16_t *by1)
{
    if (!g_float_open || !fb_rgba) return;

    static const char *const tab_names[3] = {
        "\xe9\x85\x8d\xe6\x96\xb9",                     /* 配方 */
        "\xe8\x83\xb6\xe5\x8d\xb7",                     /* 胶卷 */
        "\xe5\xae\x9e\xe6\x97\xb6 LUT"                  /* 实时 LUT */
    };

    const u32 col_bg      = RGBA(14, 16, 20, 178);
    const u32 col_border  = RGBA(255, 255, 255, 44);
    const u32 col_amber   = RGB(245, 166, 35);
    const u32 col_amber_f = RGBA(245, 166, 35, 232);
    const u32 col_row_sel = RGBA(245, 166, 35, 44);
    const u32 col_tab_off = RGBA(255, 255, 255, 18);
    const u32 col_txt_hi  = RGB(244, 246, 250);
    const u32 col_txt_dim = RGBA(190, 198, 210, 190);
    const u32 col_txt_hint = RGB(224, 230, 240);
    const u32 col_txt_dk  = RGB(16, 18, 22);
    const u32 col_div     = RGBA(255, 255, 255, 24);

    int cnt = fl_tab_count(g_float_tab);
    int act = fl_active_idx(g_float_tab);
    int str = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
    str = fl_clamp(str, 0, 100);

    char pct_buf[8];
    fl_fmt_pct(pct_buf, str);

    for (int band_y = 0; band_y < FL_H; band_y += FL_BAND_H) {
        int bh = FL_H - band_y;
        if (bh > FL_BAND_H) bh = FL_BAND_H;

        g_target(g_band_buf, 0, band_y, FL_W, bh, FL_W);
        g_noclip();
        g_clear(0);

        /* Smoked-glass card background & border */
        g_rrect(0, 0, FL_W, FL_H, 14, col_bg);
        g_rframe(0, 0, FL_W, FL_H, 14, 1, col_border);

        /* Top 3 pill tabs */
        int tab_pad = 10;
        int tab_gap = 6;
        int tab_w = (FL_W - tab_pad * 2 - tab_gap * 2) / 3;
        for (int t = 0; t < 3; t++) {
            int tx = tab_pad + t * (tab_w + tab_gap);
            int is_t = (t == (int)g_float_tab);
            g_rrect(tx, FL_TAB_Y, tab_w, FL_TAB_H, 8, is_t ? col_amber_f : col_tab_off);
            g_textb_cfit(&F_SM, tx + tab_w / 2, FL_TAB_Y + 21, tr(tab_names[t]),
                         is_t ? col_txt_dk : col_txt_dim, 0, tab_w - 8);
        }

        /* Divider below tabs */
        g_fill(10, FL_LIST_Y - 3, FL_W - 20, 1, col_div);

        /* Middle 7 visible rows */
        for (int r = 0; r < FL_VIS_ROWS; r++) {
            int idx = g_float_scroll + r;
            int ry = FL_LIST_Y + r * FL_ROW_H;
            if (idx >= cnt) {
                if (g_float_tab == 2 && n_luts == 0 && r == 1) {
                    g_textb_fit(&F_SM, 22, ry + 24, tr("\xe6\x97\xa0 SD \xe5\x8d\xa1 LUT"), /* 无 SD 卡 LUT */
                                col_txt_dim, 0, FL_W - 44);
                }
                continue;
            }
            int is_sel = (idx == g_float_sel);
            int is_act = (idx == act && idx > 0);
            if (is_sel) {
                g_rrect(10, ry + 2, FL_W - 22, FL_ROW_H - 4, 8, col_row_sel);
                g_rrect(10, ry + 6, 4, FL_ROW_H - 12, 2, col_amber);
            }
            const char *lbl = fl_item_label(g_float_tab, idx);
            u32 tc = is_sel ? col_amber : (is_act ? col_txt_hi : col_txt_dim);
            g_textb_fit(&F_MDB, 22, ry + 24, (g_float_tab == 0 || idx == 0) ? tr(lbl) : lbl, tc, 0, FL_W - 48);
            if (is_act && !is_sel) {
                g_rrect(FL_W - 26, ry + (FL_ROW_H / 2) - 3, 6, 6, 3, col_amber);
            }
        }

        /* Thin scrollbar when list exceeds 7 items */
        if (cnt > FL_VIS_ROWS) {
            int track_y = FL_LIST_Y + 4;
            int track_h = FL_VIS_ROWS * FL_ROW_H - 8;
            int thumb_h = (track_h * FL_VIS_ROWS) / cnt;
            if (thumb_h < 18) thumb_h = 18;
            int max_sc = cnt - FL_VIS_ROWS;
            int thumb_y = track_y + ((track_h - thumb_h) * g_float_scroll) / max_sc;
            g_rrect(FL_W - 7, track_y, 3, track_h, 1, RGBA(255, 255, 255, 24));
            g_rrect(FL_W - 7, thumb_y, 3, thumb_h, 1, col_amber);
        }

        /* Divider above strength bar */
        g_fill(10, FL_BAR_Y - 2, FL_W - 20, 1, col_div);

        /* Bottom strength slider + percentage */
        int sx = 16;
        int sw = FL_W - 76;
        int sy = FL_BAR_Y + 11;
        int fill_w = (sw * str) / 100;
        g_rrect(sx, sy, sw, 6, 3, RGBA(255, 255, 255, 36));
        if (fill_w > 0) g_rrect(sx, sy, fill_w, 6, 3, col_amber);
        g_rrect(sx + fill_w - 5, sy - 3, 10, 12, 5, col_txt_hi);
        g_textb_r(&F_SM, FL_W - 14, FL_BAR_Y + 19, pct_buf, col_amber, 0);

        /* Bottom hint or A/B bypass badge */
        if (g_ab_bypass) {
            g_textb_cfit(&F_XS, FL_W / 2, FL_BAR_Y + 40,
                         tr("\xe5\x8e\x9f\xe5\x9b\xbe\xe5\xaf\xb9\xe6\xaf\x94\xe4\xb8\xad"), /* 原图对比中 */
                         col_amber, 0, FL_W - 24);
        } else {
            g_textb_cfit(&F_XS, FL_W / 2, FL_BAR_Y + 40,
                         tr("DISP/Fn1 \xe5\x88\x87\xe9\xa1\xb5  \xe5\xb7\xa6\xe5\x8f\xb3 \xe5\xbc\xba\xe5\xba\xa6  Fn2 \xe9\x80\x80\xe5\x87\xba"), /* DISP/Fn1 切页  左右 强度  Fn2 退出 */
                         col_txt_hint, 0, FL_W - 16);
        }

        /* Blit band to HUD RGBA framebuffer */
        for (int r = 0; r < bh; r++) {
            uint32_t *dst = fb_rgba + (uint32_t)(FL_Y + band_y + r) * GX9_OSD_W + FL_X;
            const u32 *src = g_band_buf + r * FL_W;
            for (int x = 0; x < FL_W; x++) {
                u32 c = src[x];
                if (c >> 24) dst[x] = argb_to_rgba(c);
            }
        }
    }

    g_noclip();

    if (bx0 && FL_X < *bx0) *bx0 = FL_X;
    if (bx1 && FL_X + FL_W > *bx1) *bx1 = FL_X + FL_W;
    if (by0 && FL_Y < *by0) *by0 = FL_Y;
    if (by1 && FL_Y + FL_H > *by1) *by1 = FL_Y + FL_H;
}

void gx9_float_tick(uint32_t *key_status)
{
    uint32_t keys = key_status ? *key_status : 0u;
    uint32_t rising = keys & ~g_float_prev_keys;
    g_float_prev_keys = keys;

    /* Swallow MENU / Fn2 until physically released after closing the card */
    if (g_float_swallow_mask) {
        g_float_swallow_mask &= keys;
        if (key_status) *key_status &= ~g_float_swallow_mask;
    }

    /* Debounced save timer */
    if (g_float_dirty && g_float_save_ticks > 0u) {
        if (--g_float_save_ticks == 0u) {
            fl_flush_save();
        }
    }

    if (!g_float_open) {
        /* Replay short-press AF/AE LOCK tap if released before long-press threshold */
        if (g_afae_tap_ticks > 0u) {
            if (key_status) *key_status |= K_AFAE;
            g_afae_tap_ticks--;
        }

        if (gx9_quick_card && !gx9_screen_lock && p_plain_shooting()) {
            if (keys & K_AFAE) {
                g_afae_tap_ticks = 0u;
                if (key_status) *key_status &= ~K_AFAE;
                if (g_afae_hold_cnt < 1000u) g_afae_hold_cnt++;
                if (g_afae_hold_cnt == FL_HOLD_TICKS) {
                    g_float_open = 1;
                    g_float_wait_afae_rel = 1;
                    int init_tab = (gx9_recipe_idx > 0) ? 0 : (cfg.lut > 0 ? 2 : (cfg.look > 0 ? 1 : 0));
                    fl_select_tab(init_tab);
                    if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
                }
            } else {
                if (g_afae_hold_cnt > 0u && g_afae_hold_cnt < FL_HOLD_TICKS) {
                    g_afae_tap_ticks = 6u;
                    if (key_status) *key_status |= K_AFAE;
                    g_afae_tap_ticks--;
                }
                g_afae_hold_cnt = 0u;
            }
        } else {
            g_afae_hold_cnt = 0u;
        }
        return;
    }

    /* Card is OPEN */
    if (!p_plain_shooting() || gx9_screen_lock) {
        fl_close();
        return;
    }

    /* Shutter / Movie / Playback: close immediately without swallowing the key */
    if (keys & (K_HALF | 0x02u | K_MOVIE | K_PLAY)) {
        fl_close();
        return;
    }

    /* MENU or Fn2: close and swallow until physical release */
    if (rising & (K_MENU | K_FN2)) {
        g_float_swallow_mask = keys & (K_MENU | K_FN2);
        if (key_status) *key_status &= ~g_float_swallow_mask;
        fl_close();
        return;
    }

    /* Up / Down navigation with 42-tick repeat delay, 16-tick repeat interval */
    int8_t ud = (keys & K_UP) ? -1 : ((keys & K_DOWN) ? 1 : 0);
    if (ud != 0) {
        if (ud != g_float_ud_dir) {
            g_float_ud_dir = ud;
            g_float_ud_cnt = 0u;
            fl_move_sel(ud);
        } else {
            g_float_ud_cnt++;
            if (g_float_ud_cnt >= FL_REP_DELAY &&
                ((g_float_ud_cnt - FL_REP_DELAY) % FL_REP_INTV) == 0u) {
                fl_move_sel(ud);
            }
        }
    } else {
        g_float_ud_dir = 0;
        g_float_ud_cnt = 0u;
    }

    /* Front / Rear rotary dials */
    if (key_status) {
        int16_t fd = *(volatile int16_t *)((uint8_t *)key_status + 0x32u);
        int16_t rd = *(volatile int16_t *)((uint8_t *)key_status + 0x2Eu);
        if (fd != 0 || rd != 0) {
            int step = (fd < 0 ? 1 : (fd > 0 ? -1 : 0)) +
                       (rd < 0 ? 1 : (rd > 0 ? -1 : 0));
            *(volatile int16_t *)((uint8_t *)key_status + 0x2Eu) = 0;
            *(volatile int16_t *)((uint8_t *)key_status + 0x32u) = 0;
            *(volatile uint32_t *)0x05ECAC90u = 0u;
            if (step != 0) fl_move_sel(step);
        }
    }

    /* Left / Right: adjust strength +/-10% */
    if (rising & K_LEFT) {
        int cur = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
        fl_set_strength(cur - 10);
    } else if (rising & K_RIGHT) {
        int cur = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
        fl_set_strength(cur + 10);
    }

    /* DISP or Fn1: cycle tabs 0 -> 1 -> 2 -> 0 */
    if (rising & (K_DISP | K_FN1)) {
        fl_select_tab((g_float_tab + 1) % 3);
    }

    /* AF/AE LOCK inside card: toggle live A/B bypass after initial release */
    if (g_float_wait_afae_rel) {
        if (!(keys & K_AFAE)) g_float_wait_afae_rel = 0;
    } else if (rising & K_AFAE) {
        g_ab_bypass = g_ab_bypass ? 0u : 1u;
        publish_isp_mbox(g_isp_hook_enabled);
        int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level());
        if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0);
        else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off();
    }

    /* Mask card-consumed keys from stock camera */
    if (key_status) {
        *key_status &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT |
                         K_DISP | K_FN1 | K_AFAE | K_MENU | K_FN2);
    }
}

void gx9_float_touch(int x864, int y480, int st)
{
    if (!g_float_open) return;

    int lx = x864 - FL_X;
    int ly = y480 - FL_Y;

    if (st == 2) {
        g_float_drag_bar = 0;
        return;
    }

    if (st == 1) {
        if (lx < 0 || lx >= FL_W || ly < 0 || ly >= FL_H) {
            fl_close();
            return;
        }
        /* Top 3 tabs */
        if (ly >= 4 && ly < FL_LIST_Y) {
            int tab_pad = 10;
            int tab_gap = 6;
            int tab_w = (FL_W - tab_pad * 2 - tab_gap * 2) / 3;
            for (int t = 0; t < 3; t++) {
                int tx = tab_pad + t * (tab_w + tab_gap);
                if (lx >= tx && lx < tx + tab_w) {
                    fl_select_tab(t);
                    break;
                }
            }
            return;
        }
        /* 7 visible list rows */
        if (ly >= FL_LIST_Y && ly < FL_LIST_Y + FL_VIS_ROWS * FL_ROW_H) {
            int row = (ly - FL_LIST_Y) / FL_ROW_H;
            int idx = g_float_scroll + row;
            int cnt = fl_tab_count(g_float_tab);
            if (idx >= 0 && idx < cnt) {
                g_float_sel = idx;
                fl_sync_scroll(cnt);
                fl_apply_item(g_float_tab, g_float_sel);
            }
            return;
        }
        /* Strength bar */
        if (ly >= FL_BAR_Y - 4 && ly < FL_H) {
            g_float_drag_bar = 1;
        }
    }

    if ((st == 1 || st == 3) && g_float_drag_bar) {
        int sx = 16;
        int sw = FL_W - 76;
        int rel = fl_clamp(lx - sx, 0, sw);
        int pct = ((rel * 10 + sw / 2) / sw) * 10;
        fl_set_strength(pct);
    }
}

#endif /* GX9_FLOAT_CARD_INC */
