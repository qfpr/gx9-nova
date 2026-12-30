/* gx9_float_card.inc - Live-View Smoked-Glass 4-Tab Quick Film / LUT / Tone & Grain Floating Card.
 * Included directly inside nova/gx9_plat.c right before update_closed_hud(). */

#ifndef GX9_FLOAT_CARD_INC
#define GX9_FLOAT_CARD_INC

int gx9_quick_card = 1;
volatile uint8_t g_float_clear_commits = 0;

#define FL_X            20
#define FL_Y            54
#define FL_W            304
#define FL_H            364
#define FL_BAND_H       48
#define FL_TAB_Y        8
#define FL_TAB_H        30
#define FL_NTABS        4
#define FL_LIST_Y       44
#define FL_ROW_H        37
#define FL_VIS_ROWS     7
#define FL_BAR_Y        308
#define FL_BAR_H        52
#define FL_HOLD_TICKS   40u
#define FL_REP_DELAY    28u
#define FL_REP_INTV     5u

/* Sub-pages inside Tab 3 (影调 / Tone & Grain) */
#define FL_TP_ROOT      0u  /* 影调与颗粒 (11 items: 3 submenus + 8 direct imaging controls) */
#define FL_TP_TONE      1u  /* 色调调节 (Contrast, Shadows, Highlights, Midtones, Black, White) */
#define FL_TP_MIXS      2u  /* 色彩混合器 · 饱和度 (8 bands + ▶ 各色相) */
#define FL_TP_MIXH      3u  /* 色彩混合器 · 各色相 (8 bands) */
#define FL_TP_SPLIT     4u  /* 分离色调 (Highlight tint, Shadow tint, Strength) */

/* Row kinds inside Tab 3 */
#define FL_K_SUB        0u
#define FL_K_BACK       1u
#define FL_K_RESET      2u
#define FL_K_TOGGLE     3u
#define FL_K_CHOICE     4u
#define FL_K_INT        5u

static void update_closed_hud(int force);
static void gx9_ext_changed_nosave(void);
void gx9_natmenu_defer_ext_save(void);
extern void gx9_feat_arm_autosave(void);
void gx9_recipe_apply_live(void);
void gx9_on_lut_selected(void);
void gx9_awb_lock_changed(void);
extern uint8_t g_gx9_live_switch;
extern int ui_lut_strength;
extern int gx9_organic_iq, gx9_split_hi, gx9_split_sh, gx9_split_str, gx9_jpeg_hq;
extern int gx9_grain_iso_atten, gx9_bw_filter, gx9_awb_lock;
#ifdef GX9_FLASH_ENH
extern int gx9_flash_wants_afae_key(void);
extern int gx9_flash_on_short_afae(void);
static uint8_t g_afae_fel_swallow = 0u;
#endif

static uint8_t  g_float_open = 0;
static uint8_t  g_float_inited = 0;
static uint8_t  g_float_tab = 0;       /* 0=配方, 1=胶卷, 2=LUT, 3=影调 */
static int      g_float_sel = 0;
static int      g_float_scroll = 0;
static uint8_t  g_fl_tpg = FL_TP_ROOT;
static uint8_t  g_fl_t3_sel = 0;
static uint8_t  g_fl_t3_sc = 0;
static uint8_t  g_fl_root_sel = 0;
static uint8_t  g_fl_root_sc = 0;
static uint8_t  g_fl_mixs_sel = 2;
static uint8_t  g_fl_mixs_sc = 0;

static uint8_t  g_float_wait_afae_rel = 0;
static uint8_t  g_afae_from_lv = 0;
static uint16_t g_afae_hold_cnt = 0;
static uint8_t  g_afae_tap_ticks = 0;
static uint32_t g_float_prev_keys = 0;
static uint32_t g_float_swallow_mask = 0;
static int8_t   g_float_ud_dir = 0;
static uint16_t g_float_ud_cnt = 0;
static int8_t   g_float_lr_dir = 0;
static uint16_t g_float_lr_cnt = 0;
static uint8_t  g_float_dirty = 0;
static uint8_t  g_float_drag_bar = 0;
static uint8_t  g_float_tp_in_list = 0;
static uint8_t  g_float_tp_dragged = 0;
static int16_t  g_float_tp_x0 = 0;
static int16_t  g_float_tp_y0 = 0;
static int16_t  g_float_tp_sc0 = 0;
static int16_t  g_float_tp_row = -1;

static int fl_clamp(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static const u32 g_fl_band_col[8] = {
    RGB(232, 52, 52), RGB(240, 140, 60), RGB(240, 212, 60), RGB(80, 190, 80),
    RGB(60, 200, 200), RGB(70, 110, 235), RGB(150, 90, 230), RGB(225, 70, 190)
};

static const char *const g_fl_band_names[8] = {
    "Reds", "Oranges / skin", "Yellows", "Greens",
    "Cyans", "Blues", "Violets", "Magentas"
};

static const char *const g_fl_ch_bwf[5]  = { "OFF", "黄滤镜", "橙滤镜", "红滤镜", "绿滤镜" };
static const char *const g_fl_ch_tex[4]  = { "OFF", "Low", "Standard", "High" };
static const char *const g_fl_ch_tint[7] = { "OFF", "琥珀", "青蓝", "胶片绿", "暖红", "冷蓝", "洋红" };

typedef struct {
    uint8_t            kind;
    uint8_t            target_pg;
    int8_t             band_dot; /* -1 = none, 0..7 = colour mixer swatch */
    const char        *label;
    int               *val;
    const char *const *choices;
    int16_t            nchoices;
    int16_t            min_v;
    int16_t            max_v;
    int16_t            step_v;
    int16_t            def_v;
    const char        *unit;
    uint8_t            fx;       /* 0=tone/look, 1=ext/3dlut, 2=grain, 3=awb */
} fl_trow_t;

static int fl_tone_edited(void)
{
    return (cfg.t_contrast || cfg.t_shadows || cfg.t_highlights ||
            cfg.t_mid || cfg.t_black || cfg.t_white) ? 1 : 0;
}

static int fl_mixh_edited(void)
{
    const int *mh = &cfg.cm_h0;
    for (int i = 0; i < 8; i++) if (mh[i]) return 1;
    return 0;
}

static int fl_mix_edited(void)
{
    const int *ms = &cfg.cm_s0;
    for (int i = 0; i < 16; i++) if (ms[i]) return 1;
    return 0;
}

static int fl_split_edited(void)
{
    return (gx9_split_str > 0 && (gx9_split_hi > 0 || gx9_split_sh > 0)) ? 1 : 0;
}

static int fl_tpg_rows(uint8_t pg, const fl_trow_t **out_rows)
{
    static const fl_trow_t r_root[6] = {
        { FL_K_SUB,    FL_TP_TONE,  -1, "Tone tuner",             0,              0,          0, 0, 0, 0, 0, 0, 0 },
        { FL_K_SUB,    FL_TP_MIXS,  -1, "Colour mixer",           0,              0,          0, 0, 0, 0, 0, 0, 0 },
        { FL_K_SUB,    FL_TP_SPLIT, -1, "分离色调",                0,              0,          0, 0, 0, 0, 0, 0, 0 },
        { FL_K_CHOICE, 0,           -1, "黑白滤镜",                &gx9_bw_filter, g_fl_ch_bwf, 5, 0, 4, 1, 0, 0, 1 },
        { FL_K_CHOICE, 0,           -1, "Texture (video / live)", &cfg.texture,   g_fl_ch_tex, 4, 0, 3, 1, 0, 0, 0 },
        { FL_K_TOGGLE, 0,           -1, "锁定色温",                &gx9_awb_lock,  0,          0, 0, 1, 1, 0, 0, 3 },
    };
    static const fl_trow_t r_tone[8] = {
        { FL_K_BACK,   FL_TP_ROOT,  -1, "返回",        0,                 0, 0,   0,   0, 0, 0, 0,   0 },
        { FL_K_INT,    0,           -1, "Contrast",    &cfg.t_contrast,   0, 0, -50,  50, 5, 0, 0,   0 },
        { FL_K_INT,    0,           -1, "Shadows",     &cfg.t_shadows,    0, 0, -50,  50, 5, 0, 0,   0 },
        { FL_K_INT,    0,           -1, "Highlights",  &cfg.t_highlights, 0, 0, -50,  50, 5, 0, 0,   0 },
        { FL_K_INT,    0,           -1, "Midtones",    &cfg.t_mid,        0, 0, -50,  50, 5, 0, 0,   0 },
        { FL_K_INT,    0,           -1, "Black level", &cfg.t_black,      0, 0,   0,  30, 1, 0, "%", 0 },
        { FL_K_INT,    0,           -1, "White level", &cfg.t_white,      0, 0,   0,  30, 1, 0, "%", 0 },
        { FL_K_RESET,  1,           -1, "重置",        0,                 0, 0,   0,   0, 0, 0, 0,   0 },
    };
    static const fl_trow_t r_mixs[11] = {
        { FL_K_BACK,   FL_TP_ROOT,  -1, "返回",           0,         0, 0,    0,   0, 0, 0, 0,   0 },
        { FL_K_SUB,    FL_TP_MIXH,  -1, "Hue per colour", 0,         0, 0,    0,   0, 0, 0, 0,   0 },
        { FL_K_INT,    0,            0, "Reds",           &cfg.cm_s0, 0, 0, -100, 100, 5, 0, "%", 0 },
        { FL_K_INT,    0,            1, "Oranges / skin", &cfg.cm_s1, 0, 0, -100, 100, 5, 0, "%", 0 },
        { FL_K_INT,    0,            2, "Yellows",        &cfg.cm_s2, 0, 0, -100, 100, 5, 0, "%", 0 },
        { FL_K_INT,    0,            3, "Greens",         &cfg.cm_s3, 0, 0, -100, 100, 5, 0, "%", 0 },
        { FL_K_INT,    0,            4, "Cyans",          &cfg.cm_s4, 0, 0, -100, 100, 5, 0, "%", 0 },
        { FL_K_INT,    0,            5, "Blues",          &cfg.cm_s5, 0, 0, -100, 100, 5, 0, "%", 0 },
        { FL_K_INT,    0,            6, "Violets",        &cfg.cm_s6, 0, 0, -100, 100, 5, 0, "%", 0 },
        { FL_K_INT,    0,            7, "Magentas",       &cfg.cm_s7, 0, 0, -100, 100, 5, 0, "%", 0 },
        { FL_K_RESET,  2,           -1, "重置",           0,         0, 0,    0,   0, 0, 0, 0,   0 },
    };
    static const fl_trow_t r_mixh[10] = {
        { FL_K_BACK,   FL_TP_MIXS,  -1, "返回",           0,         0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_INT,    0,            0, "Reds",           &cfg.cm_h0, 0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_INT,    0,            1, "Oranges / skin", &cfg.cm_h1, 0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_INT,    0,            2, "Yellows",        &cfg.cm_h2, 0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_INT,    0,            3, "Greens",         &cfg.cm_h3, 0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_INT,    0,            4, "Cyans",          &cfg.cm_h4, 0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_INT,    0,            5, "Blues",          &cfg.cm_h5, 0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_INT,    0,            6, "Violets",        &cfg.cm_h6, 0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_INT,    0,            7, "Magentas",       &cfg.cm_h7, 0, 0, -24, 24, 1, 0, 0, 0 },
        { FL_K_RESET,  3,           -1, "重置",           0,         0, 0,   0,  0, 0, 0, 0, 0 },
    };
    static const fl_trow_t r_split[5] = {
        { FL_K_BACK,   FL_TP_ROOT,  -1, "返回",     0,              0,            0, 0,   0,  0,  0, 0,   0 },
        { FL_K_CHOICE, 0,           -1, "高光色调",  &gx9_split_hi,  g_fl_ch_tint, 7, 0,   6,  1,  0, 0,   1 },
        { FL_K_CHOICE, 0,           -1, "阴影色调",  &gx9_split_sh,  g_fl_ch_tint, 7, 0,   6,  1,  0, 0,   1 },
        { FL_K_INT,    0,           -1, "色调强度",  &gx9_split_str, 0,            0, 0, 100, 10, 40, "%", 1 },
        { FL_K_RESET,  4,           -1, "重置",     0,              0,            0, 0,   0,  0,  0, 0,   1 },
    };

    switch (pg) {
    case FL_TP_TONE:  if (out_rows) *out_rows = r_tone;  return 8;
    case FL_TP_MIXS:  if (out_rows) *out_rows = r_mixs;  return 11;
    case FL_TP_MIXH:  if (out_rows) *out_rows = r_mixh;  return 10;
    case FL_TP_SPLIT: if (out_rows) *out_rows = r_split; return 5;
    default:          if (out_rows) *out_rows = r_root;  return 6;
    }
}

static const char *fl_recipe_label(int idx)
{
    static const char *const names[9] = {
        "关闭", "富士负片", "人像暖调", "电影青橙", "富士清透",
        "暗调正片", "徕卡黑白", "自定义 1", "自定义 2",
    };
    if (idx < 0 || idx > 8) idx = 0;
    return names[idx];
}

static int fl_tab_count(int tab)
{
    if (tab == 0) return 9;
    if (tab == 1) return 1 + look_count();
    if (tab == 2) return 1 + (n_luts > 0 ? n_luts : 0);
    return fl_tpg_rows(g_fl_tpg, 0);
}

static int fl_active_idx(int tab)
{
    if (tab == 3) return -1;
    if (tab == 0) return fl_clamp(gx9_recipe_idx, 0, 8);
    if (gx9_recipe_idx > 0) return 0;
    if (tab == 1) return fl_clamp(cfg.look, 0, look_count());
    if (cfg.look > 0 && feat_vlog_companion(cfg.look) >= 0) return 0;
    return fl_clamp(cfg.lut, 0, n_luts > 0 ? n_luts : 0);
}

static const char *fl_item_label(int tab, int idx)
{
    if (idx == 0) return "关闭";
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

static void fl_save_t3_pos(void)
{
    if (g_float_tab == 3) {
        g_fl_t3_sel = (uint8_t)fl_clamp(g_float_sel, 0, 15);
        g_fl_t3_sc  = (uint8_t)fl_clamp(g_float_scroll, 0, 15);
    }
}

static void fl_select_tab(int tab)
{
    fl_save_t3_pos();
    g_float_tab = (uint8_t)fl_clamp(tab, 0, FL_NTABS - 1);
    int cnt = fl_tab_count(g_float_tab);
    if (g_float_tab == 3) {
        g_float_sel = fl_clamp((int)g_fl_t3_sel, 0, cnt - 1);
        g_float_scroll = fl_clamp((int)g_fl_t3_sc, 0, cnt > FL_VIS_ROWS ? cnt - FL_VIS_ROWS : 0);
    } else {
        g_float_sel = fl_clamp(fl_active_idx(g_float_tab), 0, cnt - 1);
        g_float_scroll = 0;
        if (cnt > FL_VIS_ROWS && g_float_sel >= FL_VIS_ROWS) {
            g_float_scroll = g_float_sel - (FL_VIS_ROWS / 2);
        }
    }
    fl_sync_scroll(cnt);
    fl_save_t3_pos();
}

static void fl_enter_tpg(uint8_t next_pg)
{
    if (g_fl_tpg == FL_TP_ROOT && next_pg != FL_TP_ROOT) {
        g_fl_root_sel = (uint8_t)fl_clamp(g_float_sel, 0, 5);
        g_fl_root_sc  = 0u;
        g_fl_tpg = next_pg;
        g_float_sel = (next_pg == FL_TP_MIXS) ? 2 : 1;
        g_float_scroll = 0;
    } else if (g_fl_tpg == FL_TP_MIXS && next_pg == FL_TP_MIXH) {
        g_fl_mixs_sel = (uint8_t)fl_clamp(g_float_sel, 0, 10);
        g_fl_mixs_sc  = (uint8_t)fl_clamp(g_float_scroll, 0, 10);
        g_fl_tpg = FL_TP_MIXH;
        g_float_sel = 1;
        g_float_scroll = 0;
    } else if (next_pg == FL_TP_MIXS && g_fl_tpg == FL_TP_MIXH) {
        g_fl_tpg = FL_TP_MIXS;
        g_float_sel = g_fl_mixs_sel;
        g_float_scroll = g_fl_mixs_sc;
    } else {
        g_fl_tpg = FL_TP_ROOT;
        g_float_sel = g_fl_root_sel;
        g_float_scroll = g_fl_root_sc;
    }
    fl_sync_scroll(fl_tab_count(3));
    fl_save_t3_pos();
}

static void fl_mark_dirty(void)
{
    g_float_dirty = 1u;
    gx9_natmenu_defer_ext_save();
    gx9_feat_arm_autosave();
}

static void fl_apply_tone_fx(uint8_t fx)
{
    if (fx == 3u) {
        gx9_awb_lock_changed();
        return; /* Runtime-only AWB latch; no SD config write needed */
    }
    if (fx == 0u) {
        feat_apply_look();
    } else if (fx == 2u) {
        feat_grain_changed();
    }
    gx9_ext_changed_nosave();
    fl_mark_dirty();
}

static void fl_do_tone_reset(uint8_t which)
{
    if (which == 1u) {
        cfg.t_contrast = cfg.t_shadows = cfg.t_highlights = 0;
        cfg.t_mid = cfg.t_black = cfg.t_white = 0;
        fl_apply_tone_fx(0u);
    } else if (which == 2u) {
        int *p = &cfg.cm_s0;
        for (int i = 0; i < 16; i++) p[i] = 0;
        fl_apply_tone_fx(0u);
    } else if (which == 3u) {
        int *mh = &cfg.cm_h0;
        for (int i = 0; i < 8; i++) mh[i] = 0;
        fl_apply_tone_fx(0u);
    } else if (which == 4u) {
        gx9_split_hi = 0;
        gx9_split_sh = 0;
        gx9_split_str = 40;
        fl_apply_tone_fx(1u);
    }
}

static void fl_step_trow(const fl_trow_t *r, int dir)
{
    if (!r) return;
    if (r->kind == FL_K_SUB) {
        if (dir > 0) fl_enter_tpg(r->target_pg);
        return;
    }
    if (r->kind == FL_K_BACK) {
        if (dir < 0) fl_enter_tpg(r->target_pg);
        return;
    }
    if (!r->val) return;
    if (r->kind == FL_K_TOGGLE) {
        *r->val = *r->val ? 0 : 1;
        fl_apply_tone_fx(r->fx);
    } else if (r->kind == FL_K_CHOICE && r->nchoices > 0) {
        int cur = *r->val;
        int next = cur + (dir >= 0 ? 1 : -1);
        if (next >= r->nchoices) next = 0;
        if (next < 0) next = r->nchoices - 1;
        if (next != cur) {
            *r->val = next;
            fl_apply_tone_fx(r->fx);
        }
    } else if (r->kind == FL_K_INT) {
        int step = r->step_v > 0 ? r->step_v : 1;
        int next = fl_clamp(*r->val + (dir >= 0 ? step : -step), r->min_v, r->max_v);
        if (next != *r->val) {
            *r->val = next;
            fl_apply_tone_fx(r->fx);
        }
    }
}

static void fl_activate_trow(const fl_trow_t *r)
{
    if (!r) return;
    if (r->kind == FL_K_SUB || r->kind == FL_K_BACK) {
        fl_enter_tpg(r->target_pg);
    } else if (r->kind == FL_K_RESET) {
        fl_do_tone_reset(r->target_pg);
    } else if (r->kind == FL_K_TOGGLE || r->kind == FL_K_CHOICE) {
        fl_step_trow(r, 1);
    } else if (r->kind == FL_K_INT && r->val) {
        if (*r->val != r->def_v) {
            *r->val = r->def_v;
            fl_apply_tone_fx(r->fx);
        }
    }
}

static void fl_apply_item(int tab, int idx)
{
    if (tab == 3) return;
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
    fl_mark_dirty();
}

static void fl_set_strength(int val)
{
    int v = fl_clamp(val, 0, 100);
    if (g_float_tab == 2) {
        if (ui_lut_strength != v || (cfg.look == 0 && cfg.look_strength != v)) {
            ui_lut_strength = v;
            if (cfg.look == 0) cfg.look_strength = v;
            if (cfg.lut) feat_apply_engine();
            fl_mark_dirty();
        }
    } else if (g_float_tab < 2) {
        if (cfg.look_strength != v) {
            cfg.look_strength = v;
            if (cfg.lut == 0) ui_lut_strength = v;
            feat_apply_look();
            fl_mark_dirty();
        }
    }
}

static void fl_arm_deferred_save(void)
{
    if (!g_float_dirty) return;
    g_float_dirty = 0;
    gx9_natmenu_defer_ext_save();
    gx9_feat_arm_autosave();
}

static void fl_close(void)
{
    if (!g_float_open) return;
    g_float_open = 0;
    g_float_clear_commits = 8u;
    g_float_ud_dir = 0;
    g_float_ud_cnt = 0;
    g_float_lr_dir = 0;
    g_float_lr_cnt = 0;
    g_float_drag_bar = 0;
    g_float_tp_in_list = 0;
    g_float_tp_dragged = 0;
    g_float_tp_row = -1;
    g_float_wait_afae_rel = 0;
    if (g_ab_bypass) {
        g_ab_bypass = 0;
        publish_isp_mbox(g_isp_hook_enabled);
        int gl = gx9_effective_grain_level(feat_grain_level());
        if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0);
        else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off();
    }
    fl_arm_deferred_save();
    if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
}

void gx9_float_on_reset(void)
{
    if (g_float_open) {
        g_float_dirty = 0;
        fl_close();
    }
    g_float_inited = 0;
    g_float_tab = 0;
    g_float_sel = 0;
    g_float_scroll = 0;
    g_fl_tpg = FL_TP_ROOT;
    g_fl_t3_sel = 0;
    g_fl_t3_sc = 0;
    g_fl_root_sel = 0;
    g_fl_root_sc = 0;
    g_fl_mixs_sel = 2;
    g_fl_mixs_sc = 0;
    g_float_dirty = 0;
    g_afae_from_lv = 0;
    g_afae_hold_cnt = 0;
    g_afae_tap_ticks = 0;
}

static void fl_move_sel(int delta)
{
    int cnt = fl_tab_count(g_float_tab);
    if (cnt <= 0) return;
    int next = fl_clamp(g_float_sel + delta, 0, cnt - 1);
    if (next == g_float_sel) return;
    g_float_sel = next;
    fl_sync_scroll(cnt);
    fl_save_t3_pos();
    if (g_float_tab < 3) {
        fl_apply_item(g_float_tab, g_float_sel);
    }
}

int gx9_float_is_open(void)
{
    return g_float_open ? 1 : 0;
}

uint32_t gx9_float_state_hash(void)
{
    if (!g_float_open) return 0u;
    uint32_t h = 0x9e3779b9u;
    h = h * 33u ^ (uint32_t)g_float_tab;
    h = h * 33u ^ (uint32_t)g_fl_tpg;
    h = h * 33u ^ (uint32_t)g_float_sel;
    h = h * 33u ^ (uint32_t)g_float_scroll;
    h = h * 33u ^ (uint32_t)(cfg.look_strength & 0xff) ^ ((uint32_t)(ui_lut_strength & 0xff) << 8);
    h = h * 33u ^ (uint32_t)g_ab_bypass;
    h = h * 33u ^ (uint32_t)gx9_recipe_idx;
    h = h * 33u ^ (uint32_t)cfg.look;
    h = h * 33u ^ (uint32_t)cfg.lut;
    h = h * 33u ^ (uint32_t)look_count();
    h = h * 33u ^ (uint32_t)n_luts;
    h = h * 33u ^ (uint32_t)(cfg.t_contrast + 128) ^ ((uint32_t)(cfg.t_shadows + 128) << 8);
    h = h * 33u ^ (uint32_t)(cfg.t_highlights + 128) ^ ((uint32_t)(cfg.t_mid + 128) << 8);
    h = h * 33u ^ (uint32_t)(cfg.t_black & 0xff) ^ ((uint32_t)(cfg.t_white & 0xff) << 8);
    const int *cm = &cfg.cm_s0;
    for (int i = 0; i < 16; i++) h = h * 33u ^ (uint32_t)(cm[i] + 256);
    h = h * 33u ^ (uint32_t)cfg.cinelike ^ ((uint32_t)cfg.grain << 2) ^ ((uint32_t)cfg.texture << 6);
    h = h * 33u ^ (uint32_t)gx9_bw_filter ^ ((uint32_t)gx9_grain_iso_atten << 4) ^ ((uint32_t)gx9_organic_iq << 8);
    h = h * 33u ^ (uint32_t)gx9_jpeg_hq ^ ((uint32_t)gx9_awb_lock << 4);
    h = h * 33u ^ (uint32_t)gx9_split_hi ^ ((uint32_t)gx9_split_sh << 4) ^ ((uint32_t)gx9_split_str << 8);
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

static void fl_fmt_trow_val(const fl_trow_t *r, char *out)
{
    out[0] = '\0';
    if (!r) return;
    if (r->kind == FL_K_SUB) {
        int ed = 0;
        if (r->target_pg == FL_TP_TONE)  ed = fl_tone_edited();
        if (r->target_pg == FL_TP_MIXS)  ed = fl_mix_edited();
        if (r->target_pg == FL_TP_MIXH)  ed = fl_mixh_edited();
        if (r->target_pg == FL_TP_SPLIT) ed = fl_split_edited();
        if (ed) s_cat(out, tr("已调"));
        return;
    }
    if (r->kind == FL_K_BACK || r->kind == FL_K_RESET || !r->val) return;
    if (r->kind == FL_K_TOGGLE) {
        s_cat(out, *r->val ? "ON" : "OFF");
        return;
    }
    if (r->kind == FL_K_CHOICE && r->choices && r->nchoices > 0) {
        int idx = fl_clamp(*r->val, 0, r->nchoices - 1);
        const char *c = r->choices[idx];
        s_cat(out, (c[0] == 'O' && c[1] == 'F' && c[2] == 'F') ? "OFF" : tr(c));
        return;
    }
    if (r->kind == FL_K_INT) {
        int v = *r->val;
        char num[12];
        if (r->min_v < 0 && v > 0) s_cat(out, "+");
        fmt_int(num, v);
        s_cat(out, num);
        if (r->unit) s_cat(out, r->unit);
    }
}

void gx9_float_render_to_hud(uint32_t *fb_rgba, uint16_t *bx0, uint16_t *bx1, uint16_t *by0, uint16_t *by1)
{
    if (!g_float_open || !fb_rgba) return;

    static const char *const tab_names[FL_NTABS] = {
        "配方", "胶卷", "LUT", "影调"
    };

    const u32 col_bg      = RGBA(14, 16, 20, 182);
    const u32 col_border  = RGBA(255, 255, 255, 44);
    const u32 col_amber   = RGB(245, 166, 35);
    const u32 col_amber_f = RGBA(245, 166, 35, 232);
    const u32 col_row_sel = RGBA(245, 166, 35, 44);
    const u32 col_tab_off = RGBA(255, 255, 255, 18);
    const u32 col_btn_bg  = RGBA(255, 255, 255, 28);
    const u32 col_txt_hi  = RGB(244, 246, 250);
    const u32 col_txt_dim = RGBA(190, 198, 210, 196);
    const u32 col_txt_hint = RGB(224, 230, 240);
    const u32 col_txt_dk  = RGB(16, 18, 22);
    const u32 col_div     = RGBA(255, 255, 255, 24);

    const fl_trow_t *trows = 0;
    int cnt = (g_float_tab == 3) ? fl_tpg_rows(g_fl_tpg, &trows) : fl_tab_count(g_float_tab);
    int act = fl_active_idx(g_float_tab);
    int str = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
    str = fl_clamp(str, 0, 100);

    char pct_buf[8];
    fl_fmt_pct(pct_buf, str);

    const fl_trow_t *sel_tr = (g_float_tab == 3 && trows && g_float_sel >= 0 && g_float_sel < cnt)
                              ? &trows[g_float_sel] : 0;

    for (int band_y = 0; band_y < FL_H; band_y += FL_BAND_H) {
        int bh = FL_H - band_y;
        if (bh > FL_BAND_H) bh = FL_BAND_H;

        g_target(g_band_buf, 0, band_y, FL_W, bh, FL_W);
        g_noclip();
        g_clear(0);

        /* Smoked-glass card background & border */
        g_rrect(0, 0, FL_W, FL_H, 14, col_bg);
        g_rframe(0, 0, FL_W, FL_H, 14, 1, col_border);

        /* Top 4 pill tabs */
        int tab_pad = 8;
        int tab_gap = 4;
        int tab_w = (FL_W - tab_pad * 2 - tab_gap * (FL_NTABS - 1)) / FL_NTABS;
        for (int t = 0; t < FL_NTABS; t++) {
            int tx = tab_pad + t * (tab_w + tab_gap);
            int is_t = (t == (int)g_float_tab);
            g_rrect(tx, FL_TAB_Y, tab_w, FL_TAB_H, 8, is_t ? col_amber_f : col_tab_off);
            g_textb_cfit(&F_SM, tx + tab_w / 2, FL_TAB_Y + 21, tr(tab_names[t]),
                         is_t ? col_txt_dk : col_txt_dim, 0, tab_w - 6);
        }

        /* Divider below tabs */
        g_fill(10, FL_LIST_Y - 3, FL_W - 20, 1, col_div);

        /* Middle 7 visible rows */
        for (int r = 0; r < FL_VIS_ROWS; r++) {
            int idx = g_float_scroll + r;
            int ry = FL_LIST_Y + r * FL_ROW_H;
            if (idx >= cnt) {
                if (g_float_tab == 2 && n_luts == 0 && r == 1) {
                    g_textb_fit(&F_SM, 22, ry + 24, tr("无 SD 卡 LUT"),
                                col_txt_dim, 0, FL_W - 44);
                }
                continue;
            }
            int is_sel = (idx == g_float_sel);
            if (is_sel) {
                g_rrect(8, ry + 2, FL_W - 18, FL_ROW_H - 4, 8, col_row_sel);
                g_rrect(8, ry + 6, 4, FL_ROW_H - 12, 2, col_amber);
            }

            if (g_float_tab < 3) {
                int is_act = (idx == act && idx > 0);
                const char *lbl = fl_item_label(g_float_tab, idx);
                u32 tc = is_sel ? col_amber : (is_act ? col_txt_hi : col_txt_dim);
                g_textb_fit(&F_MDB, 20, ry + 25, (g_float_tab == 0 || idx == 0) ? tr(lbl) : lbl, tc, 0, FL_W - 44);
                if (is_act && !is_sel) {
                    g_rrect(FL_W - 24, ry + (FL_ROW_H / 2) - 3, 6, 6, 3, col_amber);
                }
            } else if (trows) {
                const fl_trow_t *trw = &trows[idx];
                char vbuf[36];
                fl_fmt_trow_val(trw, vbuf);
                int lx = 18;
                u32 tc = is_sel ? col_amber : col_txt_hi;

                if (trw->kind == FL_K_BACK) {
                    g_textb(&F_SM, lx, ry + 24, "<", col_amber, 0);
                    lx += 14;
                } else if (trw->kind == FL_K_SUB) {
                    g_textb(&F_SM, lx, ry + 24, ">", is_sel ? col_amber : col_txt_dim, 0);
                    lx += 14;
                } else if (trw->band_dot >= 0 && trw->band_dot < 8) {
                    g_rrect(lx, ry + 14, 9, 9, 4, g_fl_band_col[trw->band_dot]);
                    lx += 15;
                }

                int vw = vbuf[0] ? (g_text_w(&F_SM, vbuf) + 12) : 0;
                int max_lw = (FL_W - 18) - lx - vw;
                if (max_lw < 64) max_lw = 64;
                g_textb_fit(&F_MDB, lx, ry + 25, tr(trw->label), tc, 0, max_lw);

                if (vbuf[0]) {
                    int is_on = !(vbuf[0] == 'O' && vbuf[1] == 'F' && vbuf[2] == 'F' && vbuf[3] == '\0') &&
                                !(vbuf[0] == '0' && (vbuf[1] == '\0' || vbuf[1] == '%'));
                    u32 vc = (is_sel || is_on) ? col_amber : col_txt_dim;
                    g_textb_r(&F_SM, FL_W - 14, ry + 24, vbuf, vc, 0);
                }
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
            g_rrect(FL_W - 6, track_y, 3, track_h, 1, RGBA(255, 255, 255, 24));
            g_rrect(FL_W - 6, thumb_y, 3, thumb_h, 1, col_amber);
        }

        /* Divider above bottom control bar */
        g_fill(10, FL_BAR_Y - 3, FL_W - 20, 1, col_div);

        /* Bottom Control Bar */
        if (g_float_tab < 3) {
            int sx = 16;
            int sw = FL_W - 76;
            int sy = FL_BAR_Y + 11;
            int fill_w = (sw * str) / 100;
            g_rrect(sx, sy, sw, 6, 3, RGBA(255, 255, 255, 36));
            if (fill_w > 0) g_rrect(sx, sy, fill_w, 6, 3, col_amber);
            g_rrect(sx + fill_w - 5, sy - 3, 10, 12, 5, col_txt_hi);
            g_textb_r(&F_SM, FL_W - 14, FL_BAR_Y + 19, pct_buf, col_amber, 0);
        } else if (sel_tr && sel_tr->kind == FL_K_INT && sel_tr->val) {
            /* Interactive touch slider + [-] / [+] buttons for any live Tone/Mixer/Split parameter */
            char vbuf[24];
            fl_fmt_trow_val(sel_tr, vbuf);
            g_rrect(10, FL_BAR_Y + 3, 24, 22, 6, col_btn_bg);
            g_textb_cfit(&F_SM, 22, FL_BAR_Y + 19, "-", col_txt_hi, 0, 20);

            int sx = 40;
            int sw = FL_W - 134;
            int sy = FL_BAR_Y + 11;
            int span = sel_tr->max_v - sel_tr->min_v;
            if (span < 1) span = 1;
            int cur_v = fl_clamp(*sel_tr->val, sel_tr->min_v, sel_tr->max_v);
            int pos = ((cur_v - sel_tr->min_v) * sw) / span;
            g_rrect(sx, sy, sw, 6, 3, RGBA(255, 255, 255, 36));
            if (sel_tr->min_v < 0) {
                int zpos = ((0 - sel_tr->min_v) * sw) / span;
                g_fill(sx + zpos, sy - 3, 2, 12, RGBA(255, 255, 255, 90));
                if (pos > zpos) g_rrect(sx + zpos, sy, pos - zpos, 6, 3, col_amber);
                else if (pos < zpos) g_rrect(sx + pos, sy, zpos - pos, 6, 3, col_amber);
            } else if (pos > 0) {
                g_rrect(sx, sy, pos, 6, 3, col_amber);
            }
            g_rrect(sx + pos - 5, sy - 3, 10, 12, 5, col_txt_hi);

            int px = sx + sw + 6;
            g_rrect(px, FL_BAR_Y + 3, 24, 22, 6, col_btn_bg);
            g_textb_cfit(&F_SM, px + 12, FL_BAR_Y + 19, "+", col_txt_hi, 0, 20);
            g_textb_r(&F_SM, FL_W - 10, FL_BAR_Y + 19, vbuf, col_amber, 0);
        } else if (sel_tr && (sel_tr->kind == FL_K_CHOICE || sel_tr->kind == FL_K_TOGGLE)) {
            char vbuf[36];
            fl_fmt_trow_val(sel_tr, vbuf);
            g_rrect(12, FL_BAR_Y + 3, 34, 22, 6, col_btn_bg);
            g_textb_cfit(&F_SM, 29, FL_BAR_Y + 19, "<", col_txt_hi, 0, 24);
            g_textb_cfit(&F_SM, FL_W / 2, FL_BAR_Y + 19, vbuf, col_amber, 0, FL_W - 108);
            g_rrect(FL_W - 46, FL_BAR_Y + 3, 34, 22, 6, col_btn_bg);
            g_textb_cfit(&F_SM, FL_W - 29, FL_BAR_Y + 19, ">", col_txt_hi, 0, 24);
        } else {
            const char *pg_title =
                (g_fl_tpg == FL_TP_TONE)  ? "Tone tuner" :
                (g_fl_tpg == FL_TP_MIXS)  ? "Colour mixer" :
                (g_fl_tpg == FL_TP_MIXH)  ? "Hue per colour" :
                (g_fl_tpg == FL_TP_SPLIT) ? "分离色调" : "影调与颗粒";
            g_textb_cfit(&F_SM, FL_W / 2, FL_BAR_Y + 19, tr(pg_title), col_amber, 0, FL_W - 24);
        }

        /* Bottom hint or A/B bypass badge */
        if (g_ab_bypass) {
            g_textb_cfit(&F_XS, FL_W / 2, FL_BAR_Y + 41,
                         tr("原图对比中"),
                         col_amber, 0, FL_W - 24);
        } else if (g_float_tab == 3) {
            const char *hint = (g_fl_tpg == FL_TP_ROOT)
                ? tr("DISP 切页  左右 调节  Fn2 退出")
                : tr("左右 调节  SET 重置  Fn2 返回");
            g_textb_cfit(&F_XS, FL_W / 2, FL_BAR_Y + 41, hint, col_txt_hint, 0, FL_W - 14);
        } else {
            g_textb_cfit(&F_XS, FL_W / 2, FL_BAR_Y + 41,
                         tr("DISP/Fn1 切页  左右 强度  Fn2 退出"),
                         col_txt_hint, 0, FL_W - 14);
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

    g_band(g_band_buf, 0, 48);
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

    if (!g_float_open) {
#ifdef GX9_FLASH_ENH
        if (g_afae_fel_swallow) {
            if (keys & K_AFAE) {
                if (key_status) *key_status &= ~K_AFAE;
            } else {
                g_afae_fel_swallow = 0u;
            }
        }
#endif
        if (g_afae_tap_ticks > 0u) {
            if (key_status) *key_status |= K_AFAE;
            g_afae_tap_ticks--;
        }

        int shoot_busy = (keys & (K_HALF | 0x02u | K_MOVIE | K_PLAY)) != 0u;
        if (gx9_quick_card && !gx9_screen_lock && p_plain_shooting() && !shoot_busy) {
            if (rising & K_AFAE) {
                g_afae_from_lv = 1u;
                g_afae_hold_cnt = 0u;
            }
            if (g_afae_from_lv && (keys & K_AFAE)) {
                g_afae_tap_ticks = 0u;
                if (key_status) *key_status &= ~K_AFAE;
                if (g_afae_hold_cnt < 1000u) g_afae_hold_cnt++;
                if (g_afae_hold_cnt == FL_HOLD_TICKS) {
                    g_afae_from_lv = 0u;
                    g_float_open = 1;
                    g_float_wait_afae_rel = 1;
                    if (!g_float_inited) {
                        g_float_inited = 1;
                        int init_tab = (gx9_recipe_idx > 0) ? 0 : (cfg.lut > 0 ? 2 : (cfg.look > 0 ? 1 : 0));
                        fl_select_tab(init_tab);
                    } else {
                        fl_select_tab(g_float_tab);
                    }
                    if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
                }
            } else if (!(keys & K_AFAE)) {
                if (g_afae_from_lv && g_afae_hold_cnt > 0u && g_afae_hold_cnt < FL_HOLD_TICKS) {
#ifdef GX9_FLASH_ENH
                    if (!gx9_flash_on_short_afae())
#endif
                    {
                        g_afae_tap_ticks = 6u;
                        if (key_status) *key_status |= K_AFAE;
                        g_afae_tap_ticks--;
                    }
                }
                g_afae_from_lv = 0u;
                g_afae_hold_cnt = 0u;
            }
        } else {
            /* Never intercept or delay AF/AE LOCK while shooting or outside plain LV
             * (except FEL toggle when flash TTL firing is active & permitted during S1 or when Quick Card is OFF)! */
            g_afae_from_lv = 0u;
            g_afae_hold_cnt = 0u;
#ifdef GX9_FLASH_ENH
            if (!gx9_screen_lock && p_plain_shooting() &&
                !(keys & (0x02u | K_MOVIE | K_PLAY)) &&
                (!gx9_quick_card || (keys & K_HALF)) &&
                gx9_flash_wants_afae_key()) {
                if (rising & K_AFAE) {
                    g_afae_tap_ticks = 0u;
                    g_afae_fel_swallow = 1u;
                    if (key_status) *key_status &= ~K_AFAE;
                    gx9_flash_on_short_afae();
                }
            }
#endif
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

    /* Fn2: step back one sub-page inside Tab 3, or close card at root */
    if (rising & K_FN2) {
        if (g_float_tab == 3 && g_fl_tpg != FL_TP_ROOT) {
            fl_enter_tpg((g_fl_tpg == FL_TP_MIXH) ? FL_TP_MIXS : FL_TP_ROOT);
        } else {
            g_float_swallow_mask = keys & K_FN2;
            if (key_status) *key_status &= ~g_float_swallow_mask;
            fl_close();
            return;
        }
    }

    /* MENU/SET: activate row inside Tab 3 (enter submenu / back / toggle / reset slider), or confirm-close in Tabs 0..2 */
    if (rising & K_MENU) {
        if (g_float_tab == 3) {
            const fl_trow_t *trows = 0;
            int cnt = fl_tpg_rows(g_fl_tpg, &trows);
            if (trows && g_float_sel >= 0 && g_float_sel < cnt) {
                fl_activate_trow(&trows[g_float_sel]);
            }
        } else {
            g_float_swallow_mask = keys & K_MENU;
            if (key_status) *key_status &= ~g_float_swallow_mask;
            fl_close();
            return;
        }
    }

    /* Up / Down navigation with fast repeat */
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

    /* Front / Rear rotary dials:
     * Tabs 0..2: both dials scroll presets;
     * Tab 3 (影调): Rear dial scrolls rows, Front dial adjusts active parameter live! */
    if (key_status) {
        int16_t fd = *(volatile int16_t *)((uint8_t *)key_status + 0x32u);
        int16_t rd = *(volatile int16_t *)((uint8_t *)key_status + 0x2Eu);
        if (fd != 0 || rd != 0) {
            int f_step = (fd < 0 ? 1 : (fd > 0 ? -1 : 0));
            int r_step = (rd < 0 ? 1 : (rd > 0 ? -1 : 0));
            *(volatile int16_t *)((uint8_t *)key_status + 0x2Eu) = 0;
            *(volatile int16_t *)((uint8_t *)key_status + 0x32u) = 0;
            *(volatile uint32_t *)0x05ECAC90u = 0u;
            if (g_float_tab == 3) {
                if (r_step != 0) fl_move_sel(r_step);
                if (f_step != 0) {
                    const fl_trow_t *trows = 0;
                    int cnt = fl_tpg_rows(g_fl_tpg, &trows);
                    if (trows && g_float_sel >= 0 && g_float_sel < cnt) {
                        fl_step_trow(&trows[g_float_sel], f_step);
                    }
                }
            } else {
                int step = f_step + r_step;
                if (step != 0) fl_move_sel(step);
            }
        }
    }

    /* Left / Right: adjust strength in Tabs 0..2, or adjust live parameter / submenu in Tab 3 (with hold-to-repeat on sliders!) */
    int8_t lr = (keys & K_LEFT) ? -1 : ((keys & K_RIGHT) ? 1 : 0);
    if (g_float_tab < 3) {
        if (rising & K_LEFT) {
            int cur = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
            fl_set_strength(cur - 10);
        } else if (rising & K_RIGHT) {
            int cur = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
            fl_set_strength(cur + 10);
        }
        g_float_lr_dir = 0;
        g_float_lr_cnt = 0u;
    } else {
        const fl_trow_t *trows = 0;
        int cnt = fl_tpg_rows(g_fl_tpg, &trows);
        const fl_trow_t *sr = (trows && g_float_sel >= 0 && g_float_sel < cnt) ? &trows[g_float_sel] : 0;
        if (lr != 0 && sr) {
            if (lr != g_float_lr_dir) {
                g_float_lr_dir = lr;
                g_float_lr_cnt = 0u;
                fl_step_trow(sr, lr);
            } else if (sr->kind == FL_K_INT) {
                g_float_lr_cnt++;
                if (g_float_lr_cnt >= 24u && ((g_float_lr_cnt - 24u) % 4u) == 0u) {
                    fl_step_trow(sr, lr);
                }
            }
        } else {
            g_float_lr_dir = 0;
            g_float_lr_cnt = 0u;
        }
    }

    /* DISP or Fn1: cycle tabs 0 -> 1 -> 2 -> 3 -> 0 */
    if (rising & (K_DISP | K_FN1)) {
        fl_select_tab((g_float_tab + 1) % FL_NTABS);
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
        if (g_float_tp_in_list && !g_float_tp_dragged && g_float_tp_row >= 0 &&
            lx >= 0 && lx < FL_W && ly >= FL_LIST_Y && ly < FL_LIST_Y + FL_VIS_ROWS * FL_ROW_H) {
            int rel_row = (ly - FL_LIST_Y) / FL_ROW_H;
            int cnt = fl_tab_count(g_float_tab);
            int idx = g_float_tp_row;
            if (g_float_scroll + rel_row == idx && idx >= 0 && idx < cnt) {
                if (g_float_tab < 3) {
                    g_float_sel = idx;
                    fl_sync_scroll(cnt);
                    fl_apply_item(g_float_tab, g_float_sel);
                } else {
                    const fl_trow_t *trows = 0;
                    fl_tpg_rows(g_fl_tpg, &trows);
                    if (trows) {
                        const fl_trow_t *r = &trows[idx];
                        int was_sel = (g_float_sel == idx);
                        g_float_sel = idx;
                        fl_sync_scroll(cnt);
                        fl_save_t3_pos();
                        if (r->kind == FL_K_SUB || r->kind == FL_K_BACK || r->kind == FL_K_RESET) {
                            fl_activate_trow(r);
                        } else if ((r->kind == FL_K_TOGGLE || r->kind == FL_K_CHOICE) &&
                                   (was_sel || lx >= FL_W / 2)) {
                            fl_step_trow(r, 1);
                        }
                    }
                }
            }
        }
        g_float_drag_bar = 0;
        g_float_tp_in_list = 0;
        g_float_tp_dragged = 0;
        g_float_tp_row = -1;
        return;
    }

    if (st == 1) {
        g_float_tp_in_list = 0;
        g_float_tp_dragged = 0;
        g_float_tp_row = -1;

        if (lx < 0 || lx >= FL_W || ly < 0 || ly >= FL_H) {
            fl_close();
            return;
        }
        /* Top 4 tabs */
        if (ly >= 4 && ly < FL_LIST_Y) {
            int tab_pad = 8;
            int tab_gap = 4;
            int tab_w = (FL_W - tab_pad * 2 - tab_gap * (FL_NTABS - 1)) / FL_NTABS;
            for (int t = 0; t < FL_NTABS; t++) {
                int tx = tab_pad + t * (tab_w + tab_gap);
                if (lx >= tx && lx < tx + tab_w) {
                    fl_select_tab(t);
                    break;
                }
            }
            return;
        }
        /* 7 visible list rows (supports both tap and vertical finger drag scroll!) */
        if (ly >= FL_LIST_Y && ly < FL_LIST_Y + FL_VIS_ROWS * FL_ROW_H) {
            int row = (ly - FL_LIST_Y) / FL_ROW_H;
            g_float_tp_in_list = 1;
            g_float_tp_x0 = (int16_t)lx;
            g_float_tp_y0 = (int16_t)ly;
            g_float_tp_sc0 = (int16_t)g_float_scroll;
            g_float_tp_row = (int16_t)(g_float_scroll + row);
            return;
        }
        /* Bottom Control Bar */
        if (ly >= FL_BAR_Y - 4 && ly < FL_H) {
            if (g_float_tab < 3) {
                g_float_drag_bar = 1;
            } else {
                const fl_trow_t *trows = 0;
                int cnt = fl_tpg_rows(g_fl_tpg, &trows);
                const fl_trow_t *sr = (trows && g_float_sel >= 0 && g_float_sel < cnt) ? &trows[g_float_sel] : 0;
                if (sr && sr->kind == FL_K_INT) {
                    int sx = 40;
                    int sw = FL_W - 134;
                    if (lx < sx - 4) {
                        fl_step_trow(sr, -1);
                    } else if (lx >= sx + sw + 5 && lx <= sx + sw + 34) {
                        fl_step_trow(sr, 1);
                    } else if (lx >= sx - 4 && lx < sx + sw + 5) {
                        g_float_drag_bar = 2;
                    }
                } else if (sr && (sr->kind == FL_K_CHOICE || sr->kind == FL_K_TOGGLE)) {
                    if (lx < 56) fl_step_trow(sr, -1);
                    else if (lx > FL_W - 56) fl_step_trow(sr, 1);
                    else fl_step_trow(sr, 1);
                }
            }
        }
    }

    if (st == 3 && g_float_tp_in_list) {
        int dx = lx - (int)g_float_tp_x0;
        int dy = ly - (int)g_float_tp_y0;
        if (dy <= -10 || dy >= 10 || dx <= -16 || dx >= 16) g_float_tp_dragged = 1;
        if (dy <= -10 || dy >= 10) {
            int cnt = fl_tab_count(g_float_tab);
            if (cnt > FL_VIS_ROWS) {
                int max_sc = cnt - FL_VIS_ROWS;
                int next_sc = fl_clamp((int)g_float_tp_sc0 - dy / FL_ROW_H, 0, max_sc);
                g_float_scroll = next_sc;
                fl_save_t3_pos();
            }
        }
        return;
    }

    if ((st == 1 || st == 3) && g_float_drag_bar == 1) {
        int sx = 16;
        int sw = FL_W - 76;
        int rel = fl_clamp(lx - sx, 0, sw);
        int pct = ((rel * 10 + sw / 2) / sw) * 10;
        fl_set_strength(pct);
    } else if ((st == 1 || st == 3) && g_float_drag_bar == 2) {
        const fl_trow_t *trows = 0;
        int cnt = fl_tpg_rows(g_fl_tpg, &trows);
        const fl_trow_t *sr = (trows && g_float_sel >= 0 && g_float_sel < cnt) ? &trows[g_float_sel] : 0;
        if (sr && sr->kind == FL_K_INT && sr->val) {
            int sx = 40;
            int sw = FL_W - 134;
            int rel = fl_clamp(lx - sx, 0, sw);
            int span = sr->max_v - sr->min_v;
            int step = sr->step_v > 0 ? sr->step_v : 1;
            int raw = sr->min_v + (rel * span + sw / 2) / sw;
            int snapped;
            if (raw >= 0) snapped = ((raw + step / 2) / step) * step;
            else snapped = -(((-raw + step / 2) / step) * step);
            snapped = fl_clamp(snapped, sr->min_v, sr->max_v);
            if (*sr->val != snapped) {
                *sr->val = snapped;
                fl_apply_tone_fx(sr->fx);
            }
        }
    }
}

#endif /* GX9_FLOAT_CARD_INC */
