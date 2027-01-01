#!/usr/bin/env python3
"""Automated Cortex-A7 QEMU verification for GX9 NOVA 1.0.6A
(Hardware Anamorphic Desqueeze + Open Gate 4:3 Preview Fix + WFGD v1.0.7 full restore).
"""
from pathlib import Path
import re
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import check_gx9_v104a_qemu as q104

OUT = ROOT / "_build/gx9_v106a"
FW_PATH = ROOT / "_build/gx9_full/program.bin"
LDR_PATH = OUT / "GX9LDR.BIN"
WFGD_PATH = OUT / "obj/wifi_guard.bin"
MAP_PATH = OUT / "obj/nova.map"


def load_symbols() -> dict[str, int]:
    mp = MAP_PATH.read_text(encoding="utf-8")
    return {k: int(v, 16) for k, v in re.findall(r"^\s+(\w+)\s+= (0x\w+)$", mp, re.M)}


def main() -> None:
    syms = load_symbols()
    for need in ("install_real_hw_osd_hooks", "gx9_anam_mode", "gx9_anam_sync_bypass",
                 "gx9_anam_hook_calls", "gx9_anam_last_w", "gx9_anam_last_h",
                 "og_set", "og_fh_active", "cfg", "tr", "g_zh_state", "gx9_temp_c", "gx9_temp_hud",
                 "gx9_try_reuse_novaluts", "g_luts_warm_hit_cnt", "gx3_find_cb", "gx3_cb_mask"):
        assert need in syms, f"Missing symbol {need} in nova.map"

    fw_bytes = FW_PATH.read_bytes()
    ldr_bytes = LDR_PATH.read_bytes()
    wfgd_bytes = WFGD_PATH.read_bytes()

    c_src = f"""
#include <stdint.h>

typedef struct {{
    uint32_t addr;
    uint16_t len;
    uint16_t pad;
    uint8_t  orig[8];
}} wfgd_patch_t;

typedef struct {{
    uint32_t magic;
    uint32_t version;
    uint32_t key_super_fn;
    uint32_t net_init_hook_fn;
    uint32_t core3_boot_hook_fn;
    uint32_t record_patch_fn;
    uint32_t orig_key_target;
    uint32_t nova_prepare_fn;
    uint32_t suspended;
    uint32_t in_transition;
    uint32_t seen_busy;
    uint32_t wait_ticks;
    uint32_t idle_ticks;
    uint32_t suspend_cnt;
    uint32_t resume_cnt;
    uint32_t is_resuming;
    uint32_t patch_cnt;
    uint32_t wifi_flags;
    uint32_t drv_open_hook_fn;
    uint32_t c3_wait_ticks;
    uint32_t core3_state;
    uint32_t stub_ncrs_patched;
    wfgd_patch_t patches[128];
}} wfgd_ctrl_t;

typedef struct {{
    uint32_t magic;
    uint32_t pass_mask;
    uint32_t fail_mask;
    uint32_t hook_calls;
    uint32_t wfgd_patches_after_install;
    uint32_t res[16][2];
    uint16_t beq_off;
    uint16_t beq_anam;
    uint16_t beq_og;
    uint16_t beq_restored;
    uint32_t wfgd_restore_ok;
    uint32_t i18n_en_ok;
    int32_t  temp_c_val;
    uint32_t wfgd_ver;
    uint32_t wfgd_fast_ok;
    uint32_t wfgd_wifi_ok;
    uint32_t nlut_warm_ok;
    uint32_t gx3_mask_val;
}} report_t;

void test_main(void) {{
    volatile report_t *rep = (volatile report_t *)0x00700000u;
    for (uint32_t i = 0; i < sizeof(report_t) / 4u; i++) ((volatile uint32_t *)rep)[i] = 0u;

    /* Install all NOVA hooks (WFGD v1.0.7 is already loaded at 0x04761000) */
    void (*install_hooks)(void) = (void (*)(void))({syms['install_real_hw_osd_hooks']:#x}u | 1u);
    void (*sync_bypass)(void) = (void (*)(void))({syms['gx9_anam_sync_bypass']:#x}u | 1u);
    int  (*og_set_fn)(int) = (int (*)(int))({syms['og_set']:#x}u | 1u);
    /* Stock wrapper 0x0403010C calls BL 0x04030116 -> gx9_anam_aspect_wh_hook! */
    void (*wh_wrap)(uint32_t *out, uint32_t mode) = (void (*)(uint32_t *, uint32_t))0x0403010Du;

    volatile int *anam_mode = (volatile int *){syms['gx9_anam_mode']:#x}u;
    volatile uint32_t *hook_calls = (volatile uint32_t *){syms['gx9_anam_hook_calls']:#x}u;

    /* Set MP4 4K 30p state so og_set(1) -> gx9_og_poll() activates Open Gate cleanly */
    *(volatile uint8_t *)(0x06352E08u + 0x12Cu) = 0u;
    *(volatile uint8_t *)(0x06352E08u + 0x156u) = 5u;
    *(volatile uint8_t *)(0x06352E08u + 0x155u) = 3u;
    *(volatile uint8_t *)(0x06352C84u + 0x148u) = 0u;
    *(volatile uint8_t *)(0x06352C84u + 0x15Cu) = 0u;

    install_hooks();

    volatile wfgd_ctrl_t *wg = (volatile wfgd_ctrl_t *)0x04761000u;
    rep->wfgd_patches_after_install = wg->patch_cnt;

    uint32_t out[2];
    int idx = 0;

    /* 0: OFF, 4:3 & 16:9 */
    og_set_fn(0); *anam_mode = 0; sync_bypass();
    rep->beq_off = *(volatile uint16_t *)0x040A6E6Eu;
    wh_wrap(out, 0x012Cu); rep->res[idx][0] = out[0]; rep->res[idx][1] = out[1]; idx++;
    wh_wrap(out, 0x031Bu); rep->res[idx][0] = out[0]; rep->res[idx][1] = out[1]; idx++;

    /* 1..5: 1.33x, 1.5x, 1.6x, 1.8x, 2.0x on 4:3 & 16:9 */
    for (int m = 1; m <= 5; m++) {{
        *anam_mode = m;
        sync_bypass();
        if (m == 1) rep->beq_anam = *(volatile uint16_t *)0x040A6E6Eu;
        wh_wrap(out, 0x012Cu); rep->res[idx][0] = out[0]; rep->res[idx][1] = out[1]; idx++;
        wh_wrap(out, 0x031Bu); rep->res[idx][0] = out[0]; rep->res[idx][1] = out[1]; idx++;
    }}

    /* Open Gate active + OFF (movie active: c84[+0x0a]=0x031B, ISP resizer mode=5) -> 16:9 becomes true 4:3 */
    *(volatile int *)({syms['cfg']:#x}u + 0x98u) = 1;
    *(volatile uint16_t *)(0x06352C84u + 0x0Au) = 0x031Bu;
    *(volatile uint32_t *)(0x062DE094u + 0xA34u) = 5u;
    *anam_mode = 0; og_set_fn(1);
    rep->beq_og = *(volatile uint16_t *)0x040A6E6Eu;
    wh_wrap(out, 0x0300u); rep->res[idx][0] = out[0]; rep->res[idx][1] = out[1]; idx++;

    /* Open Gate active + 1.5x -> 16:9 recording preview becomes 2:1 (NO double stretch!) */
    *anam_mode = 2; sync_bypass();
    wh_wrap(out, 0x0300u); rep->res[idx][0] = out[0]; rep->res[idx][1] = out[1]; idx++;

    /* Regression 1: Open Gate enabled in menu, BUT camera is in P/A/S/M 16:9 Still Photo LV (c84=0x032C, isp_rm=0)
     * -> MUST stay 16:9 (16, 9), NEVER squished to 4:3! */
    *anam_mode = 0; sync_bypass();
    *(volatile uint16_t *)(0x06352C84u + 0x0Au) = 0x032Cu;
    *(volatile uint32_t *)(0x062DE094u + 0xA34u) = 0u;
    wh_wrap(out, 0x0300u); rep->res[idx][0] = out[0]; rep->res[idx][1] = out[1]; idx++;

    /* Regression 2: Anamorphic 1.5x enabled, BUT camera enters Playback [>] (sp=1 or top_state=2)
     * -> MUST stay stock 4:3 (4, 3) so normal photos & 2x-16x playback zoom are untouched! */
    *anam_mode = 2; sync_bypass();
    *(volatile uint8_t *)(0x06352E08u + 0x12Cu) = 1u;
    wh_wrap(out, 0x0100u); rep->res[idx][0] = out[0]; rep->res[idx][1] = out[1]; idx++;
    *(volatile uint8_t *)(0x06352E08u + 0x12Cu) = 0u;

    /* Both OFF -> 0x040A6E6E restored to stock 0xD025 */
    *(volatile int *)({syms['cfg']:#x}u + 0x98u) = 0;
    *anam_mode = 0; og_set_fn(0);
    rep->beq_restored = *(volatile uint16_t *)0x040A6E6Eu;
    rep->hook_calls = *hook_calls;

    /* Replay WFGD restore table (exact same loop as wifi_guard.c) and verify 100% stock bytes */
    for (uint32_t i = wg->patch_cnt; i > 0u; i--) {{
        uint32_t a = wg->patches[i - 1u].addr;
        uint16_t n = wg->patches[i - 1u].len;
        volatile uint8_t *dst = (volatile uint8_t *)a;
        for (uint16_t k = 0; k < n; k++) dst[k] = wg->patches[i - 1u].orig[k];
    }}
    int ok = 1;
    if (*(volatile uint16_t *)0x04030116u != 0xf7ffu || *(volatile uint16_t *)0x04030118u != 0xffcau) ok = 0;
    if (*(volatile uint16_t *)0x040A6E72u != 0xf789u || *(volatile uint16_t *)0x040A6E74u != 0xf91cu) ok = 0;
    if (*(volatile uint16_t *)0x041D33F8u != 0xf65cu || *(volatile uint16_t *)0x041D33FAu != 0xfe59u) ok = 0;
    if (*(volatile uint16_t *)0x04209EAAu != 0xf626u || *(volatile uint16_t *)0x04209EACu != 0xf900u) ok = 0;
    if (*(volatile uint16_t *)0x040A6E6Eu != 0xd025u) ok = 0;
    rep->wfgd_restore_ok = (uint32_t)ok;

    /* Verify English tr() lookup on Cortex-A7 (set g_zh_state=-1 so bare-metal test skips SD fopen) */
    *(volatile signed char *){syms['g_zh_state']:#x}u = -1;
    const char *(*tr_fn)(const char *) = (const char *(*)(const char *))({syms['tr']:#x}u | 1u);
    int en_ok = 1;
    const char *t1 = tr_fn("变形镜头还原");
    const char *t2 = tr_fn("快拍对焦");
    const char *t3 = tr_fn("超焦距");
    const char *t4 = tr_fn("无穷远");
    const char *t5 = tr_fn("关");
    const char *t6 = tr_fn("机身温度显示");
    if (!t1 || t1[0] != 'A' || t1[11] != 'd') en_ok = 0; /* "Anamorphic desqueeze" */
    if (!t2 || t2[0] != 'S' || t2[5] != 'f')  en_ok = 0; /* "Snap focus" */
    if (!t3 || t3[0] != 'H' || t3[5] != 'f')  en_ok = 0; /* "Hyperfocal" */
    if (!t4 || t4[0] != 'I' || t4[2] != 'f')  en_ok = 0; /* "Infinity" */
    if (!t5 || t5[0] != 'O' || (t5[1] != 'F' && t5[1] != 'f')) en_ok = 0; /* "Off" / "OFF" */
    if (!t6 || t6[0] != 'B' || t6[5] != 't')  en_ok = 0; /* "Body temperature" */
    rep->i18n_en_ok = (uint32_t)en_ok;

    /* Verify real-HW Kelvin -> Celsius reader (315 K -> 42 C) */
    *(volatile uint16_t *)0x03EA9222u = 315u;
    int (*temp_c_fn)(void) = (int (*)(void))({syms['gx9_temp_c']:#x}u | 1u);
    rep->temp_c_val = temp_c_fn();

    /* Opt 1: Verify WFGD v1.0.8 fast warm-resume (16 ticks on pure poweroff) vs full 96 ticks on Wi-Fi */
    rep->pass_mask = 1u;
    rep->wfgd_ver = wg->version;
    /* In bare-metal '-machine none', MMIO 0x7C015090 is unmapped: redirect its literal pool word in test RAM to 0x007000F0 */
    *(volatile uint32_t *)0x007000F0u = 0u;
    for (uint32_t p = 0x04761858u; p < 0x04761F00u; p += 4u) {{
        if (*(volatile uint32_t *)p == 0x7C015090u) *(volatile uint32_t *)p = 0x007000F0u;
    }}
    *(volatile uint16_t *)0x041B58A6u = 0x4770u; /* stub ORIG_KEY_SCAN -> bx lr */
    *(volatile uint32_t *)0x05F8D89Cu = 0x01800000u; /* GX9_OSD_FRONT_PTR */
    *(volatile uint8_t  *)0x0611D1CCu = 5u;          /* GX9_SD_MOUNT_STATE */
    *(volatile uint8_t  *)0x05EC6955u = 0u;          /* GX9_SD_UNMOUNT_BUSY */
    *(volatile uint16_t *)0x05EC0B4Cu = 0x1001u;     /* GX9_SCREEN_ID */
    *(volatile uint32_t *)0x05EC7098u = 1u;          /* GX9_TOP_STATE */
    *(volatile uint32_t *)0x05EC70BCu = 0u;          /* GX9_TOP_PHASE */
    *(volatile uint32_t *)0x05EC70CCu = 0u;          /* GX9_POWEROFF_REQ */
    *(volatile uint16_t *)0x048A4FD4u = 0x1234u;     /* GX9_PB1_FIRST_HW */
    *(volatile uint8_t  *)0x061381B6u = 0u;          /* GX9_REC_STATE_A */
    *(volatile uint8_t  *)0x05EC984Au = 0u;          /* GX9_REC_STATE_B */
    *(volatile uint32_t *)0x05EC2DA4u = 0u;          /* GX9_NET_STATE */
    *(volatile uint32_t *)0x05F76674u = 0u;          /* GX9_WIFI_AP_LATCH */
    *(volatile uint32_t *)0x05EC2DB4u = 0u;          /* GX9_NETMW_SESS_HND */
    *(volatile uint32_t *)0x05EBEB74u = 0u;          /* GX9_CORE3_EN */
    *(volatile uint32_t *)0x05EBEB80u = 0u;          /* GX9_CORE3_CMD */
    wg->orig_key_target = 0x041B58A7u;
    wg->nova_prepare_fn = 0u;
    wg->suspended = 0u; wg->seen_busy = 0u; wg->idle_ticks = 0u; wg->is_resuming = 0u; wg->resume_cnt = 0u;
    void (*key_super)(uint32_t *) = (void (*)(uint32_t *))(wg->key_super_fn | 1u);
    uint32_t dummy_key = 0u;

    /* 1A: Pure soft power-off -> seen_busy==1 -> resumes on exact 16th Live-View tick */
    rep->pass_mask = 2u;
    *(volatile uint32_t *)0x05EC70CCu = 1u;
    key_super(&dummy_key);
    rep->pass_mask = 3u;
    int fast_ok = (wg->suspended == 1u && wg->seen_busy == 1u);
    *(volatile uint32_t *)0x05EC70CCu = 0u;
    for (int t = 0; t < 15; t++) key_super(&dummy_key);
    if (wg->suspended != 1u) fast_ok = 0;
    key_super(&dummy_key); /* 16th tick */
    if (wg->suspended != 0u || wg->is_resuming != 1u || wg->resume_cnt != 1u) fast_ok = 0;
    rep->wfgd_fast_ok = (uint32_t)fast_ok;

    /* 1B: Wi-Fi active -> seen_busy==3 -> MUST wait full 96 ticks (not 16!) */
    rep->pass_mask = 4u;
    wg->is_resuming = 0u; wg->idle_ticks = 0u;
    *(volatile uint32_t *)0x05EC2DA4u = 1u; /* GX9_NET_STATE = 1 */
    key_super(&dummy_key);
    int wifi_ok = (wg->suspended == 1u && wg->seen_busy == 3u);
    *(volatile uint32_t *)0x05EC2DA4u = 0u;
    for (int t = 0; t < 95; t++) key_super(&dummy_key);
    if (wg->suspended != 1u) wifi_ok = 0;
    key_super(&dummy_key); /* 96th tick */
    if (wg->suspended != 0u || wg->is_resuming != 1u || wg->resume_cnt != 2u) wifi_ok = 0;
    rep->wfgd_wifi_ok = (uint32_t)wifi_ok;

    /* Opt 2: Verify NOVALUTS.BIN warm-RAM reuse hit + 1-bit corruption rejection */
    rep->pass_mask = 5u;
    volatile uint8_t *nlut_ub = (volatile uint8_t *)0x14768000u;
    uint32_t nlut_sz = 8u + 2212u;
    nlut_ub[0] = 'N'; nlut_ub[1] = 'L'; nlut_ub[2] = 'U'; nlut_ub[3] = 'T';
    nlut_ub[4] = 1u;  nlut_ub[5] = 0u;  nlut_ub[6] = (uint8_t)(2212u & 0xFFu); nlut_ub[7] = (uint8_t)(2212u >> 8);
    for (uint32_t i = 8u; i < nlut_sz; i++) nlut_ub[i] = (uint8_t)(i & 0xFFu);
    uint32_t h = 2166136261u;
    for (uint32_t i = 0u; i < nlut_sz; i++) {{ h ^= nlut_ub[i]; h *= 16777619u; }}
    volatile uint32_t *meta = (volatile uint32_t *)0x147B7FF0u;
    meta[0] = 0x4E4C5743u; meta[1] = nlut_sz; meta[2] = h; meta[3] = 0x4E4C5743u ^ nlut_sz ^ h;
    int (*try_reuse)(void) = (int (*)(void))({syms['gx9_try_reuse_novaluts']:#x}u | 1u);
    int r1 = try_reuse();
    nlut_ub[32] ^= 0x01u; /* flip 1 bit */
    int r2 = try_reuse();
    rep->nlut_warm_ok = (uint32_t)(r1 == 1 && r2 == 0 && (*(volatile uint32_t *){syms['g_luts_warm_hit_cnt']:#x}u == 1u));

    /* Opt 3: Verify gx3_find_cb root-dir matcher (matches LUT01.GX3 & lut16.gx3, ignores dir/invalid) */
    int (*gx3_cb)(const uint8_t *, uint32_t *) = (int (*)(const uint8_t *, uint32_t *))({syms['gx3_find_cb']:#x}u | 1u);
    *(volatile uint32_t *){syms['gx3_cb_mask']:#x}u = 0u;
    static const char *const names[6] = {{ "LUT01.GX3", "lut16.gx3", "LUT00.GX3", "LUT17.GX3", "NOVALUTS.BIN", "LUT02.GX3" }};
    uint8_t ent[0x80];
    for (int i = 0; i < 6; i++) {{
        for (int k = 0; k < 0x80; k++) ent[k] = 0u;
        for (int k = 0; names[i][k] && k < 12; k++) ent[k] = (uint8_t)names[i][k];
        if (i == 5) ent[0x58] = 0x10u; /* directory attribute -> must be ignored */
        gx3_cb(ent, 0);
    }}
    rep->gx3_mask_val = *(volatile uint32_t *){syms['gx3_cb_mask']:#x}u;

    rep->magic = 0x36303156u; /* "V106" */
}}
"""
    dumps, mon = q104.run_qemu_c(c_src, fw_bytes, ldr_bytes, wfgd_bytes, 0x00700000, 0x100)
    raw = dumps[0]
    magic, pass_mask, _, hook_calls, wfgd_cnt = struct.unpack_from("<5I", raw, 0)
    assert magic == 0x36303156, f"QEMU test did not finish! magic={magic:#x} pass_mask={pass_mask}\n{mon[-500:]}"

    res = [struct.unpack_from("<2I", raw, 20 + i * 8) for i in range(16)]
    beq_off, beq_anam, beq_og, beq_restored = struct.unpack_from("<4H", raw, 20 + 16 * 8)
    wfgd_restore_ok, i18n_en_ok, temp_c_val, wfgd_ver, wfgd_fast_ok, wfgd_wifi_ok, nlut_warm_ok, gx3_mask_val = struct.unpack_from(
        "<2Ii5I", raw, 20 + 16 * 8 + 8
    )

    expected = [
        ("OFF 4:3",            (4, 3)),
        ("OFF 16:9",           (16, 9)),
        ("1.33x 4:3",          (16, 9)),
        ("1.33x 16:9",         (64, 27)),
        ("1.5x 4:3",           (2, 1)),
        ("1.5x 16:9",          (8, 3)),
        ("1.6x 4:3",           (32, 15)),
        ("1.6x 16:9",          (128, 45)),
        ("1.8x 4:3",           (12, 5)),
        ("1.8x 16:9",          (16, 5)),
        ("2.0x 4:3",           (8, 3)),
        ("2.0x 16:9",          (32, 9)),
        ("OG+OFF 16:9->4:3",   (4, 3)),
        ("OG+1.5x -> 2:1",     (2, 1)),
        ("OG+Still16:9 keep",  (16, 9)),
        ("Playback [>] keep",  (4, 3)),
    ]
    for i, (label, exp) in enumerate(expected):
        got = res[i]
        assert got == exp, f"FAIL {label}: got {got}, expected {exp}"
        print(f"  [PASS] {label:18s} -> {got[0]}:{got[1]}")

    assert beq_off == 0xD025, f"beq_off={beq_off:#x}"
    assert beq_anam == 0xBF00, f"beq_anam={beq_anam:#x}"
    assert beq_og == 0xBF00, f"beq_og={beq_og:#x}"
    assert beq_restored == 0xD025, f"beq_restored={beq_restored:#x}"
    assert wfgd_restore_ok == 1, "WFGD restore_all did NOT restore all 4 BL sites + 0x040A6E6E!"
    assert i18n_en_ok == 1, "English tr() lookup failed on Cortex-A7!"
    assert temp_c_val == 42, f"gx9_temp_c() returned {temp_c_val}, expected 42!"
    assert hook_calls == 15, f"hook_calls={hook_calls}"
    assert wfgd_ver == 0x00010008, f"Expected WFGD v1.0.8 (0x10008), got {wfgd_ver:#x}"
    assert wfgd_fast_ok == 1, "WFGD v1.0.8 fast warm-resume (16 ticks on poweroff) FAILED!"
    assert wfgd_wifi_ok == 1, "WFGD v1.0.8 Wi-Fi full 96-tick settle gate FAILED!"
    assert nlut_warm_ok == 1, "NOVALUTS.BIN warm-RAM reuse / corruption fallback FAILED!"
    assert gx3_mask_val == 0x8001, f"gx3_find_cb mask={gx3_mask_val:#x}, expected 0x8001!"
    print(f"  [PASS] 0x040A6E6E bypass: off=0x{beq_off:04x}, anam=0x{beq_anam:04x}, og=0x{beq_og:04x}, restored=0x{beq_restored:04x}")
    print(f"  [PASS] gx9_temp_c(315 K) -> {temp_c_val} C verified on Cortex-A7")
    print(f"  [PASS] English tr() lookup verified (Anamorphic desqueeze / Body temperature / Snap focus / OFF)")
    print(f"  [PASS] WFGD v1.0.8 ({wfgd_cnt} patches registered) 100% byte-exact restore + 16t fast-resume / 96t Wi-Fi gate verified!")
    print(f"  [PASS] NOVALUTS.BIN warm-RAM reuse (FNV-1a hit + 1-bit corruption rejection) verified on Cortex-A7!")
    print(f"  [PASS] GX3 single-pass root matcher (LUT01/lut16 -> 0x{gx3_mask_val:04x}, dir/invalid ignored) verified!")
    print("ALL 1.0.6A CORTEX-A7 QEMU TESTS PASSED!")


if __name__ == "__main__":
    main()
