#!/usr/bin/env python3
"""Isolated builder for GX9 NOVA 1.0.2D (Native Stock-Menu Fusion + Flash Enhancement Suite + Live Waveform Branch).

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
RELEASE_102_SHA256S = {
    "6ed99c36cfabfa09e9ad3c0f2331d13dee27fe7c16bf28f8215ea14b9450de91",
    "9c599dd1a71e2714bb73feba8df273a17ccfeb8e41392dc1209d5d9963a21f35",
}
RELEASE_102A_SHA256 = "0c42ba363fc253075d2afe095ff04d012ae765c9d0db3162506e07be3c490d33"
RELEASE_102C_SHA256 = "1543eca82815329645b7d9da6a63f3bb677b8a3ca046067cc8cc08571df4255a"


def verify_protected_baselines() -> None:
    rel101 = BASE_NOVA / "releases/1.0.1/GX9LDR.BIN"
    if rel101.exists():
        h = hashlib.sha256(rel101.read_bytes()).hexdigest()
        assert h == RELEASE_101_SHA256, f"Protected 1.0.1 hash mismatch: {h}"
    rel102 = BASE_NOVA / "releases/1.0.2/GX9LDR.BIN"
    if rel102.exists():
        h2 = hashlib.sha256(rel102.read_bytes()).hexdigest()
        assert h2 in RELEASE_102_SHA256S, f"Protected 1.0.2 hash mismatch: {h2}"
    rel102a = BASE_NOVA / "releases/1.0.2A/GX9LDR.BIN"
    if rel102a.exists():
        h2a = hashlib.sha256(rel102a.read_bytes()).hexdigest()
        assert h2a == RELEASE_102A_SHA256, f"Protected 1.0.2A hash mismatch: {h2a}"
    rel102c = BASE_NOVA / "releases/1.0.2C/GX9LDR.BIN"
    if rel102c.exists():
        h2c = hashlib.sha256(rel102c.read_bytes()).hexdigest()
        assert h2c == RELEASE_102C_SHA256, f"Protected 1.0.2C hash mismatch: {h2c}"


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
        "实时波形图": "Live waveform",
        "在取景画面右下角显示半透明纯白亮度波形图": "Minimalist semi-transparent white luma waveform in bottom-right",
        "内闪单次预闪": "Single pre-flash",
        "闪光曝光锁": "FEL lock",
        "手动按键锁": "Manual key",
        "首张自动锁": "Auto 1st shot",
        "跳过二次预闪降低快门延迟（仅内置闪光灯生效）": "Skip 2nd TTL pre-flash to cut lag (built-in flash)",
        "短按 AF/AE LOCK 锁定 TTL 闪光功率，无预闪触发": "Short-press AF/AE LOCK to lock TTL power (0 pre-flash)",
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
    # Verify shared 1.0.2 / 1.0.2A fixes are present in feat_gx9.c
    assert "X(cinelike,0,2)" in s
    assert "if (nova_raw_keys() & 0x02) as_key_t = now ? now : 1;" in s
    assert "X(lut_str, ui_lut_strength, 0, 100, 100)" in s
    assert "/* p->texture handled by gx9_ip_push_hook" in s
    hook = "\nvoid gx9_feat_arm_autosave(void) { as_force = 1; as_change_t = 0; }\n"
    return s + hook


def make_pages_nat_source() -> str:
    s = (BASE_OBJ / "pages_gx9.c").read_text(encoding="utf-8")
    old_v = '#define NOVA_VERSION "GX9 V1.0.2"'
    new_v = '#define NOVA_VERSION "GX9 V1.0.2D"'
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

    # Verify shared 1.0.2 / 1.0.2A mutual exclusion & ui_lut_strength sync fixes are present in pages_gx9.c
    assert "extern void gx9_on_lut_selected(void);" in s
    assert "ui_lut_strength = cfg.look_strength;" in s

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

    # 1b. Verify 3-way Cinelike D / V IT_CHOICE is present and use Panasonic stock uppercase "OFF" in inf_gx9_cinelike
    assert "GX9_CINELIKE_MODES" in s
    old_cine_off = '    if (cfg.cinelike == 2) return "Cinelike V";\n    return "Off";'
    new_cine_off = '    if (cfg.cinelike == 2) return "Cinelike V";\n    return "OFF";'
    assert old_cine_off in s
    s = s.replace(old_cine_off, new_cine_off, 1)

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
 {"波谷快门", IT_CHOICE, FL_NEW, IC_SHUTTER_SPEED, &gx9_ui_st1b_sel, GX9_ST1B_MODES, 4, 0,0,0,0, gx9_st1b_choice_changed, 0, "半按合焦后全按保持，自动等待手抖波谷瞬间释放快门", 0},
 {"实时波形图", IT_TOGGLE, FL_NEW, IC_EQUALIZER, &gx9_waveform_on, 0,0, 0,0,0,0, gx9_waveform_ui_changed, 0, "取景半透明纯白亮度波形图（按住可自由拖动，选中按 DISP 复位右下角）", 0},
 {"内闪单次预闪", IT_TOGGLE, FL_NEW, IC_SHUTTER_SPEED, &gx9_single_preflash, 0,0, 0,0,0,0, gx9_flash_ui_changed, 0, "跳过二次预闪降低快门延迟（仅内置闪光灯生效）", 0},
 {"闪光曝光锁", IT_CHOICE, FL_NEW, IC_SHUTTER_SPEED, &gx9_fel_mode, GX9_FEL_MODES, 3, 0,0,0,0, gx9_flash_ui_changed, 0, "短按 AF/AE LOCK 锁定 TTL 闪光功率，无预闪触发", 0},"""
    assert old_tools_blk in s
    wf_decls = (
        "extern int gx9_waveform_on;\n"
        "extern void gx9_natmenu_note_waveform_changed(void);\n"
        "static void gx9_waveform_ui_changed(item *it) { (void)it; gx9_natmenu_note_waveform_changed(); }\n"
        "extern int gx9_single_preflash;\n"
        "extern int gx9_fel_mode;\n"
        "extern void gx9_natmenu_note_flash_cfg_changed(void);\n"
        "static const char *const GX9_FEL_MODES[] = {\"关\", \"手动按键锁\", \"首张自动锁\"};\n"
        "static void gx9_flash_ui_changed(item *it) { (void)it; gx9_natmenu_note_flash_cfg_changed(); }\n"
    )
    s = s.replace(old_tools_blk, wf_decls + new_tools_blk, 1)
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

    # 1.0.2A uses the 4-tab Quick Floating Card (nova/gx9_float_card_nat.inc), while 1.0.2 keeps 3-tab gx9_float_card.inc!
    old_fl_inc = '#include "gx9_float_card.inc"'
    new_fl_inc = '#include "gx9_float_card_nat.inc"'
    assert old_fl_inc in s
    s = s.replace(old_fl_inc, new_fl_inc, 1)

    # Verify shared 1.0.2 / 1.0.2A imaging, SMP 3D LUT, Cinelike D/V, and cache fixes are already in nova/gx9_plat.c
    assert "dcache_clean_inval_range_pub((uint32_t)(uintptr_t)dst, sz);" in s
    assert "g_mix_packed[2][LUT3D_PACKED_U16] __attribute__((aligned(4)));" in s
    assert "0x044CB564u" in s and "0x044CB4BCu" in s
    assert "*(volatile uint16_t *)(img + 0x85cu) = (uint16_t)nr;" in s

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

    # 1.0.2C includes gx9_waveform.inc and gx9_flash.inc right after gx9_steady_1a.inc and wires HUD + IP + Flash hooks cleanly
    old_st_inc = '#include "gx9_steady_1a.inc"'
    new_st_inc = '#include "gx9_steady_1a.inc"\n#include "gx9_waveform.inc"\n#include "gx9_flash.inc"'
    assert old_st_inc in s
    s = s.replace(old_st_inc, new_st_inc, 1)

    old_st_vis = "    int st1a_on = gx9_steady_1a_visible();\n    if (st1a_on) has_any = 1;"
    new_st_vis = (
        "    int st1a_on = gx9_steady_1a_visible();\n"
        "    if (st1a_on) has_any = 1;\n"
        "    int wf_on = gx9_waveform_visible();\n"
        "    if (wf_on) has_any = 1;\n"
        "    int fel_vis = gx9_flash_fel_visible();\n"
        "    uint32_t fel_h = fel_vis ? gx9_flash_fel_hash() : 0u;\n"
        "    if (g_prev_fel_vis && (!fel_vis || fel_h != g_prev_fel_hash)) g_fel_clear_commits = 8u;\n"
        "    g_prev_fel_vis = (uint8_t)(fel_vis != 0);\n"
        "    g_prev_fel_hash = fel_h;\n"
        "    if (fel_vis) has_any = 1;"
    )
    assert old_st_vis in s
    s = s.replace(old_st_vis, new_st_vis, 1)

    old_no_any = """            g_last_hud_hash = 0u;
            __asm__ volatile ("dsb sy" ::: "memory");
        }
        return;"""
    new_no_any = """            g_last_hud_hash = 0u;
            __asm__ volatile ("dsb sy" ::: "memory");
            gx9_waveform_push_front_hw(0u);
        }
        return;"""
    assert old_no_any in s
    s = s.replace(old_no_any, new_no_any, 1)

    old_st_hash = "    if (st1a_on) h = h * 33u ^ gx9_steady_1a_hash();"
    new_st_hash = (
        "    if (st1a_on) h = h * 33u ^ gx9_steady_1a_hash();\n"
        "    if (wf_on) h = h * 33u ^ gx9_waveform_hash();\n"
        "    if (fel_vis) h = h * 33u ^ fel_h;"
    )
    assert old_st_hash in s
    s = s.replace(old_st_hash, new_st_hash, 1)

    old_hud_bbox = """    if (bx0 >= bx1 || by0 >= by1) { bx0 = 312u; bx1 = 552u; by0 = 46u; by1 = 74u; }"""
    new_hud_bbox = """    if (fel_vis) {
        if ((uint16_t)FEL_X < bx0) bx0 = (uint16_t)FEL_X;
        if ((uint16_t)(FEL_X + FEL_W) > bx1) bx1 = (uint16_t)(FEL_X + FEL_W);
        if ((uint16_t)FEL_Y < by0) by0 = (uint16_t)FEL_Y;
        if ((uint16_t)(FEL_Y + FEL_H) > by1) by1 = (uint16_t)(FEL_Y + FEL_H);
    }
    if (wf_on) {
        if ((uint16_t)gx9_wf_x < bx0) bx0 = (uint16_t)gx9_wf_x;
        if ((uint16_t)(gx9_wf_x + WF_W) > bx1) bx1 = (uint16_t)(gx9_wf_x + WF_W);
        if ((uint16_t)gx9_wf_y < by0) by0 = (uint16_t)gx9_wf_y;
        if ((uint16_t)(gx9_wf_y + WF_H) > by1) by1 = (uint16_t)(gx9_wf_y + WF_H);
    }
    if (fl_open) {
        if ((uint16_t)FL_X < bx0) bx0 = (uint16_t)FL_X;
        if ((uint16_t)(FL_X + FL_W) > bx1) bx1 = (uint16_t)(FL_X + FL_W);
        if ((uint16_t)FL_Y < by0) by0 = (uint16_t)FL_Y;
        if ((uint16_t)(FL_Y + FL_H) > by1) by1 = (uint16_t)(FL_Y + FL_H);
    }
    if (bx0 >= bx1 || by0 >= by1) { bx0 = 312u; bx1 = 552u; by0 = 46u; by1 = 74u; }"""
    assert old_hud_bbox in s
    s = s.replace(old_hud_bbox, new_hud_bbox, 1)

    # 0a. Verify High-DDR isolated framebuffers (0x1B100000..0x1BB5FFFF, 100% outside Core-3 Linux!)
    assert "#define NOVA_FB0_PA         0x1B440000u" in s
    assert "#define NOVA_FB1_PA         0x1B7D0000u" in s
    assert "#define NOVA_HUD_PA         0x1B100000u" in s
    assert "#define HUD_CACHED_0        0x0B100000u" in s
    assert "#define HUD_CACHED_1        0x0B2A0000u" in s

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
    new_zoom = """        (menu_is_open() || (gx9_natmenu_is_open() && !gx9_natmenu_is_peek())) &&
        (desc[2] == 6u || (desc[0] == 1u && desc[4] == 7u))) {
        if (desc[2] == 6u) {
            desc[3] = g_nova_cur_fb_pa;
            desc[4] = g_nova_cur_fb_pa;
        } else {
            desc[5] = g_nova_cur_fb_pa;
            desc[6] = g_nova_cur_fb_pa;
        }
    }
    if (dpa >= 0x04000000u && dpa < 0x1E000000u && (dpa & 3u) == 0u &&
        !(menu_is_open() || (gx9_natmenu_is_open() && !gx9_natmenu_is_peek()))) {
        if (desc[2] == 6u) {
            gx9_natmenu_save_plane6_desc(desc);
            gx9_natmenu_on_stock_plane6(&desc[3], &desc[4]);
            if (desc[3] != NOVA_FB0_PA && desc[3] != NOVA_FB1_PA && !gx9_is_qemu_host()) {
                volatile nova_io_mbox_t *io_zm = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
                if (g_hud_active_slot != 0u && io_zm->nova_hud_pa != 0u &&
                    g_plain_stable_ticks >= 25u && (desc[3] & 3u) == 0u) {
                    gx9_hud_blend_onto_osd(desc[3], desc);
                } else {
                    gx9_waveform_sync_plane6_desc(desc[3], desc, 0, 0, 0, 0);
                }
            }
        } else if (desc[0] == 1u && desc[4] == 7u) {
            gx9_natmenu_on_stock_plane6(&desc[5], &desc[6]);
            if (desc[5] != NOVA_FB0_PA && desc[5] != NOVA_FB1_PA && !gx9_is_qemu_host()) {
                const uint32_t *d1_zm = (const uint32_t *)0x05F8D9A0u;
                volatile nova_io_mbox_t *io_zm = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
                if (g_hud_active_slot != 0u && io_zm->nova_hud_pa != 0u &&
                    g_plain_stable_ticks >= 25u && (desc[5] & 3u) == 0u) {
                    gx9_hud_blend_onto_osd(desc[5], d1_zm);
                } else {
                    gx9_waveform_sync_plane6_desc(desc[5], d1_zm, 0, 0, 0, 0);
                }
            }
        }"""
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
            if (pkt[2] != NOVA_FB0_PA && pkt[2] != NOVA_FB1_PA && !gx9_is_qemu_host()) {
                const uint32_t *d1_ff = (const uint32_t *)0x05F8D9A0u;
                volatile nova_io_mbox_t *io_evf = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
                if (g_hud_active_slot != 0u && io_evf->nova_hud_pa != 0u &&
                    g_plain_stable_ticks >= 25u && (pkt[2] & 3u) == 0u) {
                    gx9_hud_blend_onto_osd(pkt[2], d1_ff);
                } else {
                    gx9_waveform_sync_plane6_desc(pkt[2], d1_ff, 0, 0, 0, 0);
                }
            }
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

    # 3. Hook gx9_touch_dispatch_hook so tapping ✨ on stock rail opens natmenu, tapping stock tabs hands back,
    #    and dragging the Live-View waveform moves it smoothly like GX9's stock histogram without firing Touch-AF!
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

    old_touch_lock_end = """            dbg[3] = g_tp_evm_freed;
        }
        return;
    }"""
    new_touch_lock_end = old_touch_lock_end + """
    if (!mine && !fl_open && st == 1u) {
        g_tp_fw_down = 0u;
    }
    if (!mine && !fl_open && !g_tp_fw_down &&
        gx9_waveform_on_touch(((int)x * 27) / 20, (int)y, st)) {
        if (ev_ok) {
            GX9_EVM_FREE(ev);
            g_tp_evm_freed++;
            dbg[3] = g_tp_evm_freed;
        }
        return;
    }"""
    assert old_touch_lock_end in s
    s = s.replace(old_touch_lock_end, new_touch_lock_end, 1)

    # 3b. Strip unused legacy 720->864 card render_and_flip() body
    s, n_rf = re.subn(
        r"static void render_and_flip\(void\)\n\{.*?\n\}",
        "static void render_and_flip(void) {}",
        s,
        count=1,
        flags=re.S,
    )
    assert n_rf == 1

    # 4. Include gx9_natmenu.inc right before nova_init() and reset natmenu state on Wi-Fi suspend
    anchor_init = "/* ---- NOVA Entry Points ---- */"
    assert anchor_init in s
    s = s.replace(anchor_init, '#include "gx9_natmenu.inc"\n\n' + anchor_init, 1)
    old_wf_prep = "    g_float_open = 0u;"
    new_wf_prep = "    gx9_natmenu_wifi_suspend();\n    gx9_flash_wifi_suspend();\n    g_float_open = 0u;"
    assert old_wf_prep in s
    s = s.replace(old_wf_prep, new_wf_prep, 1)

    old_st1b_inst = "    gx9_steady_1b_install();"
    new_st1b_inst = "    gx9_steady_1b_install();\n    gx9_flash_install_hooks();"
    assert old_st1b_inst in s
    s = s.replace(old_st1b_inst, new_st1b_inst, 1)

    # 5. Boot cleanly to Live View (no forced SC_HOME modal on boot) & init natmenu
    old_boot_open = """    /* Open NOVA Home screen immediately on boot and flip OSD! */
    if (!was_resuming) {
        menu_open();
        g_was_open = 1;
        g_need_redraw = 1;
        render_and_flip();
    }"""
    new_boot_open = """    /* Initialize Native Panasonic Stock-Menu Fusion (boots straight to clean Live View) */
    (void)was_resuming;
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
            (void)gx9_flash_poll(keys, 1);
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

    old_st_draw = "    if (st1a_on) gx9_steady_1a_render_to_hud(fb);"
    new_st_draw = (
        "    if (st1a_on) gx9_steady_1a_render_to_hud(fb);\n"
        "    if (fel_vis) gx9_flash_fel_render_to_hud(fb);\n"
        "    gx9_waveform_latch_hud_slot(back_idx, wf_on);\n"
        "    if (wf_on) gx9_waveform_render_to_hud(fb);"
    )
    assert old_st_draw in s
    s = s.replace(old_st_draw, new_st_draw, 1)

    old_hud_done = """    io->nova_hud_pa = back_c | 0x10000000u;
    io->nova_hud_seq = ++g_hud_seq;
    __asm__ volatile ("dsb sy" ::: "memory");
}"""
    new_hud_done = """    io->nova_hud_pa = back_c | 0x10000000u;
    io->nova_hud_seq = ++g_hud_seq;
    __asm__ volatile ("dsb sy" ::: "memory");
    gx9_waveform_push_front_hw(g_hud_active_slot);
}"""
    assert old_hud_done in s
    s = s.replace(old_hud_done, new_hud_done, 1)

    old_blend_sig = "static void gx9_hud_blend_onto_osd(uint32_t osd_pa)"
    new_blend_sig = "static __attribute__((noinline)) void gx9_hud_blend_onto_osd(uint32_t osd_pa, const uint32_t *desc)"
    assert old_blend_sig in s
    s = s.replace(old_blend_sig, new_blend_sig, 1)

    old_blend_head = "    int fl_on = gx9_float_is_open();\n    for (uint32_t y = y0; y < y1; y++) {"
    new_blend_head = (
        "    int fl_on = gx9_float_is_open();\n"
        "    int wf_s_on = (int)g_wf_slot_on[slot - 1u];\n"
        "    uint32_t wf_s_x = (uint32_t)g_wf_slot_x[slot - 1u];\n"
        "    uint32_t wf_s_y = (uint32_t)g_wf_slot_y[slot - 1u];\n"
        "    uint32_t dst_stride = GX9_OSD_STRIDE;\n"
        "    int dst_cw = (int)GX9_OSD_W, dst_ch = (int)GX9_OSD_H;\n"
        "    gx9_wf_geom_from_desc(desc, &dst_stride, &dst_cw, &dst_ch);\n"
        "    if (dst_stride == GX9_OSD_STRIDE && dst_cw >= (int)GX9_OSD_W && dst_ch >= (int)GX9_OSD_H)\n"
        "    for (uint32_t y = y0; y < y1; y++) {"
    )
    assert old_blend_head in s
    s = s.replace(old_blend_head, new_blend_head, 1)

    old_blend_tail = (
        "                if (p1 && ((p1 & 0xffu) >= 240u || dst[x + 1u] == 0u)) dst[x + 1u] = p1;\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "    __asm__ volatile (\"dsb sy\" ::: \"memory\");\n}"
    )
    new_blend_tail = (
        "                if (p1 && ((p1 & 0xffu) >= 240u || dst[x + 1u] == 0u)) dst[x + 1u] = p1;\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "    gx9_waveform_sync_plane6_desc(osd_pa, desc, hud, wf_s_on, (int)wf_s_x, (int)wf_s_y);\n"
        "    __asm__ volatile (\"dsb sy\" ::: \"memory\");\n}"
    )
    assert old_blend_tail in s
    s = s.replace(old_blend_tail, new_blend_tail, 1)

    old_st_blend_y = "        int in_st1a_y = (gx9_steady_1a_visible() && y >= (uint32_t)ST1A_Y && y < (uint32_t)(ST1A_Y + ST1A_H));"
    new_st_blend_y = (
        "        int in_st1a_y = (gx9_steady_1a_visible() && y >= (uint32_t)ST1A_Y && y < (uint32_t)(ST1A_Y + ST1A_H));\n"
        "        int in_fel_y = (gx9_flash_fel_visible() && y >= (uint32_t)FEL_Y && y < (uint32_t)(FEL_Y + FEL_H));\n"
        "        int in_wf_y = (wf_s_on && y >= wf_s_y && y < wf_s_y + (uint32_t)WF_H);"
    )
    assert old_st_blend_y in s
    s = s.replace(old_st_blend_y, new_st_blend_y, 1)

    old_blend_box = "(in_st1a_y && x >= (uint32_t)ST1A_X && x < (uint32_t)(ST1A_X + ST1A_W))) {"
    new_blend_box = (
        "(in_st1a_y && x >= (uint32_t)ST1A_X && x < (uint32_t)(ST1A_X + ST1A_W)) ||\n"
        "                (in_fel_y && x >= (uint32_t)FEL_X && x < (uint32_t)(FEL_X + FEL_W))) {"
    )
    assert old_blend_box in s
    s = s.replace(old_blend_box, new_blend_box, 1)

    old_st_clr = "                        g_steady_clear_commits--;\n                    }"
    new_st_clr = (
        "                        g_steady_clear_commits--;\n"
        "                    }\n"
        "                    if (g_fel_clear_commits > 0u && g_plain_stable_ticks >= 25u &&\n"
        "                        desc[3] >= 0x10000000u && desc[3] < 0x1E000000u && (desc[3] & 3u) == 0u) {\n"
        "                        uint32_t *db = (uint32_t *)(unsigned long)desc[3];\n"
        "                        for (uint32_t y = (uint32_t)FEL_Y; y < (uint32_t)(FEL_Y + FEL_H); y++) {\n"
        "                            memset(db + y * GX9_OSD_STRIDE + (uint32_t)FEL_X, 0, (uint32_t)FEL_W * 4u);\n"
        "                        }\n"
        "                        __asm__ volatile (\"dsb sy\" ::: \"memory\");\n"
        "                        g_fel_clear_commits--;\n"
        "                    }"
    )
    assert old_st_clr in s
    s = s.replace(old_st_clr, new_st_clr, 1)

    old_p0p1 = "            uint32_t p0 = src[x], p1 = src[x + 1u];\n            if ((p0 | p1) == 0u) continue;"
    new_p0p1 = (
        "            if (in_wf_y && x >= wf_s_x && x < wf_s_x + (uint32_t)WF_W) continue;\n"
        "            uint32_t p0 = src[x], p1 = src[x + 1u];\n"
        "            if ((p0 | p1) == 0u) continue;"
    )
    assert old_p0p1 in s
    s = s.replace(old_p0p1, new_p0p1, 1)

    old_hud_call = """                    if (g_hud_active_slot != 0u && io->nova_hud_pa != 0u &&
                        g_plain_stable_ticks >= 25u && (desc[3] & 3u) == 0u) {
                        gx9_hud_blend_onto_osd(desc[3]);
                    }"""
    new_hud_call = """                    if (g_hud_active_slot != 0u && io->nova_hud_pa != 0u &&
                        g_plain_stable_ticks >= 25u && (desc[3] & 3u) == 0u) {
                        gx9_hud_blend_onto_osd(desc[3], desc);
                    } else {
                        gx9_waveform_sync_plane6_desc(desc[3], desc, 0, 0, 0, 0);
                    }"""
    assert old_hud_call in s
    s = s.replace(old_hud_call, new_hud_call, 1)

    old_plain_else = """    } else {
        g_plain_stable_ticks = 0u;
        gx9_steady_1a_withdraw();"""
    new_plain_else = """    } else {
        g_plain_stable_ticks = 0u;
        gx9_steady_1a_withdraw();
        gx9_waveform_withdraw();
        if (g_prev_fel_vis) {
            g_prev_fel_vis = 0u;
            g_prev_fel_hash = 0u;
            g_fel_clear_commits = 8u;
        }
        if (g_hud_active_slot != 0u) {
            volatile nova_io_mbox_t *io_w = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
            g_hud_active_slot = 0u;
            g_last_hud_hash = 0u;
            io_w->nova_hud_pa = 0u;
            io_w->nova_hud_seq = ++g_hud_seq;
            __asm__ volatile ("dsb sy" ::: "memory");
            gx9_waveform_push_front_hw(0u);
        }"""
    assert old_plain_else in s
    s = s.replace(old_plain_else, new_plain_else, 1)

    old_ip_ret = "        }\n    }\n    return image;\n}"
    new_ip_ret = "        }\n        if (type == 0u) gx9_wf_on_ip_push(image);\n    }\n    return image;\n}"
    assert old_ip_ret in s
    s = s.replace(old_ip_ret, new_ip_ret, 1)

    old_boot_sv = '    p_file_write("A:\\\\GX9BOOT.BIN", &snap, sizeof(snap));'
    new_boot_sv = (
        "    void gx9_natmenu_on_boot_save_default(void);\n"
        "    gx9_natmenu_on_boot_save_default();\n"
        '    p_file_write("A:\\\\GX9BOOT.BIN", &snap, sizeof(snap));'
    )
    assert old_boot_sv in s
    s = s.replace(old_boot_sv, new_boot_sv, 1)

    old_boot_rs = "    gx9_ext_apply_struct(&snap.ext_cfg);"
    new_boot_rs = (
        "    void gx9_natmenu_on_boot_restore_default(void);\n"
        "    gx9_ext_apply_struct(&snap.ext_cfg);\n"
        "    gx9_natmenu_on_boot_restore_default();"
    )
    assert old_boot_rs in s
    s = s.replace(old_boot_rs, new_boot_rs, 1)

    old_ab_hdr = "    /* Before/After original comparison: short press replays native DISP./Fn1; hold >=0.28s bypasses look */"
    new_ab_hdr = (
        "    if (!is_open && !gx9_screen_lock && !gx9_float_is_open() && p_plain_shooting()) {\n"
        "        gx9_waveform_filter_keys(key_status, &keys, &rising);\n"
        "    }\n"
        + old_ab_hdr
    )
    assert old_ab_hdr in s
    s = s.replace(old_ab_hdr, new_ab_hdr, 1)

    old_st_poll = """        if (gx9_steady_1a_poll(keys, is_open) && g_plain_stable_ticks >= 25u) {
            update_closed_hud(1);
        }"""
    new_st_poll = old_st_poll + """
        if (gx9_flash_poll(keys, is_open) && g_plain_stable_ticks >= 25u) {
            update_closed_hud(1);
        }
        if (gx9_waveform_poll(is_open) && g_plain_stable_ticks >= 25u) {
            update_closed_hud(1);
        }
        if (gx9_waveform_take_save_req()) {
            void gx9_natmenu_note_waveform_pos_changed(void);
            gx9_natmenu_note_waveform_pos_changed();
        }"""
    assert old_st_poll in s
    s = s.replace(old_st_poll, new_st_poll, 1)

    # 7b. Treat Floating Card as menu-open inside feat_tick() so NOVA.CFG autosave and .cube background
    #     conversion NEVER stall the UI while the user is dragging Floating Card sliders!
    old_ftick = "    feat_tick(g_now_ms, is_open);"
    new_ftick = "    feat_tick(g_now_ms, is_open || gx9_float_is_open());"
    assert old_ftick in s
    s = s.replace(old_ftick, new_ftick, 1)
    assert "if (fl_now != g_float_prev_open || (fl_now && fl_hash != g_float_prev_hash))" in s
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
        + (ROOT / "nova/gx9_float_card_nat.inc").read_text(encoding="utf-8")
        + "\n"
        + (ROOT / "nova/gx9_waveform.inc").read_text(encoding="utf-8")
        + "\n"
        + (ROOT / "nova/gx9_flash.inc").read_text(encoding="utf-8")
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
        "-w", "-DCUBE_HOST", "-DCN_HOST", "-DNOVA_NO_S9", "-DGX9_ND_TEST", "-DGX9_FLASH_ENH",
        "-I", str(OBJ_OUT),
        "-I", str(ROOT / "nova"),
        "-I", str(ROOT / "nova/inc"),
        "-I", str(NOVA_DEV / "cn/src"),
        "-I", str(NOVA_DEV / "src"),
    ]

    # Build standalone Wi-Fi / Core-3 Guard @ 0x04761000 (0-VFP checked)
    wfgd_o = OBJ_OUT / "wifi_guard.o"
    wfgd_bin = OBJ_OUT / "wifi_guard.bin"
    compile_soft_checked(cflags, ROOT / "nova/stub/wifi_guard.c", wfgd_o, ["-Oz"])
    subprocess.run(
        [sys.executable, str(ROOT / "nova/link_flat.py"), "0x04761000", str(wfgd_bin), str(wfgd_o)],
        stdout=subprocess.DEVNULL,
        check=True,
    )
    wfgd_bytes = wfgd_bin.read_bytes()
    assert 64 <= len(wfgd_bytes) <= 3584, f"wifi_guard.bin out of bounds: {len(wfgd_bytes)} B"
    wfgd_rows = [",".join(f"0x{x:02x}u" for x in wfgd_bytes[i:i + 16]) for i in range(0, len(wfgd_bytes), 16)]
    (OBJ_OUT / "wifi_guard_blob.h").write_text(
        f"/* Auto-generated from wifi_guard.bin ({len(wfgd_bytes)} bytes @ 0x04761000) */\n"
        f"static const uint8_t g_wifi_guard_blob[{len(wfgd_bytes)}] = {{\n    "
        + ",\n    ".join(wfgd_rows)
        + "\n};\n",
        encoding="utf-8",
    )

    modules: list[tuple[str, Path, list[str]]] = [
        ("gx9_plat", plat_c, [
            "-Dp_plain_shooting=real_p_plain_shooting",
            "-Dp_file_write=real_p_file_write",
            "-Dp_file_remove=real_p_file_remove",
        ]),
        ("gfx", NOVA_DEV / "src/gfx.c", []),
        ("ui_stubs", ui_stubs_c, []),
        ("pages", pages_c, ["-Os"]),
        ("feat", feat_c, []),
        ("looks", NOVA_DEV / "src/looks.c", []),
        ("assets", assets_c, []),
        ("lut3d", NOVA_DEV / "src/lut3d.c", []),
        ("cube", NOVA_DEV / "src/cube.c", ["-Os"]),
        ("filmdb", NOVA_DEV / "src/filmdb.c", ["-Os"]),
        ("lutc", NOVA_DEV / "src/lutc.c", []),
        ("g9menu", NOVA_DEV / "src/g9menu.c", ["-Os", "-Dg9p_tick=real_g9p_tick"]),
        ("cn", NOVA_DEV / "cn/src/cn.c", []),
        ("cn_hooks", cnh_c, []),
        ("i18n_renamed", NOVA_DEV / "cn/src/i18n_renamed.c", ["-Os"]),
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
    assert "#define NM_GCACHE_BASE  ((nm_gcache_slot_t *)0x0AC00000u)" in inc_text
    assert 0x00800000 + len(ldr_bytes) <= 0x009F0000, (
        f"GX9LDR.BIN end {0x00800000 + len(ldr_bytes):#x} exceeds 0x00800000..0x009F0000 payload window!"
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
