#!/bin/bash
# Build REAL NOVA-CN (nova-zh-cn) for GX9 QEMU:
#   1. Tiny Flash SD-Loader Stub (0x04760000) -> loads A:\GX9LDR.BIN into 0x1E000000
#   2. Full real nova-zh-cn C sources + nova/gx9_plat.c -> _build/gx9_nova/GX9LDR.BIN
#   3. A:\NOVAZH.BIN (Chinese strings + 7 font sizes)
#   4. Patched copies of program.bin + gx9_flash_full.bin + FAT16 SD image with GX9LDR.BIN & NOVAZH.BIN
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
NOVA="$HERE/nova-zh-cn/developer"
OUT="$HERE/_build/gx9_nova"
if [ "${GX9_IS_TEST:-0}" = 1 ]; then
  export GX9_ND_TEST=1
  OUT="$HERE/_build/gx9_is_test"
elif [ "${GX9_ND_TEST:-0}" = 1 ]; then
  OUT="$HERE/_build/gx9_nd_test"
fi
OBJ="$OUT/obj"
mkdir -p "$OUT" "$OBJ"

CFLAGS=(
  -target armv7-none-eabi
  -mcpu=cortex-a7
  -mthumb
  -O2
  -mfloat-abi=soft
  -save-temps=obj
  -ffreestanding
  -nostdlib
  -fno-builtin
  -fno-stack-protector
  -fno-jump-tables
  -fno-unwind-tables
  -fno-asynchronous-unwind-tables
  -w
)

echo "==> [1/5] Compiling Flash SD-Loader Stub (0x04760000), Wi-Fi Guard (0x04761000) & USB OG Trampoline (0x04760A00)..."
clang "${CFLAGS[@]}" -c "$HERE/nova/stub/loader_stub.c" -o "$OBJ/loader_stub.o"
python3 "$HERE/nova/link_flat.py" 0x04760000 "$OUT/loader_stub.bin" "$OBJ/loader_stub.o"
clang "${CFLAGS[@]}" -Oz -I"$HERE/nova/inc" -c "$HERE/nova/stub/wifi_guard.c" -o "$OBJ/wifi_guard.o"
python3 "$HERE/nova/link_flat.py" 0x04761000 "$OUT/wifi_guard.bin" "$OBJ/wifi_guard.o"
python3 - <<'PYEOF' "$OUT/wifi_guard.bin" "$OBJ/wifi_guard_blob.h"
import sys
b = open(sys.argv[1], "rb").read()
assert 64 <= len(b) <= 3584, f"wifi_guard.bin out of bounds: {len(b)} B"
rows = [",".join(f"0x{x:02x}u" for x in b[i:i+16]) for i in range(0, len(b), 16)]
open(sys.argv[2], "w").write(
    f"/* Auto-generated from wifi_guard.bin ({len(b)} bytes @ 0x04761000) */\n"
    f"static const uint8_t g_wifi_guard_blob[{len(b)}] = {{\n    " + ",\n    ".join(rows) + "\n};\n"
)
PYEOF
clang "${CFLAGS[@]}" -c "$HERE/nova/stub/og_usb_patch.c" -o "$OBJ/og_usb_patch.o"
python3 "$HERE/nova/link_flat.py" 0x04760A00 "$OUT/og_usb_patch.bin" "$OBJ/og_usb_patch.o"

echo "==> [2/5] Generating A:\\NOVAZH.BIN + A:\\NOVALUTS.BIN..."
if [ ! -f "$OUT/NOVAZH.BIN" ]; then
  python3 "$NOVA/cn/tools/mkzh.py" -o "$OUT/NOVAZH.BIN"
fi
if [ ! -f "$OUT/NOVALUTS.BIN" ]; then
  python3 "$HERE/nova/mk_novaluts.py" "$OUT/NOVALUTS.BIN"
fi

echo "==> [3/5] Compiling REAL nova-zh-cn C modules for ARMv7 Cortex-A7..."
NFLAGS=(
  "${CFLAGS[@]}"
  -DCUBE_HOST
  -DCN_HOST
  -DNOVA_NO_S9
  -I"$OBJ"
  -I"$HERE/nova/inc"
  -I"$NOVA/cn/src"
  -I"$NOVA/src"
)
# The R15 feature guard also enables Digital ND in the regular V1.0.1 build.
NFLAGS+=(-DGX9_ND_TEST)
if [ "${GX9_IS_TEST:-0}" = 1 ]; then
  NFLAGS+=(-DGX9_IS_TEST)
fi

SRCS=(
  "$HERE/nova/gx9_plat.c"
  "$HERE/nova/gx9_usb_route_r3.c"
  "$NOVA/src/gfx.c"
  "$NOVA/src/menu.c"
  "$NOVA/src/pages.c"
  "$NOVA/src/feat.c"
  "$NOVA/src/looks.c"
  "$NOVA/src/assets.c"
  "$NOVA/src/lut3d.c"
  "$NOVA/src/cube.c"
  "$NOVA/src/ui.c"
  "$NOVA/src/can.c"
  "$NOVA/src/filmdb.c"
  "$NOVA/src/lutc.c"
  "$NOVA/src/g9menu.c"
  "$NOVA/cn/src/cn.c"
  "$NOVA/cn/src/cn_hooks.c"
  "$NOVA/cn/src/i18n_renamed.c"
  "$NOVA/cn/host/stubs.c"
)

OBJS=()
for src in "${SRCS[@]}"; do
  base=$(basename "$src" .c)
  obj="$OBJ/${base}.o"
  if [ "$base" = "feat" ]; then
    # Route feat_apply_video() & br_apply() to GX9-native implementations in gx9_plat.c
    # without touching nova-zh-cn/ (eliminates GX80 hardcoded fn calls 0x00341302/0x0033c83a/0x0033dca8).
    python3 - <<'PYEOF' "$src" "$OBJ/feat_gx9.c"
import sys
s = open(sys.argv[1]).read()
s = s.replace("static void br_apply(void)", "extern void gx9_br_apply(void);\nstatic void gx80_br_apply_unused(void)", 1)
s = s.replace("br_apply();", "gx9_br_apply();")
s = s.replace("void feat_apply_video(void)", "static void gx80_feat_apply_video_unused(void)", 1)
s = s.replace("{9,16} };", "{9,16}, {3,4} };", 1)
s = s.replace("cfg.guides > 8", "cfg.guides > 9", 1)
s = s.replace("X(guides,0,8)", "X(guides,0,9)", 1)
assert "X(c24,0,3)" in s and "X(lang,0,NOVA_LANG_MAX)" in s
s = s.replace("X(c24,0,3)", "X(c24,0,1)", 1)
s = s.replace("X(cinelike,0,1)", "X(cinelike,0,2)", 1)
s = s.replace("X(lang,0,NOVA_LANG_MAX)", "X(lang,0,1)", 1)
s = s.replace("extern int og_uv; void og_uv_changed(void);", "extern int og_uv, ui_lut_strength; void og_uv_changed(void);", 1)
s = s.replace("    X(film_wb, film_wb_on, 0, 1, 1) X(wb_ab, wb_shift_ab, -12, 12, 0) X(wb_gm, wb_shift_gm, -12, 12, 0)",
              "    X(film_wb, film_wb_on, 0, 1, 1) X(wb_ab, wb_shift_ab, -12, 12, 0) X(wb_gm, wb_shift_gm, -12, 12, 0) X(lut_str, ui_lut_strength, 0, 100, 100)", 1)
s = s.replace("if (nova_raw_keys() & 0x03) as_key_t = now ? now : 1;", "if (nova_raw_keys() & 0x02) as_key_t = now ? now : 1;", 1)
s = s.replace("    if (p->texture) mg_grain_edit(image, type, p->texture);", "    /* p->texture handled by gx9_ip_push_hook with ISO attenuation & Organic IQ guard */", 1)
assert "cfg.touch = 1;" in s
s = s.replace("cfg.touch = 1;", "cfg.touch = 1; cfg.live = 1;", 1)
assert "void feat_apply_engine(void)\n{\n" in s
s = s.replace("void feat_apply_engine(void)\n{\n", "void feat_apply_engine(void)\n{\n    cfg.live = 1;\n", 1)
assert "    if (cfg.look > look_count()) cfg.look = 0;\n" in s
s = s.replace("    if (cfg.look > look_count()) cfg.look = 0;\n", "    cfg.live = 1; if (cfg.c24 > 1) cfg.c24 = 1; if (cfg.cinelike < 0 || cfg.cinelike > 2) cfg.cinelike = 0; if (cfg.lang != 1) cfg.lang = 0;\n    if (cfg.look > look_count()) cfg.look = 0;\n", 1)
s = s.replace("    if (cfg.cinelike) feat_apply_native();\n", "", 1)
assert "static int auto_look, auto_lut, lut_before;\n" in s
s = s.replace("static int auto_look, auto_lut, lut_before;\n", "", 1)
old_lut_sel = """void feat_lut_select(int lut1)
{
    int was = lut_vbase();
    cfg.lut = lut1 < 0 || lut1 > n_luts ? 0 : lut1;
    int now = lut_vbase();
    if (now && !was) { look_stash = cfg.look; stash_on = 1; cfg.look = 0; }            /* the V-Log base replaces the film */
    if (!now && was && stash_on) { cfg.look = look_stash; stash_on = 0; }             /* LUT off: the previous film comes back */
    feat_apply_look();                                                                /* curve + colour, then the engine plan */
}"""
assert old_lut_sel in s
new_lut_sel = """static int auto_look, auto_lut, lut_before;
void feat_lut_select(int lut1)
{
    extern void gx9_on_lut_selected(void);
    cfg.lut = lut1 < 0 || lut1 > n_luts ? 0 : lut1;
    stash_on = 0; auto_look = 0; auto_lut = 0; lut_before = 0;
    if (cfg.lut > 0) {
        gx9_on_lut_selected();
        cfg.look = 0;
    }
    feat_apply_look();
}"""
s = s.replace(old_lut_sel, new_lut_sel, 1)
old_film_load = "void feat_film_loading(void) { if (lut_vbase()) { cfg.lut = 0; stash_on = 0; } grain_session = 1; cfg.film_var = 0; }"
assert old_film_load in s
s = s.replace(
    old_film_load,
    "void feat_film_loading(void) { extern void gx9_on_film_selected(void); cfg.lut = 0; stash_on = 0; auto_look = 0; auto_lut = 0; lut_before = 0; gx9_on_film_selected(); grain_session = 1; cfg.film_var = 0; }",
    1,
)
s = s.replace(
    'og_is24c() ? "Open gate 4:3 24.00p on: re-enter movie mode" : "Open gate 4:3 23.98p on: re-enter movie mode"',
    '"Open Gate 4:3 30p \\xe5\\xb7\\xb2\\xe5\\xbc\\x80\\xe5\\x90\\xaf\\xef\\xbc\\x88MP4 4K 30p \\xe7\\x94\\x9f\\xe6\\x95\\x88\\xef\\xbc\\x89"'
)
old_eng_sat = """    int want_tone = cfg.live && (have_look || tone_active()), want_sat = cfg.live && cfg.look_sat, want_tex = cfg.texture > 0 && cfg.texture <= 3;"""
assert old_eng_sat in s
new_eng_sat = """    int mono_curve = (have_look && !cfg.lmonod && look_get(cfg.look)->mono && !(lutfilm_active() && !lut_vbase()));
    int eff_sat = mono_curve ? (((100 - cfg.look_strength) * (100 + cfg.look_sat)) / 100) : (100 + cfg.look_sat);
    if (eff_sat < 0) eff_sat = 0;
    int want_tone = cfg.live && (have_look || tone_active()), want_sat = cfg.live && (eff_sat != 100), want_tex = cfg.texture > 0 && cfg.texture <= 3;"""
s = s.replace(old_eng_sat, new_eng_sat, 1)
assert "    p->sat = 100 + cfg.look_sat;" in s
s = s.replace("    p->sat = 100 + cfg.look_sat;", "    p->sat = eff_sat;", 1)
old_lcy = "    if (look == 0) rec_blend(rec_standard, rec_standard, 0, tmp); else rec_blend(rec_standard, look_get(look)->rec, cfg.look_strength, tmp);"
assert old_lcy in s
s = s.replace(
    old_lcy,
    "    if (look == 0 && !g_tune && cfg.cinelike > 0) { rec_decode((const u8 *)(cfg.cinelike == 2 ? 0x044CB4BCu : 0x044CB564u), &k); return knots_at(&k, x); }\n" + old_lcy,
    1,
)
s += "\nvoid gx9_set_status(const char *m) { set_status(m); }\nint feat_lut_active_now(void) { const plan *p = cur_plan; return (p && p->lut_on) ? 1 : 0; }\n"
s = s.replace("feat_reset_all(); theme_changed(0);", "{ extern void gx9_ext_reset_all(void); feat_reset_all(); gx9_ext_reset_all(); } theme_changed(0);", 1)
open(sys.argv[2], "w").write(s)
PYEOF
    clang "${NFLAGS[@]}" -Wno-unused-function -c "$OBJ/feat_gx9.c" -o "$obj" &
  elif [ "$base" = "pages" ]; then
    # Remove disabled GX80-only items (Hidden quality FHD ALL-I & USB webcam) and inject
    # GX9-native imaging extensions (Organic IQ, Split Toning, V-Log View Assist)
    # without touching nova-zh-cn/.
    python3 - <<'PYEOF' "$src" "$OBJ/pages_gx9.c"
import os, sys
s = open(sys.argv[1]).read()
drop = (
    '{"Hidden quality",',
    '{"USB webcam",',
    '{"Webcam: camera HUD',
    '{"Ultraviolet",',
    '{"Audio", IT_HEADER,',
    '{"Auto level control off",',
    '{"Camera menu theme",',
    '{"Grain type",',
    '{"Look colour",',
    '{"Start-up indicator",',
    '{"Apply instantly",',
    'G9P_TOOLS_ITEMS,',
    '{"Photo Styles", IT_HEADER,',
    '{"Cinelike D / V in Photo Style",',
    '{"L.Monochrome D in Photo Style",',
)
s = "".join(l for l in s.splitlines(True) if not any(k in l for k in drop))
old_cp_nm = '    const char *nm = lk ? look_get(lk)->name : (tone_active() ? "Custom tone" : "Camera default");'
assert old_cp_nm in s
s = s.replace(
    old_cp_nm,
    '    const char *nm = lk ? look_get(lk)->name : (tone_active() ? "Custom tone" : (cfg.cinelike == 1 ? "Cinelike D" : (cfg.cinelike == 2 ? "Cinelike V" : "Camera default")));',
    1,
)
old_cp_wrap = '    } else wrap("The camera\'s own curve for the selected Photo Style.", x + 16, yy, w - 32, T.dim);'
assert old_cp_wrap in s
s = s.replace(
    old_cp_wrap,
    '    } else if (!tone_active() && cfg.cinelike == 1) wrap("原厂隐藏平坦高宽容曲线", x + 16, yy, w - 32, T.dim);\n'
    '    else if (!tone_active() && cfg.cinelike == 2) wrap("原厂隐藏电影高反差曲线", x + 16, yy, w - 32, T.dim);\n'
    '    else wrap("The camera\'s own curve for the selected Photo Style.", x + 16, yy, w - 32, T.dim);',
    1,
)
old_lchg = "static void look_changed(item *it) { (void)it; feat_apply_look(); }"
assert old_lchg in s
s = s.replace(
    old_lchg,
    "static void look_changed(item *it) { extern int ui_lut_strength; (void)it; ui_lut_strength = cfg.look_strength; feat_apply_look(); }",
    1,
)
old_picks = """static const char *inf_look_on(item *it) { return cfg.look == it->min ? "Active" : ""; }
static const char *inf_lut_on(item *it) { return cfg.lut == it->min ? "Active" : ""; }
static void pick_look(item *it) { cfg.look = cfg.look == it->min ? 0 : it->min; feat_apply_look(); menu_toast(cfg.look ? look_get(cfg.look)->name : "Look off", 1200); }
static void pick_lut(item *it) { feat_lut_select(cfg.lut == it->min ? 0 : it->min); menu_toast(cfg.lut ? lut_name[cfg.lut - 1] : (it->min ? "Could not load LUT" : "LUT off"), 1200); }"""
assert old_picks in s
s = s.replace(
    old_picks,
    """extern int gx9_recipe_idx;
extern void gx9_on_lut_selected(void);
static const char *inf_look_on(item *it) { return (!gx9_recipe_idx && cfg.look == it->min) ? "Active" : ""; }
static const char *inf_lut_on(item *it) { return (!gx9_recipe_idx && cfg.lut == it->min) ? "Active" : ""; }
static void pick_look(item *it) { int next = (!gx9_recipe_idx && cfg.look == it->min) ? 0 : it->min; if (next > 0 && cfg.lut > 0) feat_lut_select(0); feat_film_loading(); cfg.look = next; feat_apply_look(); menu_toast(cfg.look ? look_get(cfg.look)->name : "Look off", 1200); }
static void pick_lut(item *it) { int next = (!gx9_recipe_idx && cfg.lut == it->min) ? 0 : it->min; if (gx9_recipe_idx != 0) gx9_on_lut_selected(); if (next > 0 && cfg.look > 0) { cfg.look = 0; feat_apply_look(); } feat_lut_select(next); menu_toast(cfg.lut ? lut_name[cfg.lut - 1] : (it->min ? "Could not load LUT" : "LUT off"), 1200); }""",
    1,
)
old_offs = """static void look_off(item *it) { (void)it; cfg.look = 0; feat_apply_look(); menu_toast("Look off", 1000); }
static void lut_off(item *it) { (void)it; feat_lut_select(0); menu_toast("LUT off", 1000); }"""
assert old_offs in s
s = s.replace(
    old_offs,
    """static void look_off(item *it) { (void)it; feat_film_loading(); cfg.look = 0; feat_apply_look(); menu_toast("Look off", 1000); }
static void lut_off(item *it) { (void)it; if (gx9_recipe_idx != 0 && cfg.lut != 0) gx9_on_lut_selected(); feat_lut_select(0); menu_toast("LUT off", 1000); }""",
    1,
)
old_inf_look = 'static const char *inf_cur_look(item *it) { (void)it; return cfg.look ? look_get(cfg.look)->name : "Off"; }'
assert old_inf_look in s
s = s.replace(
    old_inf_look,
    'static const char *inf_cur_look(item *it) { extern int gx9_recipe_idx; (void)it; return (!gx9_recipe_idx && cfg.look) ? look_get(cfg.look)->name : "Off"; }',
    1,
)
old_inf_lut = 'static const char *inf_cur_lut(item *it) { (void)it; return (cfg.lut > 0 && cfg.lut <= n_luts) ? lut_name[cfg.lut - 1] : (n_luts ? "Off" : "No NOVALUTS.BIN"); }'
assert old_inf_lut in s
s = s.replace(
    old_inf_lut,
    'static const char *inf_cur_lut(item *it) { extern int gx9_recipe_idx; (void)it; return (!gx9_recipe_idx && cfg.lut > 0 && cfg.lut <= n_luts) ? lut_name[cfg.lut - 1] : (n_luts ? "Off" : "No NOVALUTS.BIN"); }',
    1,
)

gx9_defs = """
extern int gx9_organic_iq, gx9_split_hi, gx9_split_sh, gx9_split_str, gx9_vlog_assist, gx9_jpeg_hq, gx9_hl_protect;
extern int gx9_recipe_idx, gx9_comp_guide, gx9_grain_iso_atten, gx9_shutter_flash, gx9_ab_mode, gx9_screen_lock, gx9_boot_mode, gx9_batt_hud;
extern int gx9_bw_filter, gx9_awb_lock;
extern int gx9_quick_card, gx9_clean_level, gx9_compact_hist, gx9_brfhd;
extern void gx9_ext_changed(void);
extern void gx9_ext_reset_all(void);
extern void gx9_awb_lock_changed(void);
extern void gx9_recipe_apply(void);
extern void gx9_recipe_save_slot(int slot);
extern const char *gx9_recipe_name(void);
extern void gx9_boot_save_default(void);
extern void gx9_boot_restore_default(int show_toast);
extern const char *gx9_batt_text(int with_volt, int two_dec);
static void gx9_ext_ui_changed(item *it) { (void)it; gx9_ext_changed(); }
static void gx9_awb_ui_changed(item *it) { (void)it; gx9_awb_lock_changed(); }
static void gx9_recipe_ui_changed(item *it) { (void)it; gx9_recipe_apply(); }
static void gx9_recipe_save1(item *it) { (void)it; gx9_recipe_save_slot(0); }
static void gx9_recipe_save2(item *it) { (void)it; gx9_recipe_save_slot(1); }
static const char *inf_gx9_recipe(item *it) { (void)it; return gx9_recipe_name(); }
static const char *inf_gx9_batt(item *it) { (void)it; return gx9_batt_text(1, 1); }
static void gx9_boot_save_act(item *it) { (void)it; gx9_boot_save_default(); }
static void gx9_boot_rest_act(item *it) { (void)it; gx9_boot_restore_default(1); }
static const char *const GX9_ORG[] = {"关闭", "轻度", "电影", "无降噪"};
static const char *const GX9_JHQ[] = {"关闭", "精细 95%", "极高 98%"};
static const char *const GX9_HL[]  = {"关闭", "轻度", "标准", "强"};
static const char *const GX9_TINT[] = {"关闭", "琥珀", "青蓝", "胶片绿", "暖红", "冷蓝", "洋红"};
static const char *const GX9_RECIPES[] = {"关闭", "富士负片", "人像暖调", "电影青橙", "富士清透", "暗调正片", "徕卡黑白", "自定义 1", "自定义 2"};
static const char *const GX9_GATTEN[] = {"关闭", "标准", "强"};
static const char *const GX9_AB[] = {"关闭", "按住 DISP.", "按住 Fn1"};
static const char *const GX9_COMP[] = {"关闭", "对角线", "两对角线", "比例曲线 左上", "比例曲线 右上", "比例曲线 右下", "比例曲线 左下"};
static const char *const GX9_SFLASH[] = {"关闭", "白色", "黄色", "红色"};
static const char *const GX9_BOOTM[] = {"自动恢复上次", "固定开机默认"};
static const char *const GX9_LANGS[] = {"简体中文", "English"};
static const char *const GX9_BHUD[] = {"关闭", "电量 %", "电量 % + 电压"};
static const char *const GX9_BWF[]  = {"关闭", "黄滤镜", "橙滤镜", "红滤镜", "绿滤镜"};
static const char *const GX9_BRFHD[] = {"相机 28M", "42M"};
static item it_gx9_split[] = {
 {"高光色调", IT_CHOICE, FL_NEW, IC_GRADIENT, &gx9_split_hi, GX9_TINT, N(GX9_TINT), 0,0,0,0, gx9_ext_ui_changed, 0, "3D LUT 高光与阴影分离色调", 0},
 {"阴影色调", IT_CHOICE, FL_NEW, IC_GRADIENT, &gx9_split_sh, GX9_TINT, N(GX9_TINT), 0,0,0,0, gx9_ext_ui_changed, 0, "3D LUT 高光与阴影分离色调", 0},
 {"色调强度", IT_INT, FL_NEW, IC_TUNE, &gx9_split_str, 0,0, 0,100,10,"%", gx9_ext_ui_changed, 0, "3D LUT 高光与阴影分离色调", 0},
};
static const page pg_gx9_split = {"分离色调", IC_GRADIENT, it_gx9_split, N(it_gx9_split), 0};
static item it_gx9_recipe[] = {
 {"选择配方", IT_CHOICE, FL_NEW, IC_FILTER_VINTAGE, &gx9_recipe_idx, GX9_RECIPES, N(GX9_RECIPES), 0,0,0,0, gx9_recipe_ui_changed, 0, "一键打包加载胶片、颗粒、色调、分离色调与白平衡偏移", 0},
 {"保存至自定义 1", IT_ACTION, FL_NEW, IC_SAVE, 0, 0,0, 0,0,0,0, gx9_recipe_save1, 0, "将当前色彩、颗粒、色调与白平衡保存为自定义配方", 0},
 {"保存至自定义 2", IT_ACTION, FL_NEW, IC_SAVE, 0, 0,0, 0,0,0,0, gx9_recipe_save2, 0, "将当前色彩、颗粒、色调与白平衡保存为自定义配方", 0},
};
static const page pg_gx9_recipe = {"胶片配方", IC_FILTER_VINTAGE, it_gx9_recipe, N(it_gx9_recipe), 0};
static const char *const GX9_CINELIKE_MODES[] = {
    "关",
    "Cinelike D (平坦高宽容)",
    "Cinelike V (电影高反差)"
};
static const char *inf_gx9_cinelike(item *it)
{
    (void)it;
    if (cfg.cinelike == 1) return "Cinelike D";
    if (cfg.cinelike == 2) return "Cinelike V";
    return "Off";
}
static void gx9_cinelike_changed(item *it)
{
    look_changed(it);
    if (cfg.cinelike > 0 && (cfg.look > 0 || tone_active())) {
        menu_toast(tr("关闭胶片模拟与色调调节后生效"), 1800);
    }
}
"""

anchor_looks = "static item it_looks[] = {"
assert anchor_looks in s
s = s.replace(anchor_looks, gx9_defs + "\n" + anchor_looks, 1)

anchor_looks_hdr = '{"Looks", IT_HEADER,'
assert anchor_looks_hdr in s
idx = s.index("\n", s.index(anchor_looks_hdr)) + 1
cine_row = ' {"Cinelike 电影曲线", IT_CHOICE, FL_EXP, IC_SHOW_CHART, &cfg.cinelike, GX9_CINELIKE_MODES, 3, 0,0,0,0, gx9_cinelike_changed, 0, "解锁松下原厂隐藏 Cinelike D (平坦高宽容) 与 Cinelike V (电影高反差) 曲线", inf_gx9_cinelike},\n'
s = s[:idx] + cine_row + s[idx:]

anchor_lut = '{"Live LUT", IT_SUB'
assert anchor_lut in s
idx = s.index("\n", s.index(anchor_lut)) + 1
recipe_row = ' {"胶片配方", IT_SUB, FL_NEW, IC_FILTER_VINTAGE, 0, 0,0, 0,0,0,0, 0, &pg_gx9_recipe, "一键打包加载胶片、颗粒、色调、分离色调与白平衡偏移", inf_gx9_recipe},\n'
s = s[:idx] + recipe_row + s[idx:]

anchor_mix = '{"Colour mixer", IT_SUB'
assert anchor_mix in s
idx = s.index("\n", s.index(anchor_mix)) + 1
split_row = (
    ' {"分离色调", IT_SUB, FL_NEW, IC_GRADIENT, 0, 0,0, 0,0,0,0, 0, &pg_gx9_split, "3D LUT 高光与阴影分离色调", 0},\n'
    ' {"黑白滤镜", IT_CHOICE, FL_NEW, IC_FILTER_B_AND_W, &gx9_bw_filter, GX9_BWF, N(GX9_BWF), 0,0,0,0, gx9_ext_ui_changed, 0, "用 3D LUT 模拟黑白胶片彩色滤镜（黄 / 橙 / 红 / 绿）", 0},\n'
    ' {"锁定色温", IT_TOGGLE, FL_NEW, IC_WB_SUNNY, &gx9_awb_lock, 0,0, 0,0,0,0, gx9_awb_ui_changed, 0, "锁定当前自动白平衡色温，防止连拍偏色", 0},\n'
)
s = s[:idx] + split_row + s[idx:]

anchor_grain = '{"Grain (photos)",'
assert anchor_grain in s
idx = s.index("\n", s.index(anchor_grain)) + 1
gatten_row = ' {"高感颗粒减弱", IT_CHOICE, FL_NEW, IC_TEXTURE, &gx9_grain_iso_atten, GX9_GATTEN, N(GX9_GATTEN), 0,0,0,0, gx9_ext_ui_changed, 0, "高 ISO 时自动降低颗粒强度，防止暗部噪点叠加", 0},\n'
s = s[:idx] + gatten_row + s[idx:]

anchor_tex = '{"Texture (video / live)",'
assert anchor_tex in s
idx = s.index("\n", s.index(anchor_tex)) + 1
org_row = ' {"有机画质", IT_CHOICE, FL_NEW, IC_TUNE, &gx9_organic_iq, GX9_ORG, N(GX9_ORG), 0,0,0,0, gx9_ext_ui_changed, 0, "降低数码降噪与白边，保留自然胶片画质", 0},\n'
jhq_row = ' {"JPEG 画质", IT_CHOICE, FL_NEW, IC_SPEED, &gx9_jpeg_hq, GX9_JHQ, N(GX9_JHQ), 0,0,0,0, gx9_ext_ui_changed, 0, "提高静态照片 JPEG 编码质量，保留更多细节与颗粒", 0},\n'
s = s[:idx] + org_row + jhq_row + s[idx:]

anchor_opts = '{"Options", IT_HEADER,'
assert anchor_opts in s
idx = s.index("\n", s.index(anchor_opts)) + 1
ab_row = ' {"原图对比", IT_CHOICE, FL_NEW, IC_VISIBILITY, &gx9_ab_mode, GX9_AB, N(GX9_AB), 0,0,0,0, gx9_ext_ui_changed, 0, "拍摄时按住指定按键暂时关闭色彩与 LUT，松开立即恢复", 0},\n'
qcard_row = ' {"快捷浮窗", IT_TOGGLE, FL_NEW, IC_TUNE, &gx9_quick_card, 0,0, 0,0,0,0, gx9_ext_ui_changed, 0, "取景时长按 AF/AE LOCK 键打开半透明胶片与 LUT 快捷切换窗", 0},\n'
s = s[:idx] + ab_row + qcard_row + s[idx:]

s = s.replace('"9:16"};', '"9:16", "3:4"};', 1)
anchor_safe = '{"Safe area",'
assert anchor_safe in s
idx = s.index("\n", s.index(anchor_safe)) + 1
over_rows = (
    ' {"构图辅助线", IT_CHOICE, FL_NEW, IC_GRID_ON, &gx9_comp_guide, GX9_COMP, N(GX9_COMP), 0,0,0,0, gx9_ext_ui_changed, 0, "在取景画面叠加对角线或四向比例引导曲线", 0},\n'
    ' {"静音快门闪框", IT_CHOICE, FL_NEW, IC_PHOTO_CAMERA, &gx9_shutter_flash, GX9_SFLASH, N(GX9_SFLASH), 0,0,0,0, gx9_ext_ui_changed, 0, "按下快门拍照时屏幕边缘轻闪，确认静音快门已触发", 0},\n'
    ' {"电池电量显示", IT_CHOICE, FL_NEW, IC_BATTERY_FULL, &gx9_batt_hud, GX9_BHUD, N(GX9_BHUD), 0,0,0,0, gx9_ext_ui_changed, 0, "在取景画面右上角显示精确电池电量与实时电压", 0},\n'
    ' {"极简水平仪", IT_TOGGLE, FL_NEW, IC_GRID_ON, &gx9_clean_level, 0,0, 0,0,0,0, gx9_ext_ui_changed, 0, "去除原厂电子水平仪黑色背景框，仅保留水平线", 0},\n'
    ' {"直方图半高", IT_TOGGLE, FL_NEW, IC_SHOW_CHART, &gx9_compact_hist, 0,0, 0,0,0,0, gx9_ext_ui_changed, 0, "将原厂实时直方图高度缩减一半，减少画面遮挡", 0},\n'
)
s = s[:idx] + over_rows + s[idx:]

anchor_shots = '{"Shutter count",'
assert anchor_shots in s
idx = s.index("\n", s.index(anchor_shots)) + 1
batt_about_row = ' {"电池电量", IT_INFO, FL_LIVE, IC_BATTERY_FULL, 0, 0,0, 0,0,0,0, 0, 0, "实时读取机身电池 ADC 电压并按 2S 电池曲线换算剩余电量", inf_gx9_batt},\n'
s = s[:idx] + batt_about_row + s[idx:]

anchor_touch = '{"Touch control",'
assert anchor_touch in s
idx = s.index("\n", s.index(anchor_touch)) + 1
lock_row = ' {"防误触锁屏", IT_TOGGLE, FL_NEW, IC_LOCK_OPEN, &gx9_screen_lock, 0,0, 0,0,0,0, 0, 0, "关闭菜单后锁定触屏与方向键（仅保留快门），长按菜单键解锁", 0},\n'
s = s[:idx] + lock_row + s[idx:]

anchor_g9disp = ' G9P_DISP_ITEMS,   /* G9P */\n'
assert anchor_g9disp in s
night_only_row = ' {"Night mode", IT_SUB, FL_EXP, IC_BRIGHTNESS_6, 0, 0,0, 0,0,0,0, 0, &g9p_pg_night, "Monitor and viewfinder in red to keep your eyes dark-adapted; separate for monitor and LVF", g9p_inf_night},\n'
s = s.replace(anchor_g9disp, night_only_row, 1)

assert '&pg_expo, &pg_focus, &pg_over' in s
s = s.replace('&pg_expo, &pg_focus, &pg_over', '&pg_expo, &pg_over', 1)

anchor_cfg = '{"NOVA settings",'
assert anchor_cfg in s
idx = s.index("\n", s.index(anchor_cfg)) + 1
boot_rows = (
    ' {"开机默认状态", IT_CHOICE, FL_NEW, IC_SETTINGS, &gx9_boot_mode, GX9_BOOTM, N(GX9_BOOTM), 0,0,0,0, gx9_ext_ui_changed, 0, "每次启动 NOVA 时自动恢复你保存的常用拍摄与色彩状态", 0},\n'
    ' {"保存当前为开机默认", IT_ACTION, FL_NEW, IC_SAVE, 0, 0,0, 0,0,0,0, gx9_boot_save_act, 0, "每次启动 NOVA 时自动恢复你保存的常用拍摄与色彩状态", 0},\n'
    ' {"恢复开机默认", IT_ACTION, FL_NEW, IC_RESTART_ALT, 0, 0,0, 0,0,0,0, gx9_boot_rest_act, 0, "每次启动 NOVA 时自动恢复你保存的常用拍摄与色彩状态", 0},\n'
)
s = s[:idx] + boot_rows + s[idx:]

anchor_c24 = '{"4K 24p",'
assert anchor_c24 in s
assert 'C24[] = {"Off", "24.00p (crop)", "23.98p full width", "24.00p full width"}' in s
s = s.replace(
    'C24[] = {"Off", "24.00p (crop)", "23.98p full width", "24.00p full width"}',
    'C24[] = {"关闭", "真 24.00p"}',
    1,
)
s = s.replace(
    'Set Rec Quality 4K 24p first. 24.00p crop, or 23.98/24.00p full width (Aspect Ratio 16:9). Not with Open gate / Hidden quality',
    '相机录制质量设为 4K 24p 时，将 23.98p 切换为真 24.00p（不与片门全开同用）',
    1,
)
old_lang_row = '{"Language", IT_CHOICE, 0, IC_APPS, &cfg.lang, lang_choices, NOVA_LANG_MAX + 1, 0,0,0,0, lang_changed, 0, "Auto follows the camera\'s language. Translations come from NOVALANG.BIN on the card; without it NOVA stays in English", 0}'
assert old_lang_row in s
s = s.replace(
    old_lang_row,
    '{"Language", IT_CHOICE, 0, IC_APPS, &cfg.lang, GX9_LANGS, 2, 0,0,0,0, lang_changed, 0, "切换 NOVA 菜单界面语言（简体中文 / English）", 0}',
    1,
)
assert '#define NOVA_VERSION "slim 1"' in s
is_test = os.environ.get('GX9_IS_TEST') == '1'
nd_test = os.environ.get('GX9_ND_TEST') == '1'
version = 'GX9 IS T01' if is_test else 'GX9 ND R15' if nd_test else 'GX9 V1.0.2'
s = s.replace('#define NOVA_VERSION "slim 1"', f'#define NOVA_VERSION "{version}"', 1)
assert 'return "1.2 + loader v6";' in s
s = s.replace('return "1.2 + loader v6";', 'return "DC-GX9 V1.5";', 1)
s = s.replace('{"Off", "4:3 24p"}', '{"Off", "4:3 30p"}', 1)
s = s.replace('{"Open gate",', '{"\\xe7\\x89\\x87\\xe9\\x97\\xa8\\xe5\\x85\\xa8\\xe5\\xbc\\x80 (Open Gate)",', 1)
s = s.replace(
    'Rec Quality 4K 24p + Aspect Ratio 4:3: 3328x2496 24p from the full sensor height (crop 1.11). Not with 4K Photo',
    'MP4 4K 30p \\xe4\\xb8\\x8b\\xe5\\xbc\\x80\\xe5\\x90\\xaf 3328x2496 4:3 30p \\xe7\\x89\\x87\\xe9\\x97\\xa8\\xe5\\x85\\xa8\\xe5\\xbc\\x80\\xe5\\xbd\\x95\\xe5\\x83\\x8f\\xef\\xbc\\x88\\xe4\\xb8\\x8d\\xe4\\xb8\\x8e 4K \\xe8\\xbf\\x9e\\xe6\\x8b\\x8d\\xe5\\x90\\x8c\\xe7\\x94\\xa8\\xef\\xbc\\x89'
)
idx = s.index("\n", s.index(anchor_c24)) + 1
vlog_row = ' {"V-Log \\xe7\\x9b\\x91\\xe7\\x9c\\x8b\\xe8\\xbf\\x98\\xe5\\x8e\\x9f", IT_TOGGLE, FL_NEW, IC_MONITOR, &gx9_vlog_assist, 0,0, 0,0,0,0, gx9_ext_ui_changed, 0, "\\xe4\\xbd\\xbf\\xe7\\x94\\xa8 V-Log L \\xe6\\x97\\xb6\\xe5\\xb1\\x8f\\xe5\\xb9\\x95\\xe6\\x98\\xbe\\xe7\\xa4\\xba 709 \\xe8\\xbf\\x98\\xe5\\x8e\\x9f\\xe9\\xa2\\x84\\xe8\\xa7\\x88\\xef\\xbc\\x8c\\xe5\\xbd\\x95\\xe5\\x88\\xb6\\xe4\\xbb\\x8d\\xe4\\xbf\\x9d\\xe6\\x8c\\x81\\xe7\\x81\\xb0\\xe7\\x89\\x87", 0},\n'
s = s[:idx] + vlog_row + s[idx:]

anchor_br4k = '{"4K bitrate (experimental)",'
assert anchor_br4k in s
idx = s.index("\n", s.index(anchor_br4k)) + 1
brfhd_row = ' {"FHD 60p 码率", IT_CHOICE, FL_NEW, IC_SPEED, &gx9_brfhd, GX9_BRFHD, N(GX9_BRFHD), 0,0,0,0, gx9_ext_ui_changed, 0, "解锁 MP4 FHD 60p/50p 至 42M（流畅不掉帧，画质优于原厂 28M）", 0},\n'
s = s[:idx] + brfhd_row + s[idx:]

anchor_ecm = '{"Exposure comp. in M",'
assert anchor_ecm in s
idx = s.index("\n", s.index(anchor_ecm)) + 1
hl_row = ' {"\\xe9\\xab\\x98\\xe5\\x85\\x89\\xe4\\xbf\\x9d\\xe6\\x8a\\xa4", IT_CHOICE, FL_NEW, IC_EXPOSURE, &gx9_hl_protect, GX9_HL, N(GX9_HL), 0,0,0,0, gx9_ext_ui_changed, 0, "\\xe5\\xae\\x9e\\xe6\\x97\\xb6\\xe7\\x9b\\x91\\xe6\\xb5\\x8b\\xe9\\xab\\x98\\xe5\\x85\\x89\\xe8\\xbf\\x87\\xe6\\x9b\\x9d\\xe5\\xb9\\xb6\\xe8\\x87\\xaa\\xe5\\x8a\\xa8\\xe5\\xbe\\xae\\xe9\\x99\\x8d\\xe6\\x9b\\x9d\\xe5\\x85\\x89\\xe8\\xa1\\xa5\\xe5\\x81\\xbf\\xef\\xbc\\x8c\\xe4\\xbf\\x9d\\xe6\\x8a\\xa4\\xe9\\xab\\x98\\xe5\\x85\\x89\\xe7\\xbb\\x86\\xe8\\x8a\\x82", 0},\n'
nd_flag = 'FL_EXP' if is_test or nd_test else 'FL_NEW'
hl_row += ' {"数字 ND", IT_CHOICE, ' + nd_flag + ', IC_EXPOSURE, &gx9_nd_choice, GX9_ND, N(GX9_ND), 0,0,0,0, gx9_nd_changed, 0, "固定帧数，请保持稳定", 0},\n'
nd_hint = '背景优先仅限 ND8 4:3 L' if is_test else '背景优先 4:3 L'
hl_row += ' {"ND 对齐", IT_CHOICE, ' + nd_flag + ', IC_EXPOSURE, &gx9_nd_align_mode, GX9_ND_ALIGN, N(GX9_ND_ALIGN), 0,0,0,0, 0, 0, "' + nd_hint + '", 0},\n'
gx9_nd_defs = """
extern int gx9_nd_choice;
extern int gx9_nd_align_mode;
extern void gx9_nd_select(void);
static const char *const GX9_ND[] = {"关闭", "ND2", "ND4", "ND6", "ND8"};
static const char *const GX9_ND_ALIGN[] = {"手持", "三脚架", "背景优先"};
static void gx9_nd_changed(item *it) { (void)it; gx9_nd_select(); }
"""
s = s[:idx] + hl_row + s[idx:]
s = s.replace('extern int gx9_organic_iq,', gx9_nd_defs + 'extern int gx9_organic_iq,', 1)

v102_tools_decls = """
extern void gx9_usb_route_toggle(void);
extern int  gx9_usb_route_on_reset(void);
extern const char *gx9_usb_route_status_text(void);
extern void gx9_steady_1a_cycle(void);
extern const char *gx9_steady_1a_info(void);
extern void gx9_steady_1b_cycle(void);
extern const char *gx9_steady_1b_info(void);
extern void gx9_steady_reset_defaults(void);
static void gx9_usb_route_act(item *it) { (void)it; gx9_usb_route_toggle(); }
static const char *inf_gx9_usb_route(item *it) { (void)it; return gx9_usb_route_status_text(); }
static void gx9_steady_1a_act(item *it) { (void)it; gx9_steady_1a_cycle(); }
static const char *inf_gx9_steady_1a(item *it) { (void)it; return gx9_steady_1a_info(); }
static void gx9_steady_1b_act(item *it) { (void)it; gx9_steady_1b_cycle(); }
static const char *inf_gx9_steady_1b(item *it) { (void)it; return gx9_steady_1b_info(); }
"""
anchor_tools = "static item it_tools[] = {\n"
assert anchor_tools in s
v102_tools_rows = (
    ' {"USB 工程模式", IT_ACTION, FL_NEW, IC_USB, 0, 0,0, 0,0,0,0, gx9_usb_route_act, 0, '
    '"未插线启用工程路由 (04DA:2370)；已连接时关闭将自动切换至原厂 PC 存储", inf_gx9_usb_route},\n'
    ' {"半按手抖提示", IT_ACTION, FL_NEW, IC_VISIBILITY, 0, 0,0, 0,0,0,0, gx9_steady_1a_act, 0, '
    '"半按快门时在左黑边半透明竖条实时显示手抖强弱（纯只读，不触碰防抖与快门）", inf_gx9_steady_1a},\n'
    ' {"波谷快门", IT_ACTION, FL_NEW, IC_SHUTTER_SPEED, 0, 0,0, 0,0,0,0, gx9_steady_1b_act, 0, '
    '"半按合焦后全按保持，自动等待手抖波谷瞬间释放快门（最长 0.3 秒，提前松手取消）", inf_gx9_steady_1b},\n'
)
s = s.replace(anchor_tools, v102_tools_decls + anchor_tools + v102_tools_rows, 1)
s = s.replace(
    "feat_reset_all(); theme_changed(0);",
    "{ extern int gx9_usb_route_on_reset(void); extern void gx9_ext_reset_all(void); extern void gx9_steady_reset_defaults(void); if (gx9_usb_route_on_reset() != 0) return; feat_reset_all(); gx9_ext_reset_all(); gx9_steady_reset_defaults(); } theme_changed(0);",
    1,
)
open(sys.argv[2], "w").write(s)
PYEOF
    clang "${NFLAGS[@]}" -Wno-unused-const-variable -Wno-unused-function -c "$OBJ/pages_gx9.c" -o "$obj" &
  elif [ "$base" = "ui" ]; then
    python3 - <<'PYEOF' "$src" "$OBJ/ui_gx9.c"
import sys
s = open(sys.argv[1]).read()
old_batt = (
    '    { int bars = p_battery_bars(); if (bars >= 0) { int pct = bars >= 3 ? 100 : bars * 33, x = rx - 25, y = by + bh / 2 - 6; u32 c = pct <= 10 ? C_RED : pct <= 33 ? C_ACCENT : C_TEXT2;\n'
    '        g_rframe(x, y, 22, 12, 3, 1, ui_gray(120)); g_fill(x + 22, y + 4, 2, 4, ui_gray(120)); int w = pct <= 0 ? 0 : 2 + pct * 16 / 100; if (w) g_rrect(x + 2, y + 2, w, 8, 1, c); rx -= 25 + 12; } }'
)
assert old_batt in s
new_batt = (
    '    { extern int gx9_batt_pct(void); extern const char *gx9_batt_text(int with_volt, int two_dec);\n'
    '      int pct = gx9_batt_pct(); if (pct >= 0) {\n'
    '        u32 c = pct <= 15 ? C_RED : pct <= 30 ? C_ACCENT : C_TEXT2;\n'
    '        const char *bt = gx9_batt_text(1, 0);\n'
    '        rx -= g_textb_r(&F_XS, rx, by + bh / 2 + 5, bt, c, 0) + 6;\n'
    '        int x = rx - 25, y = by + bh / 2 - 6;\n'
    '        g_rframe(x, y, 22, 12, 3, 1, ui_gray(120)); g_fill(x + 22, y + 4, 2, 4, ui_gray(120));\n'
    '        int w = pct <= 0 ? 0 : 2 + pct * 16 / 100; if (w) g_rrect(x + 2, y + 2, w, 8, 1, c);\n'
    '        rx -= 25 + 12;\n'
    '    } }'
)
s = s.replace(old_batt, new_batt, 1)
s = s.replace("feat_reset_all(); theme_changed(0);", "{ extern void gx9_ext_reset_all(void); feat_reset_all(); gx9_ext_reset_all(); } theme_changed(0);", 1)
open(sys.argv[2], "w").write(s)
PYEOF
    clang "${NFLAGS[@]}" -c "$OBJ/ui_gx9.c" -o "$obj" &
  elif [ "$base" = "cn_hooks" ]; then
    wait
    python3 - <<'PYEOF' "$src" "$OBJ/cn_hooks_gx9.c" "$OUT/NOVAZH.BIN" "$OBJ/pages_gx9.c" "$OBJ/feat_gx9.c" "$HERE/nova/gx9_plat.c" "$HERE/nova/gx9_float_card.inc" "$HERE/nova/gx9_osd_clean.inc" "$HERE/nova/gx9_steady_1a.inc" "$HERE/nova/gx9_usb_route_r3.c"
import codecs, os, re, struct, sys
from PIL import ImageFont, Image, ImageDraw

s = open(sys.argv[1]).read()
zh = open(sys.argv[3], "rb").read()
ncp, cp_off = struct.unpack_from("<H", zh, 8)[0], struct.unpack_from("<I", zh, 24)[0]
novazh_cps = set(struct.unpack_from(f"<{ncp}H", zh, cp_off))

extra_cps = {0x5766} # 坦
for p in sys.argv[4:]:
    if not os.path.exists(p):
        continue
    txt = open(p, encoding="utf-8", errors="ignore").read()
    for m in re.finditer(r'"((?:\\.|[^"\\])*)"', txt):
        raw = m.group(1)
        if "\\x" in raw:
            try:
                raw = codecs.escape_decode(raw.encode("latin1"))[0].decode("utf-8", errors="ignore")
            except Exception:
                continue
        for ch in raw:
            cp = ord(ch)
            if cp >= 0x2E80 and cp not in novazh_cps:
                extra_cps.add(cp)

def _rle(values):
    out = bytearray(); i = 0; n = len(values)
    while i < n:
        v = values[i]; j = i
        if v == 0:
            while j < n and values[j] == 0 and j - i < 128: j += 1
            out.append(0x80 | (j - i - 1))
        else:
            while j < n and values[j] == v and j - i < 8: j += 1
            out.append(((j - i - 1) << 4) | v)
        i = j
    return bytes(out)

FONT_PATH = "/System/Library/Fonts/STHeiti Medium.ttc"
if not os.path.exists(FONT_PATH):
    FONT_PATH = "/System/Library/Fonts/Hiragino Sans GB.ttc"
FACE_SPECS = [
    (0, 13), (1, 16), (2, 20), (3, 20), (4, 27), (5, 24), (7, 30)
]
pil_fonts = [ImageFont.truetype(FONT_PATH, px) for _, px in FACE_SPECS]

blob_defs = []
tab_entries = []
for cp in sorted(extra_cps):
    ch = chr(cp)
    g_arr = []
    b_arr = []
    for idx, (_, px) in enumerate(FACE_SPECS):
        f = pil_fonts[idx]
        bb = f.getbbox(ch)
        if bb is None:
            bb = (0, 0, px, px)
        w = max(1, min(px, bb[2] - bb[0]))
        h = max(1, min(px, bb[3] - bb[1]))
        im = Image.new("L", (w, h), 0)
        ImageDraw.Draw(im).text((-bb[0], -bb[1]), ch, font=f, fill=255)
        r = _rle([round(p * 15 / 255) for p in im.tobytes()])
        bname = f"g_ex_{cp:04x}_f{idx}"
        hex_b = ",".join(f"0x{b:02x}" for b in r)
        blob_defs.append(f"static const u8 {bname}[] = {{{hex_b}}};")
        by = max(0, min(px, bb[1]))
        bx = max(0, (px - w) // 2)
        g_arr.append(f"{{0,{bx},{by},{w},{h},{px * 16}}}")
        b_arr.append(bname)
    # 8 slots: F_XS, F_SM, F_MD, F_MDB, F_LG, F_ROW, F_XL(reuse LG), F_S9L
    g8 = [g_arr[0], g_arr[1], g_arr[2], g_arr[3], g_arr[4], g_arr[5], g_arr[4], g_arr[6]]
    b8 = [b_arr[0], b_arr[1], b_arr[2], b_arr[3], b_arr[4], b_arr[5], b_arr[4], b_arr[6]]
    blob_defs.append(f"static const glyph g_ex_{cp:04x}_g[8] = {{{','.join(g8)}}};")
    blob_defs.append(f"static const u8 *const g_ex_{cp:04x}_b[8] = {{{','.join(b8)}}};")
    tab_entries.append(f"    {{0x{cp:04x}u, g_ex_{cp:04x}_g, g_ex_{cp:04x}_b}}, /* RESIDENT_CP:0x{cp:04x} */")

extra_glyph = "extern const font F_XS, F_SM, F_MD, F_MDB, F_LG, F_ROW, F_XL, F_S9L;\n"
extra_glyph += "\n".join(blob_defs) + "\n"
extra_glyph += "static const struct { unsigned cp; const glyph *g; const u8 *const *b; } g_ex_tab[] = {\n"
extra_glyph += "\n".join(tab_entries) + "\n};\n"
extra_glyph += """static const glyph *gx9_extra_glyph(const font *f, unsigned cp, const u8 **blob)
{
    static const font *const F[8] = { &F_XS, &F_SM, &F_MD, &F_MDB, &F_LG, &F_ROW, &F_XL, &F_S9L };
    for (int k = 0; k < (int)(sizeof(g_ex_tab) / sizeof(g_ex_tab[0])); k++) {
        if (g_ex_tab[k].cp == cp) {
            for (int i = 0; i < 8; i++) {
                if (f->g == F[i]->g) { *blob = g_ex_tab[k].b[i]; return &g_ex_tab[k].g[i]; }
            }
            return 0;
        }
    }
    return 0;
}
"""
zh2en = {
    "关闭": "Off",
    "轻度": "Light",
    "电影": "Cinema",
    "无降噪": "No NR",
    "精细 95%": "Fine 95%",
    "极高 98%": "Super 98%",
    "标准": "Standard",
    "强": "Strong",
    "琥珀": "Amber",
    "青蓝": "Teal",
    "胶片绿": "Film Green",
    "暖红": "Warm Red",
    "冷蓝": "Cool Blue",
    "洋红": "Magenta",
    "富士负片": "Fuji Neg",
    "人像暖调": "Warm Portrait",
    "电影青橙": "Cinema Teal",
    "富士清透": "Fuji Clean",
    "暗调正片": "Dark Slide",
    "徕卡黑白": "Leica Mono",
    "自定义 1": "Custom 1",
    "自定义 2": "Custom 2",
    "按住 DISP.": "Hold DISP.",
    "按住 Fn1": "Hold Fn1",
    "对角线": "Diagonal",
    "两对角线": "Cross Diag.",
    "比例曲线 左上": "Golden TL",
    "比例曲线 右上": "Golden TR",
    "比例曲线 右下": "Golden BR",
    "比例曲线 左下": "Golden BL",
    "白色": "White",
    "黄色": "Yellow",
    "红色": "Red",
    "自动恢复上次": "Auto restore",
    "固定开机默认": "Fixed default",
    "高光色调": "Highlight tint",
    "3D LUT 高光与阴影分离色调": "3D LUT highlight and shadow split toning",
    "阴影色调": "Shadow tint",
    "色调强度": "Tint strength",
    "分离色调": "Split toning",
    "选择配方": "Select recipe",
    "一键打包加载胶片、颗粒、色调、分离色调与白平衡偏移": "Load film, grain, tone, split toning and WB shift in one tap",
    "保存至自定义 1": "Save to Custom 1",
    "将当前色彩、颗粒、色调与白平衡保存为自定义配方": "Save current look, grain, tone and WB as a custom recipe",
    "保存至自定义 2": "Save to Custom 2",
    "胶片配方": "Film recipes",
    "Cinelike D 平坦曲线": "Cinelike D flat curve",
    "未选胶片、LUT 与色调调节时，应用高动态范围平坦曲线": "Apply flat wide dynamic-range curve when no look, LUT or tone curve is active",
    "关": "Off",
    "Cinelike 电影曲线": "Cinelike curve",
    "Cinelike D (平坦高宽容)": "Cinelike D (Flat DR)",
    "Cinelike V (电影高反差)": "Cinelike V (Contrast)",
    "关闭胶片模拟与色调调节后生效": "Active when Film & Tone Tuner are Off",
    "解锁松下原厂隐藏 Cinelike D (平坦高宽容) 与 Cinelike V (电影高反差) 曲线": "Unlock factory hidden Cinelike D (flat high-DR) and Cinelike V (cinema contrast) curves",
    "高感颗粒减弱": "ISO grain atten.",
    "高 ISO 时自动降低颗粒强度，防止暗部噪点叠加": "Automatically reduce grain at high ISO to prevent muddy shadows",
    "有机画质": "Organic IQ",
    "降低数码降噪与白边，保留自然胶片画质": "Reduce digital sharpening halos and NR for a natural filmic look",
    "JPEG 画质": "JPEG quality",
    "提高静态照片 JPEG 编码质量，保留更多细节与颗粒": "Raise still JPEG encoding quality to preserve fine detail and grain",
    "原图对比": "Before / After",
    "拍摄时按住指定按键暂时关闭色彩与 LUT，松开立即恢复": "Hold assigned button while shooting to bypass colour & LUT; release to restore",
    "真 24.00p": "True 24.00p",
    "片门全开 (Open Gate)": "Open Gate (4:3)",
    "MP4 4K 30p 下开启 3328x2496 4:3 30p 片门全开录像（不与 4K 连拍同用）": "3328x2496 4:3 30p Open Gate in MP4 4K 30p (not with 4K Photo)",
    "相机录制质量设为 4K 24p 时，将 23.98p 切换为真 24.00p（不与片门全开同用）": "Switch 4K 24p from 23.98p to true 24.00p (not with Open Gate)",
    "V-Log 监看还原": "V-Log View Assist",
    "使用 V-Log L 时屏幕显示 709 还原预览，录制仍保持灰片": "Preview V-709 on screen while recording pure V-Log L",
    "构图辅助线": "Composition guides",
    "在取景画面叠加对角线或四向比例引导曲线": "Overlay diagonals or 4-way Golden Ratio curves on Live View",
    "静音快门闪框": "Shutter edge flash",
    "按下快门拍照时屏幕边缘轻闪，确认静音快门已触发": "Brief screen-edge flash on capture to confirm silent shutter release",
    "高光保护": "Highlight protect",
    "实时监测高光过曝并自动微降曝光补偿，保护高光细节": "Monitor highlight clipping and dynamically bias AE to protect highlights",
    "切换 NOVA 菜单界面语言（简体中文 / English）": "Switch NOVA menu language (Chinese / English)",
    "防误触锁屏": "Screen & key lock",
    "关闭菜单后锁定触屏与方向键（仅保留快门），长按菜单键解锁": "Lock touch & buttons after closing menu (shutter kept); hold MENU to unlock",
    "开机默认状态": "Boot default mode",
    "每次启动 NOVA 时自动恢复你保存的常用拍摄与色彩状态": "Restore your saved shooting and colour snapshot at every NOVA start",
    "保存当前为开机默认": "Save boot default",
    "恢复开机默认": "Restore boot default",
    "Open Gate 4:3 30p 已开启（MP4 4K 30p 生效）": "Open Gate 4:3 30p on (active in MP4 4K 30p)",
    "Open Gate 已关闭": "Open Gate off",
    "4K 真 24.00p 已开启": "4K true 24.00p on",
    "4K 真 24.00p 已关闭": "4K true 24.00p off",
    "4K 码率已更新": "4K bitrate updated",
    "已锁屏：长按菜单键解锁": "Locked: hold MENU to unlock",
    "原图对比中": "Comparing original",
    "胶片配方已关闭": "Film recipe off",
    "已加载胶片配方": "Film recipe loaded",
    "自定义配方为空，请先保存": "Custom slot empty: save first",
    "已保存自定义配方 1": "Saved Custom recipe 1",
    "已保存自定义配方 2": "Saved Custom recipe 2",
    "已保存为开机默认状态": "Saved as boot default",
    "尚未保存开机默认状态": "No boot default saved yet",
    "已恢复开机默认状态": "Boot default restored",
    "防误触锁屏已解除": "Screen lock released",
    "电池电量": "Battery",
    "电池电量显示": "Battery readout",
    "电量 %": "Percent (%)",
    "电量 % + 电压": "% + Voltage",
    "在取景画面右上角显示精确电池电量与实时电压": "Show exact battery percentage and live voltage at top-right of Live View",
    "实时读取机身电池 ADC 电压并按 2S 电池曲线换算剩余电量": "Live battery ADC voltage calibrated with a 2S Li-ion discharge curve",
    "黑白滤镜": "B&W colour filter",
    "黄滤镜": "Yellow",
    "橙滤镜": "Orange",
    "红滤镜": "Red",
    "绿滤镜": "Green",
    "用 3D LUT 模拟黑白胶片彩色滤镜（黄 / 橙 / 红 / 绿）": "Hardware 3D LUT B&W optical colour filters (Yellow / Orange / Red / Green)",
    "锁定色温": "Lock AWB",
    "锁定当前自动白平衡色温，防止连拍偏色": "Latch current AWB colour temperature to stop colour drift across bursts",
    "已锁定当前白平衡色温": "AWB colour temp locked",
    "已解除白平衡色温锁定": "AWB colour temp unlocked",
    "快捷浮窗": "Quick LUT card",
    "原厂隐藏平坦高宽容曲线": "Factory hidden flat high-DR cinema curve.",
    "原厂隐藏电影高反差曲线": "Factory hidden contrasty cinema curve.",
    "取景时长按 AF/AE LOCK 键打开半透明胶片与 LUT 快捷切换窗": "Hold AF/AE LOCK in Live View to open the smoked-glass quick Film/LUT switcher",
    "极简水平仪": "Clean level gauge",
    "去除原厂电子水平仪黑色背景框，仅保留水平线": "Remove black background boxes behind native level gauge, keeping clean lines",
    "直方图半高": "Compact histogram",
    "将原厂实时直方图高度缩减一半，减少画面遮挡": "Shrink native live histogram to half height to keep the viewfinder unobstructed",
    "配方": "Recipes",
    "胶卷": "Films",
    "实时 LUT": "Live LUT",
    "无 SD 卡 LUT": "No SD LUTs",
    "DISP/Fn1 切页  左右 强度  Fn2 退出": "DISP/Fn1 Tab  L/R Str  Fn2 Exit",
    "FHD 60p 码率": "FHD 60p bitrate",
    "相机 28M": "Camera 28M",
    "解锁 MP4 FHD 60p/50p 至 42M（流畅不掉帧，画质优于原厂 28M）": "Unlock MP4 FHD 60p/50p bitrate to 42M (smooth, zero dropped frames)",
}
zh2en.update({
    "数字 ND": "Digital ND",
    "固定帧数，请保持稳定": "Fixed frame count. Hold steady.",
    "ND 对齐": "ND alignment",
    "手持": "Handheld",
    "三脚架": "Tripod",
    "背景优先": "Background",
    "请保持稳定": "Hold steady",
    "A 档单拍 JPEG 或 SCN 17，数字为目标帧数": "A single JPEG or SCN 17. Number is the target frame count.",
})
zh2en.update({
    "USB 工程模式": "USB Service Mode",
    "未插线启用工程路由 (04DA:2370)；已连接时关闭将自动切换至原厂 PC 存储":
        "Arm 04DA:2370 while unplugged; turning off while connected switches to PC storage",
    "半按手抖提示": "Half-Press Shake HUD",
    "半按快门时在左黑边半透明竖条实时显示手抖强弱（纯只读，不触碰防抖与快门）":
        "Show translucent vertical shake meter in left pillarbox on half-press (read-only)",
    "柔和": "Relaxed",
    "灵敏": "Sensitive",
    "半按手抖提示：标准": "Shake HUD: Standard",
    "半按手抖提示：柔和": "Shake HUD: Relaxed",
    "半按手抖提示：灵敏": "Shake HUD: Sensitive",
    "半按手抖提示：关闭": "Shake HUD: Off",
    "波谷快门": "Gyro Valley Shutter",
    "半按合焦后全按保持，自动等待手抖波谷瞬间释放快门（最长 0.3 秒，提前松手取消）":
        "After half-press AF, hold full press to fire at hand-shake valley (<=0.3s; release cancels)",
    "智能慢门": "Smart Slow-SS",
    "常开 300ms": "Always 300ms",
    "短门控": "Short 120ms",
    "波谷快门：常开 (300ms)": "Valley Shutter: Always (300ms)",
    "波谷快门：智能慢门": "Valley Shutter: Smart Slow-SS",
    "波谷快门：短门控 (120ms)": "Valley Shutter: Short (120ms)",
    "波谷快门：关闭": "Valley Shutter: Off",
    "波谷快门不可用": "Valley Shutter unavailable",
    "未启用": "Off",
    "待插线(取景)": "Armed (Rec)",
    "启动请求中": "Starting",
    "本机已响应": "Device Responded",
    "机身工程响应": "Body Svc Active",
    "待拔线结束": "Unplug to End",
    "断开处理中": "Stopping",
    "切换存储中": "Switching to PC",
    "状态异常": "State Unknown",
    "普通USB占用": "Normal USB",
    "机身工程路由": "Body Route",
    "USB线已接入": "Cable Plugged",
    "正在切换至 PC 存储，请稍候": "Switching to PC storage; please wait",
    "取景态工程路由已就绪，退回取景后插线": "Live-view route armed; exit menu and plug USB",
    "已启用取景态工程路由，退回取景后插线": "Live-view service route armed; exit menu and plug USB",
    "当前已由机身工程态启用工程路由": "USB route already controlled by body service state",
    "请先安全断开当前 USB 连接": "Safely disconnect current USB first",
    "请先拔下 USB 线再启用": "Unplug USB cable before enabling",
    "请先拔下 USB 线并等待空闲": "Unplug USB cable and wait for idle",
    "机身工程态路由需断电重启退出": "Body service route requires power cycle to exit",
    "工程 USB 路由未启用": "Service USB route is already off",
    "已关闭临时工程 USB 路由": "Temporary service USB route disabled",
    "USB 线连接不稳定，请手动拔插 USB 线": "USB VBUS unstable; unplug and replug USB cable",
    "机身 USB 模式非 PC 存储，请先设为 PC": "Camera USB Mode is not PC Storage; set USB Mode to PC",
    "USB 工程通信忙碌，请稍候再试": "Engineering USB transfer busy; retry when idle",
    "相机或存储卡忙碌，请空闲后再试": "Camera or SD card busy; retry when idle",
    "工程会话状态变化，请手动拔插 USB 线": "Service USB state changed; unplug and replug cable",
    "正在断开工程模式并切换至 PC 存储...": "Stopping service USB; switching to PC storage...",
    "USB 线已拔出，已取消切换存储": "USB cable unplugged; canceled PC storage switch",
    "USB 状态异常变化，请手动拔插 USB 线": "Unexpected USB state change; unplug and replug cable",
    "断开工程会话超时，请手动拔插 USB 线": "Timed out stopping service USB; unplug and replug cable",
    "相机忙碌已取消切换，请手动拔插 USB 线": "Camera busy; canceled switch - unplug and replug cable",
    "进入 PC 存储超时，请手动拔插 USB 线": "Timed out entering PC storage; unplug and replug cable",
    "已取消存储切换；请拔线待空闲后再重置": "Storage switch canceled; unplug and wait for idle to reset",
    "USB 状态忙碌，请拔线等待空闲后再重置": "USB busy; unplug and wait for idle before resetting",
    "路由状态已外部变更，保留当前原厂值": "USB route changed externally; firmware value preserved",
    "USB 路由初值异常，已拒绝修改": "Unexpected USB route state; left untouched",
})
if os.environ.get("GX9_IS_TEST") == "1":
    zh2en["背景优先仅限 ND8 4:3 L"] = "Background requires ND8 4:3 L"
else:
    zh2en["背景优先 4:3 L"] = "Background requires 4:3 L"
def _fnv(b):
    h = 0x811c9dc5
    for c in b:
        h = ((h ^ c) * 0x01000193) & 0xffffffff
    return h
rows = sorted((_fnv(k.encode("utf-8")), v) for k, v in zh2en.items())
assert len({r[0] for r in rows}) == len(rows), "FNV-1a hash collision in gx9_zh2en!"
tbl_lines = ",\n".join(f'    {{0x{h:08x}u, "{v}"}}' for h, v in rows)
extra_glyph += f"""
static const struct {{ u32 h; const char *en; }} g_gx9_en[] = {{
{tbl_lines}
}};
static const char *gx9_tr_en(const char *s)
{{
    if (!s || !*s) return 0;
    u32 h = 0x811c9dc5u;
    for (const u8 *p = (const u8 *)s; *p; p++) h = (h ^ *p) * 0x01000193u;
    int lo = 0, hi = (int)(sizeof(g_gx9_en) / sizeof(g_gx9_en[0]));
    while (lo < hi) {{
        int m = (lo + hi) >> 1;
        if (g_gx9_en[m].h == h) return g_gx9_en[m].en;
        if (g_gx9_en[m].h < h) lo = m + 1; else hi = m;
    }}
    return 0;
}}
"""
s = s.replace("static int want_last = -1;", extra_glyph + "\nstatic int want_last = -1;", 1)
assert "if (w == CN_LANG) { if (!cn_active()) { real_forget(); cn_load(); } }\n    else { if (cn_active()) cn_unload(); real_i18n_init(); }" in s
s = s.replace(
    "if (w == CN_LANG) { if (!cn_active()) { real_forget(); cn_load(); } }\n    else { if (cn_active()) cn_unload(); real_i18n_init(); }",
    "if (!cn_active()) { real_forget(); cn_load(); }\n    if (w != CN_LANG) { int save = cfg.lang; cfg.lang = 1; real_i18n_init(); cfg.lang = save; }",
    1,
)
s = s.replace(
    "const char *tr(const char *en) { return cn_active() ? cn_tr(en) : real_tr(en); }",
    "const char *tr(const char *en) { if (cn_wanted() == CN_LANG && cn_active()) return cn_tr(en); const char *g = gx9_tr_en(en); return g ? g : real_tr(en); }",
    1,
)
s = s.replace(
    "    if (cn_active()) { const glyph *g = cn_glyph(f, cp, blob); if (g) return g; }",
    "    const glyph *eg = gx9_extra_glyph(f, cp, blob); if (eg) return eg;\n    if (cn_active()) { const glyph *g = cn_glyph(f, cp, blob); if (g) return g; }",
    1,
)
s = s.replace(
    "void i18n_init(void)\n{\n    if (cn_wanted() == CN_LANG) real_forget(); else real_i18n_init();\n    cn_init();\n}",
    "void i18n_init(void)\n{\n    real_forget();\n    cn_init();\n}",
    1,
)
s = s.replace(
    "int i18n_lang(void) { return cn_active() ? CN_LANG : real_i18n_lang(); }",
    "int i18n_lang(void) { return (cn_wanted() == CN_LANG && cn_active()) ? CN_LANG : 1; }",
    1,
)
s = s.replace(
    "u32 i18n_generation(void) { return cn_active() ? (cn_generation() | 0x40000000u) : real_i18n_generation(); }",
    "u32 i18n_generation(void) { return ((u32)(cn_wanted() == CN_LANG) << 29) | (cn_active() ? (cn_generation() | 0x40000000u) : real_i18n_generation()); }",
    1,
)
s = s.replace("feat_reset_all(); theme_changed(0);", "{ extern void gx9_ext_reset_all(void); feat_reset_all(); gx9_ext_reset_all(); } theme_changed(0);", 1)
open(sys.argv[2], "w").write(s)
PYEOF
    clang "${NFLAGS[@]}" -c "$OBJ/cn_hooks_gx9.c" -o "$obj" &
  elif [ "$base" = "gx9_plat" ]; then
    clang "${NFLAGS[@]}" -mfloat-abi=soft \
      -Dp_plain_shooting=real_p_plain_shooting \
      -Dp_file_write=real_p_file_write \
      -Dp_file_remove=real_p_file_remove \
      -c "$src" -o "$obj" &
  elif [ "$base" = "g9menu" ]; then
    clang "${NFLAGS[@]}" -mfloat-abi=soft -Dg9p_tick=real_g9p_tick -c "$src" -o "$obj" &
  elif [ "$base" = "gx9_usb_route_r3" ]; then
    clang "${NFLAGS[@]}" -mfloat-abi=soft -c "$src" -o "$obj" &
  else
    clang "${NFLAGS[@]}" -c "$src" -o "$obj" &
  fi
  OBJS+=("$obj")
done
wait

python3 "$HERE/nova/link_flat.py" 0x00800000 "$OUT/GX9LDR.BIN" "${OBJS[@]}" > "$OBJ/nova.map"
cat "$OBJ/nova.map"

# Soft-float Safety Gate: verify 0 VFP/NEON instructions across all compiled ARMv7 modules
python3 - <<'PYEOF' "$OBJ"
from pathlib import Path
import re, sys
obj_dir = Path(sys.argv[1])
s_files = sorted(obj_dir.glob("*.s"))
if len(s_files) < 21:
    sys.exit(f"FATAL: Expected >=21 assembly files in {obj_dir}, found {len(s_files)}")
for s_path in s_files:
    asm = s_path.read_text(encoding="utf-8", errors="ignore")
    hits = [ln.strip() for ln in asm.splitlines() if re.match(r"^\s+v[a-z0-9.]+\s", ln)]
    if hits:
        sys.exit(f"FATAL: VFP/NEON instruction leaked into {s_path.name}: {hits[:5]}")
print(f"  [Safety Gate] Verified 0 VFP/NEON instructions across all {len(s_files)} compiled modules")
PYEOF

# Safety gate: fail build if any GX80 V1.2 hardcoded function pointer leaks into GX9LDR.BIN
python3 -c '
import struct, sys
data = open(sys.argv[1], "rb").read()
banned = [
    (0x00341303, "GX80 mode_entry"), (0x0033c83b, "GX80 mode_rc"), (0x0033dca9, "GX80 mode_r12"),
    (0x002bd115, "GX80 UI redraw"),  (0x0036c135, "GX80 QL_SET"),  (0x002baf3b, "GX80 fs_get_volume"),
    (0x002baaeb, "GX80 fs_find"),    (0x002bac65, "GX80 fs_find_close"), (0x002da915, "GX80 fs_is_dir"),
    (0x00243c2f, "GX80 led_fn"),     (0x002b19bd, "GX80 drive_4kphoto"),
]
bad = [f"{n} (0x{a:08x})" for a, n in banned if data.count(struct.pack("<I", a)) or data.count(struct.pack("<I", a & ~1))]
if bad:
    sys.exit("FATAL: GX80 hardcoded function pointer leaked into GX9LDR.BIN: " + ", ".join(bad))
print("  [Safety Gate] Verified 0 GX80 hardcoded function pointers in GX9LDR.BIN")
' "$OUT/GX9LDR.BIN"

# Glyph Safety Gate: fail build if any injected CJK char is missing from NOVAZH.BIN (+ resident glyphs)
python3 - <<'PYEOF' "$OUT/NOVAZH.BIN" "$OBJ/cn_hooks_gx9.c" "$OBJ/pages_gx9.c" "$OBJ/feat_gx9.c" "$HERE/nova/gx9_plat.c" "$HERE/nova/gx9_float_card.inc" "$HERE/nova/gx9_osd_clean.inc" "$HERE/nova/gx9_nd_progress.inc" "$HERE/nova/gx9_steady_1a.inc" "$HERE/nova/gx9_usb_route_r3.c"
import codecs, re, struct, sys

zh = open(sys.argv[1], "rb").read()
ncp, cp_off = struct.unpack_from("<H", zh, 8)[0], struct.unpack_from("<I", zh, 24)[0]
cps = set(chr(c) for c in struct.unpack_from(f"<{ncp}H", zh, cp_off))
hooks_txt = open(sys.argv[2], encoding="utf-8", errors="ignore").read()
for m in re.finditer(r"RESIDENT_CP:0x([0-9a-fA-F]+)", hooks_txt):
    cps.add(chr(int(m.group(1), 16)))

missing = {}
for path in sys.argv[3:]:
    txt = open(path, encoding="utf-8", errors="ignore").read()
    for m in re.finditer(r'"((?:\\.|[^"\\])*)"', txt):
        raw = m.group(1)
        if "\\x" in raw:
            try:
                raw = codecs.escape_decode(raw.encode("latin1"))[0].decode("utf-8", errors="ignore")
            except Exception:
                continue
        for ch in raw:
            if ord(ch) >= 0x2E80 and ch not in cps:
                missing.setdefault(ch, path)

if missing:
    detail = ", ".join(f"{ch} (in {p})" for ch, p in sorted(missing.items()))
    sys.exit("FATAL: Missing CJK glyph(s) in NOVAZH.BIN: " + detail)
print("  [Glyph Safety Gate] Verified 100% CJK glyph coverage in NOVAZH.BIN")
PYEOF

python3 -B "$HERE/tools/check_gx9_nd.py"
python3 -B "$HERE/tools/check_gx9_nd_aperture.py"
python3 -B "$HERE/tools/check_gx9_nd_iris.py"
python3 -B "$HERE/tools/check_gx9_nd_frames.py"
python3 -B "$HERE/tools/check_gx9_nd_merge.py"
python3 -B "$HERE/tools/check_gx9_nd_audio.py"
python3 -B "$HERE/tools/check_gx9_nd_progress.py"
if [ "${GX9_ND_TEST:-0}" != 1 ] && [ "${GX9_IS_TEST:-0}" != 1 ]; then
  python3 -B "$HERE/tools/check_gx9_v102_steady_usb.py"
fi
if [ "${GX9_ND_TEST:-0}" = 1 ]; then
  if [ "${GX9_IS_TEST:-0}" = 1 ]; then
    python3 -B "$HERE/tools/check_gx9_is.py"
    echo "==> Local IS telemetry build: $OUT/GX9LDR.BIN"
    exit 0
  fi
  echo "==> Local digital ND build (A / SCN 17): $OUT/GX9LDR.BIN"
  exit 0
fi

echo "==> [4/5] Patching copy of GX9 V1.5 program.bin + NAND flash..."
python3 "$HERE/nova/patch_gx9_loader.py" \
  "$OUT/loader_stub.bin" \
  "$HERE/_build/gx9_full/program.bin" \
  "$HERE/_build/gx9_flash_full.bin" \
  "$OUT/program_nova.bin" \
  "$OUT/gx9_flash_nova.bin"

echo "==> [5/5] Creating NOVA SD card image with A:\\GX9LDR.BIN + A:\\NOVAZH.BIN + A:\\NOVALUTS.BIN..."
python3 "$HERE/nova/mk_nova_sdcard.py" \
  "$HERE/_build/gx9_sdcard.img" \
  "$OUT/gx9_sdcard_nova.img" \
  "$OUT/GX9LDR.BIN" \
  "$OUT/NOVAZH.BIN" \
  "$OUT/NOVALUTS.BIN" \
  "$@"

echo "==> Done! Ready to run REAL NOVA-CN on GX9 QEMU:"
echo "    $HERE/nova/run_nova.sh -display cocoa"
