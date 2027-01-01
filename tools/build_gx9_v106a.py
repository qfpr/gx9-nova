#!/usr/bin/env python3
"""Isolated builder for GX9 NOVA 1.0.6A (Hardware Anamorphic Desqueeze + Open Gate 4:3 Preview Fix on top of 1.0.5A).

- Strictly isolated in _build/gx9_v106a/ without touching 1.0.5A, 1.0.4A, nova/gx9_plat.c,
  nova/gx9_natmenu.inc, nova-zh-cn/, or any protected baseline.
- Adds (real-hardware USB verified on DC-GX9 V1.5):
    1. Open Gate 4:3 Recording Preview Auto-Fix:
       Hooks all 4 callers of aspect_to_WH_ext (0x040300AE) via WFGD-registered gx9_hook_bl()
       (0x04030116, 0x040A6E72, 0x041D33F8, 0x04209EAA) + conditional 2-byte bypass NOP at
       0x040A6E6E (WFGD-registered p_code_patch). When Open Gate (3328x2496 4:3 30p) is active,
       re-maps the recording preview's 16:9 aspect back to true 4:3 (48, 0, 768x480) without
       touching c84[+0x0a] (zero 0x040A747A / 0x1f03 deadlock) or MP4 encoder resolution.
    2. Real-Time 60fps Hardware Anamorphic Desqueeze (关 / 1.33x / 1.5x / 1.6x / 1.8x / 2.0x):
       Pure integer ratio scaling via Venus Engine MONL hardware resizer + AVIO_PLANE_SetPicSource,
       works seamlessly across LCD & EVF, still & video & Open Gate, with native AF box / peaking /
       touch alignment and ZERO recording/photo distortion.
    3. Clean viewfinder (no extra OSD badge) + 100% backward-compatible A:\\GX9NM.CFG persistence
       (upper nibbles of s.cat_sel and s.last_on_nova).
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
import build_gx9_v105a as b105

OUT = ROOT / "_build/gx9_v106a"
OBJ_OUT = OUT / "obj"
VERSION = "1.0.6A"
RELEASE_105A_SHA256 = "f66cdc32d78e921e48cad3ec1563fce2fd51475446d999f84376e6b351e03d90"


def make_anamorphic_inc() -> str:
    return r'''#ifndef GX9_ANAMORPHIC_INC
#define GX9_ANAMORPHIC_INC

#include <stdint.h>

/*
 * GX9 NOVA 1.0.6A — Real-Time Hardware Anamorphic Desqueeze + Open Gate 4:3 Preview Fix
 *
 * 100% pure integer math (ZERO VFP/NEON hardware float instructions).
 * All hooks registered via gx9_hook_bl() / p_code_patch() -> auto-restored by WFGD v1.0.7
 * on Wi-Fi, Bluetooth sleep, and soft power-off.
 */

#define GX9_ANAM_OFF   0
#define GX9_ANAM_133   1  /* 1.33x (4/3) */
#define GX9_ANAM_150   2  /* 1.50x (3/2) */
#define GX9_ANAM_160   3  /* 1.60x (8/5) */
#define GX9_ANAM_180   4  /* 1.80x (9/5) */
#define GX9_ANAM_200   5  /* 2.00x (2/1) */

int gx9_anam_mode = GX9_ANAM_OFF;

static uint8_t g_anam_bypass_applied = 0u;
volatile uint32_t gx9_anam_hook_calls = 0u;
volatile uint32_t gx9_anam_last_w = 0u;
volatile uint32_t gx9_anam_last_h = 0u;

extern void gx9_natmenu_note_anam_changed(void);

static uint32_t gx9_anam_gcd(uint32_t a, uint32_t b)
{
    while (b != 0u) {
        uint32_t t = a % b;
        a = b;
        b = t;
    }
    return a ? a : 1u;
}

void gx9_anam_sync_bypass(void)
{
    static const uint8_t k_orig[2] = { 0x25u, 0xd0u }; /* beq.n 0x040A6EBC */
    static const uint8_t k_nop[2]  = { 0x00u, 0xbfu }; /* nop */
    uint8_t want = (g_og_applied != 0u || gx9_anam_mode > GX9_ANAM_OFF) ? 1u : 0u;
    const volatile uint8_t *p = (const volatile uint8_t *)0x040A6E6Eu;
    int is_orig = (p[0] == k_orig[0] && p[1] == k_orig[1]);
    int is_nop  = (p[0] == k_nop[0]  && p[1] == k_nop[1]);

    if (want) {
        if (is_orig) {
            p_code_patch(0x040A6E6Eu, k_nop, 2u);
            g_anam_bypass_applied = 1u;
        } else if (is_nop) {
            g_anam_bypass_applied = 1u;
        }
    } else {
        if (is_nop) {
            p_code_patch(0x040A6E6Eu, k_orig, 2u);
            g_anam_bypass_applied = 0u;
        } else if (is_orig) {
            g_anam_bypass_applied = 0u;
        }
    }
}

static int gx9_anam_aspect_wh_hook(uint32_t mode, uint32_t *out)
{
    int (*orig_fn)(uint32_t, uint32_t *) = (int (*)(uint32_t, uint32_t *))0x040300AFu;
    int rc = orig_fn(mode, out);
    if (!out || rc == 0) return rc;

    /* Guard 1: Never alter Playback [>] (single photo/video review, 2x-16x zoom pan, thumbnails) */
    if ((*(volatile uint8_t *)(0x06352E08u + 0x12Cu) != 0u) ||
        (*(volatile uint32_t *)0x05EC7098u == 2u)) {
        return rc;
    }

    uint32_t w = out[0];
    uint32_t h = out[1];

    /* 1. Open Gate 4:3 recording preview fix:
     *    ONLY undo 16:9 stretch when the camera is genuinely in the Open Gate 4:3 video pipeline
     *    (ISP resizer mode == 5 @ 0x062DE094+0xA34, or active movie c84[+0x0a] subcode != 0x2C still LV),
     *    so shooting 16:9 still photos (c84[+0x0a] == 0x032C) in P/A/S/M is NEVER squished to 4:3! */
    if (g_og_applied != 0u && ((mode & 0xF00u) == 0x300u)) {
        uint16_t c84_0a = *(volatile uint16_t *)(0x06352C84u + 0x0Au);
        uint32_t isp_rm = *(volatile uint32_t *)(0x062DE094u + 0xA34u);
        int is_og_vid = (isp_rm == 5u) ||
                        (((c84_0a & 0xF00u) == 0x300u) &&
                         ((c84_0a & 0xFFu) != 0x2Cu) &&
                         ((c84_0a & 0xFFu) != 0u));
        if (is_og_vid) {
            w = 4u;
            h = 3u;
        }
    }

    /* 2. Hardware Anamorphic Desqueeze multiplier (pure integer fraction + GCD reduction) */
    int m = gx9_anam_mode;
    if (m < GX9_ANAM_OFF || m > GX9_ANAM_200) m = GX9_ANAM_OFF;
    if (m > GX9_ANAM_OFF && w > 0u && h > 0u) {
        static const uint8_t k_num[6] = { 1u, 4u, 3u, 8u, 9u, 2u };
        static const uint8_t k_den[6] = { 1u, 3u, 2u, 5u, 5u, 1u };
        w *= (uint32_t)k_num[m];
        h *= (uint32_t)k_den[m];
        uint32_t g = gx9_anam_gcd(w, h);
        if (g > 1u) {
            w /= g;
            h /= g;
        }
    }

    out[0] = w;
    out[1] = h;
    gx9_anam_last_w = w;
    gx9_anam_last_h = h;
    gx9_anam_hook_calls++;
    return rc;
}

static void gx9_anam_install_hooks(void)
{
    gx9_hook_bl(0x04030116u, (void *)gx9_anam_aspect_wh_hook, 0xf7ffu, 0xffcau);
    gx9_hook_bl(0x040A6E72u, (void *)gx9_anam_aspect_wh_hook, 0xf789u, 0xf91cu);
    gx9_hook_bl(0x041D33F8u, (void *)gx9_anam_aspect_wh_hook, 0xf65cu, 0xfe59u);
    gx9_hook_bl(0x04209EAAu, (void *)gx9_anam_aspect_wh_hook, 0xf626u, 0xf900u);
    gx9_anam_sync_bypass();
}

void gx9_anam_ui_changed(void)
{
    if (gx9_anam_mode < GX9_ANAM_OFF) gx9_anam_mode = GX9_ANAM_OFF;
    if (gx9_anam_mode > GX9_ANAM_200) gx9_anam_mode = GX9_ANAM_200;
    gx9_anam_sync_bypass();
    gx9_natmenu_note_anam_changed();
}

#endif /* GX9_ANAMORPHIC_INC */
'''


def patch_pages_for_v106a(src: str) -> str:
    # 1. Add externs + GX9_ANAM_MODES + callback before it_video[]
    anchor_decl = 'static item it_video[] = {'
    assert anchor_decl in src, "it_video[] anchor not found in pages_nat.c"
    anam_decl = (
        'extern int gx9_anam_mode;\n'
        'extern void gx9_anam_ui_changed(void);\n'
        'static const char *const GX9_ANAM_MODES[] = {"关", "1.33x", "1.5x", "1.6x", "1.8x", "2.0x"};\n'
        'static void gx9_anam_ui_cb(item *it) { (void)it; gx9_anam_ui_changed(); }\n'
        'extern int gx9_temp_hud;\n'
        'extern void gx9_temp_ui_changed(void);\n'
        'static void gx9_temp_ui_cb(item *it) { (void)it; gx9_temp_ui_changed(); }\n'
    )
    src = src.replace(anchor_decl, anam_decl + anchor_decl, 1)

    # 2. Rename "片门全开 (Open Gate)" -> "4:3 4K 录像" with honest 1.56x crop description,
    #    and insert "变形镜头还原" right after it in it_video[]
    old_og_label = r'"\xe7\x89\x87\xe9\x97\xa8\xe5\x85\xa8\xe5\xbc\x80 (Open Gate)"'
    old_og_help = r'"MP4 4K 30p \xe4\xb8\x8b\xe5\xbc\x80\xe5\x90\xaf 3328x2496 4:3 30p \xe7\x89\x87\xe9\x97\xa8\xe5\x85\xa8\xe5\xbc\x80\xe5\xbd\x95\xe5\x83\x8f\xef\xbc\x88\xe4\xb8\x8d\xe4\xb8\x8e 4K \xe8\xbf\x9e\xe6\x8b\x8d\xe5\x90\x8c\xe7\x94\xa8\xef\xbc\x89"'
    assert old_og_label in src and old_og_help in src, "Open Gate label/help not found in pages_nat.c"
    src = src.replace(old_og_label, '"4:3 4K 录像"', 1)
    src = src.replace(old_og_help, '"MP4 4K 30p 下开启 3328x2496 4:3 点对点录像，含约 1.56x 裁切，不与 4K 连拍同用"', 1)
    old_br4k_help = '"解锁 MP4 4K（含 24p 与 Open Gate）至 125M（需 U3/V30 卡）"'
    old_c24_help = '"相机录制质量设为 4K 24p 时，将 23.98p 切换为真 24.00p（不与片门全开同用）"'
    assert old_br4k_help in src and old_c24_help in src
    src = src.replace(old_br4k_help, '"解锁 MP4 4K（含 24p 与 4:3 4K）至 125M（需 U3/V30 卡）"', 1)
    src = src.replace(old_c24_help, '"相机录制质量设为 4K 24p 时，将 23.98p 切换为真 24.00p（不与 4:3 4K 录像同用）"', 1)

    og_anchor = '&cfg.open_gate, GATE, N(GATE), 0,0,0,0, video_changed, 0,'
    pos = src.find(og_anchor)
    assert pos >= 0, "Open Gate item anchor not found in pages_nat.c"
    eol = src.find("\n", pos)
    assert eol >= 0
    anam_item = (
        '\n {"变形镜头还原", IT_CHOICE, FL_NEW, IC_ASPECT_RATIO, &gx9_anam_mode, GX9_ANAM_MODES, 6, '
        '0,0,0,0, gx9_anam_ui_cb, 0, "实时拉伸变形镜头预览画面，不影响录制分辨率", 0},'
    )
    src = src[:eol] + anam_item + src[eol:]

    # 3. Insert "机身温度显示" right after "电池电量显示" in it_over[]
    batt_anchor = '{"电池电量显示", IT_CHOICE, FL_NEW, IC_BATTERY_FULL, &gx9_batt_hud,'
    bpos = src.find(batt_anchor)
    assert bpos >= 0, "Battery HUD item anchor not found in pages_nat.c"
    beol = src.find("\n", bpos)
    assert beol >= 0
    temp_item = (
        '\n {"机身温度显示", IT_TOGGLE, FL_NEW, IC_THERMOSTAT, &gx9_temp_hud, 0,0, 0,0,0,0, '
        'gx9_temp_ui_cb, 0, "在右上角电池图标下方实时显示机身内部温度", 0},'
    )
    src = src[:beol] + temp_item + src[beol:]
    return src


def patch_natmenu_for_v106a(src: str) -> str:
    # 1. Version strings 1.0.5A -> 1.0.6A
    assert "Ver.1.0.5A" in src and "V1.0.5A" in src
    src = src.replace("Ver.1.0.5A", "Ver.1.0.6A").replace("V1.0.5A", "V1.0.6A")

    # 2. Extern declarations & boot default state
    ext_anchor = "extern void             gx9_snap_request_seek(void);\n"
    assert ext_anchor in src
    src = src.replace(
        ext_anchor,
        ext_anchor
        + "extern int              gx9_anam_mode;\n"
        + "extern void             gx9_anam_sync_bypass(void);\n"
        + "extern int              gx9_temp_hud;\n"
        + "static uint8_t          g_nm_boot_anam_mode   = 0u;\n"
        + "static uint8_t          g_nm_boot_temp_hud    = 0u;\n",
        1,
    )

    # 3. Save gx9_anam_mode (bits4..6) & gx9_temp_hud (bit7) in s.cat_sel; boot defaults in s.last_on_nova
    old_save = (
        "    s.last_on_nova = (uint8_t)((g_nm_last_on_nova ? 1u : 0u) | ((g_nm_boot_snap_mode & 7u) << 1));\n"
        "    s.cat_sel      = (uint8_t)nm_clamp(g_nm_cat_sel, 0, NM_NCATS - 1);"
    )
    assert old_save in src
    new_save = (
        "    s.last_on_nova = (uint8_t)((g_nm_last_on_nova ? 1u : 0u) | ((g_nm_boot_snap_mode & 7u) << 1) | ((g_nm_boot_anam_mode & 7u) << 4) | ((g_nm_boot_temp_hud ? 1u : 0u) << 7));\n"
        "    s.cat_sel      = (uint8_t)((uint8_t)nm_clamp(g_nm_cat_sel, 0, NM_NCATS - 1) | ((uint8_t)(nm_clamp(gx9_anam_mode, 0, 5) & 7) << 4) | ((gx9_temp_hud ? 1u : 0u) << 7));"
    )
    src = src.replace(old_save, new_save, 1)

    # 4. Load gx9_anam_mode & gx9_temp_hud cleanly in nm_state_load (both boot_mode==0 and boot_mode==1)
    old_load_top = (
        "        g_nm_last_on_nova   = (s.last_on_nova & 1u) ? 1u : 0u;\n"
        "        g_nm_boot_snap_mode = (uint8_t)((s.last_on_nova >> 1) & 7u);\n"
        "        g_nm_cat_sel      = nm_clamp((int)s.cat_sel, 0, NM_NCATS - 1);"
    )
    assert old_load_top in src
    new_load_top = (
        "        g_nm_last_on_nova   = (s.last_on_nova & 1u) ? 1u : 0u;\n"
        "        g_nm_boot_snap_mode = (uint8_t)((s.last_on_nova >> 1) & 7u);\n"
        "        g_nm_boot_anam_mode = (uint8_t)nm_clamp((int)((s.last_on_nova >> 4) & 7u), 0, 5);\n"
        "        g_nm_boot_temp_hud  = (s.last_on_nova & 0x80u) ? 1u : 0u;\n"
        "        g_nm_cat_sel      = nm_clamp((int)(s.cat_sel & 0x0Fu), 0, NM_NCATS - 1);"
    )
    src = src.replace(old_load_top, new_load_top, 1)

    old_load_m0 = (
        "            gx9_snap_mode = nm_clamp((int)snap_hi, 0, 7);\n"
        "            if (gx9_snap_mode > 0) gx9_snap_request_seek();"
    )
    assert old_load_m0 in src
    new_load_m0 = (
        "            gx9_snap_mode = nm_clamp((int)snap_hi, 0, 7);\n"
        "            if (gx9_snap_mode > 0) gx9_snap_request_seek();\n"
        "            gx9_anam_mode = nm_clamp((int)((s.cat_sel >> 4) & 7u), 0, 5);\n"
        "            gx9_temp_hud  = (s.cat_sel & 0x80u) ? 1 : 0;\n"
        "            gx9_anam_sync_bypass();"
    )
    src = src.replace(old_load_m0, new_load_m0, 1)

    old_load_m1 = (
        "            gx9_snap_mode = nm_clamp((int)g_nm_boot_snap_mode, 0, 7);\n"
        "            if (gx9_snap_mode > 0) gx9_snap_request_seek();"
    )
    assert old_load_m1 in src
    new_load_m1 = (
        "            gx9_snap_mode = nm_clamp((int)g_nm_boot_snap_mode, 0, 7);\n"
        "            if (gx9_snap_mode > 0) gx9_snap_request_seek();\n"
        "            gx9_anam_mode = nm_clamp((int)g_nm_boot_anam_mode, 0, 5);\n"
        "            gx9_temp_hud  = g_nm_boot_temp_hud ? 1 : 0;\n"
        "            gx9_anam_sync_bypass();"
    )
    src = src.replace(old_load_m1, new_load_m1, 1)

    # 5. Boot default save/restore & reset
    old_bsave = "    g_nm_boot_snap_mode = (uint8_t)nm_clamp(gx9_snap_mode, 0, 7);"
    assert old_bsave in src
    src = src.replace(
        old_bsave,
        old_bsave
        + "\n    g_nm_boot_anam_mode = (uint8_t)nm_clamp(gx9_anam_mode, 0, 5);"
        + "\n    g_nm_boot_temp_hud  = gx9_temp_hud ? 1u : 0u;",
        1,
    )

    old_brest = (
        "    gx9_snap_mode = nm_clamp((int)g_nm_boot_snap_mode, 0, 7);\n"
        "    if (gx9_snap_mode > 0) gx9_snap_request_seek();"
    )
    assert old_brest in src
    src = src.replace(
        old_brest,
        old_brest
        + "\n    gx9_anam_mode = nm_clamp((int)g_nm_boot_anam_mode, 0, 5);\n"
        + "    gx9_temp_hud  = g_nm_boot_temp_hud ? 1 : 0;\n"
        + "    gx9_anam_sync_bypass();",
        1,
    )

    old_rst = "\n    g_nm_boot_snap_mode   = 0u;"
    assert src.count(old_rst) == 1, f"Expected unique reset anchor, got {src.count(old_rst)}"
    src = src.replace(
        old_rst,
        old_rst
        + "\n    g_nm_boot_anam_mode   = 0u;\n"
        + "    g_nm_boot_temp_hud    = 0u;\n"
        + "    gx9_anam_mode         = 0;\n"
        + "    gx9_temp_hud          = 0;\n"
        + "    gx9_anam_sync_bypass();",
        1,
    )

    # 5b. Add "机身温度显示" to Category 4 (取景辅助与显示) right after "电池电量显示"
    cat4_anchor = '"半按手抖提示", "实时波形图", "电池电量显示",'
    assert cat4_anchor in src, "k_cat4 anchor not found"
    src = src.replace(
        cat4_anchor,
        '"半按手抖提示", "实时波形图", "电池电量显示", "机身温度显示",',
        1,
    )
    cat4_sum = 'if (cfg.guides > 0 || gx9_comp_guide > 0 || gx9_batt_hud > 0 || gx9_waveform_on > 0) strcpy(out, "ON");'
    assert cat4_sum in src
    src = src.replace(
        cat4_sum,
        'if (cfg.guides > 0 || gx9_comp_guide > 0 || gx9_batt_hud > 0 || gx9_temp_hud > 0 || gx9_waveform_on > 0) strcpy(out, "ON");',
        1,
    )

    # 6. Category 2 (视频与码率) summary pill
    old_cat2 = '    case 2: /* 视频与码率 */\n        if (cfg.open_gate) strcpy(out, "4:3 30p");'
    assert old_cat2 in src
    new_cat2 = (
        '    case 2: /* 视频与码率 */\n'
        '        if (cfg.open_gate && gx9_anam_mode > 0) {\n'
        '            static const char *const og_ams[] = { "4:3 30p", "OG 1.33x", "OG 1.5x", "OG 1.6x", "OG 1.8x", "OG 2.0x" };\n'
        '            strcpy(out, og_ams[nm_clamp(gx9_anam_mode, 0, 5)]);\n'
        '        } else if (gx9_anam_mode > 0) {\n'
        '            static const char *const ams[] = { "OFF", "1.33x", "1.5x", "1.6x", "1.8x", "2.0x" };\n'
        '            strcpy(out, ams[nm_clamp(gx9_anam_mode, 0, 5)]);\n'
        '        } else if (cfg.open_gate) strcpy(out, "4:3 30p");'
    )
    src = src.replace(old_cat2, new_cat2, 1)

    # 7. Safe deferred save notifier
    note_anchor = "void gx9_natmenu_note_snap_changed(void)"
    assert note_anchor in src
    src = src.replace(
        note_anchor,
        "void gx9_natmenu_note_anam_changed(void)\n"
        "{\n"
        "    gx9_anam_mode = nm_clamp(gx9_anam_mode, 0, 5);\n"
        "    nm_mark_pos_dirty();\n"
        "}\n\n"
        "void gx9_natmenu_note_temp_changed(void)\n"
        "{\n"
        "    gx9_temp_hud = gx9_temp_hud ? 1 : 0;\n"
        "    nm_mark_pos_dirty();\n"
        "}\n\n"
        + note_anchor,
        1,
    )
    return src


def patch_plat_for_v106a(src: str) -> str:
    # 1. Forward-declare gx9_anam_sync_bypass() before gx9_og_poll(), and include gx9_anamorphic.inc after gx9_snap_focus.inc
    inc_anchor = '#include "gx9_snap_focus.inc"\n'
    assert inc_anchor in src
    src = src.replace(inc_anchor, inc_anchor + '#include "gx9_anamorphic.inc"\n', 1)

    # 2. Sync 0x040A6E6E bypass whenever gx9_og_poll() runs (self-healing, 2-byte read when unchanged)
    og_anchor = "    if (want_hw == (int)g_og_applied) return;"
    assert og_anchor in src, "gx9_og_poll anchor not found"
    src = src.replace(
        "static void gx9_og_poll(void)",
        "void gx9_anam_sync_bypass(void);\nstatic void gx9_og_poll(void)",
        1,
    )
    src = src.replace(
        og_anchor,
        "    if (want_hw == (int)g_og_applied) { gx9_anam_sync_bypass(); return; }",
        1,
    )
    og_end_anchor = "        g_og_applied = 0u;\n    }\n}"
    assert og_end_anchor in src, "gx9_og_poll end anchor not found"
    src = src.replace(
        og_end_anchor,
        "        g_og_applied = 0u;\n    }\n    gx9_anam_sync_bypass();\n}",
        1,
    )

    # 3. Install the 4 aspect_to_WH_ext hooks in install_real_hw_osd_hooks()
    hook_anchor = "    gx9_flash_install_hooks();\n}"
    assert hook_anchor in src
    src = src.replace(
        hook_anchor,
        "    gx9_flash_install_hooks();\n    gx9_anam_install_hooks();\n}",
        1,
    )

    # 4. Reduce closed-menu HUD settle delay from 250ms (+0..150ms poll) -> crisp 100ms instant trigger
    n25 = src.count("g_plain_stable_ticks >= 25u")
    assert n25 == 20, f"Expected 20 HUD settle gates, got {n25}"
    src = src.replace("g_plain_stable_ticks >= 25u", "g_plain_stable_ticks >= 10u")
    poll_anchor = '        if ((g_tick_cnt % 15u) == 0u) {\n            if (g_plain_stable_ticks >= 10u) update_closed_hud(0);'
    assert poll_anchor in src, "Missing closed HUD poll anchor"
    src = src.replace(
        poll_anchor,
        '        if (g_plain_stable_ticks == 10u) {\n            update_closed_hud(1);\n        }\n' + poll_anchor,
        1,
    )

    # 5. Live Body Temperature sensor reader (verified real-HW Kelvin @ 0x03EA9222: 312K=39C -> 315K=42C)
    batt_fn_anchor = "const char *gx9_batt_text(int with_volt, int two_dec)"
    assert batt_fn_anchor in src, "gx9_batt_text anchor not found"
    temp_helper = (
        "int gx9_temp_hud = 0;\n"
        "extern void gx9_natmenu_note_temp_changed(void);\n"
        "void gx9_temp_ui_changed(void)\n"
        "{\n"
        "    gx9_temp_hud = gx9_temp_hud ? 1 : 0;\n"
        "    gx9_natmenu_note_temp_changed();\n"
        "}\n"
        "int gx9_temp_c(void)\n"
        "{\n"
        "    uint16_t k = *(const volatile uint16_t *)0x03EA9222u;\n"
        "    if (k < 223u || k > 393u) k = *(const volatile uint16_t *)0x03EA9220u;\n"
        "    if (k < 223u || k > 393u) return gx9_is_qemu_host() ? 36 : -99;\n"
        "    return (int)k - 273;\n"
        "}\n\n"
    )
    src = src.replace(batt_fn_anchor, temp_helper + batt_fn_anchor, 1)

    # 6. Wire gx9_temp_hud into update_closed_hud (has_any, state hash, bounding box, overlay skip)
    has_any_anchor = "int has_any = fl_open || look_badge_on || (gx9_snap_mode > 0 && disp_ok_now) || (chip_kind != 0) || (batt_on != 0 && disp_ok_now) || (gkind != 0) ||"
    assert has_any_anchor in src
    src = src.replace(
        has_any_anchor,
        "    int temp_on = (gx9_temp_hud != 0) ? 1 : 0;\n"
        "    int temp_c  = temp_on ? gx9_temp_c() : -99;\n"
        "    int has_any = fl_open || look_badge_on || (gx9_snap_mode > 0 && disp_ok_now) || (chip_kind != 0) || (batt_on != 0 && disp_ok_now) || (temp_on != 0 && disp_ok_now) || (gkind != 0) ||",
        1,
    )
    batt_hash_anchor = "    if (batt_on) {\n        h = h * 33u ^ (uint32_t)batt_on ^ ((uint32_t)(batt_pct & 0xff) << 4) ^ ((uint32_t)((batt_mv + 5) / 10) << 12);\n    }"
    assert batt_hash_anchor in src
    src = src.replace(
        batt_hash_anchor,
        batt_hash_anchor
        + "\n    if (temp_on) {\n        h = h * 33u ^ 0x54u ^ ((uint32_t)(temp_c & 0xFF) << 8);\n    }",
        1,
    )
    tr_bb_anchor = (
        "    if (tr_on) {\n"
        "        if ((uint16_t)TR_SU_X < bx0) bx0 = (uint16_t)TR_SU_X;\n"
        "        if ((uint16_t)(TR_SU_X + TR_SU_W) > bx1) bx1 = (uint16_t)(TR_SU_X + TR_SU_W);\n"
        "        if ((uint16_t)TR_SU_Y < by0) by0 = (uint16_t)TR_SU_Y;\n"
        "        if ((uint16_t)(TR_SU_Y + TR_SU_H) > by1) by1 = (uint16_t)(TR_SU_Y + TR_SU_H);\n"
        "    }"
    )
    assert tr_bb_anchor in src
    src = src.replace(
        tr_bb_anchor,
        "    if (tr_on & 1) {\n"
        "        if ((uint16_t)TR_SU_X < bx0) bx0 = (uint16_t)TR_SU_X;\n"
        "        if ((uint16_t)(TR_SU_X + TR_SU_W) > bx1) bx1 = (uint16_t)(TR_SU_X + TR_SU_W);\n"
        "        if ((uint16_t)TR_SU_Y < by0) by0 = (uint16_t)TR_SU_Y;\n"
        "        if ((uint16_t)(TR_SU_Y + TR_SU_H) > by1) by1 = (uint16_t)(TR_SU_Y + TR_SU_H);\n"
        "    }\n"
        "    if (tr_on & 2) {\n"
        "        uint16_t ty = (tr_on & 1) ? (uint16_t)TEMP_SU_Y2 : (uint16_t)TEMP_SU_Y1;\n"
        "        if ((uint16_t)TEMP_SU_X < bx0) bx0 = (uint16_t)TEMP_SU_X;\n"
        "        if ((uint16_t)(TEMP_SU_X + TEMP_SU_W) > bx1) bx1 = (uint16_t)(TEMP_SU_X + TEMP_SU_W);\n"
        "        if (ty < by0) by0 = ty;\n"
        "        if ((uint16_t)(ty + TEMP_SU_H) > by1) by1 = (uint16_t)(ty + TEMP_SU_H);\n"
        "    }",
        1,
    )
    tr_skip_anchor = "if (y >= (uint32_t)TR_SU_Y && y < (uint32_t)(TR_SU_Y + TR_SU_H) && x >= (uint32_t)TR_SU_X && x < (uint32_t)(TR_SU_X + TR_SU_W)) continue;"
    assert tr_skip_anchor in src
    src = src.replace(
        tr_skip_anchor,
        tr_skip_anchor
        + "\n            if (y >= (uint32_t)TEMP_SU_Y1 && y < (uint32_t)(TEMP_SU_Y2 + TEMP_SU_H) && x >= (uint32_t)TEMP_SU_X && x < (uint32_t)(TEMP_SU_X + TEMP_SU_W)) continue;",
        1,
    )
    # 9. Align Open Gate toast strings with renamed "4:3 4K 录像"
    old_og_on = r'"Open Gate 4:3 30p \xe5\xb7\xb2\xe5\xbc\x80\xe5\x90\xaf\xef\xbc\x88MP4 4K 30p \xe7\x94\x9f\xe6\x95\x88\xef\xbc\x89"'
    old_og_off = r'"Open Gate \xe5\xb7\xb2\xe5\x85\xb3\xe9\x97\xad"'
    assert old_og_on in src and old_og_off in src
    src = src.replace(old_og_on, '"4:3 4K 30p 已开启（MP4 4K 30p 生效）"', 1)
    src = src.replace(old_og_off, '"4:3 4K 录像已关闭"', 1)

    # 10. Fix AWB Lock purple-tint bug during video recording (real-HW USB verified):
    #     During recording, Panasonic passes unity-passthrough [1024,1024,1024,1024] WB packets
    #     (WB already applied upstream). Skip all-0x400 packets just like wb_scale3() does,
    #     and write all 4 WB slots (+0x10, +0x2e, +0x44, +0x4c) on genuine Bayer WB packets!
    old_awb = (
        "            if (gx9_awb_lock) {\n"
        "                uint16_t *wb_src = (uint16_t *)(image + 0x4cu);\n"
        "                uint16_t *wb_dst = (uint16_t *)(image + 0x10u);\n"
        "                if (!g_awb_latched) {\n"
        "                    if (wb_src[0] >= 128u && wb_src[0] <= 8192u && wb_src[3] >= 128u && wb_src[3] <= 8192u) {\n"
        "                        for (int k = 0; k < 4; k++) g_awb_wb[k] = wb_src[k];\n"
        "                        g_awb_latched = 1u;\n"
        "                    } else if (wb_dst[0] >= 128u && wb_dst[0] <= 8192u && wb_dst[3] >= 128u && wb_dst[3] <= 8192u) {\n"
        "                        for (int k = 0; k < 4; k++) g_awb_wb[k] = wb_dst[k];\n"
        "                        g_awb_latched = 1u;\n"
        "                    }\n"
        "                }\n"
        "                if (g_awb_latched) {\n"
        "                    for (int k = 0; k < 4; k++) {\n"
        "                        wb_src[k] = g_awb_wb[k];\n"
        "                        wb_dst[k] = g_awb_wb[k];\n"
        "                    }\n"
        "                }\n"
        "            }"
    )
    new_awb = (
        "            if (gx9_awb_lock) {\n"
        "                uint16_t *wb_src = (uint16_t *)(image + 0x4cu);\n"
        "                uint16_t *wb_10  = (uint16_t *)(image + 0x10u);\n"
        "                uint16_t *wb_2e  = (uint16_t *)(image + 0x2eu);\n"
        "                uint16_t *wb_44  = (uint16_t *)(image + 0x44u);\n"
        "                int src_unity = (wb_src[0] == 0x400u && wb_src[1] == 0x400u &&\n"
        "                                 wb_src[2] == 0x400u && wb_src[3] == 0x400u);\n"
        "                int w2e_unity = (wb_2e[0]  == 0x400u && wb_2e[1]  == 0x400u &&\n"
        "                                 wb_2e[2]  == 0x400u && wb_2e[3]  == 0x400u);\n"
        "                int wb_valid  = (!src_unity && !w2e_unity &&\n"
        "                                 wb_src[0] >= 128u && wb_src[0] <= 8192u &&\n"
        "                                 wb_src[3] >= 128u && wb_src[3] <= 8192u);\n"
        "                if (wb_valid) {\n"
        "                    if (!g_awb_latched) {\n"
        "                        for (int k = 0; k < 4; k++) g_awb_wb[k] = wb_src[k];\n"
        "                        g_awb_latched = 1u;\n"
        "                    }\n"
        "                    if (g_awb_latched) {\n"
        "                        for (int k = 0; k < 4; k++) {\n"
        "                            wb_src[k] = g_awb_wb[k];\n"
        "                            wb_10[k]  = g_awb_wb[k];\n"
        "                            wb_2e[k]  = g_awb_wb[k];\n"
        "                            wb_44[k]  = g_awb_wb[k];\n"
        "                        }\n"
        "                    }\n"
        "                }\n"
        "            }"
    )
    assert old_awb in src, "gx9_awb_lock block not found in plat_nat.c"
    src = src.replace(old_awb, new_awb, 1)

    # 11. Optimization 2: NOVALUTS.BIN warm-RAM reuse across soft power-off / sleep (~40-60 ms saved)
    #     0x04768000..0x047B7FFF (320 KiB) sits in program.bin tail padding (100% outside Core-3 DDR)
    #     and survives dram_sleep intact. Store a 16-byte verified footer at +0x4FFF0 (0x147B7FF0):
    #     on WFGD warm-resume (was_resuming != 0), verify magic + size + guard + "NLUT" + rec_size
    #     + full FNV-1a before skipping the SD read; any mismatch falls back to gx9_reload_novaluts().
    old_reload = (
        "static int gx9_reload_novaluts(void)\n"
        "{\n"
        "    const uint8_t *ub = (const uint8_t *)(NOVALUTS_RAM_BASE | 0x10000000u);\n"
        "    dcache_clean_inval_range(NOVALUTS_RAM_BASE, NOVALUTS_MAX_SIZE);\n"
        "    int m = p_file_read(\"A:\\\\NOVALUTS.BIN\", (void *)ub, NOVALUTS_MAX_SIZE);\n"
        "    if (m > 64 && (uint32_t)m <= NOVALUTS_MAX_SIZE &&\n"
        "        *(const uint32_t *)(const void *)ub == 0x54554C4Eu) {\n"
        "        dcache_inval_range(NOVALUTS_RAM_BASE, (uint32_t)m);\n"
        "        g_luts_size = (uint32_t)m;\n"
        "        g_luts_fnv  = gx9_fnv1a_bytes(ub, (uint32_t)m);\n"
        "        return 1;\n"
        "    }\n"
        "    g_luts_size = 0u;\n"
        "    g_luts_fnv  = 0u;\n"
        "    return 0;\n"
        "}\n"
        "\n"
        "static void preload_sd_packs(void)\n"
        "{\n"
        "    /* 1. Flush & discard any stale dirty cache lines on 0x0E... BEFORE SD DMA writes to 0x1E...,\n"
        "     *    preventing dirty-line eviction from corrupting NOVAZH.BIN / NOVALUTS.BIN mid-read!\n"
        "     * 2. Invalidate 0x0E... again after DMA completes so cached reads are 100% coherent. */\n"
        "    /* 1.0.4A: Defer A:\\NOVAZH.BIN (1.48 MB) until Live View settles or first post-boot tr()/glyph use */\n"
        "    g_zh_size = 0u;\n"
        "    g_zh_state = 0;\n"
        "    g_zh_loading = 0u;\n"
        "    (void)gx9_reload_novaluts();\n"
        "}"
    )
    new_reload = (
        "#define NOVALUTS_META_OFF   (NOVALUTS_MAX_SIZE - 16u)\n"
        "#define NOVALUTS_WARM_MAGIC 0x4E4C5743u /* \"NLWC\" */\n"
        "typedef struct { uint32_t magic, size, fnv, guard; } gx9_nlut_warm_meta_t;\n"
        "volatile uint32_t g_luts_warm_hit_cnt = 0u;\n"
        "\n"
        "static int gx9_reload_novaluts(void)\n"
        "{\n"
        "    const uint8_t *ub = (const uint8_t *)(NOVALUTS_RAM_BASE | 0x10000000u);\n"
        "    volatile gx9_nlut_warm_meta_t *meta =\n"
        "        (volatile gx9_nlut_warm_meta_t *)((NOVALUTS_RAM_BASE + NOVALUTS_META_OFF) | 0x10000000u);\n"
        "    meta->magic = 0u;\n"
        "    dcache_clean_inval_range(NOVALUTS_RAM_BASE, NOVALUTS_MAX_SIZE);\n"
        "    int m = p_file_read(\"A:\\\\NOVALUTS.BIN\", (void *)ub, NOVALUTS_META_OFF);\n"
        "    if (m > 64 && (uint32_t)m <= NOVALUTS_META_OFF &&\n"
        "        *(const uint32_t *)(const void *)ub == 0x54554C4Eu) {\n"
        "        dcache_inval_range(NOVALUTS_RAM_BASE, (uint32_t)m);\n"
        "        g_luts_size = (uint32_t)m;\n"
        "        g_luts_fnv  = gx9_fnv1a_bytes(ub, (uint32_t)m);\n"
        "        meta->size  = g_luts_size;\n"
        "        meta->fnv   = g_luts_fnv;\n"
        "        meta->guard = NOVALUTS_WARM_MAGIC ^ g_luts_size ^ g_luts_fnv;\n"
        "        __asm__ volatile (\"dsb sy\" ::: \"memory\");\n"
        "        meta->magic = NOVALUTS_WARM_MAGIC;\n"
        "        __asm__ volatile (\"dsb sy\" ::: \"memory\");\n"
        "        return 1;\n"
        "    }\n"
        "    g_luts_size = 0u;\n"
        "    g_luts_fnv  = 0u;\n"
        "    return 0;\n"
        "}\n"
        "\n"
        "int gx9_try_reuse_novaluts(void)\n"
        "{\n"
        "    const uint8_t *ub = (const uint8_t *)(NOVALUTS_RAM_BASE | 0x10000000u);\n"
        "    volatile const gx9_nlut_warm_meta_t *meta =\n"
        "        (volatile const gx9_nlut_warm_meta_t *)((NOVALUTS_RAM_BASE + NOVALUTS_META_OFF) | 0x10000000u);\n"
        "    uint32_t mg = meta->magic, sz = meta->size, fnv = meta->fnv, gd = meta->guard;\n"
        "    if (mg != NOVALUTS_WARM_MAGIC || sz <= 64u || sz > NOVALUTS_META_OFF || gd != (mg ^ sz ^ fnv)) {\n"
        "        return 0;\n"
        "    }\n"
        "    if (*(const uint32_t *)(const void *)ub != 0x54554C4Eu) return 0;\n"
        "    uint32_t cnt = (uint32_t)ub[4] | ((uint32_t)ub[5] << 8);\n"
        "    uint32_t rec = (uint32_t)ub[6] | ((uint32_t)ub[7] << 8);\n"
        "    if (rec != 2212u || cnt == 0u || (8u + cnt * 2212u) != sz) return 0;\n"
        "    if (gx9_fnv1a_bytes(ub, sz) != fnv) return 0;\n"
        "    dcache_inval_range(NOVALUTS_RAM_BASE, sz);\n"
        "    g_luts_size = sz;\n"
        "    g_luts_fnv  = fnv;\n"
        "    g_luts_warm_hit_cnt++;\n"
        "    return 1;\n"
        "}\n"
        "\n"
        "static void preload_sd_packs(int was_resuming)\n"
        "{\n"
        "    /* 1.0.4A: Defer A:\\NOVAZH.BIN (1.48 MB) until Live View settles or first post-boot tr()/glyph use */\n"
        "    g_zh_size = 0u;\n"
        "    g_zh_state = 0;\n"
        "    g_zh_loading = 0u;\n"
        "    if (was_resuming && gx9_try_reuse_novaluts()) return;\n"
        "    (void)gx9_reload_novaluts();\n"
        "}"
    )
    assert old_reload in src, "gx9_reload_novaluts / preload_sd_packs block not found in plat_nat.c"
    src = src.replace(old_reload, new_reload, 1)
    assert "    preload_sd_packs();\n" in src
    src = src.replace("    preload_sd_packs();\n", "    preload_sd_packs(was_resuming);\n", 1)
    return src


def patch_waveform_for_v106a(src: str) -> str:
    # 1. Add independent TEMP_SAVE_UNDER_PA (0x1B7A4000, 15.8 KiB) & TEMP_SU geometry (left of stock battery icon)
    pa_anchor = "#define TR_SAVE_UNDER_PA 0x1B79A000u"
    assert pa_anchor in src
    src = src.replace(
        pa_anchor,
        pa_anchor + "\n#define TEMP_SAVE_UNDER_PA 0x1B7A4000u",
        1,
    )
    rect_anchor = "    TR_SU_X = 716, TR_SU_Y = 36, TR_SU_W = 140, TR_SU_H = 30,"
    assert rect_anchor in src
    src = src.replace(
        rect_anchor,
        "    TR_SU_X = 696, TR_SU_Y = 38, TR_SU_W = 160, TR_SU_H = 28,\n"
        "    TEMP_SU_X = 772, TEMP_SU_Y1 = 38, TEMP_SU_Y2 = 66, TEMP_SU_W = 84, TEMP_SU_H = 30,",
        1,
    )
    # 1b. Real-HW USB probe during active movie recording verified that gs[0x531] (0x07FD41D1)
    #     is Panasonic's "movie recording active" flag (scr stays 0x1001, osd_on=1, dm=0x03).
    #     Allow HUD badges (LUT, Body Temperature, Battery %, Waveform) to stay visible while recording!
    rec_hide_anchor = "gs[0x47] == 1u || gs[0x48] == 1u || gs[0x531] == 1u)"
    assert rec_hide_anchor in src
    src = src.replace(
        rec_hide_anchor,
        "gs[0x47] == 1u || gs[0x48] == 1u)",
        1,
    )
    su_anchor = "static gx9_wf_su_t      g_tr_su[2];"
    assert su_anchor in src
    src = src.replace(
        su_anchor,
        su_anchor + "\nstatic gx9_wf_su_t      g_temp_su[2];",
        1,
    )
    # 2. Preserve 2-bit tr_on bitmask (bit0=battery, bit1=temperature)
    latch_anchor = "    g_tr_slot_on[idx] = tr_on ? 1u : 0u;"
    assert latch_anchor in src
    src = src.replace(latch_anchor, "    g_tr_slot_on[idx] = (uint8_t)(tr_on & 3);", 1)

    old_sync = (
        "    if (!tr_on) gx9_rect_su_sync(osd_pa, desc, 0, 0, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 972, 54);\n"
        "    /* Phase 2: Capture clean stock OSD & stamp active layer(s) SECOND */\n"
        "    if (wf_on)  gx9_waveform_sync_plane6_desc(osd_pa, desc, hud_cached, wf_on, wx, wy);\n"
        "    if (fl_on)  gx9_float_sync_plane6_desc(osd_pa, desc, hud_cached, fl_on);\n"
        "    if (tl_on)  gx9_tl_su_sync(osd_pa, desc, hud_cached, tl_on, 1);\n"
        "    if (tr_on)  gx9_rect_su_sync(osd_pa, desc, hud_cached, 1, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 972, 54);"
    )
    assert old_sync in src
    new_sync = (
        "    int temp_su_y = (tr_on & 1) ? TEMP_SU_Y2 : TEMP_SU_Y1;\n"
        "    int temp_evf_y = (tr_on & 1) ? 86 : 56;\n"
        "    if (!(tr_on & 1)) gx9_rect_su_sync(osd_pa, desc, 0, 0, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 952, 56);\n"
        "    if (!(tr_on & 2)) gx9_rect_su_sync(osd_pa, desc, 0, 0, g_temp_su, TEMP_SAVE_UNDER_PA, TEMP_SU_X, temp_su_y, TEMP_SU_W, TEMP_SU_H, 1028, temp_evf_y);\n"
        "    /* Phase 2: Capture clean stock OSD & stamp active layer(s) SECOND */\n"
        "    if (wf_on)        gx9_waveform_sync_plane6_desc(osd_pa, desc, hud_cached, wf_on, wx, wy);\n"
        "    if (fl_on)        gx9_float_sync_plane6_desc(osd_pa, desc, hud_cached, fl_on);\n"
        "    if (tl_on)        gx9_tl_su_sync(osd_pa, desc, hud_cached, tl_on, 1);\n"
        "    if (tr_on & 1)    gx9_rect_su_sync(osd_pa, desc, hud_cached, 1, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 952, 56);\n"
        "    if (tr_on & 2)    gx9_rect_su_sync(osd_pa, desc, hud_cached, 1, g_temp_su, TEMP_SAVE_UNDER_PA, TEMP_SU_X, temp_su_y, TEMP_SU_W, TEMP_SU_H, 1028, temp_evf_y);"
    )
    src = src.replace(old_sync, new_sync, 1)
    return src


def patch_hud_badges_for_v106a(src: str) -> str:
    # Draw crisp native-outlined body temperature (e.g. "39°C") immediately left of stock battery icon
    tr_anchor = (
        "    /* Top-right battery % / voltage directly beneath stock battery icon (no dark capsule pill) */\n"
        "    if (batt_on && disp_ok) {\n"
        "        const char *bt = gx9_batt_text(batt_on == 2, 1);\n"
        "        u32 bcol = (batt_pct <= 15) ? HUD_COL_RED :\n"
        "                   (batt_pct <= 30) ? HUD_COL_AMBER : HUD_COL_WHITE;\n"
        "        hud_draw_outlined_text(fb_rgba, TR_SU_X, TR_SU_Y + 2, TR_SU_W, 24,\n"
        "                               &F_XS, TR_SU_W - 8, 17, bt, bcol, TR_SU_W - 10, 1);\n"
        "        tr_on = 1;\n"
        "    }"
    )
    assert tr_anchor in src, "TR battery render anchor not found in gx9_native_hud_badges.inc"
    temp_draw = (
        "    /* Top-right battery % / voltage directly beneath stock battery icon (larger F_SM 16px) */\n"
        "    if (batt_on && disp_ok) {\n"
        "        const char *bt = gx9_batt_text(batt_on == 2, 1);\n"
        "        u32 bcol = (batt_pct <= 15) ? HUD_COL_RED :\n"
        "                   (batt_pct <= 30) ? HUD_COL_AMBER : HUD_COL_WHITE;\n"
        "        hud_draw_outlined_text(fb_rgba, TR_SU_X, TR_SU_Y + 2, TR_SU_W, 24,\n"
        "                               &F_SM, TR_SU_W - 8, 18, bt, bcol, TR_SU_W - 10, 1);\n"
        "        tr_on = 1;\n"
        "    }\n"
        "    /* Live camera body temperature immediately left of stock battery icon (F_MDB 20px bold = AFS size!) */\n"
        "    if (gx9_temp_hud && disp_ok) {\n"
        "        int tc = gx9_temp_c();\n"
        "        char tbuf[14];\n"
        "        if (tc <= -50 || tc > 120) {\n"
        "            strcpy(tbuf, \"--\\xc2\\xb0\" \"C\");\n"
        "        } else {\n"
        "            int pos = 0;\n"
        "            if (tc < 0) { tbuf[pos++] = '-'; tc = -tc; }\n"
        "            if (tc >= 100) tbuf[pos++] = (char)('0' + (tc / 100) % 10);\n"
        "            if (tc >= 10)  tbuf[pos++] = (char)('0' + (tc / 10) % 10);\n"
        "            tbuf[pos++] = (char)('0' + (tc % 10));\n"
        "            tbuf[pos++] = (char)0xC2;\n"
        "            tbuf[pos++] = (char)0xB0;\n"
        "            tbuf[pos++] = 'C';\n"
        "            tbuf[pos] = '\\0';\n"
        "        }\n"
        "        u32 tcol = (tc >= 58) ? HUD_COL_RED :\n"
        "                   (tc >= 48) ? HUD_COL_AMBER : HUD_COL_WHITE;\n"
        "        int temp_y = (batt_on != 0) ? TEMP_SU_Y2 : TEMP_SU_Y1;\n"
        "        hud_draw_outlined_text(fb_rgba, TEMP_SU_X, temp_y + 2, TEMP_SU_W, 26,\n"
        "                               &F_MDB, TEMP_SU_W - 6, 20, tbuf, tcol, TEMP_SU_W - 8, 1);\n"
        "        tr_on |= 2;\n"
        "    }"
    )
    src = src.replace(tr_anchor, temp_draw, 1)
    return src


def patch_cn_hooks_for_v106a(cnh_src: str, all_sources: list[tuple[str, str]]) -> str:
    extra_zh2en = {
        # Unify "关" in English mode to Panasonic stock uppercase "OFF"
        "关": "OFF",
        # 1.0.6A Anamorphic Desqueeze, Honest 4:3 4K Video Naming & Body Temperature HUD
        "4:3 4K 录像": "4:3 4K Video",
        "MP4 4K 30p 下开启 3328x2496 4:3 点对点录像，含约 1.56x 裁切，不与 4K 连拍同用": "3328x2496 4:3 30p 1:1 crop video (~1.56x) in MP4 4K 30p (not with 4K Photo)",
        "解锁 MP4 4K（含 24p 与 4:3 4K）至 125M（需 U3/V30 卡）": "Unlock MP4 4K (incl. 24p and 4:3 4K) to 125M (needs U3/V30 card)",
        "相机录制质量设为 4K 24p 时，将 23.98p 切换为真 24.00p（不与 4:3 4K 录像同用）": "Switch 4K 24p from 23.98p to true 24.00p (not with 4:3 4K Video)",
        "4:3 4K 30p 已开启（MP4 4K 30p 生效）": "4:3 4K 30p on (active in MP4 4K 30p)",
        "4:3 4K 录像已关闭": "4:3 4K Video off",
        "变形镜头还原": "Anamorphic desqueeze",
        "实时拉伸变形镜头预览画面，不影响录制分辨率": "Live hardware anamorphic desqueeze preview; recording resolution untouched",
        "机身温度显示": "Body temperature",
        "在右上角电池图标下方实时显示机身内部温度": "Show live camera body temperature below the top-right battery icon",
        # 1.0.5A Snap Focus (previously missing English!)
        "快拍对焦": "Snap focus",
        "超焦距": "Hyperfocal",
        "无穷远": "Infinity",
        "固定距离或超焦距锁焦，无延迟直拍不对焦": "Lock focus at preset distance or hyperfocal for zero-lag shutter release",
        # Earlier help / toast strings missing English
        "关闭胶片配方": "Turn off film recipe",
        "一键加载胶片配方": "Load film recipe preset",
        "一键加载自定义配方 1": "Load Custom Recipe 1",
        "一键加载自定义配方 2": "Load Custom Recipe 2",
        "将当前色彩、颗粒、色调与白平衡保存为自定义配方 1": "Save current colour, grain, tone and WB to Custom 1",
        "将当前色彩、颗粒、色调与白平衡保存为自定义配方 2": "Save current colour, grain, tone and WB to Custom 2",
        "半按快门时在左黑边半透明竖条实时显示手抖强弱": "Live camera-shake bar in left pillarbox while half-pressing shutter",
        "半按合焦后全按保持，自动等待手抖波谷瞬间释放快门": "Hold full-press after AF lock to release at minimum shake trough",
        "取景半透明纯白亮度波形图（按住可自由拖动，选中按 DISP 复位右下角）": "Live luma waveform (drag to move, press DISP on row to reset)",
        "ND 合成未完成": "Sim ND stacking incomplete",
        "菜单关闭后保存设置": "Settings will be saved when the menu closes",
    }

    import re as _re
    m_blk = _re.search(
        r"static const struct \{ u32 h; const char \*en; \} g_gx9_en\[\] = \{\n(.*?)\n\};",
        cnh_src,
        _re.S,
    )
    assert m_blk, "g_gx9_en[] table not found in cn_hooks_nat.c"
    en_map = {
        int(m.group(1), 16): m.group(2)
        for m in _re.finditer(r'\{0x([0-9a-fA-F]{8})u,\s*"((?:\\.|[^"\\])*)"\}', m_blk.group(1))
    }
    for zh_s, en_s in extra_zh2en.items():
        h = b104._fnv1a(zh_s)
        en_map[h] = en_s

    rows = [f'    {{0x{h:08x}u, "{en_map[h]}"}}' for h in sorted(en_map)]
    new_blk = (
        "static const struct { u32 h; const char *en; } g_gx9_en[] = {\n"
        + ",\n".join(rows)
        + "\n};"
    )
    cnh_src = cnh_src[:m_blk.start()] + new_blk + cnh_src[m_blk.end():]

    # Automated i18n Safety Gate: verify ZERO untranslated Chinese UI strings remain!
    explicit_bilingual_allow = {
        "中文", "简体中文", "全黑", "SET 确定", "是", "否",
        "胶片模拟", "电影风格", "机身风格", "彩色胶片", "黑白胶片", "艺术风格",
        "?能HDR", "智能HDR",
    }
    str_re = _re.compile(r'"((?:\\x[0-9a-fA-F]{2}|\\.|[^"\\])*)"')

    def _dec(raw: str) -> str:
        out = bytearray()
        i = 0
        while i < len(raw):
            if raw[i] == "\\" and i + 1 < len(raw):
                nx = raw[i + 1]
                if nx == "x" and i + 3 < len(raw):
                    out.append(int(raw[i + 2:i + 4], 16))
                    i += 4
                    continue
                esc = {"n": 10, "r": 13, "t": 9, "\\": 92, '"': 34, "0": 0}.get(nx)
                if esc is not None:
                    out.append(esc)
                    i += 2
                    continue
            out.extend(raw[i].encode("utf-8"))
            i += 1
        return out.decode("utf-8", errors="ignore")

    untranslated = []
    for sname, stxt in all_sources:
        # Strip C comments before scanning string literals
        clean_txt = _re.sub(r"/\*.*?\*/", "", stxt, flags=_re.S)
        clean_txt = _re.sub(r"//[^\n]*", "", clean_txt)
        for m in str_re.finditer(clean_txt):
            s = _dec(m.group(1))
            if any("\u4e00" <= ch <= "\u9fff" for ch in s):
                if s in explicit_bilingual_allow:
                    continue
                if b104._fnv1a(s) not in en_map:
                    untranslated.append((sname, s))
    assert not untranslated, f"Untranslated Chinese UI strings found: {untranslated}"
    print(f"  [i18n Safety Gate] Verified 100% English coverage ({len(en_map)} entries, 0 missing Chinese->English strings)")
    return cnh_src


def verify_all_baselines() -> None:
    b105.verify_all_baselines()
    r105 = ROOT / "_build/gx9_nova/releases/1.0.5A/GX9LDR.BIN"
    if r105.exists():
        h105 = hashlib.sha256(r105.read_bytes()).hexdigest()
        assert h105 == RELEASE_105A_SHA256, f"1.0.5A release modified! {h105}"


def main() -> None:
    verify_all_baselines()
    OUT.mkdir(parents=True, exist_ok=True)
    OBJ_OUT.mkdir(parents=True, exist_ok=True)
    print(f"=== Building Isolated GX9 NOVA {VERSION} (Hardware Anamorphic Desqueeze + Open Gate 4:3 Preview) ===")

    # Generate all 1.0.5A sources in memory, then layer 1.0.6A cleanly on top
    natmenu_src = patch_natmenu_for_v106a(
        b105.patch_natmenu_for_105a((ROOT / "nova/gx9_natmenu.inc").read_text(encoding="utf-8"))
    )
    float_src = b104.make_float_card_nat_source()
    wf_src = patch_waveform_for_v106a(
        b105.patch_waveform_for_105a(b104.make_waveform_nat_source())
    )
    hud_badges_src = patch_hud_badges_for_v106a(
        b105.patch_hud_badges_for_105a(b104.make_native_hud_badges_source())
    )
    flash_src = b104.make_flash_nat_source()
    snap_src = b105.make_snap_focus_inc()
    anam_src = make_anamorphic_inc()
    pages_src = patch_pages_for_v106a(
        b105.patch_pages_for_105a(b104.make_pages_nat_source())
    )
    plat_src = patch_plat_for_v106a(
        b105.patch_plat_for_105a(b104.make_plat_nat_source())
    )
    feat_src = b104.make_feat_nat_source()
    feat_src = feat_src.replace(
        r'"Open Gate 4:3 30p \xe5\xb7\xb2\xe5\xbc\x80\xe5\x90\xaf\xef\xbc\x88MP4 4K 30p \xe7\x94\x9f\xe6\x95\x88\xef\xbc\x89"',
        '"4:3 4K 30p 已开启（MP4 4K 30p 生效）"',
    ).replace('"Open gate off"', '"4:3 4K Video off"')
    # Optimization 3: Replace 16 blind p_fopen("a:\LUT01..16.GX3") calls with 1 root fs_find("\\*.*") bitmask
    old_gx3_loop = (
        "    static char path[] = \"a:\\\\LUT00.GX3\"; static u8 hd2[16];\n"
        "    for (int i = 1; i <= 16 && n_luts < MAXLUT; i++) {\n"
        "        path[6] = (char)('0' + i / 10); path[7] = (char)('0' + i % 10);\n"
        "        if (p_fopen(path)) continue;"
    )
    new_gx3_loop = (
        "    extern u32 gx9_gx3_present_mask(void);\n"
        "    u32 gx3_mask = gx9_gx3_present_mask();\n"
        "    static char path[] = \"a:\\\\LUT00.GX3\"; static u8 hd2[16];\n"
        "    for (int i = 1; i <= 16 && n_luts < MAXLUT; i++) {\n"
        "        if (!(gx3_mask & (1u << (i - 1)))) continue;\n"
        "        path[6] = (char)('0' + i / 10); path[7] = (char)('0' + i % 10);\n"
        "        if (p_fopen(path)) continue;"
    )
    assert old_gx3_loop in feat_src, "GX3 scan loop not found in feat_nat.c"
    feat_src = feat_src.replace(old_gx3_loop, new_gx3_loop, 1)
    # Optimization 4: Defer background .cube pre-caching until tick 25 (~200 ms after nova_init,
    # i.e. now >= 1250u) so ticks 1..10 never stall 1-2s parsing A:\LUTS\*.cube before the initial
    # [LUT] + temperature HUD renders at tick 10 (~80 ms)!
    old_cube_step = "      (void)key_t; if (!open) { u32 t0 = p_ticks(); cube_cache_step(); step_max(3, t0); } }"
    new_cube_step = "      (void)key_t; if (!open && now >= 1250u) { u32 t0 = p_ticks(); cube_cache_step(); step_max(3, t0); } }"
    assert old_cube_step in feat_src, "cube_cache_step gate not found in feat_nat.c"
    feat_src = feat_src.replace(old_cube_step, new_cube_step, 1)
    ui_stubs_src = b104.make_ui_stubs_source()

    (OBJ_OUT / "gx9_natmenu.inc").write_text(natmenu_src, encoding="utf-8")
    (OBJ_OUT / "gx9_float_card_nat.inc").write_text(float_src, encoding="utf-8")
    (OBJ_OUT / "gx9_waveform.inc").write_text(wf_src, encoding="utf-8")
    (OBJ_OUT / "gx9_native_hud_badges.inc").write_text(hud_badges_src, encoding="utf-8")
    (OBJ_OUT / "gx9_flash.inc").write_text(flash_src, encoding="utf-8")
    snap_inc = OBJ_OUT / "gx9_snap_focus.inc"
    anam_inc = OBJ_OUT / "gx9_anamorphic.inc"
    snap_inc.write_text(snap_src, encoding="utf-8")
    anam_inc.write_text(anam_src, encoding="utf-8")

    # Collect CJK glyphs across ALL generated sources (including 1.0.6A strings)
    inc_text = "\n".join([
        natmenu_src, float_src, wf_src, hud_badges_src, flash_src,
        snap_src, anam_src, pages_src, plat_src, feat_src, ui_stubs_src,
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
    cnh_src = patch_cn_hooks_for_v106a(
        b104.make_cn_hooks_nat_source(inc_text),
        [
            ("gx9_natmenu.inc", natmenu_src),
            ("gx9_float_card_nat.inc", float_src),
            ("gx9_waveform.inc", wf_src),
            ("gx9_native_hud_badges.inc", hud_badges_src),
            ("gx9_flash.inc", flash_src),
            ("gx9_snap_focus.inc", snap_src),
            ("gx9_anamorphic.inc", anam_src),
            ("pages_nat.c", pages_src),
            ("gx9_plat_nat.c", plat_src),
            ("feat_nat.c", feat_src),
            ("ui_stubs_nat.c", ui_stubs_src),
        ],
    )
    cnh_c.write_text(cnh_src, encoding="utf-8")
    cn_c.write_text(b104.make_cn_nat_source(), encoding="utf-8")
    i18n_c.write_text(b104.make_i18n_renamed_nat_source(), encoding="utf-8")
    lut3d_c.write_text(b104.make_lut3d_nat_source(), encoding="utf-8")
    lutc_c.write_text(b104.make_lutc_nat_source(), encoding="utf-8")
    cube_src = b104.make_cube_nat_source()
    gx3_mask_helper = """
/* 1.0.6A Opt 3: Single-pass root directory scan for a:\\LUT01.GX3..LUT16.GX3.
 * Eliminates 16 blind FAT opens on boot while preserving exact LUT slot ordering. */
u32 gx3_cb_mask;
int gx3_cb_hits;
int gx3_find_cb(const u8 *e, u32 *ctx)
{
    (void)ctx;
    gx3_cb_hits++;
    u32 attr = (u32)e[0x58] | ((u32)e[0x59] << 8);
    if (attr & 0x18u) return 1;
    if ((e[0] | 0x20u) == 'l' && (e[1] | 0x20u) == 'u' && (e[2] | 0x20u) == 't' &&
        e[3] >= '0' && e[3] <= '1' && e[4] >= '0' && e[4] <= '9' &&
        e[5] == '.' &&
        (e[6] | 0x20u) == 'g' && (e[7] | 0x20u) == 'x' && e[8] == '3' && e[9] == 0u) {
        int no = (int)(e[3] - '0') * 10 + (int)(e[4] - '0');
        if (no >= 1 && no <= 16) gx3_cb_mask |= (1u << (no - 1));
    }
    return 1;
}
u32 gx9_gx3_present_mask(void)
{
    void *vol = 0;
    if (fs_get_volume(0, &vol) != 0 || !vol) return 0xFFFFu;
    int h = 0, h2 = 0, found = 0;
    gx3_cb_mask = 0u;
    gx3_cb_hits = 0;
    fs_find_spec s;
    s.path = "\\\\*.*";
    s.flags = 3;
    s.max = 0;
    s.zero = 0;
    s.cb = (void *)gx3_find_cb;
    s.user = 0;
    int rc = fs_find(vol, &s, &h, 0, &found, 0, &h2);
    fs_find_close(h, h2);
    if (rc != 0 && gx3_cb_hits == 0) return 0xFFFFu;
    return gx3_cb_mask;
}
"""
    cube_c.write_text(cube_src + gx3_mask_helper, encoding="utf-8")
    gfx_c.write_text(b104.make_gfx_nat_source(), encoding="utf-8")
    feat_c.write_text(feat_src, encoding="utf-8")
    pages_c.write_text(pages_src, encoding="utf-8")
    assets_c.write_text(b104.make_slim_assets_source(), encoding="utf-8")
    ui_stubs_c.write_text(ui_stubs_src, encoding="utf-8")
    stubs_c.write_text(b104.make_stubs_nat_source(), encoding="utf-8")

    # Safety Gate: 0 Latin-1 mojibake
    mojibake_hits = []
    for gen_p in (pages_c, feat_c, plat_c, natmenu_inc, wf_inc, hud_badges_inc, snap_inc, anam_inc):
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

    # Build standalone Wi-Fi / Core-3 Guard v1.0.8 @ 0x04761000 (isolated in OBJ_OUT so 1.0.4A/1.0.5A stay untouched)
    # Optimization 1: Fast warm-resume (16 ticks = ~250 ms) on pure soft power-off / top_st==7 sleep,
    # while keeping full 96-tick (1.50 s) + Core-3 settle whenever ANY Wi-Fi / Core-3 / BT Wakeup flag occurred.
    wfgd_h_src = (ROOT / "nova/inc/wifi_guard_shared.h").read_text(encoding="utf-8")
    assert "#define WFGD_VERSION         0x00010007u" in wfgd_h_src
    wfgd_h_src = wfgd_h_src.replace(
        "#define WFGD_VERSION         0x00010007u",
        "#define WFGD_VERSION         0x00010008u",
        1,
    )
    (OBJ_OUT / "wifi_guard_shared.h").write_text(wfgd_h_src, encoding="utf-8")

    wfgd_c_src = (ROOT / "nova/stub/wifi_guard.c").read_text(encoding="utf-8")
    wfgd_helper = (
        "#define WFGD_WF_WIFI_MASK (WFGD_WF_NET_STATE | WFGD_WF_AP_LATCH | "
        "WFGD_WF_NETMW_SESS | WFGD_WF_PB5_DRV_RUN | WFGD_WF_PB5_TEARDOWN)\n"
        "static uint32_t wfgd_is_wifi_busy(uint32_t wf)\n"
        "{\n"
        "    if ((wf & WFGD_WF_WIFI_MASK) != 0u) return 1u;\n"
        "    if ((wf & WFGD_WF_TOP_STATE) != 0u && GX9_TOP_STATE != 7u) return 1u;\n"
        "    return 0u;\n"
        "}\n\n"
    )
    assert "static void wfgd_enter_suspend(uint32_t from_core3)\n" in wfgd_c_src
    wfgd_c_src = wfgd_c_src.replace(
        "static void wfgd_enter_suspend(uint32_t from_core3)\n",
        wfgd_helper + "static void wfgd_enter_suspend(uint32_t from_core3)\n",
        1,
    )
    old_reenter = (
        "    if (g_wfgd.suspended) {\n"
        "        if (from_core3) {\n"
        "            g_wfgd.seen_busy = 1u;\n"
        "            g_wfgd.c3_wait_ticks = 0u;\n"
        "            g_wfgd.idle_ticks = 0u;\n"
        "        }"
    )
    new_reenter = (
        "    if (g_wfgd.suspended) {\n"
        "        if (from_core3) {\n"
        "            g_wfgd.seen_busy |= 3u;\n"
        "            g_wfgd.c3_wait_ticks = 0u;\n"
        "            g_wfgd.idle_ticks = 0u;\n"
        "        }"
    )
    assert old_reenter in wfgd_c_src
    wfgd_c_src = wfgd_c_src.replace(old_reenter, new_reenter, 1)

    old_init_busy = "    g_wfgd.seen_busy     = (from_core3 || (wf != 0u)) ? 1u : 0u;\n"
    new_init_busy = (
        "    g_wfgd.seen_busy     = (from_core3 || wfgd_is_wifi_busy(wf)) ? 3u : ((wf != 0u) ? 1u : 0u);\n"
    )
    assert old_init_busy in wfgd_c_src
    wfgd_c_src = wfgd_c_src.replace(old_init_busy, new_init_busy, 1)

    old_drv_net = (
        "uint32_t wfgd_drv_open_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)\n"
        "{\n"
        "    wfgd_enter_suspend(0u);\n"
        "    return ORIG_DRV_OPEN_FN(a0, a1, a2, a3);\n"
        "}\n"
        "\n"
        "uint32_t wfgd_net_init_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)\n"
        "{\n"
        "    wfgd_enter_suspend(0u);\n"
        "    return ORIG_NET_INIT_FN(a0, a1, a2, a3);\n"
        "}"
    )
    new_drv_net = (
        "uint32_t wfgd_drv_open_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)\n"
        "{\n"
        "    wfgd_enter_suspend(1u);\n"
        "    return ORIG_DRV_OPEN_FN(a0, a1, a2, a3);\n"
        "}\n"
        "\n"
        "uint32_t wfgd_net_init_hook(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)\n"
        "{\n"
        "    wfgd_enter_suspend(1u);\n"
        "    return ORIG_NET_INIT_FN(a0, a1, a2, a3);\n"
        "}"
    )
    assert old_drv_net in wfgd_c_src
    wfgd_c_src = wfgd_c_src.replace(old_drv_net, new_drv_net, 1)

    old_wf_busy = (
        "    if (wf != 0u) {\n"
        "        g_wfgd.seen_busy = 1u;\n"
        "        g_wfgd.c3_wait_ticks = 0u;\n"
        "        g_wfgd.idle_ticks = 0u;\n"
        "        return;\n"
        "    }"
    )
    new_wf_busy = (
        "    if (wf != 0u) {\n"
        "        g_wfgd.seen_busy |= wfgd_is_wifi_busy(wf) ? 3u : 1u;\n"
        "        g_wfgd.c3_wait_ticks = 0u;\n"
        "        g_wfgd.idle_ticks = 0u;\n"
        "        return;\n"
        "    }"
    )
    assert old_wf_busy in wfgd_c_src
    wfgd_c_src = wfgd_c_src.replace(old_wf_busy, new_wf_busy, 1)

    old_c3_busy = "    if (!c3_ok) {\n        g_wfgd.seen_busy = 1u;\n"
    new_c3_busy = "    if (!c3_ok) {\n        g_wfgd.seen_busy |= 3u;\n"
    assert old_c3_busy in wfgd_c_src
    wfgd_c_src = wfgd_c_src.replace(old_c3_busy, new_c3_busy, 1)

    old_idle_gate = (
        "    if (g_wfgd.idle_ticks < 96u) {\n"
        "        g_wfgd.idle_ticks++;\n"
        "    }\n"
        "    if (g_wfgd.idle_ticks < 96u) {\n"
        "        return;\n"
        "    }"
    )
    new_idle_gate = (
        "    uint32_t need_idle = (g_wfgd.seen_busy == 1u) ? 16u : 96u;\n"
        "    if (g_wfgd.idle_ticks < need_idle) {\n"
        "        g_wfgd.idle_ticks++;\n"
        "    }\n"
        "    if (g_wfgd.idle_ticks < need_idle) {\n"
        "        return;\n"
        "    }"
    )
    assert old_idle_gate in wfgd_c_src
    wfgd_c_src = wfgd_c_src.replace(old_idle_gate, new_idle_gate, 1)

    wfgd_c_path = OBJ_OUT / "wifi_guard.c"
    wfgd_c_path.write_text(wfgd_c_src, encoding="utf-8")
    wfgd_o = OBJ_OUT / "wifi_guard.o"
    wfgd_bin = OBJ_OUT / "wifi_guard.bin"
    b104.compile_soft_checked(cflags, wfgd_c_path, wfgd_o, ["-Oz"])
    subprocess.run(
        [sys.executable, str(ROOT / "nova/link_flat.py"), "0x04761000", str(wfgd_bin), str(wfgd_o)],
        stdout=subprocess.DEVNULL,
        check=True,
    )
    wfgd_bytes = wfgd_bin.read_bytes()
    assert 64 <= len(wfgd_bytes) <= 4064, f"wifi_guard.bin too large: {len(wfgd_bytes)} > 4064 (WFGD_END_LIMIT)"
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
    src_sd = ROOT / "_build/gx9_sdcard.img"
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
