#!/usr/bin/env python3
"""Isolated builder for GX9 NOVA 1.0.2A (Native Panasonic Stock-Menu Fusion Branch).

- Compiles 100% of C modules with -mfloat-abi=soft and enforces a hard 0-VFP/0-NEON
  assembly gate across every object file (preventing Cortex-A7 ThreadX FPEXC=0 traps).
- Strips obsolete graphics & legacy UI modules (3D physical film canister art can.c,
  84 Material icons_M, 10 unused legacy/S9 fonts & 75 S9 pictograms, old SC_HOME /
  s9menu / ui_iris card renderer).
- Outputs strictly to _build/gx9_natmenu_test/ without touching nova/gx9_plat.c,
  nova/build_nova.sh, nova-zh-cn/, _build/gx9_nova/*, or any protected release baseline.
"""
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "_build/gx9_natmenu_test"
OBJ_OUT = OUT / "obj"
BASE_NOVA = ROOT / "_build/gx9_nova"
BASE_OBJ = BASE_NOVA / "obj"
NOVA_DEV = ROOT / "nova-zh-cn/developer"

RELEASE_101_SHA256 = "62ce5e0c962e0a1bfdbc0d6055a25987bc794b7fd13fb5fd0cf1c9aabbe18a58"
RELEASE_102_SHA256 = "7e9212f4d804e3818f31b8ba505b262d8d6f47899e24aa9deb524194b21e32fd"


def verify_protected_baselines() -> None:
    rel101 = BASE_NOVA / "releases/1.0.1/GX9LDR.BIN"
    if rel101.exists():
        h = hashlib.sha256(rel101.read_bytes()).hexdigest()
        assert h == RELEASE_101_SHA256, f"Protected 1.0.1 hash mismatch: {h}"
    rel102 = BASE_NOVA / "releases/1.0.2/GX9LDR.BIN"
    if rel102.exists():
        h2 = hashlib.sha256(rel102.read_bytes()).hexdigest()
        assert h2 == RELEASE_102_SHA256, f"Protected 1.0.2 hash mismatch: {h2}"


def _fnv1a(text: str) -> int:
    h = 0x811C9DC5
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def make_cn_hooks_nat_source(inc_text: str) -> str:
    base_cnh = (BASE_OBJ / "cn_hooks_gx9.c").read_text(encoding="utf-8")
    zh = (BASE_NOVA / "NOVAZH.BIN").read_bytes()
    ncp = struct.unpack_from("<H", zh, 8)[0]
    cp_off = struct.unpack_from("<I", zh, 24)[0]
    novazh_cps = set(struct.unpack_from(f"<{ncp}H", zh, cp_off))
    existing_extra = {
        int(m.group(1), 16)
        for m in re.finditer(r"RESIDENT_CP:0x([0-9a-fA-F]{4})", base_cnh)
    }

    # Safety Gate: verify 100% CJK glyph coverage in existing NOVAZH.BIN / resident table
    missing = set()
    for m in re.finditer(r'"((?:\\.|[^"\\])*)"', inc_text):
        raw = m.group(1)
        if "\\x" in raw:
            raw = (
                raw.encode("latin1")
                .decode("unicode_escape")
                .encode("latin1")
                .decode("utf-8", errors="ignore")
            )
        for ch in raw:
            o = ord(ch)
            if o >= 0x2E80 and o not in novazh_cps and o not in existing_extra:
                missing.add(ch)
    assert not missing, f"Missing CJK glyphs in NOVAZH.BIN: {sorted(missing)}"

    # Register English translations for the 8 native 2nd-level categories & UI labels
    en_map = {
        int(m.group(1), 16): m.group(2)
        for m in re.finditer(r'\{0x([0-9a-fA-F]{8})u,\s*"((?:\\.|[^"\\])*)"\}', base_cnh)
    }
    zh2en = {
        "色彩与胶片": "Colour & Film",
        "影调与颗粒": "Tone & Grain",
        "视频与码率": "Video & Bitrate",
        "曝光与快门": "Exposure & Shutter",
        "取景辅助与显示": "Viewfinder & Display",
        "操作与系统": "Operation & System",
        "版本与机身信息": "Version & Body Info",
        "风格强度": "Strength",
        "USB 连接模式": "USB Mode",
        "原厂存储": "PC Storage",
        "工程模式": "Service USB",
        "智能慢门": "Smart Slow SS",
        "常开 300ms": "Always 300ms",
        "短门控": "Short 120ms",
        "柔和": "Relaxed",
        "原厂 100M": "Stock 100M",
        "原厂 28M": "Stock 28M",
        "保存当前至自定义 1": "Save to Custom 1",
        "保存当前至自定义 2": "Save to Custom 2",
        "无配方": "No recipe",
        "请先开启数字 ND": "Enable Sim ND first",
        "请先开启画幅框线": "Enable Frame guide first",
        "请先开启同频扫描": "Enable Synchro Scan first",
        "当前胶片无可选变体": "No variants for current film",
        "NOVA 固件": "NOVA Firmware",
        "机身固件": "Body Firmware",
        "快门次数": "Shutter Count",
        "电池状态": "Battery Status",
        "影调": "Tone",
        "已调": "Edited",
        "返回": "Back",
        "重置": "Reset",
        "DISP 切页  左右 调节  Fn2 退出": "DISP Tab  L/R/Dial Tune  Fn2 Exit",
        "左右 调节  SET 重置  Fn2 返回": "L/R/Dial Tune  SET Reset  Fn2 Back",
        "关": "OFF",
        "Cinelike 电影曲线": "Cinelike curve",
        "Cinelike D (平坦高宽容)": "Cinelike D (Flat DR)",
        "Cinelike V (电影高反差)": "Cinelike V (Contrast)",
        "关闭胶片模拟与色调调节后生效": "Active when Film & Tone Tuner are OFF",
    }
    for zh_s, en_s in zh2en.items():
        h = _fnv1a(zh_s)
        en_map.setdefault(h, en_s)

    new_en_block = "static const struct { u32 h; const char *en; } g_gx9_en[] = {\n" + ",\n".join(
        f'    {{0x{h:08x}u, "{en_s}"}}' for h, en_s in sorted(en_map.items())
    ) + "\n};"
    base_cnh, n_rep = re.subn(
        r"static const struct \{ u32 h; const char \*en; \} g_gx9_en\[\] = \{.*?\n\};",
        new_en_block,
        base_cnh,
        count=1,
        flags=re.S,
    )
    assert n_rep == 1
    return base_cnh


def make_feat_nat_source() -> str:
    s = (BASE_OBJ / "feat_gx9.c").read_text(encoding="utf-8")
    # Allow cfg.cinelike = 0 (OFF), 1 (Cinelike D Flat DR @ 0x044CB564), 2 (Cinelike V Contrast @ 0x044CB4BC)
    old_cl_cfg = "X(cinelike,0,1)"
    new_cl_cfg = "X(cinelike,0,2)"
    assert old_cl_cfg in s
    s = s.replace(old_cl_cfg, new_cl_cfg, 1)
    # Only Full-Shutter S2 (0x02, actual photo capture) writes to SD; Half-Shutter S1 (0x01)
    # is used to dismiss menus to Live View and never writes to SD, so don't block NOVA.CFG for 4s on S1!
    old_s12 = "if (nova_raw_keys() & 0x03) as_key_t = now ? now : 1;"
    new_s12 = "if (nova_raw_keys() & 0x02) as_key_t = now ? now : 1;"
    assert old_s12 in s
    s = s.replace(old_s12, new_s12, 1)
    # Persist Live LUT opacity (ui_lut_strength) in NOVA.CFG so independent Tab-2 / Live-LUT strength survives cold reboot!
    old_ex_it = "    X(film_wb, film_wb_on, 0, 1, 1) X(wb_ab, wb_shift_ab, -12, 12, 0) X(wb_gm, wb_shift_gm, -12, 12, 0)"
    new_ex_it = "    X(film_wb, film_wb_on, 0, 1, 1) X(wb_ab, wb_shift_ab, -12, 12, 0) X(wb_gm, wb_shift_gm, -12, 12, 0) X(lut_str, ui_lut_strength, 0, 100, 100)"
    assert old_ex_it in s
    s = s.replace("extern int og_uv; void og_uv_changed(void);", "extern int og_uv, ui_lut_strength; void og_uv_changed(void);", 1)
    s = s.replace(old_ex_it, new_ex_it, 1)
    # Do not run un-attenuated p->texture inside feat_ip_edit: gx9_ip_push_hook applies gx9_effective_grain_level(cfg.texture)
    # cleanly gated by gx9_organic_iq == 0 so ISO attenuation and Organic IQ sharpening scale are never sabotaged!
    old_ft_tex = "    if (p->texture) mg_grain_edit(image, type, p->texture);"
    assert old_ft_tex in s
    s = s.replace(old_ft_tex, "    /* p->texture handled by gx9_ip_push_hook with ISO attenuation & Organic IQ guard */", 1)
    hook = "\nvoid gx9_feat_arm_autosave(void) { as_force = 1; as_change_t = 0; }\n"
    return s + hook


def make_pages_nat_source() -> str:
    s = (BASE_OBJ / "pages_gx9.c").read_text(encoding="utf-8")
    old_v = '#define NOVA_VERSION "GX9 V1.0.2"'
    new_v = '#define NOVA_VERSION "GX9 V1.0.2A"'
    assert old_v in s
    s = s.replace(old_v, new_v, 1)

    # Strip dead legacy right-panel card preview renderers (curve_panel / mixer_panel)
    s, n_cp = re.subn(
        r"static void curve_panel\(const page \*p, int sel, int x, int y, int w, int h\)\n\{.*?\n\}",
        "static void curve_panel(const page *p, int sel, int x, int y, int w, int h) { (void)p;(void)sel;(void)x;(void)y;(void)w;(void)h;(void)wrap; }",
        s,
        count=1,
        flags=re.S,
    )
    assert n_cp == 1

    s, n_mp = re.subn(
        r"static void mixer_panel\(const page \*p, int sel, int x, int y, int w, int h\)\n\{.*?\n\}",
        "static void mixer_panel(const page *p, int sel, int x, int y, int w, int h) { (void)p;(void)sel;(void)x;(void)y;(void)w;(void)h;(void)BANDCOL; }",
        s,
        count=1,
        flags=re.S,
    )
    assert n_mp == 1

    # Mutual exclusion between Film Sim (Look), Live LUT, and Film Recipe (gx9_recipe_idx)
    old_picks = """static const char *inf_look_on(item *it) { return cfg.look == it->min ? "Active" : ""; }
static const char *inf_lut_on(item *it) { return cfg.lut == it->min ? "Active" : ""; }
static void pick_look(item *it) { int next = (cfg.look == it->min) ? 0 : it->min; feat_film_loading(); cfg.look = next; feat_apply_look(); menu_toast(cfg.look ? look_get(cfg.look)->name : "Look off", 1200); }
static void pick_lut(item *it) { feat_lut_select(cfg.lut == it->min ? 0 : it->min); menu_toast(cfg.lut ? lut_name[cfg.lut - 1] : (it->min ? "Could not load LUT" : "LUT off"), 1200); }"""
    new_picks = """extern int gx9_recipe_idx;
extern void gx9_on_lut_selected(void);
static const char *inf_look_on(item *it) { return (!gx9_recipe_idx && cfg.look == it->min) ? "Active" : ""; }
static const char *inf_lut_on(item *it) { return (!gx9_recipe_idx && cfg.lut == it->min) ? "Active" : ""; }
static void pick_look(item *it) { int next = (!gx9_recipe_idx && cfg.look == it->min) ? 0 : it->min; if (next > 0 && cfg.lut > 0) feat_lut_select(0); feat_film_loading(); cfg.look = next; feat_apply_look(); menu_toast(cfg.look ? look_get(cfg.look)->name : "Look off", 1200); }
static void pick_lut(item *it) { int next = (!gx9_recipe_idx && cfg.lut == it->min) ? 0 : it->min; if (gx9_recipe_idx != 0) gx9_on_lut_selected(); if (next > 0 && cfg.look > 0) { cfg.look = 0; feat_apply_look(); } feat_lut_select(next); menu_toast(cfg.lut ? lut_name[cfg.lut - 1] : (it->min ? "Could not load LUT" : "LUT off"), 1200); }"""
    assert old_picks in s
    s = s.replace(old_picks, new_picks, 1)

    old_offs = """static void look_off(item *it) { (void)it; feat_film_loading(); cfg.look = 0; feat_apply_look(); menu_toast("Look off", 1000); }
static void lut_off(item *it) { (void)it; feat_lut_select(0); menu_toast("LUT off", 1000); }"""
    new_offs = """static void look_off(item *it) { (void)it; feat_film_loading(); cfg.look = 0; feat_apply_look(); menu_toast("Look off", 1000); }
static void lut_off(item *it) { (void)it; if (gx9_recipe_idx != 0 && cfg.lut != 0) gx9_on_lut_selected(); feat_lut_select(0); menu_toast("LUT off", 1000); }"""
    assert old_offs in s
    s = s.replace(old_offs, new_offs, 1)

    # Sync Live LUT opacity (ui_lut_strength) whenever "Strength" (look_changed) is adjusted
    old_lchg = "static void look_changed(item *it) { (void)it; feat_apply_look(); }"
    new_lchg = "static void look_changed(item *it) { extern int ui_lut_strength; (void)it; ui_lut_strength = cfg.look_strength; feat_apply_look(); }"
    assert old_lchg in s
    s = s.replace(old_lchg, new_lchg, 1)

    # 1. Flatten pg_gx9_recipe: list all recipes directly (0=OFF without right-side ON, 1..8=ON when active) + Save Custom 1/2
    old_recipe = """static item it_gx9_recipe[] = {
 {"选择配方", IT_CHOICE, FL_NEW, IC_FILTER_VINTAGE, &gx9_recipe_idx, GX9_RECIPES, N(GX9_RECIPES), 0,0,0,0, gx9_recipe_ui_changed, 0, "一键打包加载胶片、颗粒、色调、分离色调与白平衡偏移", 0},
 {"保存至自定义 1", IT_ACTION, FL_NEW, IC_SAVE, 0, 0,0, 0,0,0,0, gx9_recipe_save1, 0, "将当前色彩、颗粒、色调与白平衡保存为自定义配方", 0},
 {"保存至自定义 2", IT_ACTION, FL_NEW, IC_SAVE, 0, 0,0, 0,0,0,0, gx9_recipe_save2, 0, "将当前色彩、颗粒、色调与白平衡保存为自定义配方", 0},
};"""
    new_recipe = """static const char *inf_gx9_rec_row(item *it) { return (it->min > 0 && gx9_recipe_idx == it->min) ? "Active" : ""; }
static void gx9_pick_rec_row(item *it) { gx9_recipe_idx = it->min; gx9_recipe_apply(); }
static item it_gx9_recipe[] = {
 {"无配方", IT_ACTION, FL_NEW, IC_RADIO_BUTTON_UNCHECKED, 0, 0,0, 0,0,0,0, gx9_pick_rec_row, 0, "关闭胶片配方", 0},
 {"富士负片", IT_ACTION, FL_NEW, IC_FILTER_VINTAGE, 0, 0,0, 1,0,0,0, gx9_pick_rec_row, 0, "一键加载胶片配方", inf_gx9_rec_row},
 {"人像暖调", IT_ACTION, FL_NEW, IC_FILTER_VINTAGE, 0, 0,0, 2,0,0,0, gx9_pick_rec_row, 0, "一键加载胶片配方", inf_gx9_rec_row},
 {"电影青橙", IT_ACTION, FL_NEW, IC_FILTER_VINTAGE, 0, 0,0, 3,0,0,0, gx9_pick_rec_row, 0, "一键加载胶片配方", inf_gx9_rec_row},
 {"富士清透", IT_ACTION, FL_NEW, IC_FILTER_VINTAGE, 0, 0,0, 4,0,0,0, gx9_pick_rec_row, 0, "一键加载胶片配方", inf_gx9_rec_row},
 {"暗调正片", IT_ACTION, FL_NEW, IC_FILTER_VINTAGE, 0, 0,0, 5,0,0,0, gx9_pick_rec_row, 0, "一键加载胶片配方", inf_gx9_rec_row},
 {"徕卡黑白", IT_ACTION, FL_NEW, IC_FILTER_VINTAGE, 0, 0,0, 6,0,0,0, gx9_pick_rec_row, 0, "一键加载胶片配方", inf_gx9_rec_row},
 {"自定义 1", IT_ACTION, FL_NEW, IC_STAR, 0, 0,0, 7,0,0,0, gx9_pick_rec_row, 0, "一键加载自定义配方 1", inf_gx9_rec_row},
 {"自定义 2", IT_ACTION, FL_NEW, IC_STAR, 0, 0,0, 8,0,0,0, gx9_pick_rec_row, 0, "一键加载自定义配方 2", inf_gx9_rec_row},
 {"保存当前至自定义 1", IT_ACTION, FL_NEW, IC_SAVE, 0, 0,0, 0,0,0,0, gx9_recipe_save1, 0, "将当前色彩、颗粒、色调与白平衡保存为自定义配方 1", 0},
 {"保存当前至自定义 2", IT_ACTION, FL_NEW, IC_SAVE, 0, 0,0, 0,0,0,0, gx9_recipe_save2, 0, "将当前色彩、颗粒、色调与白平衡保存为自定义配方 2", 0},
};"""
    assert old_recipe in s
    s = s.replace(old_recipe, new_recipe, 1)

    # 1b. Upgrade "Cinelike D 平坦曲线" IT_TOGGLE -> 3-way IT_CHOICE unlocking BOTH hidden GX9 ROM cinema curves:
    #     0 = 关 (OFF), 1 = Cinelike D (平坦高宽容 @ 0x044CB564), 2 = Cinelike V (电影高反差 @ 0x044CB4BC)
    old_cined_row = ' {"Cinelike D 平坦曲线", IT_TOGGLE, FL_EXP, IC_SHOW_CHART, &cfg.cinelike, 0,0, 0,0,0,0, look_changed, 0, "未选胶片、LUT 与色调调节时，应用高动态范围平坦曲线", 0},'
    new_cined_hdr = """static const char *const GX9_CINELIKE_MODES[] = {
    "关",
    "Cinelike D (平坦高宽容)",
    "Cinelike V (电影高反差)"
};
static const char *inf_gx9_cinelike(item *it)
{
    (void)it;
    if (cfg.cinelike == 1) return "Cinelike D";
    if (cfg.cinelike == 2) return "Cinelike V";
    return "OFF";
}
static void gx9_cinelike_changed(item *it)
{
    look_changed(it);
    if (cfg.cinelike > 0 && (cfg.look > 0 || tone_active())) {
        menu_toast(tr("关闭胶片模拟与色调调节后生效"), 1800);
    }
}
static item it_looks[] = {"""
    assert "static item it_looks[] = {" in s and old_cined_row in s
    s = s.replace("static item it_looks[] = {", new_cined_hdr, 1)
    new_cined_row = ' {"Cinelike 电影曲线", IT_CHOICE, FL_EXP, IC_SHOW_CHART, &cfg.cinelike, GX9_CINELIKE_MODES, 3, 0,0,0,0, gx9_cinelike_changed, 0, "解锁松下原厂隐藏 Cinelike D (平坦高宽容) 与 Cinelike V (电影高反差) 曲线", inf_gx9_cinelike},'
    s = s.replace(old_cined_row, new_cined_row, 1)

    # 2. Shorten stock bitrate labels for crisp native right-column display & strip legacy "Peek (DISP.)" text
    s = s.replace(". Peek (DISP.) to tune live", "", 1)
    s = s.replace("Peek (DISP.) and turn the dial to tune it while watching the picture", "0.1 Hz steps", 1)
    s = s.replace('{"Camera (100)", "125 Mbps", "150 Mbps", "200 Mbps"}', '{"原厂 100M", "125M", "150M", "200M"}', 1)
    s = s.replace('{"相机 28M", "42M"}', '{"原厂 28M", "42M"}', 1)

    # 3. Convert USB 工程模式, 半按手抖提示, 波谷快门 from blind-cycle IT_ACTION into native Panasonic IT_CHOICE popups!
    old_tools_blk = """static void gx9_usb_route_act(item *it) { (void)it; gx9_usb_route_toggle(); }
static const char *inf_gx9_usb_route(item *it) { (void)it; return gx9_usb_route_status_text(); }
static void gx9_steady_1a_act(item *it) { (void)it; gx9_steady_1a_cycle(); }
static const char *inf_gx9_steady_1a(item *it) { (void)it; return gx9_steady_1a_info(); }
static void gx9_steady_1b_act(item *it) { (void)it; gx9_steady_1b_cycle(); }
static const char *inf_gx9_steady_1b(item *it) { (void)it; return gx9_steady_1b_info(); }
static item it_tools[] = {
 {"USB 工程模式", IT_ACTION, FL_NEW, IC_USB, 0, 0,0, 0,0,0,0, gx9_usb_route_act, 0, "未插线启用工程路由 (04DA:2370)；已连接时关闭将自动切换至原厂 PC 存储", inf_gx9_usb_route},
 {"半按手抖提示", IT_ACTION, FL_NEW, IC_VISIBILITY, 0, 0,0, 0,0,0,0, gx9_steady_1a_act, 0, "半按快门时在左黑边半透明竖条实时显示手抖强弱（纯只读，不触碰防抖与快门）", inf_gx9_steady_1a},
 {"波谷快门", IT_ACTION, FL_NEW, IC_SHUTTER_SPEED, 0, 0,0, 0,0,0,0, gx9_steady_1b_act, 0, "半按合焦后全按保持，自动等待手抖波谷瞬间释放快门（最长 0.3 秒，提前松手取消）", inf_gx9_steady_1b},"""
    new_tools_blk = """extern volatile int gx9_steady_1a_mode;
extern volatile int gx9_steady_1b_mode;
extern int gx9_usb_route_is_armed(void);
extern int gx9_usb_route_enable(int show_toast);
extern int gx9_usb_route_disable(int show_toast);
int gx9_ui_usb_mode = 0;
int gx9_ui_st1a_mode = 1;
int gx9_ui_st1b_sel = 1; /* 0=OFF, 1=智能慢门(mode 2), 2=常开 300ms(mode 1), 3=短门控(mode 3) */
static const char *const GX9_USB_MODES[] = {"原厂存储", "工程模式"};
static const char *const GX9_ST1A_MODES[] = {"OFF", "标准", "灵敏", "柔和"};
static const char *const GX9_ST1B_MODES[] = {"OFF", "智能慢门", "常开 300ms", "短门控"};
void gx9_sync_ui_modes_from_hw(void)
{
    gx9_ui_usb_mode = gx9_usb_route_is_armed() ? 1 : 0;
    int m1a = gx9_steady_1a_mode;
    gx9_ui_st1a_mode = (m1a >= 0 && m1a <= 3) ? m1a : 1;
    int m1b = gx9_steady_1b_mode;
    gx9_ui_st1b_sel = (m1b == 2) ? 1 : (m1b == 1) ? 2 : (m1b == 3) ? 3 : 0;
}
static void gx9_usb_choice_changed(item *it)
{
    (void)it;
    if (gx9_ui_usb_mode) gx9_usb_route_enable(1);
    else gx9_usb_route_disable(1);
    gx9_ui_usb_mode = gx9_usb_route_is_armed() ? 1 : 0;
}
static void gx9_st1a_choice_changed(item *it)
{
    (void)it;
    int want = (gx9_ui_st1a_mode >= 0 && gx9_ui_st1a_mode <= 3) ? gx9_ui_st1a_mode : 0;
    for (int k = 0; k < 4 && gx9_steady_1a_mode != want; k++) gx9_steady_1a_cycle();
    gx9_sync_ui_modes_from_hw();
}
static void gx9_st1b_choice_changed(item *it)
{
    (void)it;
    static const int sel2mode[4] = { 0, 2, 1, 3 };
    int want = sel2mode[(gx9_ui_st1b_sel >= 0 && gx9_ui_st1b_sel <= 3) ? gx9_ui_st1b_sel : 0];
    for (int k = 0; k < 4 && gx9_steady_1b_mode != want; k++) gx9_steady_1b_cycle();
    gx9_sync_ui_modes_from_hw();
}
static item it_tools[] = {
 {"USB 连接模式", IT_CHOICE, FL_NEW, IC_USB, &gx9_ui_usb_mode, GX9_USB_MODES, 2, 0,0,0,0, gx9_usb_choice_changed, 0, "未插线启用工程路由 (04DA:2370)；已连接时关闭将自动切换至原厂 PC 存储", 0},
 {"半按手抖提示", IT_CHOICE, FL_NEW, IC_VISIBILITY, &gx9_ui_st1a_mode, GX9_ST1A_MODES, 4, 0,0,0,0, gx9_st1a_choice_changed, 0, "半按快门时在左黑边半透明竖条实时显示手抖强弱", 0},
 {"波谷快门", IT_CHOICE, FL_NEW, IC_SHUTTER_SPEED, &gx9_ui_st1b_sel, GX9_ST1B_MODES, 4, 0,0,0,0, gx9_st1b_choice_changed, 0, "半按合焦后全按保持，自动等待手抖波谷瞬间释放快门", 0},"""
    assert old_tools_blk in s
    s = s.replace(old_tools_blk, new_tools_blk, 1)
    return s


def make_slim_assets_source() -> str:
    """Prune ~197 KB of unused legacy fonts, 84 Material icons_M, and unused S9 pictograms.

    Retains ONLY:
      - F_XS, F_SM, F_MD, F_MDB (+ aliases F_SMALL, F_BODY, F_BOLD) for Live-View HUD chips
        and quick floating card (bytes 0..35164 of asset_blob instead of 134,272 B!).
      - The 9 active vector icons (S9T_NOVA in F_S9IT + 8 category icons in F_S9IS) repacked
        into a tiny ~3.0 KB asset_blob_s9 (instead of 100,668 B!).
    """
    lines = (NOVA_DEV / "src/assets.c").read_text(encoding="utf-8").splitlines()
    # Lines 1..30 define F_XS, F_SM, F_MD, F_MDB (0-indexed: lines[0:30])
    head_defs = "\n".join(lines[0:30])

    # Parse full asset_blob (lines 86..119) and slice first 35165 bytes (exact end of F_MDB)
    blob_text = "".join(lines[85:119])
    m_b = re.search(r"\{([0-9,\s]+)\}", blob_text)
    assert m_b
    full_blob = [int(x) for x in m_b.group(1).split(",") if x.strip()]
    assert len(full_blob) == 134272
    slim_blob = full_blob[:35165]

    # Parse full asset_blob_s9 (lines 120..138) and repack ONLY the 9 active icons
    s9_text = "".join(lines[119:138])
    m_s9 = re.search(r"\{([0-9,\s]+)\}", s9_text)
    assert m_s9
    full_s9 = [int(x) for x in m_s9.group(1).split(",") if x.strip()]

    def parse_glyphs(line_s: str):
        m = re.search(r"=\{\{(.*)\}\};", line_s)
        assert m
        out = []
        for item in m.group(1).split("},{"):
            vals = [int(v) for v in item.split(",")]
            out.append(vals)  # [off, bx, by, w, h, adv16]
        return out

    s9it_g = parse_glyphs(lines[76])  # 7 glyphs; S9T_NOVA = index 6
    s9is_g = parse_glyphs(lines[79])  # 33 glyphs
    s9ib_g = parse_glyphs(lines[82])  # 1 glyph (gives end offset of s9is_g[32])

    # S9T_NOVA is index 6 (end offset = s9is_g[0][0])
    it_keep = {6: (s9it_g[6][0], s9is_g[0][0])}
    # Active S9S category icons: S9S_IQ=0, S9S_PB_INFO=23, S9S_N_FILM=26, S9S_N_VIDEO=28,
    # S9S_N_EXPO=29, S9S_N_OVERLAY=30, S9S_N_INTERFACE=31, S9S_N_TOOLS=32
    active_s9s = [0, 23, 26, 28, 29, 30, 31, 32]
    is_keep = {}
    for idx in active_s9s:
        start = s9is_g[idx][0]
        end = s9is_g[idx + 1][0] if idx + 1 < len(s9is_g) else s9ib_g[0][0]
        is_keep[idx] = (start, end)

    slim_s9 = []
    new_s9it = []
    for i, g in enumerate(s9it_g):
        if i in it_keep:
            st, en = it_keep[i]
            noff = len(slim_s9)
            slim_s9.extend(full_s9[st:en])
            new_s9it.append([noff, g[1], g[2], g[3], g[4], g[5]])
        else:
            new_s9it.append([0, 0, 0, 0, 0, 0])

    new_s9is = []
    for i, g in enumerate(s9is_g):
        if i in is_keep:
            st, en = is_keep[i]
            noff = len(slim_s9)
            slim_s9.extend(full_s9[st:en])
            new_s9is.append([noff, g[1], g[2], g[3], g[4], g[5]])
        else:
            new_s9is.append([0, 0, 0, 0, 0, 0])

    def fmt_bytes(arr):
        rows = []
        for i in range(0, len(arr), 24):
            rows.append("    " + ",".join(str(v) for v in arr[i:i + 24]))
        return ",\n".join(rows)

    def fmt_g_arr(name, garr):
        body = ",".join("{" + ",".join(str(x) for x in g) + "}" for g in garr)
        return f"static const glyph {name}[]={{{body}}};"

    out = [
        "/* Auto-slimmed GX9 1.0.2A asset pack (~197 KB unused legacy icons & fonts stripped) */",
        head_defs,
        "const font F_SMALL={F_SM_g,F_SM_cp,139,20,16,F_SM_k,F_SM_ks,F_SM_cc,F_SM_cm,165};",
        "const font F_BODY={F_MD_g,F_MD_cp,139,24,20,F_MD_k,F_MD_ks,F_MD_cc,F_MD_cm,165};",
        "const font F_BOLD={F_MDB_g,F_MDB_cp,139,24,20,F_MDB_k,F_MDB_ks,F_MDB_cc,F_MDB_cm,165};",
        "/* Distinct empty font descriptors for CN pointer-index identity (0 B glyph data) */",
        "const font F_LG={0,0,0,33,27,0,0,0,0,0};",
        "const font F_ROW={0,0,0,29,24,0,0,0,0,0};",
        "const font F_XL={0,0,0,60,50,0,0,0,0,0};",
        "const font F_S9L={0,0,0,42,33,0,0,0,0,0};",
        fmt_g_arr("F_S9IT_g", new_s9it),
        lines[77],
        lines[78],
        fmt_g_arr("F_S9IS_g", new_s9is),
        lines[80],
        lines[81],
        f"const unsigned char asset_blob[{len(slim_blob)}]={{\n{fmt_bytes(slim_blob)}\n}};",
        f"const unsigned char asset_blob_s9[{len(slim_s9)}]={{\n{fmt_bytes(slim_s9)}\n}};",
        "",
    ]
    return "\n".join(out)


def make_ui_stubs_source() -> str:
    """Replaces retired menu.o (102 KB) + ui.o (20 KB) + can.o (40 KB 3D canister art)."""
    return """/* Lightweight stubs replacing retired legacy NOVA card UI, S9 UI, and 3D film canister art */
#include "menu.h"
#include "feat.h"
#include "i18n.h"

extern int  gx9_natmenu_is_open(void);
extern void gx9_natmenu_close(int handback_stock, u32 swallow_keys);
extern void gx9_natmenu_toast(const char *msg, u32 ms);

theme T = {
    RGBA(16, 16, 19, 246), RGB(24, 24, 28), RGB(30, 30, 35), RGB(48, 48, 56),
    RGB(242, 242, 245), RGB(150, 150, 160), RGB(255, 196, 0), RGB(20, 16, 0),
    RGB(255, 122, 69), RGB(95, 211, 141), RGB(58, 58, 66)
};

int ui_lut_strength = 100;
int menu_touch_on = 1;

static const page *const *g_reg_tabs = 0;
static int g_reg_ntabs = 0;

int fmt_int(char *d, int v)
{
    char t[12];
    int n = 0, neg = v < 0;
    u32 u = neg ? (u32)(-(v + 1)) + 1u : (u32)v;
    do {
        t[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u);
    int k = 0;
    if (neg) d[k++] = '-';
    while (n) d[k++] = t[--n];
    d[k] = 0;
    return k;
}

char *s_cat(char *d, const char *s)
{
    if (!s) return d;
    while (*d) d++;
    while ((*d = *s++)) d++;
    return d;
}

void menu_init(const page *const *tabs, int ntabs)
{
    g_reg_tabs = tabs;
    g_reg_ntabs = ntabs;
}

const page *const *menu_pages(int *n)
{
    if (n) *n = g_reg_ntabs;
    return g_reg_tabs;
}

int  menu_is_open(void) { return 0; }
int  menu_animating(void) { return 0; }
void menu_open(void) {}
void menu_close(void)
{
    if (gx9_natmenu_is_open()) {
        gx9_natmenu_close(0, 0u);
    }
}
void menu_tick(u32 now) { (void)now; }
void menu_draw(void) {}
void menu_key(u32 pressed, u32 held) { (void)pressed; (void)held; }
void menu_touch(int x, int y, int ev) { (void)x; (void)y; (void)ev; }
void menu_delegate(int what, const page *pg, void (*ret)(int)) { (void)what; (void)pg; (void)ret; }
void menu_toast(const char *msg, u32 ms)
{
    if (!msg || !*msg) return;
    if (gx9_natmenu_is_open()) {
        gx9_natmenu_toast(msg, ms);
    } else {
        feat_note(msg, ms ? (int)ms : 1800);
    }
}
void can_lease(int on) { (void)on; }
"""


def make_plat_nat_source() -> str:
    s = (ROOT / "nova/gx9_plat.c").read_text(encoding="utf-8")

    # Keep full 48-row g_band_buf[SCR_W * 48] intact because gx9_float_card.inc
    # (AF/AE LOCK quick floating card) renders 286x48 bands directly into g_band_buf!

    # Ensure p_file_read / p_file_write flush Cortex-A7 L1/L2 D-cache around TMIO-SD DMA
    old_fread = """    int rc = FS_READ(fd, dst, sz, &nread, 0u, 0u);
    FS_CLOSE(fd, 0u);"""
    new_fread = """    extern void dcache_clean_inval_range_pub(uint32_t start, uint32_t size);
    dcache_clean_inval_range_pub((uint32_t)(uintptr_t)dst, sz);
    int rc = FS_READ(fd, dst, sz, &nread, 0u, 0u);
    dcache_clean_inval_range_pub((uint32_t)(uintptr_t)dst, sz);
    FS_CLOSE(fd, 0u);"""
    assert old_fread in s
    s = s.replace(old_fread, new_fread, 1)

    old_fwrite = """    int rc = FS_WRITE(fd, src, len, &nw, 0u, 0u);
    FS_CLOSE(fd, 0u);"""
    new_fwrite = """    extern void dcache_clean_inval_range_pub(uint32_t start, uint32_t size);
    dcache_clean_inval_range_pub((uint32_t)(uintptr_t)src, len);
    int rc = FS_WRITE(fd, src, len, &nw, 0u, 0u);
    FS_CLOSE(fd, 0u);"""
    assert old_fwrite in s
    s = s.replace(old_fwrite, new_fwrite, 1)

    old_dc = "static void dcache_clean_inval_range(uint32_t start, uint32_t size)\n{"
    new_dc = """static void dcache_clean_inval_range(uint32_t start, uint32_t size);
void dcache_clean_inval_range_pub(uint32_t start, uint32_t size) { dcache_clean_inval_range(start, size); }
static void dcache_clean_inval_range(uint32_t start, uint32_t size)
{"""
    assert old_dc in s
    s = s.replace(old_dc, new_dc, 1)

    # Ensure ALL gx9_ext_save() callers (gx9_ext_changed, gx9_steady_1a/1b_cycle, gx9_nd_select,
    # gx9_recipe_apply, gx9_awb_lock_changed) defer SD writes until idle Live View when any menu is open
    old_ext_save = """static void gx9_ext_save(void)
{
    gx9_ext_cfg_t c;
    gx9_ext_fill_struct(&c);
    p_file_write("A:\\\\GX9EXT.CFG", &c, sizeof(c));
}"""
    new_ext_save = """void gx9_natmenu_defer_ext_save(void);
int gx9_float_is_open(void);
static void gx9_ext_save_now(void)
{
    gx9_ext_cfg_t c;
    gx9_ext_fill_struct(&c);
    p_file_write("A:\\\\GX9EXT.CFG", &c, sizeof(c));
}
static void gx9_ext_save(void)
{
    if (gx9_natmenu_is_open() || gx9_float_is_open() || !real_p_plain_shooting()) {
        gx9_natmenu_defer_ext_save();
        return;
    }
    gx9_ext_save_now();
}"""
    assert old_ext_save in s
    s = s.replace(old_ext_save, new_ext_save, 1)

    # Ensure gx9_ext_reset_all also resets GX9NM.CFG cursor state and Floating Card state
    old_rst = "void gx9_ext_reset_all(void)\n{"
    new_rst = """void gx9_natmenu_on_reset(void);
void gx9_float_on_reset(void);
void gx9_ext_reset_all(void)
{
    gx9_natmenu_on_reset();
    gx9_float_on_reset();"""
    assert old_rst in s
    s = s.replace(old_rst, new_rst, 1)

    # Preserve manual Tab-3 (影调) adjustments (Split Toning / B&W Filter / Tone Tuner / Colour Mixer)
    # when browsing standalone Films or LUTs; ONLY clear bundled overrides when exiting an active Recipe!
    old_rcp_ovr = "    if (gx9_recipe_idx != 0 || gx9_bw_filter != 0 || gx9_split_hi != 0 || gx9_split_sh != 0) {"
    new_rcp_ovr = "    if (gx9_recipe_idx != 0) {"
    assert old_rcp_ovr in s
    s = s.replace(old_rcp_ovr, new_rcp_ovr, 1)

    # Calibrate QEMU ISP mailbox Hue range: -24..+24 UI slider -> -60..+60 deg HSV shift (2.5 deg/step)
    old_mb_hue = """        int h = ch[i]; if (h < -30) h = -30; if (h > 30) h = 30;
        mb->mix_sat[i] = (int8_t)s;
        mb->mix_hue[i] = (int8_t)h;"""
    new_mb_hue = """        int h = ch[i]; if (h < -24) h = -24; if (h > 24) h = 24;
        mb->mix_sat[i] = (int8_t)s;
        mb->mix_hue[i] = (int8_t)((h * 5) / 2); /* -24..+24 -> -60..+60 deg full neighbor-band shift */"""
    assert old_mb_hue in s
    s = s.replace(old_mb_hue, new_mb_hue, 1)

    # Fix real-HW SMP 3D LUT race & upgrade 8-Band Colour Mixer (Saturation + Hue) to exact pure-integer
    # HSV smooth interpolation ({0,30,60,120,180,240,275,320} deg, +-60 deg full range, full Y+Cb+Cr output)
    # with ping-pong double-buffered 4-byte-aligned g_mix_packed[2] + DMB ISH atomic serial publish!
    old_mix_globals = """static u16      g_mix_packed[LUT3D_PACKED_U16];
static uint32_t g_mix_hash = 0;
static uint32_t g_mix_serial = 0x584D0001u;
static volatile uint8_t g_mix_ready = 0;"""
    new_mix_globals = """static u16      g_mix_packed[2][LUT3D_PACKED_U16] __attribute__((aligned(4)));
static volatile uint8_t g_mix_slot = 0;
static uint32_t g_mix_hash = 0;
static volatile uint32_t g_mix_serial = 0x584D0001u;
static volatile uint8_t g_mix_ready = 0;"""
    assert old_mix_globals in s
    s = s.replace(old_mix_globals, new_mix_globals, 1)

    old_mix_fn = s[s.index("static void gx9_rebuild_mix_lut_if_needed(void)\n{"):s.index("static void gx9_organic_iq_edit")]
    new_mix_fn = """static void gx9_rebuild_mix_lut_if_needed(void)
{
    uint32_t h = (uint32_t)cfg.lmonod ^ (g_isp_seq << 3) ^ ((uint32_t)cfg.look << 12) ^ ((uint32_t)cfg.lut << 20);
    h = h * 33u ^ ((uint32_t)(cfg.look_strength & 0xff) << 16) ^ ((uint32_t)(ui_lut_strength & 0xff) << 8) ^ (uint32_t)(cfg.film_var & 0xff);
    h = h * 33u ^ ((uint32_t)gx9_split_hi << 16) ^ ((uint32_t)gx9_split_sh << 8) ^ (uint32_t)gx9_split_str ^ ((uint32_t)gx9_bw_filter << 24);
    const int *ms = &cfg.cm_s0, *mh = &cfg.cm_h0;
    int any_cm = 0;
    for (int i = 0; i < 8; i++) {
        h = h * 33u ^ (uint32_t)(ms[i] + 128) ^ ((uint32_t)(mh[i] + 128) << 8);
        if (ms[i] != 0 || mh[i] != 0) any_cm = 1;
    }
    if (h == g_mix_hash) return;

    static uint8_t lut[2187]; /* static: NEVER allocate 2.2 KB on GX9 ISP task stack! */
    if (!feat_hw_table(lut)) {
        for (int iy = 0; iy < 9; iy++) {
            int yv = (iy == 8) ? 63 : iy * 8;
            for (int icb = 0; icb < 9; icb++) {
                int cbv = (icb == 8) ? 63 : icb * 8;
                for (int icr = 0; icr < 9; icr++) {
                    int crv = (icr == 8) ? 63 : icr * 8;
                    int idx = ((iy * 9 + icb) * 9 + icr) * 3;
                    lut[idx] = (uint8_t)yv; lut[idx + 1] = (uint8_t)cbv; lut[idx + 2] = (uint8_t)crv;
                }
            }
        }
    }

    static const int8_t  st_cb[7]    = { 0, -7,  7, -3, -3,  8,  4 };
    static const int8_t  st_cr[7]    = { 0,  7, -5, -6,  8, -2,  7 };
    static const uint8_t bwf_r[5]    = { 77, 115, 166, 212,  46 };
    static const uint8_t bwf_g[5]    = { 150, 125,  82,  40, 184 };
    static const uint8_t bwf_b[5]    = { 29,  16,   8,   4,  26 };
    /* Perceptual HSV hue band centers * 16 (0..5760 = 0..360 deg): R=0, O=30, Y=60, G=120, C=180, B=240, V=275, M=320 */
    static const int16_t h_ctr16[8]  = { 0, 480, 960, 1920, 2880, 3840, 4400, 5120 };

    int sp_on = gx9_split_active();
    int sh_i = (gx9_split_sh >= 0 && gx9_split_sh <= 6) ? gx9_split_sh : 0;
    int hi_i = (gx9_split_hi >= 0 && gx9_split_hi <= 6) ? gx9_split_hi : 0;
    int sp_s = (gx9_split_str < 0) ? 0 : (gx9_split_str > 100 ? 100 : gx9_split_str);
    int bwf  = (gx9_bw_filter >= 1 && gx9_bw_filter <= 4) ? gx9_bw_filter : 0;

    for (int i = 0; i < 729; i++) {
        int idx = i * 3;
        int yv = lut[idx], cb = (int)lut[idx + 1] - 32, cr = (int)lut[idx + 2] - 32;
        int ncb = cb, ncr = cr;
        if (bwf > 0) {
            int r = yv * 256 + 359 * cr;
            int g = yv * 256 - 88 * cb - 183 * cr;
            int b = yv * 256 + 454 * cb;
            if (r < 0) r = 0; else if (r > 16128) r = 16128;
            if (g < 0) g = 0; else if (g > 16128) g = 16128;
            if (b < 0) b = 0; else if (b > 16128) b = 16128;
            yv = (r * (int)bwf_r[bwf] + g * (int)bwf_g[bwf] + b * (int)bwf_b[bwf] + 32768) >> 16;
            int d = yv - 32;
            yv = yv + (d * (32 - (d < 0 ? -d : d))) / (cfg.lmonod ? 112 : 176);
            if (yv < 0) yv = 0; if (yv > 63) yv = 63;
            lut[idx] = (uint8_t)yv;
            ncb = 0; ncr = 0;
        } else {
            int lm_str = cfg.lmonod ? ((cfg.look > 0) ? cfg.look_strength : 100) : 0;
            if (lm_str < 0) lm_str = 0; else if (lm_str > 100) lm_str = 100;
            if (any_cm && lm_str < 100 && (cb | cr) != 0) {
                /* Pure-integer 6-bit BT.601 YCbCr -> 8-bit RGB -> smooth 8-band HSV -> tapered gamut-delta 6-bit YCbCr */
                int y8  = (yv >= 63) ? 255 : (yv * 4);
                int cb8 = cb * 4;
                int cr8 = cr * 4;
                int ru = y8 + ((359 * cr8 + 128) >> 8);
                int gu = y8 - ((88 * cb8 + 183 * cr8 + 128) >> 8);
                int bu = y8 + ((454 * cb8 + 128) >> 8);
                int r = ru < 0 ? 0 : (ru > 255 ? 255 : ru);
                int g = gu < 0 ? 0 : (gu > 255 ? 255 : gu);
                int b = bu < 0 ? 0 : (bu > 255 ? 255 : bu);

                int cmax = r > g ? (r > b ? r : b) : (g > b ? g : b);
                int cmin = r < g ? (r < b ? r : b) : (g < b ? g : b);
                int delta = cmax - cmin;
                if (delta >= 4 && cmax >= 4) {
                    int hue16;
                    if (cmax == r) {
                        hue16 = (960 * (g - b)) / delta;
                        if (hue16 < 0) hue16 += 5760;
                    } else if (cmax == g) {
                        hue16 = 1920 + (960 * (b - r)) / delta;
                    } else {
                        hue16 = 3840 + (960 * (r - g)) / delta;
                    }

                    int b0 = 7, b1 = 0, h0 = 5120, h1 = 5760;
                    for (int k = 0; k < 8; k++) {
                        int j = (k + 1) & 7;
                        int lo = h_ctr16[k];
                        int hi = (j == 0) ? 5760 : h_ctr16[j];
                        if (hue16 >= lo && hue16 <= hi) {
                            b0 = k; b1 = j; h0 = lo; h1 = hi;
                            break;
                        }
                    }
                    int span = h1 - h0;
                    int ds = ms[b0] + ((ms[b1] - ms[b0]) * (hue16 - h0)) / span;
                    int dh_raw = mh[b0] + ((mh[b1] - mh[b0]) * (hue16 - h0)) / span;
                    int dh16 = dh_raw * 40; /* -24..+24 -> -60..+60 deg (*16 = -960..+960) */

                    if (ds != 0 || dh16 != 0) {
                        int sat_mul = 100 + ds;
                        if (sat_mul < 0) sat_mul = 0;
                        if (sat_mul > 200) sat_mul = 200;
                        int sat_q8 = (delta * 256) / cmax;
                        sat_q8 = (sat_q8 * sat_mul + 50) / 100;
                        if (sat_q8 < 0) sat_q8 = 0;
                        if (sat_q8 > 256) sat_q8 = 256;

                        int nh = hue16 + dh16;
                        while (nh < 0) nh += 5760;
                        while (nh >= 5760) nh -= 5760;

                        int c = (cmax * sat_q8 + 128) >> 8;
                        int m = cmax - c;
                        int af = (nh % 1920) - 960;
                        if (af < 0) af = -af;
                        int x = (c * (960 - af) + 480) / 960;
                        int sec = nh / 960;
                        int nr = 0, ng = 0, nb = 0;
                        if (sec == 0)      { nr = c; ng = x; nb = 0; }
                        else if (sec == 1) { nr = x; ng = c; nb = 0; }
                        else if (sec == 2) { nr = 0; ng = c; nb = x; }
                        else if (sec == 3) { nr = 0; ng = x; nb = c; }
                        else if (sec == 4) { nr = x; ng = 0; nb = c; }
                        else               { nr = c; ng = 0; nb = x; }
                        nr += m; ng += m; nb += m;

                        /* Tapered cube.c gamut-delta preserves out-of-gamut YCbCr cell corners continuously at +-1..+-24 */
                        int adh = dh16 < 0 ? -dh16 : dh16;
                        int ex_w = (adh >= 960) ? 0 : (960 - adh);
                        int ex_mul = ((sat_mul < 100 ? sat_mul : 100) * ex_w) / 960;
                        nr += ((ru - r) * ex_mul) / 100;
                        ng += ((gu - g) * ex_mul) / 100;
                        nb += ((bu - b) * ex_mul) / 100;

                        int ny8  = (77 * nr + 150 * ng + 29 * nb + 128) >> 8;
                        int ncb8 = (-43 * nr - 85 * ng + 128 * nb + 128) >> 8;
                        int ncr8 = (128 * nr - 107 * ng - 21 * nb + 128) >> 8;
                        yv = (ny8 + 2) >> 2;
                        if (yv < 0) yv = 0; else if (yv > 63) yv = 63;
                        lut[idx] = (uint8_t)yv;
                        ncb = ((ncb8 + 130) >> 2) - 32;
                        ncr = ((ncr8 + 130) >> 2) - 32;
                    }
                }
            }
            if (cfg.lmonod) {
                int d = yv - 32;
                int dy = (d * (32 - (d < 0 ? -d : d))) / 128;
                yv = yv + (dy * lm_str) / 100;
                if (yv < 0) yv = 0; if (yv > 63) yv = 63;
                lut[idx] = (uint8_t)yv;
                ncb = (ncb * (100 - lm_str)) / 100;
                ncr = (ncr * (100 - lm_str)) / 100;
            }
        }
        /* Hardware Split Toning: smooth shadow/highlight tint, tapering to 0 at pure black/white */
        if (sp_on && yv > 0 && yv < 63) {
            int dcb = 0, dcr = 0;
            if (sh_i > 0 && yv < 36) {
                int w = (yv <= 16) ? (yv * 16) : ((36 - yv) * 12);
                if (w > 256) w = 256;
                dcb += (st_cb[sh_i] * w * sp_s) / 25600;
                dcr += (st_cr[sh_i] * w * sp_s) / 25600;
            }
            if (hi_i > 0 && yv > 28) {
                int w = (yv >= 48) ? ((63 - yv) * 17) : ((yv - 28) * 12);
                if (w > 256) w = 256;
                dcb += (st_cb[hi_i] * w * sp_s) / 25600;
                dcr += (st_cr[hi_i] * w * sp_s) / 25600;
            }
            ncb += dcb;
            ncr += dcr;
        }
        ncb += 32; ncr += 32;
        if (ncb < 0) ncb = 0; if (ncb > 63) ncb = 63;
        if (ncr < 0) ncr = 0; if (ncr > 63) ncr = 63;
        lut[idx + 1] = (uint8_t)ncb;
        lut[idx + 2] = (uint8_t)ncr;
    }

    /* Pack into inactive ping-pong slot FIRST, fence with DMB ISH, then publish new slot & serial atomically! */
    uint8_t next_slot = (uint8_t)(g_mix_slot ^ 1u);
    lut3d_pack(g_mix_packed[next_slot], lut);
    __asm__ volatile ("dmb ish" ::: "memory");
    g_mix_hash = h;
    g_mix_slot = next_slot;
    g_mix_serial++;
    __asm__ volatile ("dmb ish" ::: "memory");
}

"""
    s = s.replace(old_mix_fn, new_mix_fn, 1)

    old_apply_pk = "                lut3d_apply_packed(image, g_mix_packed, g_mix_serial);"
    new_apply_pk = "                lut3d_apply_packed(image, g_mix_packed[g_mix_slot & 1u], g_mix_serial);"
    assert old_apply_pk in s
    s = s.replace(old_apply_pk, new_apply_pk, 1)

    # Suppress internal "Settings will be saved when the menu closes" banner on Live View HUD
    # and include Floating Card bounds BEFORE the bx0>=bx1 fallback so AVIO blend width stays tight (304px vs 532px)!
    old_hud_chip = """    } else {
        chip_kind = feat_chip_text(chip_txt);
    }"""
    new_hud_chip = """    } else {
        chip_kind = feat_chip_text(chip_txt);
        if (chip_kind == 3 &&
            (strcmp(chip_txt, "Settings will be saved when the menu closes") == 0 ||
             strcmp(chip_txt, "\\xe8\\x8f\\x9c\\xe5\\x8d\\x95\\xe5\\x85\\xb3\\xe9\\x97\\xad\\xe5\\x90\\x8e\\xe4\\xbf\\x9d\\xe5\\xad\\x98\\xe8\\xae\\xbe\\xe7\\xbd\\xae") == 0)) {
            chip_kind = 0;
            chip_txt[0] = '\\0';
        }
    }"""
    assert old_hud_chip in s
    s = s.replace(old_hud_chip, new_hud_chip, 1)

    old_hud_bbox = """    if (bx0 >= bx1 || by0 >= by1) { bx0 = 312u; bx1 = 552u; by0 = 46u; by1 = 74u; }"""
    new_hud_bbox = """    if (fl_open) {
        if ((uint16_t)FL_X < bx0) bx0 = (uint16_t)FL_X;
        if ((uint16_t)(FL_X + FL_W) > bx1) bx1 = (uint16_t)(FL_X + FL_W);
        if ((uint16_t)FL_Y < by0) by0 = (uint16_t)FL_Y;
        if ((uint16_t)(FL_Y + FL_H) > by1) by1 = (uint16_t)(FL_Y + FL_H);
    }
    if (bx0 >= bx1 || by0 >= by1) { bx0 = 312u; bx1 = 552u; by0 = 46u; by1 = 74u; }"""
    assert old_hud_bbox in s
    s = s.replace(old_hud_bbox, new_hud_bbox, 1)

    # Fix publish_isp_mbox(0) vs publish_isp_mbox(1) asymmetry:
    # Previously cfg.cinelike was ONLY applied inside `if (!eff_on)` (when Texture/Look/LUT/Tone were all 0),
    # and DROPPED inside `eff_on == 1` (when Texture > 0), causing the tone curve to jump abruptly between
    # Texture = OFF (publish_isp_mbox(0)) and Texture = Low (publish_isp_mbox(1)) whenever cfg.cinelike == 1!
    old_mbox_off = """        if (!g_ab_bypass && cfg.cinelike && !cfg.look && !cfg.lut && !tone_active()) {
            memcpy((void *)mb->tone_rec, (const void *)0x044CB4BCu, 42u);
            mb->tone_on = 1u;
            mb->sat_pct = 88;
            mb->sat_on = 1u;
            mb->grain = 0;
            mb->active = 1u;
        } else {
            mb->sat_on = 0;
            mb->tone_on = 0;
            mb->grain = 0;
            mb->active = (uint8_t)((mb->lut_on || mb->mix_on || mb->lmonod || mb->ecm_on ||
                                    mb->ae_iso_lo || mb->ae_iso_hi ||
                                    mb->ae_minss || mb->ae_expo_ofs) ? 1u : 0u);
        }"""
    new_mbox_off = """        int gl0 = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level());
        if (gl0 < 0) gl0 = 0;
        if (gl0 > 3) gl0 = 3;
        mb->grain = (uint8_t)gl0;
        if (!g_ab_bypass && cfg.cinelike > 0 && !cfg.look && !tone_active()) {
            const void *crec = (cfg.cinelike == 2) ? (const void *)0x044CB4BCu : (const void *)0x044CB564u;
            memcpy((void *)mb->tone_rec, crec, 42u);
            mb->tone_on = 1u;
            mb->sat_pct = (cfg.cinelike == 2) ? 96 : 88;
            mb->sat_on = 1u;
            mb->active = 1u;
        } else {
            mb->sat_on = 0;
            mb->tone_on = 0;
            mb->active = (uint8_t)((mb->lut_on || mb->mix_on || mb->lmonod || mb->grain || mb->ecm_on ||
                                    mb->ae_iso_lo || mb->ae_iso_hi ||
                                    mb->ae_minss || mb->ae_expo_ofs) ? 1u : 0u);
        }"""
    assert old_mbox_off in s
    s = s.replace(old_mbox_off, new_mbox_off, 1)

    old_mbox_on = """    mb->tone_on = (uint8_t)has_tone;"""
    new_mbox_on = """    if (!has_tone && !g_ab_bypass && cfg.cinelike > 0 && !cfg.look && !tone_active()) {
        const void *crec = (cfg.cinelike == 2) ? (const void *)0x044CB4BCu : (const void *)0x044CB564u;
        memcpy((void *)mb->tone_rec, crec, 42u);
        has_tone = 1;
        if (!mb->sat_on) {
            mb->sat_pct = (cfg.cinelike == 2) ? 96 : 88;
            mb->sat_on = 1u;
        }
    }
    mb->tone_on = (uint8_t)has_tone;"""
    assert old_mbox_on in s
    s = s.replace(old_mbox_on, new_mbox_on, 1)

    # Real-HW Venus Engine ISP hook (gx9_ip_push_hook): apply true Cinelike D (0x044CB564, sat 88%)
    # or Cinelike V (0x044CB4BC, sat 96%) 28-segment hardware gamma curve!
    # NOTE: chroma_install() takes sat_percent where 100 = 100% (unchanged), NOT 128-based fixed point!
    old_hw_cine = """            /* Apply GX9 ROM Cinelike D flat dynamic-range 42B gamma curve (0x044CB4BC) when enabled */
            if (cfg.cinelike && !cfg.look && !cfg.lut && !tone_active()) {
                tone_install(image, (const u8 *)0x044CB4BCu);
                chroma_install(image, 112); /* flat Cine-D saturation (-12%) */
            }"""
    new_hw_cine = """            /* Apply GX9 ROM Cinelike D (0x044CB564, flat high-DR) or Cinelike V (0x044CB4BC, cinema contrast) */
            if (cfg.cinelike > 0 && !cfg.look && !tone_active()) {
                const u8 *crec = (cfg.cinelike == 2) ? (const u8 *)0x044CB4BCu : (const u8 *)0x044CB564u;
                int csat = (cfg.cinelike == 2) ? 96 : 88;
                tone_install(image, crec);
                if (!cfg.look_sat) chroma_install(image, csat);
            }"""
    assert old_hw_cine in s
    s = s.replace(old_hw_cine, new_hw_cine, 1)

    # Fix MG_IMG_NR (+0x85c) u16 width in gx9_organic_iq_edit, sync ui_lut_strength on recipe/boot restore,
    # and immediately sync g_mix_ready inside gx9_boot_apply()!
    old_oiq_nr = "    *(volatile uint8_t *)(img + 0x85cu)  = nr;"
    new_oiq_nr = "    *(volatile uint16_t *)(img + 0x85cu) = (uint16_t)nr;"
    assert old_oiq_nr in s
    s = s.replace(old_oiq_nr, new_oiq_nr, 1)

    old_rcp_str = "    cfg.look_strength = r->look_strength;"
    new_rcp_str = "    cfg.look_strength = r->look_strength;\n    ui_lut_strength   = r->look_strength;"
    assert old_rcp_str in s
    s = s.replace(old_rcp_str, new_rcp_str, 1)

    old_boot_end = """    g_mix_hash = 0u;
    publish_isp_mbox(g_isp_hook_enabled);"""
    new_boot_end = """    g_mix_hash = 0u;
    if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
    else { g_mix_ready = 0u; }
    publish_isp_mbox(g_isp_hook_enabled);"""
    assert old_boot_end in s
    s = s.replace(old_boot_end, new_boot_end, 1)

    old_bsnap_clamp = "    if (cfg.c24 > 1) cfg.c24 = 1;"
    new_bsnap_clamp = "    if (cfg.c24 > 1) cfg.c24 = 1;\n    if (cfg.cinelike < 0 || cfg.cinelike > 2) cfg.cinelike = 0;\n    ui_lut_strength = cfg.look_strength;"
    assert old_bsnap_clamp in s
    s = s.replace(old_bsnap_clamp, new_bsnap_clamp, 1)

    # 0a. Strictly isolate 1280-stride menu framebuffers (NOVA_FB0/FB1) from 864-stride Live-View HUD buffers!
    old_fbs = """#define NOVA_FB0_PA         0x10E00000u
#define NOVA_FB1_PA         0x11184000u
#define NOVA_HUD_PA         0x11520000u   /* 864 * 480 * 4 = 1.58 MiB transparent overlay */
#define HUD_CACHED_0        0x01520000u   /* uncached PA 0x11520000 (NOVA_HUD_PA) */
#define HUD_CACHED_1        0x01184000u   /* uncached PA 0x11184000 (NOVA_FB1_PA, idle when !menu_is_open()) */"""
    new_fbs = """#define NOVA_FB0_PA         0x10E00000u   /* 1280*480*4 = 0x258000 (0x10E00000..0x11057FFF) */
#define NOVA_FB1_PA         0x11058000u   /* 1280*480*4 = 0x258000 (0x11058000..0x112AFFFF) */
#define NOVA_HUD_PA         0x11520000u   /* 864*480*4  = 0x195000 (0x11520000..0x116B4FFF) */
#define HUD_CACHED_0        0x01520000u   /* uncached PA 0x11520000 (NOVA_HUD_PA) */
#define HUD_CACHED_1        0x012B0000u   /* uncached PA 0x112B0000..0x11444FFF (100% isolated from NOVA_FB0/FB1!) */"""
    assert old_fbs in s
    s = s.replace(old_fbs, new_fbs, 1)

    # 0. Forward-declare native-menu hooks & VBlank fast-flip API right before g_nova_cur_fb_pa
    fwd = """
extern int menu_touch_on;
typedef uint32_t (*avio_fast_flip_fn)(uint32_t *pkt);
#define GX9_AVIO_FAST_FLIP    ((avio_fast_flip_fn)0x040800C5u)
int  gx9_natmenu_is_open(void);
int  gx9_natmenu_is_peek(void);
int  gx9_natmenu_owns_osd(void);
void gx9_natmenu_init(void);
void gx9_natmenu_open(int over_stock, int focus_mode);
void gx9_natmenu_close(int handback_stock, uint32_t swallow_keys);
int  gx9_natmenu_filter_touch(const uint16_t *ev, int ev_ok, int x864, int y480, uint16_t st);
int  gx9_natmenu_tick(uint32_t *key_status, uint32_t keys, uint32_t rising);
static uint32_t gx9_natmenu_stock_osd_pa(void);
static void gx9_natmenu_save_plane6_desc(const uint32_t *desc);
static void gx9_natmenu_on_stock_plane6(uint32_t *p_fb0, uint32_t *p_fb1);
static void gx9_natmenu_render_and_flip(void);
"""
    anchor_avio = "static uint32_t g_nova_cur_fb_pa"
    assert anchor_avio in s
    s = s.replace(anchor_avio, fwd + "\n" + anchor_avio, 1)

    # 1. Hook gx9_avio_commit_hook, gx9_avio_zoom_hook, and EVF/HDMI ch=1 Plane-6 fast-flip (0x0405F242 ONLY;
    #    NEVER hook 0x0405F7F6 which is Live-View YUV channel {0,7}!).
    #    CRITICAL: ZERO g_nm_in_self_flip early-return bypass — on dual-core Cortex-A9 SMP, any concurrent
    #    stock 7Hz menu refresh (0x0405F850) or VBlank bank-sync (0x0405F300) MUST still be rewritten to
    #    g_nova_cur_fb_pa so stock Plane-6 PA (e.g. 0x19a2c800) can NEVER leak into 0x05F8D890 or either bank!
    old_avio = """        if (desc[2] == 6u) {
            if (menu_is_open()) {
                desc[3] = g_nova_cur_fb_pa;
            } else {"""
    new_avio = """        if (desc[2] == 6u) {
            gx9_natmenu_save_plane6_desc(desc);
            if (menu_is_open() || (gx9_natmenu_is_open() && !gx9_natmenu_is_peek())) {
                desc[3] = g_nova_cur_fb_pa;
                desc[4] = g_nova_cur_fb_pa;
            } else {
                gx9_natmenu_on_stock_plane6(&desc[3], &desc[4]);
                if (desc[3] == NOVA_FB0_PA || desc[3] == NOVA_FB1_PA) {
                    GX9_AVIO_COMMIT(desc);
                    return;
                }"""
    assert old_avio in s
    s = s.replace(old_avio, new_avio, 1)

    old_zoom = """        menu_is_open() && desc[2] == 6u) {
        desc[3] = g_nova_cur_fb_pa;"""
    new_zoom = """        (menu_is_open() || (gx9_natmenu_is_open() && !gx9_natmenu_is_peek())) && desc[2] == 6u) {
        desc[3] = g_nova_cur_fb_pa;
        desc[4] = g_nova_cur_fb_pa;
    }
    if (dpa >= 0x04000000u && dpa < 0x1E000000u && (dpa & 3u) == 0u &&
        !(menu_is_open() || (gx9_natmenu_is_open() && !gx9_natmenu_is_peek())) && desc[2] == 6u) {
        gx9_natmenu_save_plane6_desc(desc);
        gx9_natmenu_on_stock_plane6(&desc[3], &desc[4]);"""
    assert old_zoom in s
    s = s.replace(old_zoom, new_zoom, 1)

    old_zoom_end = "    GX9_AVIO_ZOOM_COMMIT(desc);\n}"
    new_zoom_end = """    GX9_AVIO_ZOOM_COMMIT(desc);
}

static uint32_t gx9_avio_fast_flip_hook(uint32_t *pkt)
{
    uint32_t ppa = (uint32_t)(unsigned long)pkt;
    /* Strictly disp_ch == 1 (EVF/HDMI OSD Plane 6 @ 0x0405F242) ONLY; ch == 0 layer 7 is Live-View YUV! */
    if (ppa >= 0x04000000u && ppa < 0x1E000000u && (ppa & 3u) == 0u &&
        pkt[0] == 1u && pkt[1] == 7u) {
        if (menu_is_open() || (gx9_natmenu_is_open() && !gx9_natmenu_is_peek())) {
            pkt[2] = g_nova_cur_fb_pa;
            pkt[3] = g_nova_cur_fb_pa;
        } else {
            gx9_natmenu_on_stock_plane6(&pkt[2], &pkt[3]);
        }
    }
    return GX9_AVIO_FAST_FLIP(pkt);
}"""
    assert old_zoom_end in s
    s = s.replace(old_zoom_end, new_zoom_end, 1)

    old_inst_hooks = "    gx9_hook_bl(0x0405F24Au, (void *)gx9_avio_commit_hook,    0xf020u, 0xfdf7u);"
    new_inst_hooks = (
        "    gx9_hook_bl(0x0405F242u, (void *)gx9_avio_fast_flip_hook, 0xf020u, 0xff3fu);\n"
        "    gx9_hook_bl(0x0405F24Au, (void *)gx9_avio_commit_hook,    0xf020u, 0xfdf7u);"
    )
    assert old_inst_hooks in s
    s = s.replace(old_inst_hooks, new_inst_hooks, 1)

    # 2. Hook p_screenshot so Screenshot action captures natmenu when open
    old_shot = "uint32_t fb_pa = menu_is_open() ? g_nova_cur_fb_pa : GX9_OSD_FRONT_PTR;"
    new_shot = "uint32_t fb_pa = (menu_is_open() || gx9_natmenu_owns_osd()) ? g_nova_cur_fb_pa : GX9_OSD_FRONT_PTR;"
    assert old_shot in s
    s = s.replace(old_shot, new_shot, 1)

    # 3. Hook gx9_touch_dispatch_hook so tapping ✨ on stock rail opens natmenu and tapping stock tabs hands back
    old_touch = """    int mine = menu_is_open();
    int fl_open = (!mine && gx9_float_is_open());"""
    new_touch = """    {
        int x864_nm = ((int)x * 27) / 20;
        int trc = gx9_natmenu_filter_touch(ev, ev_ok, x864_nm, (int)y, st);
        if (trc != 0) return;
    }
    int mine = menu_is_open();
    int fl_open = (!mine && gx9_float_is_open());"""
    assert old_touch in s
    s = s.replace(old_touch, new_touch, 1)

    # 3b. Strip unused legacy 720->864 card render_and_flip() body
    s, n_rf = re.subn(
        r"static void render_and_flip\(void\)\n\{.*?\n\}",
        "static void render_and_flip(void) {}",
        s,
        count=1,
        flags=re.S,
    )
    assert n_rf == 1

    # 4. Include gx9_natmenu.inc right before nova_init()
    anchor_init = "/* ---- NOVA Entry Points ---- */"
    assert anchor_init in s
    s = s.replace(anchor_init, '#include "gx9_natmenu.inc"\n\n' + anchor_init, 1)

    # 5. Boot cleanly to Live View (no forced SC_HOME modal on boot) & init natmenu
    old_boot_open = """    /* Open NOVA Home screen immediately on boot and flip OSD! */
    menu_open();
    g_was_open = 1;
    g_need_redraw = 1;
    render_and_flip();"""
    new_boot_open = """    /* Initialize Native Panasonic Stock-Menu Fusion (boots straight to clean Live View) */
    gx9_natmenu_init();"""
    assert old_boot_open in s
    s = s.replace(old_boot_open, new_boot_open, 1)

    # 6. Hold MENU (~0.55s) and QEMU 'F' hotkey open Panasonic-styled NOVA 2nd-level directly
    old_combo = "    int eff_combo = cfg.open_combo;"
    new_combo = """    menu_touch_on = 1;
    cfg.touch = 1;
    int eff_combo = 0; /* Hold MENU always active */"""
    assert old_combo in s
    s = s.replace(old_combo, new_combo, 1)

    old_hold = """    if (!menu_is_open() && !gx9_float_is_open() && (keys & combo_bit) && g_fn_cooldown == 0u) {
        if (++g_hold_cnt == 60u) {
            g_fn_cooldown = 35u;
            if (gx9_screen_lock) {
                gx9_screen_lock = 0;
                feat_note(tr("\\xe9\\x98\\xb2\\xe8\\xaf\\xaf\\xe8\\xa7\\xa6\\xe9\\x94\\x81\\xe5\\xb1\\x8f\\xe5\\xb7\\xb2\\xe8\\xa7\\xa3\\xe9\\x99\\xa4"), 2000); /* 防误触锁屏已解除 */
                if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
            } else {
                menu_open();
                g_need_redraw = 1u;
            }
        }
    } else {"""
    new_hold = """    static uint8_t g_hold_from_lv = 0;
    if ((rising & combo_bit) && (p_plain_shooting() || gx9_screen_lock)) {
        g_hold_from_lv = 1u;
    } else if (!(keys & combo_bit)) {
        g_hold_from_lv = 0u;
    }
    if (!menu_is_open() && !gx9_natmenu_is_open() && !gx9_float_is_open() &&
        (g_hold_from_lv || gx9_screen_lock) && (keys & combo_bit) &&
        (g_fn_cooldown == 0u || gx9_screen_lock)) {
        if (++g_hold_cnt == 50u) {
            g_fn_cooldown = 35u;
            g_hold_from_lv = 0u;
            if (gx9_screen_lock) {
                gx9_screen_lock = 0;
                g_nm_swallow |= combo_bit;
                if (key_status) *key_status &= ~combo_bit;
                feat_note(tr("\\xe9\\x98\\xb2\\xe8\\xaf\\xaf\\xe8\\xa7\\xa6\\xe9\\x94\\x81\\xe5\\xb1\\x8f\\xe5\\xb7\\xb2\\xe8\\xa7\\xa3\\xe9\\x99\\xa4"), 2000);
                update_closed_hud(1);
            } else {
                gx9_natmenu_open(gx9_stock_menu_ram_open(), NM_F_CAT);
                g_nm_swallow |= combo_bit;
            }
        }
    } else {"""
    assert old_hold in s
    s = s.replace(old_hold, new_hold, 1)

    old_f_emu = """            if (menu_is_open()) {
                menu_close();
            } else if (gx9_screen_lock) {
                gx9_screen_lock = 0;
                feat_note(tr("\\xe9\\x98\\xb2\\xe8\\xaf\\xaf\\xe8\\xa7\\xa6\\xe9\\x94\\x81\\xe5\\xb1\\x8f\\xe5\\xb7\\xb2\\xe8\\xa7\\xa3\\xe9\\x99\\xa4"), 2000);
                if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
            } else {
                menu_open();
                g_need_redraw = 1u;
            }"""
    new_f_emu = """            if (menu_is_open()) {
                menu_close();
            } else if (gx9_natmenu_is_open()) {
                gx9_natmenu_close(0, 0u);
            } else if (gx9_screen_lock) {
                gx9_screen_lock = 0;
                feat_note(tr("\\xe9\\x98\\xb2\\xe8\\xaf\\xaf\\xe8\\xa7\\xa6\\xe9\\x94\\x81\\xe5\\xb1\\x8f\\xe5\\xb7\\xb2\\xe8\\xa7\\xa3\\xe9\\x99\\xa4"), 2000);
                if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
    } else {
        gx9_natmenu_open(gx9_stock_rail_visible_on_pa(gx9_natmenu_stock_osd_pa()), NM_F_CAT);
    }"""
    assert old_f_emu in s
    s = s.replace(old_f_emu, new_f_emu, 1)

    # 7. Run gx9_natmenu_tick right after QEMU hotkey check & render when natmenu is open
    old_is_open = "    int is_open = menu_is_open();\n"
    new_is_open = """    int nm_handled = gx9_natmenu_tick(key_status, keys, rising);
    if (nm_handled || gx9_natmenu_is_open() || gx9_natmenu_owns_osd()) {
        if (gx9_natmenu_is_open()) {
            feat_tick(g_now_ms, 1);
            if ((g_tick_cnt % 15u) == 0u) {
                if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
                else { g_mix_ready = 0u; }
                { int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level()); if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0); else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off(); }
                g9_night_poll();
                ecm_poll();
                gx9_og_poll();
                gx9_br4k_poll();
                gx9_brfhd_poll();
                gx9_vq_poll();
            }
            if (g_need_redraw) {
                if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
                else { g_mix_ready = 0u; }
                gx9_natmenu_render_and_flip();
                g_need_redraw = 0u;
            }
        }
        return;
    }
    (void)nm_handled;
    int is_open = 0;
"""
    assert old_is_open in s
    s = s.replace(old_is_open, new_is_open, 1)

    # 7b. Treat Floating Card as menu-open inside feat_tick() so NOVA.CFG autosave and .cube background
    #     conversion NEVER stall the UI while the user is dragging Floating Card sliders!
    old_ftick = "    feat_tick(g_now_ms, is_open);"
    new_ftick = "    feat_tick(g_now_ms, is_open || gx9_float_is_open());"
    assert old_ftick in s
    s = s.replace(old_ftick, new_ftick, 1)

    # 8. Immediately rebuild 3D LUT (Colour Mixer / Split Toning / B&W Filter) & live grain on the exact tick
    #    any Floating Card parameter changes, giving 0-frame-lag Live View preview!
    old_fl_sync = """        if (fl_now != g_float_prev_open || (fl_now && fl_hash != g_float_prev_hash)) {
            g_float_prev_open = fl_now;
            g_float_prev_hash = fl_hash;
            if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
        }"""
    new_fl_sync = """        if (fl_now != g_float_prev_open || (fl_now && fl_hash != g_float_prev_hash)) {
            g_float_prev_open = fl_now;
            g_float_prev_hash = fl_hash;
            if (gx9_mix_or_lmonod_active()) { gx9_rebuild_mix_lut_if_needed(); g_mix_ready = 1u; }
            else { g_mix_ready = 0u; }
            { int gl = g_ab_bypass ? 0 : gx9_effective_grain_level(feat_grain_level()); if (gl > 0 && (int)(g_grain_st & 0xfu) != gl) grain_set(gl, 0); else if (gl <= 0 && (g_grain_hooked || g_still_grain_hooked)) grain_off(); }
            if (g_plain_stable_ticks >= 25u) update_closed_hud(1);
        }"""
    assert old_fl_sync in s
    s = s.replace(old_fl_sync, new_fl_sync, 1)
    return s


def compile_soft_checked(cflags: list[str], src: Path, dst_o: Path, extra: list[str] | None = None) -> None:
    """Compile with -mfloat-abi=soft and audit generated assembly for 0 VFP/NEON instructions."""
    extra_args = extra or []
    asm_out = subprocess.run(
        [*cflags, *extra_args, "-S", str(src), "-o", "-"],
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    vfp_hits = [
        ln.strip()
        for ln in asm_out.splitlines()
        if re.match(r"^\s+v[a-z0-9.]+\s", ln)
    ]
    if vfp_hits:
        raise RuntimeError(f"FATAL: VFP/NEON instruction leaked in {src.name}: {vfp_hits[:5]}")
    subprocess.run([*cflags, *extra_args, "-c", str(src), "-o", str(dst_o)], check=True)


def main() -> None:
    verify_protected_baselines()
    OUT.mkdir(parents=True, exist_ok=True)
    OBJ_OUT.mkdir(parents=True, exist_ok=True)

    pages_src = make_pages_nat_source()
    plat_src = make_plat_nat_source()
    inc_text = (
        (ROOT / "nova/gx9_natmenu.inc").read_text(encoding="utf-8")
        + "\n"
        + (ROOT / "nova/gx9_float_card.inc").read_text(encoding="utf-8")
        + "\n"
        + pages_src
        + "\n"
        + plat_src
    )
    plat_c = OBJ_OUT / "gx9_plat_nat.c"
    cnh_c = OBJ_OUT / "cn_hooks_nat.c"
    feat_c = OBJ_OUT / "feat_nat.c"
    pages_c = OBJ_OUT / "pages_nat.c"
    assets_c = OBJ_OUT / "assets_nat.c"
    ui_stubs_c = OBJ_OUT / "ui_stubs_nat.c"

    plat_c.write_text(plat_src, encoding="utf-8")
    cnh_c.write_text(make_cn_hooks_nat_source(inc_text), encoding="utf-8")
    feat_c.write_text(make_feat_nat_source(), encoding="utf-8")
    pages_c.write_text(pages_src, encoding="utf-8")
    assets_c.write_text(make_slim_assets_source(), encoding="utf-8")
    ui_stubs_c.write_text(make_ui_stubs_source(), encoding="utf-8")

    # Every single module in 1.0.2A MUST be compiled with -mfloat-abi=soft!
    cflags = [
        "clang", "-target", "armv7-none-eabi", "-mcpu=cortex-a7", "-mthumb", "-O2",
        "-mfloat-abi=soft",
        "-ffreestanding", "-nostdlib", "-fno-builtin", "-fno-stack-protector",
        "-fno-jump-tables", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
        "-w", "-DCUBE_HOST", "-DCN_HOST", "-DNOVA_NO_S9", "-DGX9_ND_TEST",
        "-I", str(ROOT / "nova"),
        "-I", str(ROOT / "nova/inc"),
        "-I", str(NOVA_DEV / "cn/src"),
        "-I", str(NOVA_DEV / "src"),
    ]

    modules: list[tuple[str, Path, list[str]]] = [
        ("gx9_plat", plat_c, [
            "-Dp_plain_shooting=real_p_plain_shooting",
            "-Dp_file_write=real_p_file_write",
            "-Dp_file_remove=real_p_file_remove",
        ]),
        ("gfx", NOVA_DEV / "src/gfx.c", []),
        ("ui_stubs", ui_stubs_c, []),
        ("pages", pages_c, []),
        ("feat", feat_c, []),
        ("looks", NOVA_DEV / "src/looks.c", []),
        ("assets", assets_c, []),
        ("lut3d", NOVA_DEV / "src/lut3d.c", []),
        ("cube", NOVA_DEV / "src/cube.c", []),
        ("filmdb", NOVA_DEV / "src/filmdb.c", []),
        ("lutc", NOVA_DEV / "src/lutc.c", []),
        ("g9menu", NOVA_DEV / "src/g9menu.c", ["-Dg9p_tick=real_g9p_tick"]),
        ("cn", NOVA_DEV / "cn/src/cn.c", []),
        ("cn_hooks", cnh_c, []),
        ("i18n_renamed", NOVA_DEV / "cn/src/i18n_renamed.c", []),
        ("stubs", NOVA_DEV / "cn/host/stubs.c", []),
        ("gx9_usb_route_r3", ROOT / "nova/gx9_usb_route_r3.c", []),
    ]

    link_objs = []
    for name, src_path, extra_flags in modules:
        dst_o = OBJ_OUT / f"{name}.o"
        compile_soft_checked(cflags, src_path, dst_o, extra_flags)
        link_objs.append(str(dst_o))

    print(f"  [Safety Gate] Verified 0 VFP/NEON instructions across all {len(modules)} compiled modules")

    out_ldr = OUT / "GX9LDR.BIN"
    map_file = OBJ_OUT / "nova.map"
    with map_file.open("w", encoding="utf-8") as mf:
        subprocess.run(
            [sys.executable, str(ROOT / "nova/link_flat.py"), "0x800000", str(out_ldr), *link_objs],
            stdout=mf,
            check=True,
        )

    ldr_bytes = out_ldr.read_bytes()
    assert 0x00800000 + len(ldr_bytes) <= 0x0094F000, (
        f"GX9LDR.BIN end {0x00800000 + len(ldr_bytes):#x} encroaches NM_GCACHE_BASE @ 0x00950000!"
    )
    assert len(ldr_bytes) <= 0x200000, f"GX9LDR.BIN too large: {len(ldr_bytes)}"
    sha = hashlib.sha256(ldr_bytes).hexdigest()

    # Build isolated 0x04762000 Flash SD-Loader Stub + program_natmenu.bin + clean NAND flash
    # (prevents 0x04760000..0x047603FC overlap with GX9_VENEER_BASE @ 0x04760200)
    stub_o = OBJ_OUT / "loader_stub_2000.o"
    stub_bin = OBJ_OUT / "loader_stub_2000.bin"
    compile_soft_checked(cflags, ROOT / "nova/stub/loader_stub.c", stub_o)
    subprocess.run(
        [sys.executable, str(ROOT / "nova/link_flat.py"), "0x04762000", str(stub_bin), str(stub_o)],
        stdout=subprocess.DEVNULL,
        check=True,
    )
    stub_bytes = stub_bin.read_bytes()
    assert len(stub_bytes) <= 0x2000, f"loader_stub_2000.bin too large: {len(stub_bytes)}"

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
    # Preserve existing virtual SD card (NOVA.CFG / GX9EXT.CFG / GX9NM.CFG / photos) in place!
    tmp_sd = OUT / "gx9_sdcard_natmenu.img.tmp"
    src_sd = out_sd if out_sd.exists() else (ROOT / "_build/gx9_sdcard.img")
    subprocess.run([
        sys.executable, str(ROOT / "nova/mk_nova_sdcard.py"),
        str(src_sd),
        str(tmp_sd),
        str(out_ldr),
        str(BASE_NOVA / "NOVAZH.BIN"),
        str(BASE_NOVA / "NOVALUTS.BIN"),
    ], check=True)
    tmp_sd.replace(out_sd)

    verify_protected_baselines()
    print(f"[OK] Built {out_ldr} ({len(ldr_bytes)} bytes, sha256={sha})")
    print(f"[OK] Built {out_prog} & {clean_flash} (stub @ 0x04762000, {len(stub_bytes)} bytes)")
    print(f"[OK] Built {out_sd}")


if __name__ == "__main__":
    main()
