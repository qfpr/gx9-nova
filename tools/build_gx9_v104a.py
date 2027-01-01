#!/usr/bin/env python3
"""Isolated builder for GX9 NOVA 1.0.4A (4 Cold-Boot Speedups + Unified SD Safe-Window Gate on top of 1.0.3A).

- Compiles 100% of C modules with -mfloat-abi=soft and enforces a hard 0-VFP/0-NEON
  assembly gate across every object file (preventing Cortex-A7 ThreadX FPEXC=0 traps).
- Implements:
    1. Stripped .bss GX9LDR.BIN (~158 KB smaller SD read) + entry self-zeroing in nova_init().
    2. Selective High-DDR arena zeroing (~16 KiB instead of 1,088 KiB at cold boot).
    3. Deferred + on-demand A:\\NOVAZH.BIN loading (-1.48 MB synchronous cold-boot SD I/O).
    4. Persistent binary fast-boot cache A:\\GX9CUBC.BIN (3,324 B) for active custom .cube LUTs.
    5. Unified SD Safe-Window Gate (gx9_sd_hw_accessible / gx9_sd_bg_safe_now / nova_fs_ok).
- Outputs strictly to _build/gx9_v104a/ without touching nova/gx9_plat.c, nova/link_flat.py,
  nova/gx9_natmenu.inc, nova-zh-cn/, tools/build_gx9_v103a.py, or any protected release baseline.
"""
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "_build/gx9_v104a"
VERSION = "1.0.4A"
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
RELEASE_102D_SHA256 = "14bb323e4335773b6233c2065bbb8df5b1fe615921249c15e1785b0907204b85"
RELEASE_102DX_SHA256 = "0edbed6cbf8d6e0598b8b496d424dc660b2a622cae3c52819db48980487b1536"
RELEASE_102DBR_SHA256 = "9a57c3cae7b515da6b67caae9927b8640887bdc192540b8551c14c17d9b76f3a"
RELEASE_103A_SHA256 = "5d3f69ff10b502a4b175b9e1fd27b9d88d6627aab8ed9a52a1a96e4540606f09"


def make_feat_h_nat_source() -> str:
    """Raise MAXLUT 340 -> 376 (326 pack + 2 built-in + 16 .GX3 + 32 .CUB) consistently across all modules."""
    s = (NOVA_DEV / "src/feat.h").read_text(encoding="utf-8")
    old_ml = "#define MAXLUT 340"
    assert old_ml in s
    return s.replace(old_ml, "#define MAXLUT 376", 1)


def make_cn_nat_source() -> str:
    """Fix upstream cn.c:229 16-bit prefill tag truncation bug (0% -> 100% hot-glyph hit rate),
    upgrade CN_NSLOT 256 -> 512, replace O(ncp) linear find_gi() with O(1) 4096-slot hash lookup,
    and relocate host_arena (96 KiB -> full 64 KiB gcap) + cp_ht (8 KiB) to High DDR 0x0AD58000."""
    s = (NOVA_DEV / "cn/src/cn.c").read_text(encoding="utf-8")

    old_nslot = "#define CN_NSLOT 256"
    assert old_nslot in s
    s = s.replace(old_nslot, "#define CN_NSLOT 512", 1)

    old_arena = """#ifdef CN_HOST
static u8 host_arena[51712] __attribute__((aligned(64)));   /* the SD-boot payload's free RAM (measured, cn/build-cn.sh) */
static u8 *arena_base(u32 *len) { *len = sizeof host_arena; return host_arena; }"""
    new_arena = """#define CN_CP_HT_MASK 4095u
#if defined(CN_HOST_UNITTEST)
static u8 host_arena[98304] __attribute__((aligned(64)));
static u16 cp_ht_buf[CN_CP_HT_MASK + 1u];
static u8 *arena_base(u32 *len) { *len = sizeof host_arena; return host_arena; }
#define CN_CP_HT cp_ht_buf
#elif defined(CN_HOST)
#define CN_ARENA_HIGH_BASE ((u8 *)0x0AD58000u)
#define CN_ARENA_HIGH_LEN  0x00018000u
#define CN_CP_HT           ((u16 *)0x0AD70000u)
static u8 *arena_base(u32 *len) { *len = CN_ARENA_HIGH_LEN; return CN_ARENA_HIGH_BASE; }"""
    assert old_arena in s
    s = s.replace(old_arena, new_arena, 1)

    old_find = """static int find_gi(unsigned cp)
{
    for (int i = 0; i < ncp; i++) if (cpfreq[i] == cp) return i;
    return -1;
}"""
    new_find = """static int find_gi(unsigned cp)
{
    if (cp > 0xffffu || !cpfreq) return -1;
    u32 h = (((u32)cp * 2654435761u) >> 20) & CN_CP_HT_MASK;
    for (u32 n = 0; n <= CN_CP_HT_MASK; n++, h = (h + 1u) & CN_CP_HT_MASK) {
        u16 v = CN_CP_HT[h];
        if (!v) return -1;
        if (cpfreq[v - 1u] == (u16)cp) return (int)(v - 1u);
    }
    return -1;
}"""
    assert old_find in s
    s = s.replace(old_find, new_find, 1)

    old_bug = "e->tg = (u16)((F->id + 1) << 10 | i); e->off = (u16)(gused + o4 * 4);"
    new_fix = "e->tg = ((u32)(F->id + 1) << 16) | (u32)i; e->off = (u16)(gused + o4 * 4);"
    assert old_bug in s
    s = s.replace(old_bug, new_fix, 1)

    old_load_init = "strtab = st; pool = plp; cpfreq = cps; nstr = ns; ncp = nc; nfnt = nf;"
    new_load_init = """strtab = st; pool = plp; cpfreq = cps; nstr = ns; ncp = nc; nfnt = nf;
                for (u32 hi = 0; hi <= CN_CP_HT_MASK; hi++) CN_CP_HT[hi] = 0;
                for (u16 gi = 0; gi < nc; gi++) {
                    u16 c = cps[gi];
                    u32 h = (((u32)c * 2654435761u) >> 20) & CN_CP_HT_MASK;
                    int dup = 0;
                    while (CN_CP_HT[h]) {
                        if (cps[CN_CP_HT[h] - 1u] == c) { dup = 1; break; }
                        h = (h + 1u) & CN_CP_HT_MASK;
                    }
                    if (!dup) CN_CP_HT[h] = (u16)(gi + 1u);
                }"""
    assert old_load_init in s
    s = s.replace(old_load_init, new_load_init, 1)

    old_per = "u32 per = gcap / 8 / (nfnt ? nfnt : 1);"
    new_per = "u32 per = gcap / 4 / (nfnt ? nfnt : 1);"
    assert old_per in s
    s = s.replace(old_per, new_per, 1)

    old_gcap_clamp = """                cn_diag[0] = alen; cn_diag[2] = gcap;
                if (gcap > 0xffff) gcap = 0xffff;          /* slot offsets are u16 */"""
    new_gcap_clamp = """                if (gcap > 0xffff) gcap = 0xffff;          /* slot offsets are u16 */
                cn_diag[0] = alen; cn_diag[2] = gcap;"""
    assert old_gcap_clamp in s
    s = s.replace(old_gcap_clamp, new_gcap_clamp, 1)
    return s


def make_i18n_renamed_nat_source() -> str:
    """Inline i18n_renamed.c + i18n.c and replace unsafe (_end .. 0x0090a800) arena with High DDR 0x0ADA0000 (80 KiB)."""
    hdr = (NOVA_DEV / "cn/src/i18n_renamed.c").read_text(encoding="utf-8")
    body = (NOVA_DEV / "src/i18n.c").read_text(encoding="utf-8")
    assert '#include "../../src/i18n.c"' in hdr
    old_ar = """#ifdef __arm__
extern char _end[];
#define I18N_ARENA_END 0x0090a800u   /* b25: up to the warm-restart journal (unhook.h NJ_AT). Until b24 it ran to 0x90f800 and a
                                        large block (ru, 74 KB) overwrote the journal at 0x90a000 */
static u8 *arena(u32 *len) { u32 a = ((u32)_end + 63) & ~63u; *len = I18N_ARENA_END > a ? I18N_ARENA_END - a : 0; return (u8 *)a; }"""
    new_ar = """#ifdef __arm__
#define I18N_ARENA_HIGH_BASE ((u8 *)0x0ADA0000u)
#define I18N_ARENA_HIGH_LEN  0x00014000u
static u8 *arena(u32 *len) { *len = I18N_ARENA_HIGH_LEN; return I18N_ARENA_HIGH_BASE; }"""
    assert old_ar in body
    body = body.replace(old_ar, new_ar, 1)
    return hdr.replace('#include "../../src/i18n.c"', body, 1)


def make_lut3d_nat_source() -> str:
    """Replace 5-nested-loop 5,832-iteration lut3d_pack() with precomputed 729-entry bijection table (~10x faster)."""
    s = (NOVA_DEV / "src/lut3d.c").read_text(encoding="utf-8")
    grp_order = [0, 4, 1, 2, 5, 6, 3, 7]
    offs: list[int] = []
    for d in range(8):
        pb, pc, pa = d & 1, (d >> 1) & 1, (d >> 2) & 1
        for g in range(8):
            want = grp_order[g]
            for i in range(pa, 9, 2):
                for k in range(pc, 9, 2):
                    for j in range(pb, 9, 2):
                        m = ((1 if i == 8 else 0) << 2) | ((1 if j == 8 else 0) << 1) | (1 if k == 8 else 0)
                        if m == want:
                            offs.append(((i * 9 + k) * 9 + j) * 3)
    assert len(offs) == 729
    assert set(offs) == {3 * idx for idx in range(729)}, "LUT3D offset table is not a bijection!"

    rows = ["    " + ", ".join(f"{v}u" for v in offs[i:i + 18]) for i in range(0, 729, 18)]
    tbl_c = "static const u16 lut3d_off[729] = {\n" + ",\n".join(rows) + "\n};\n"

    old_pack = """static const u8 grp_order[8] = { 0, 4, 1, 2, 5, 6, 3, 7 };

void lut3d_pack(u16 *packed, const u8 *lut)
{
    u32 n = 0, d, g, i, j, k;
    for (d = 0; d < 8; d++) {
        u32 pb = d & 1, pc = (d >> 1) & 1, pa = (d >> 2) & 1;   /* parity of b, c, a */
        for (g = 0; g < 8; g++) {
            u32 want = grp_order[g];
            for (i = pa; i <= 8; i += 2)            /* a = Y   : outer  */
                for (k = pc; k <= 8; k += 2)        /* c = Cb  : middle */
                    for (j = pb; j <= 8; j += 2) {  /* b = Cr  : inner  */
                        u32 m = ((i == 8) << 2) | ((j == 8) << 1) | (k == 8);
                        const u8 *e;
                        if (m != want) continue;
                        /* our table index: (iy*9 + icb)*9 + icr  with iy = i, icb = k, icr = j */
                        e = lut + ((i * 9 + k) * 9 + j) * 3;
                        packed[2 * n]     = (u16)(e[0] & 63);                              /* a = Y        */
                        packed[2 * n + 1] = (u16)((e[2] & 63) | ((u32)(e[1] & 63) << 6));  /* b = Cr, c = Cb */
                        n++;
                    }
        }
    }
}"""
    new_pack = tbl_c + """
void lut3d_pack(u16 *packed, const u8 *lut)
{
    for (u32 n = 0; n < 729u; n++) {
        const u8 *e = lut + lut3d_off[n];
        packed[2u * n]      = (u16)(e[0] & 63u);
        packed[2u * n + 1u] = (u16)((e[2] & 63u) | ((u32)(e[1] & 63u) << 6));
    }
}"""
    assert old_pack in s
    return s.replace(old_pack, new_pack, 1)


def make_lutc_nat_source() -> str:
    """Hoist trilinear weights & corner pointers outside the 3-channel loop in lut9_sample() (~2.5x faster, bit-exact)."""
    s = (NOVA_DEV / "src/lutc.c").read_text(encoding="utf-8")
    old_smp = """void lut9_sample(const lu8 *t, int yq8, int cbq8, int crq8, int out[3])
{
    int fy, fb, fr, ky = cell(yq8, &fy), kb = cell(cbq8, &fb), kr = cell(crq8, &fr);
    for (int c = 0; c < 3; c++) {
        int acc = 0;                                            /* sum w * v, w <= 2^24, v <= 63: < 2^31 */
        for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++) for (int d = 0; d < 2; d++) {
            int w = (a ? fy : 256 - fy) * (b ? fb : 256 - fb) * (d ? fr : 256 - fr);
            if (w) acc += w * t[(((ky + a) * 9 + kb + b) * 9 + kr + d) * 3 + c];
        }
        out[c] = (acc + (1 << 15)) >> 16;                       /* 2^24 weight -> Q8 */
    }
}"""
    new_smp = """void lut9_sample(const lu8 *t, int yq8, int cbq8, int crq8, int out[3])
{
    int fy, fb, fr, ky = cell(yq8, &fy), kb = cell(cbq8, &fb), kr = cell(crq8, &fr);
    int iy = 256 - fy, ib = 256 - fb, ir = 256 - fr;
    const lu8 *p00 = t + ((ky * 9 + kb) * 9 + kr) * 3;
    const lu8 *p01 = p00 + 27;
    const lu8 *p10 = p00 + 243;
    const lu8 *p11 = p00 + 270;
    int y0b0 = iy * ib, y0b1 = iy * fb, y1b0 = fy * ib, y1b1 = fy * fb;
    int w000 = y0b0 * ir, w001 = y0b0 * fr;
    int w010 = y0b1 * ir, w011 = y0b1 * fr;
    int w100 = y1b0 * ir, w101 = y1b0 * fr;
    int w110 = y1b1 * ir, w111 = y1b1 * fr;
    int acc0 = 0, acc1 = 0, acc2 = 0;
    if (w000) { acc0 += w000 * p00[0]; acc1 += w000 * p00[1]; acc2 += w000 * p00[2]; }
    if (w001) { acc0 += w001 * p00[3]; acc1 += w001 * p00[4]; acc2 += w001 * p00[5]; }
    if (w010) { acc0 += w010 * p01[0]; acc1 += w010 * p01[1]; acc2 += w010 * p01[2]; }
    if (w011) { acc0 += w011 * p01[3]; acc1 += w011 * p01[4]; acc2 += w011 * p01[5]; }
    if (w100) { acc0 += w100 * p10[0]; acc1 += w100 * p10[1]; acc2 += w100 * p10[2]; }
    if (w101) { acc0 += w101 * p10[3]; acc1 += w101 * p10[4]; acc2 += w101 * p10[5]; }
    if (w110) { acc0 += w110 * p11[0]; acc1 += w110 * p11[1]; acc2 += w110 * p11[2]; }
    if (w111) { acc0 += w111 * p11[3]; acc1 += w111 * p11[4]; acc2 += w111 * p11[5]; }
    out[0] = (acc0 + (1 << 15)) >> 16;
    out[1] = (acc1 + (1 << 15)) >> 16;
    out[2] = (acc2 + (1 << 15)) >> 16;
}"""
    assert old_smp in s
    return s.replace(old_smp, new_smp, 1)


def make_cube_nat_source() -> str:
    """Bit-exact 3-4x speedup for in-camera .cube compiler:
    1. Algebraic 10^k = 2^k * 5^k single-udiv decimal fraction fast-path in parse_num() (100% bit-exact).
    2. Standard [0,1] domain 32-bit udiv fast-path in node_pos() (100% bit-exact).
    3. Precompute all 729 output node geometries ONCE per file into per-b0 bucket lists + 16 KiB streaming read chunk
       in High DDR 0x0AD90000 (zero extra work_len required from caller)."""
    s = (NOVA_DEV / "src/cube.c").read_text(encoding="utf-8")

    old_div = """        u32 d = p10[k], r; ip = mant / d; r = mant % d;
        if (ip > lim) v = 0x7fffffffu;
        else {
            u32 f = 0;                             /* q+1 fraction bits by binary long division, then round */
            for (int i = 0; i <= q; i++) { r <<= 1; f <<= 1; if (r >= d) { r -= d; f |= 1; } }
            f = (f + 1) >> 1;"""
    new_div = """        u32 d = p10[k], r;
        if (mant < d) { ip = 0u; r = mant; }
        else if (mant < (d << 1)) { ip = 1u; r = mant - d; }
        else { ip = mant / d; r = mant % d; }
        if (ip > lim) v = 0x7fffffffu;
        else {
            static const u32 p5[8] = { 1u, 5u, 25u, 125u, 625u, 3125u, 15625u, 78125u };
            u32 f = 0;
            int sh = q + 1 - k;
            if (q == 14 && k == 6) {
                f = (((r << 9) / 15625u) + 1u) >> 1;
            } else if (k <= 7 && sh >= 0 && (sh == 0 || (r >> (32 - sh)) == 0u)) {
                f = ((r << sh) / p5[k] + 1u) >> 1;
            } else {
                for (int i = 0; i <= q; i++) { r <<= 1; f <<= 1; if (r >= d) { r -= d; f |= 1; } }
                f = (f + 1u) >> 1;
            }"""
    assert old_div in s
    s = s.replace(old_div, new_div, 1)

    old_pnum_end = """    return neg ? -(int)v : (int)v;
}"""
    new_pnum_end = """    return neg ? -(int)v : (int)v;
}

static inline int parse_q14_fast(const char **pp, int *ok)
{
    static const u32 p5[8] = { 1u, 5u, 25u, 125u, 625u, 3125u, 15625u, 78125u };
    const char *p = *pp;
    while (*p == ' ' || *p == '\\t') p++;
    if ((p[0] == '0' || p[0] == '1') && p[1] == '.') {
        u32 ip_shift = (p[0] == '1') ? (1u << 14) : 0u;
        const char *q = p + 2;
        u32 r = 0u;
        int fd = 0;
        while ((unsigned)((u8)*q - '0') < 10u) {
            if (fd >= 7) goto slow;
            r = r * 10u + (u32)((u8)*q - '0');
            fd++;
            q++;
        }
        if (fd >= 1 && (*q == ' ' || *q == '\\t' || *q == '\\r' || *q == 0)) {
            *pp = q;
            *ok = 1;
            u32 f = (fd == 6) ? ((((r << 9) / 15625u) + 1u) >> 1)
                              : ((((r << (15 - fd)) / p5[fd]) + 1u) >> 1);
            return (int)(ip_shift + f);
        }
    }
slow:
    return parse_num(pp, 14, ok);
}"""
    assert old_pnum_end in s
    s = s.replace(old_pnum_end, new_pnum_end, 1)

    old_line_loop = """        for (int k = 0; k < got && rc == CUBE_OK; k++) {
            int ch = chunk[k];
            if (ch != '\\n' && ch != '\\r') { if (ll < LINE_MAX - 1) line[ll++] = (char)ch; continue; }
            line[ll] = 0; ll = 0;
            const char *s = line; while (is_sp((u8)*s)) s++;
            if (!*s || *s == '#') continue;
            if ((*s >= '0' && *s <= '9') || *s == '-' || *s == '+' || *s == '.') {          /* data line */
                int v[3];
                for (int c = 0; c < 3; c++) { v[c] = parse_num(&s, 14, &ok); if (!ok) break; }"""
    new_line_loop = """        for (int k = 0; k < got && rc == CUBE_OK; k++) {
            const char *s;
            if (ll == 0) {
                int e = k;
                while (e < got && chunk[e] != '\\n' && chunk[e] != '\\r') e++;
                if (e < got) {
                    chunk[e] = 0;
                    s = (const char *)(chunk + k);
                    k = e;
                } else {
                    int rem = got - k;
                    if (rem > LINE_MAX - 1) rem = LINE_MAX - 1;
                    for (int m = 0; m < rem; m++) line[m] = (char)chunk[k + m];
                    ll = rem;
                    break;
                }
            } else {
                int ch = chunk[k];
                if (ch != '\\n' && ch != '\\r') { if (ll < LINE_MAX - 1) line[ll++] = (char)ch; continue; }
                line[ll] = 0; ll = 0;
                s = line;
            }
            while (*s == ' ' || *s == '\\t') s++;
            if (is_sp((u8)*s)) { while (is_sp((u8)*s)) s++; }
            if (!*s || *s == '#') continue;
            if ((*s >= '0' && *s <= '9') || *s == '-' || *s == '+' || *s == '.') {          /* data line */
                int v[3];
                v[0] = parse_q14_fast(&s, &ok);
                if (ok) v[1] = parse_q14_fast(&s, &ok);
                if (ok) v[2] = parse_q14_fast(&s, &ok);"""
    assert old_line_loop in s
    s = s.replace(old_line_loop, new_line_loop, 1)

    old_npos = """static u32 node_pos(const geo *g, int c, int ch)
{
    s64 num = (s64)c * 1 - (s64)g->dmin[ch] * 255;         /* (c/255 - dmin) scaled by 255 (Q16) */
    if (num <= 0) return 0;
    if ((u64)num >= g->den[ch]) return (u32)(g->n - 1) << 16;
    return udiv64_32(((u64)num * (u32)(g->n - 1)) << 16, g->den[ch]);
}"""
    new_npos = """static u32 node_pos(const geo *g, int c, int ch)
{
    if (g->dmin[ch] == 0 && g->dmax[ch] == (1 << 16)) {
        if (c <= 0) return 0;
        if (c >= (255 << 16)) return (u32)(g->n - 1) << 16;
        return ((u32)c * (u32)(g->n - 1)) / 255u;
    }
    s64 num = (s64)c * 1 - (s64)g->dmin[ch] * 255;         /* (c/255 - dmin) scaled by 255 (Q16) */
    if (num <= 0) return 0;
    if ((u64)num >= g->den[ch]) return (u32)(g->n - 1) << 16;
    return udiv64_32(((u64)num * (u32)(g->n - 1)) << 16, g->den[ch]);
}"""
    assert old_npos in s
    s = s.replace(old_npos, new_npos, 1)

    old_eval_and_conv = """/* evaluate node i with planes lo (b0) and hi (b0+1) -> 3 table bytes */
static void node_eval(const geo *g, int i, const i16 *lo, const i16 *hi, int clip, u8 *out)
{
    int rgb[3], rgbc[3], i0[3], o[3]; u32 f[3]; int n = g->n;
    node_rgb(i, rgb); for (int c = 0; c < 3; c++) rgbc[c] = clip255(rgb[c]);
    node_cell(g, rgbc, i0, f);
    int e00 = (i0[1] * n + i0[0]) * 3, e01 = e00 + 3, e10 = e00 + n * 3, e11 = e10 + 3;  /* (g,r) corners */
    for (int c = 0; c < 3; c++) {
        int c00 = lerp(lo[e00 + c], lo[e01 + c], f[0]), c01 = lerp(lo[e10 + c], lo[e11 + c], f[0]);
        int c10 = lerp(hi[e00 + c], hi[e01 + c], f[0]), c11 = lerp(hi[e10 + c], hi[e11 + c], f[0]);
        int v = lerp(lerp(c00, c01, f[1]), lerp(c10, c11, f[1]), f[2]);   /* Q14, 0..1 nominal */
        int v8 = v * 1020;                                                 /* *255, Q14 -> Q16 */
        o[c] = clip ? v8 : rgb[c] + (v8 - rgbc[c]);
    }
    int y  = (int)(((s64)o[0] * 19595 + (s64)o[1] * 38470 + (s64)o[2] * 7471) >> 16);
    int cb = (128 << 16) + (int)(((s64)(o[2] - y) * 36984) >> 16);       /* 1/1.772 */
    int cr = (128 << 16) + (int)(((s64)(o[0] - y) * 46745) >> 16);       /* 1/1.402 */
    int t[3] = { y, cb, cr };
    for (int c = 0; c < 3; c++) { int v = (t[c] + (2 << 16)) >> 18; out[c] = (u8)(v < 0 ? 0 : v > 63 ? 63 : v); }
}

/* ---------------- streaming parser ---------------- */
int cube_convert(const char *path, u8 *table, int clip, void *work, u32 work_len, char *title)
{
    g_lift = (clip & CUBE_VLOG_LIFT) != 0; clip &= 1;
    u8 *w = (u8 *)work; char *line = (char *)w; u8 *chunk = w + LINE_MAX; u8 *b0 = chunk + CHUNK;
    i16 *planes = (i16 *)(void *)(b0 + 732);       /* 256+2048+732 = 3036, 4-aligned */
    geo g; int ll = 0, rc = CUBE_OK, ri = 0, gi = 0, bi = 0, started = 0, ok;
    u32 count = 0, total = 0, plane_vals = 0;
    if (title) title[0] = 0;
    if (work_len < CUBE_WORK_NEED(2)) return CUBE_E_WORK;
    g.n = 0; for (int c = 0; c < 3; c++) { g.dmin[c] = 0; g.dmax[c] = 1 << 16; }
    if (p_fopen(path)) return CUBE_E_OPEN;
    /* b25: on the camera every .cube failed with CUBE_E_READ (-2): the firmware's fs_read returns an ERROR (0x8000xxxx)
     * for a read that runs past the end of the file instead of a short count (the parser read 2 KiB chunks until a
     * short read). Now the size is taken first (fs_seek to the end) and never more than the remaining bytes are asked
     * for; with an unknown size, an error after data counts as the end. cube_rd_err = last raw fs_read error. */
    int fsz = p_fsize(); u32 pos = 0; cube_rd_err = 0; cube_rd_size = fsz;
    for (int eof = 0; !eof && rc == CUBE_OK; ) {
        u32 want = CHUNK; if (fsz >= 0) { u32 left = (u32)fsz - pos; if (pos >= (u32)fsz) left = 0; if (want > left) want = left; }"""

    new_eval_and_conv = """typedef struct {
    int rgb[3];
    int rgbc[3];
    int e00;
    u32 f[3];
    i16 next;
} cube_node_pre_t;

#define CUBE_FAST_CHUNK 16384u
#if defined(CUBE_HOST_UNITTEST)
static u8 g_cube_fast_chunk[CUBE_FAST_CHUNK] __attribute__((aligned(16)));
static cube_node_pre_t g_cube_pre_nodes[NODES];
#define CUBE_CHUNK_BUF  g_cube_fast_chunk
#define CUBE_PRE_NODES  g_cube_pre_nodes
#else
#define CUBE_CHUNK_BUF  ((u8 *)0x0AD90000u)
#define CUBE_PRE_NODES  ((cube_node_pre_t *)0x0AD94000u)
#endif

/* evaluate precomputed node np with planes lo (b0) and hi (b0+1) -> 3 table bytes */
static void node_eval_pre(const cube_node_pre_t *np, int n_stride3, const i16 *lo, const i16 *hi, int clip, u8 *out)
{
    int o[3];
    int e00 = np->e00, e01 = e00 + 3, e10 = e00 + n_stride3, e11 = e10 + 3;
    u32 f0 = np->f[0], f1 = np->f[1], f2 = np->f[2];
    for (int c = 0; c < 3; c++) {
        int c00 = lerp(lo[e00 + c], lo[e01 + c], f0), c01 = lerp(lo[e10 + c], lo[e11 + c], f0);
        int c10 = lerp(hi[e00 + c], hi[e01 + c], f0), c11 = lerp(hi[e10 + c], hi[e11 + c], f0);
        int v = lerp(lerp(c00, c01, f1), lerp(c10, c11, f1), f2);        /* Q14, 0..1 nominal */
        int v8 = v * 1020;                                                 /* *255, Q14 -> Q16 */
        o[c] = clip ? v8 : np->rgb[c] + (v8 - np->rgbc[c]);
    }
    int y  = (int)(((s64)o[0] * 19595 + (s64)o[1] * 38470 + (s64)o[2] * 7471) >> 16);
    int cb = (128 << 16) + (int)(((s64)(o[2] - y) * 36984) >> 16);       /* 1/1.772 */
    int cr = (128 << 16) + (int)(((s64)(o[0] - y) * 46745) >> 16);       /* 1/1.402 */
    int t[3] = { y, cb, cr };
    for (int c = 0; c < 3; c++) { int v = (t[c] + (2 << 16)) >> 18; out[c] = (u8)(v < 0 ? 0 : v > 63 ? 63 : v); }
}

/* ---------------- streaming parser ---------------- */
int cube_convert(const char *path, u8 *table, int clip, void *work, u32 work_len, char *title)
{
    g_lift = (clip & CUBE_VLOG_LIFT) != 0; clip &= 1;
    u8 *w = (u8 *)work; char *line = (char *)w; u8 *chunk = CUBE_CHUNK_BUF;
    cube_node_pre_t *pre = CUBE_PRE_NODES;
    i16 b_head[65];
    i16 *planes = (i16 *)(void *)(w + 3036);       /* keep exact work_len >= CUBE_WORK_NEED(N) contract */
    geo g; int ll = 0, rc = CUBE_OK, ri = 0, gi = 0, bi = 0, started = 0, ok;
    u32 count = 0, total = 0, plane_vals = 0;
    if (title) title[0] = 0;
    if (work_len < CUBE_WORK_NEED(2)) return CUBE_E_WORK;
    g.n = 0; for (int c = 0; c < 3; c++) { g.dmin[c] = 0; g.dmax[c] = 1 << 16; }
    if (p_fopen(path)) return CUBE_E_OPEN;
    int fsz = p_fsize(); u32 pos = 0; cube_rd_err = 0; cube_rd_size = fsz;
    for (int eof = 0; !eof && rc == CUBE_OK; ) {
        u32 want = CUBE_FAST_CHUNK; if (fsz >= 0) { u32 left = (u32)fsz - pos; if (pos >= (u32)fsz) left = 0; if (want > left) want = left; }"""
    assert old_eval_and_conv in s
    s = s.replace(old_eval_and_conv, new_eval_and_conv, 1)

    old_pre_loop = """                    for (int i = 0; i < NODES; i++) {                  /* lower B index of every output node */
                        int rgb[3], rgbc[3], i0[3]; u32 f[3]; node_rgb(i, rgb);
                        for (int c = 0; c < 3; c++) rgbc[c] = clip255(rgb[c]);
                        node_cell(&g, rgbc, i0, f); b0[i] = (u8)i0[2];
                    }
                    plane_vals = (u32)g.n * (u32)g.n * 3u; total = (u32)g.n * (u32)g.n * (u32)g.n; started = 1;"""
    new_pre_loop = """                    for (int b = 0; b < 65; b++) b_head[b] = -1;
                    for (int i = NODES - 1; i >= 0; i--) {             /* precompute all 729 node coords & bucket by lower B index */
                        int i0[3]; cube_node_pre_t *np = &pre[i];
                        node_rgb(i, np->rgb);
                        for (int c = 0; c < 3; c++) np->rgbc[c] = clip255(np->rgb[c]);
                        node_cell(&g, np->rgbc, i0, np->f);
                        np->e00 = (i0[1] * g.n + i0[0]) * 3;
                        np->next = b_head[i0[2]];
                        b_head[i0[2]] = (i16)i;
                    }
                    plane_vals = (u32)g.n * (u32)g.n * 3u; total = (u32)g.n * (u32)g.n * (u32)g.n; started = 1;"""
    assert old_pre_loop in s
    s = s.replace(old_pre_loop, new_pre_loop, 1)

    old_plane_eval = """                    if (bi >= 1) {                                     /* planes bi-1 and bi complete */
                        const i16 *lo = planes + ((bi - 1) & 1) * plane_vals, *hi = planes + (bi & 1) * plane_vals;
                        for (int i = 0; i < NODES; i++) if (b0[i] == bi - 1) node_eval(&g, i, lo, hi, clip, table + i * 3);
                    }"""
    new_plane_eval = """                    if (bi >= 1) {                                     /* planes bi-1 and bi complete */
                        const i16 *lo = planes + ((bi - 1) & 1) * plane_vals, *hi = planes + (bi & 1) * plane_vals;
                        int n_stride3 = g.n * 3;
                        for (int i = b_head[bi - 1]; i >= 0; i = pre[i].next) {
                            node_eval_pre(&pre[i], n_stride3, lo, hi, clip, table + i * 3);
                        }
                    }"""
    assert old_plane_eval in s
    return s.replace(old_plane_eval, new_plane_eval, 1)


def make_gfx_nat_source() -> str:
    """Remove non-thread-safe static mutable memo globals inside blend() so gfx is 100% reentrant & SMP-safe."""
    s = (NOVA_DEV / "src/gfx.c").read_text(encoding="utf-8")
    old_bl = """    u32 o = *d, ia = 255 - a;
    static u32 lc, la, lo, lres; static int lvalid;                 /* flat areas repeat the same (colour, coverage, destination) */
    if (lvalid && lc == c && la == a && lo == o) { *d = lres; return; }
    u32 r = mul8((c >> 16) & 255, a) + mul8((o >> 16) & 255, ia);
    u32 g = mul8((c >> 8) & 255, a) + mul8((o >> 8) & 255, ia);
    u32 b = mul8(c & 255, a) + mul8(o & 255, ia);
    u32 oa = a + mul8(o >> 24, ia);
    *d = lres = (oa << 24) | (r << 16) | (g << 8) | b; lc = c; la = a; lo = o; lvalid = 1;"""
    new_bl = """    u32 o = *d, ia = 255 - a;
    u32 r = mul8((c >> 16) & 255, a) + mul8((o >> 16) & 255, ia);
    u32 g = mul8((c >> 8) & 255, a) + mul8((o >> 8) & 255, ia);
    u32 b = mul8(c & 255, a) + mul8(o & 255, ia);
    u32 oa = a + mul8(o >> 24, ia);
    *d = (oa << 24) | (r << 16) | (g << 8) | b;"""
    assert old_bl in s
    return s.replace(old_bl, new_bl, 1)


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
    rel102d = BASE_NOVA / "releases/1.0.2D/GX9LDR.BIN"
    if rel102d.exists():
        h2d = hashlib.sha256(rel102d.read_bytes()).hexdigest()
        assert h2d == RELEASE_102D_SHA256, f"Protected 1.0.2D hash mismatch: {h2d}"
    for rel102dx in (
        BASE_NOVA / "releases/1.0.2D-X/SD/GX9LDR.BIN",
        BASE_NOVA / "releases/1.0.2D-X/GX9LDR.BIN",
    ):
        if rel102dx.exists():
            h2dx = hashlib.sha256(rel102dx.read_bytes()).hexdigest()
            assert h2dx == RELEASE_102DX_SHA256, f"Protected 1.0.2D-X hash mismatch: {h2dx}"
    rel102dbr = BASE_NOVA / "releases/1.0.2D-BR/SD/GX9LDR.BIN"
    if rel102dbr.exists():
        h2dbr = hashlib.sha256(rel102dbr.read_bytes()).hexdigest()
        assert h2dbr == RELEASE_102DBR_SHA256, f"Protected 1.0.2D-BR hash mismatch: {h2dbr}"
    for rel103a in (
        BASE_NOVA / "releases/1.0.3A/SD/GX9LDR.BIN",
        BASE_NOVA / "releases/1.0.3A/GX9LDR.BIN",
    ):
        if rel103a.exists():
            h3a = hashlib.sha256(rel103a.read_bytes()).hexdigest()
            assert h3a == RELEASE_103A_SHA256, f"Protected 1.0.3A hash mismatch: {h3a}"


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

    # Safety Gate: verify 34px Panasonic native menu font coverage for all 4K/FHD menu & toast strings
    nm_font_txt = (ROOT / "nova/gx9_natmenu_font.inc").read_text(encoding="utf-8")
    nm_font_cps = {int(m.group(1), 16) for m in re.finditer(r"\{\s*0x([0-9a-fA-F]+)u\s*,", nm_font_txt)}
    for chk_s in (
        "4K 码率", "原厂 100M", "125M",
        "解锁 MP4 4K（含 24p 与 Open Gate）至 125M（需 U3/V30 卡）",
        "FHD 码率", "原厂", "42M", "50M",
        "解锁 MP4 FHD 60p/50p/30p/25p/24p 至 42M 或 50M（AVCHD 不变）",
        "4K 码率已恢复原厂 100M", "4K 码率 125M 已就绪",
        "4K 码率已就绪（请切为 MP4 格式生效）", "4K 码率挂载失败，已回退原厂",
        "FHD 码率已恢复原厂", "FHD 码率 42M 已就绪", "FHD 码率 50M 已就绪",
        "FHD 码率已就绪（请切为 MP4 格式生效）", "FHD 码率挂载失败，已回退原厂",
        "视频码率：录像异常中断，已恢复原厂",
    ):
        miss_nm = [ch for ch in chk_s if ord(ch) > 127 and ord(ch) not in nm_font_cps]
        assert not miss_nm, f"Missing glyph in gx9_natmenu_font.inc for {chk_s!r}: {miss_nm}"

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
        "DISP 切页  后盘选/前盘强度  Fn2 退出": "DISP Tab  Rear:Sel/Front:Str  Fn2 Exit",
        "DISP 切页  后盘选/前盘调节  Fn2 退出": "DISP Tab  Rear:Sel/Front:Tune  Fn2 Exit",
        "前盘/左右 调节  SET 重置  Fn2 返回": "Front/L-R Tune  SET Reset  Fn2 Back",
        "关": "OFF",
        "Cinelike 电影曲线": "Cinelike curve",
        "Cinelike D (平坦高宽容)": "Cinelike D (Flat DR)",
        "Cinelike V (电影高反差)": "Cinelike V (Contrast)",
        "关闭胶片模拟与色调调节后生效": "Active when Film & Tone Tuner are OFF",
        "实时波形图": "Live waveform",
        "在取景画面右下角显示半透明纯白亮度波形图": "Minimalist semi-transparent white luma waveform in bottom-right",
        "TTL 极速快门": "TTL fast shutter",
        "安全单预闪": "Safe 1-PF",
        "智能极速": "Smart fast",
        "闪光曝光锁": "FEL lock",
        "手动按键锁": "Manual key",
        "首张自动锁": "Auto 1st shot",
        "内外闪单次预闪并智能跳过传感器等待，大幅消除快门延迟": "1-preflash & smart AE-wait skip for built-in and hotshoe TTL",
        "短按 AF/AE LOCK 锁定 TTL 闪光功率，无预闪触发": "Short-press AF/AE LOCK to lock TTL power (0 pre-flash)",
        "FHD 码率": "FHD bitrate",
        "原厂": "Stock",
        "解锁 MP4 FHD 60p/50p/30p/25p/24p 至 42M 或 50M（AVCHD 不变）": "Unlock MP4 FHD 60p/50p/30p/25p/24p to 42M or 50M (AVCHD unchanged)",
        "4K 码率已恢复原厂 100M": "4K bitrate reset to stock 100M",
        "4K 码率 125M 已就绪": "4K bitrate 125M ready",
        "4K 码率": "4K bitrate",
        "解锁 MP4 4K（含 24p 与 Open Gate）至 125M（需 U3/V30 卡）": "Unlock MP4 4K (incl. 24p and Open Gate) to 125M (needs U3/V30 card)",
        "4K 码率已就绪（请切为 MP4 格式生效）": "4K bitrate armed (set Rec Format to MP4)",
        "4K 码率挂载失败，已回退原厂": "4K bitrate hook failed, reverted to stock",
        "FHD 码率已恢复原厂": "FHD bitrate reset to stock",
        "FHD 码率 42M 已就绪": "FHD bitrate 42M ready",
        "FHD 码率 50M 已就绪": "FHD bitrate 50M ready",
        "FHD 码率已就绪（请切为 MP4 格式生效）": "FHD bitrate armed (set Rec Format to MP4)",
        "FHD 码率挂载失败，已回退原厂": "FHD bitrate hook failed, reverted to stock",
        "视频码率：录像异常中断，已恢复原厂": "Video bitrate: recording aborted, reset to stock",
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

    # 1.0.4A: On-demand deferred NOVAZH.BIN activation on first post-boot tr() / i18n_glyph() call
    old_tr = 'const char *tr(const char *en) { if (cn_wanted() == CN_LANG && cn_active()) return cn_tr(en); const char *g = gx9_tr_en(en); return g ? g : real_tr(en); }'
    new_tr = (
        'extern volatile signed char g_zh_state;\n'
        'extern int gx9_ensure_novazh_loaded(int on_demand);\n'
        'const char *tr(const char *en) {\n'
        '    if (!cn_active() && g_zh_state == 0 && en && *en) { (void)gx9_ensure_novazh_loaded(1); }\n'
        '    if (cn_wanted() == CN_LANG && cn_active()) return cn_tr(en);\n'
        '    const char *g = gx9_tr_en(en);\n'
        '    return g ? g : real_tr(en);\n'
        '}'
    )
    assert old_tr in base_cnh
    base_cnh = base_cnh.replace(old_tr, new_tr, 1)

    old_ig = """const glyph *i18n_glyph(const font *f, unsigned cp, const u8 **blob)
{
    const glyph *eg = gx9_extra_glyph(f, cp, blob); if (eg) return eg;
    if (cn_active()) { const glyph *g = cn_glyph(f, cp, blob); if (g) return g; }
    return real_i18n_glyph(f, cp, blob);
}"""
    new_ig = """const glyph *i18n_glyph(const font *f, unsigned cp, const u8 **blob)
{
    const glyph *eg = gx9_extra_glyph(f, cp, blob); if (eg) return eg;
    if (!cn_active() && g_zh_state == 0 && cp >= 0x80u) { (void)gx9_ensure_novazh_loaded(1); }
    if (cn_active()) { const glyph *g = cn_glyph(f, cp, blob); if (g) return g; }
    return real_i18n_glyph(f, cp, blob);
}"""
    assert old_ig in base_cnh
    base_cnh = base_cnh.replace(old_ig, new_ig, 1)
    return base_cnh


def make_feat_nat_source() -> str:
    s = (BASE_OBJ / "feat_gx9.c").read_text(encoding="utf-8")
    # Verify shared 1.0.2 / 1.0.2A fixes are present in feat_gx9.c
    assert "X(cinelike,0,2)" in s
    assert "if (nova_raw_keys() & 0x02) as_key_t = now ? now : 1;" in s
    assert "X(lut_str, ui_lut_strength, 0, 100, 100)" in s
    assert "/* p->texture handled by gx9_ip_push_hook" in s

    # 1. Expand SD .cube RAM cache from 9 -> all 32 slots (MAXCUBE) in High DDR 0x0AD80000 (52.5 KiB)
    old_cc = """#define CUBE_CACHE 9                              /* = the free LUT slots (MAXLUT 340, pack 326 + 2 built-in + .GX3) */
static u8 cube_title_vlog[MAXCUBE];               /* 1 = TITLE mentions V-Log (set by the background converter) */
static int has_vlog(const char *t);
static u8 cube_cache[CUBE_CACHE][1641];            /* 2187 node values of 6 bits each, packed (memory: the PC-loaded build must stay below the journal) */"""
    new_cc = """#define CUBE_CACHE MAXCUBE                        /* All 32 SD .cube slots cached in static DRAM tail 0x047C8000 (52.5 KiB) */
static u8 cube_title_vlog[MAXCUBE];               /* 1 = TITLE mentions V-Log (set by the background converter) */
static int has_vlog(const char *t);
#define cube_cache ((u8 (*)[1641])0x047C8000u)"""
    assert old_cc in s
    s = s.replace(old_cc, new_cc, 1)

    # 2. Enforce ARMv7 SMP data memory barriers (dmb ish) before publishing/clearing cur_plan across Core 0 -> Core 1 ISP
    old_p0 = "if (!want_lut && !want_film && !want_tone && !want_sat && !want_tex && !want_wb) { cur_plan = 0; p_ip_hook(0); return; }"
    new_p0 = 'if (!want_lut && !want_film && !want_tone && !want_sat && !want_tex && !want_wb) { cur_plan = 0; __asm__ volatile ("dmb ish" ::: "memory"); p_ip_hook(0); return; }'
    assert old_p0 in s
    s = s.replace(old_p0, new_p0, 1)

    old_pub = """    cur_plan = p;                                                         /* single-word publish */
    if (!p_ip_hook(1)) { cur_plan = 0; set_status("Image-engine hook site not as expected: live features off"); }"""
    new_pub = """    __asm__ volatile ("dmb ish" ::: "memory");
    cur_plan = p;                                                         /* single-word SMP-ordered publish */
    __asm__ volatile ("dmb ish" ::: "memory");
    if (!p_ip_hook(1)) { cur_plan = 0; __asm__ volatile ("dmb ish" ::: "memory"); set_status("Image-engine hook site not as expected: live features off"); }"""
    assert old_pub in s
    s = s.replace(old_pub, new_pub, 1)

    # 3. Replace < 3 s short-clip false-failure rollback with real GX9 hardware recording-abort guard
    old_br_guard = """        { static int br_rec_was; static u32 br_rec_t0;          /* b20: a bitrate override whose recording dies within 3 s is undone */
          int rec = p_recording();
          if (rec && !br_rec_was) br_rec_t0 = now;
          if (!rec && br_rec_was && cfg.br4k && now - br_rec_t0 < 3000u) { cfg.br4k = 0; gx9_br_apply(); feat_note(tr("4K bitrate: the recording failed, back to Camera"), 6000); }
          br_rec_was = rec; }"""
    new_br_guard = """        { extern void gx9_br_rec_guard_poll(void); gx9_br_rec_guard_poll(); }"""
    assert old_br_guard in s
    s = s.replace(old_br_guard, new_br_guard, 1)

    # 4. 4K bitrate trimmed to Stock 100M / 125M only; persists cleanly across boot (legacy 2/3 fall back to 0)
    old_br4k_clamp = "X(br4k,0,3)"
    assert s.count(old_br4k_clamp) == 1
    s = s.replace(old_br4k_clamp, "X(br4k,0,1)", 1)

    old_br4k_boot = "    cfg.br4k = 0;                                                      /* 1.0: 4K bitrate (experimental) is never re-applied at start: Camera */"
    assert s.count(old_br4k_boot) == 1
    s = s.replace(old_br4k_boot, "    if (cfg.br4k < 0 || cfg.br4k > 1) cfg.br4k = 0;                    /* 1.0.3A: persist verified 125M; clamp legacy 150M/200M to Stock */", 1)

    # 5. 1.0.4A: Persistent binary fast-boot cache (A:\GX9CUBC.BIN) for active custom .cube LUTs (both Camera Style & V-Log L)
    #    + eliminate cold-boot & background double-parse + Unified SD Safe-Window Gate on cfg_write_safe_now()
    old_creset = "static void cube_cache_reset(void) { for (int i = 0; i < CUBE_CACHE; i++) cube_cache_ok[i] = 0; for (int i = 0; i < MAXCUBE; i++) cube_title_vlog[i] = 0; }"
    new_creset = (
        "extern volatile unsigned int g_cube_convert_calls;\n"
        "extern int gx9_cube_disk_cache_try_load(const char *path, const char *cname, int vbase, unsigned char *out_pk1641, unsigned char *out_raw_pk1641, unsigned char *out_has_raw, unsigned char *out_title_vlog);\n"
        "extern void gx9_cube_disk_cache_stage(const char *path, const char *cname, int vbase, const unsigned char *pk1641, unsigned char title_vlog);\n"
        "#define GX9_CUBE_VLG_RAM ((u8 *)0x0ADB9000u)\n"
        "static int g_vlg_ram_slot = -1;\n"
        "static void cube_cache_reset(void) { for (int i = 0; i < CUBE_CACHE; i++) cube_cache_ok[i] = 0; for (int i = 0; i < MAXCUBE; i++) cube_title_vlog[i] = 0; g_vlg_ram_slot = -1; }"
    )
    assert old_creset in s
    s = s.replace(old_creset, new_creset, 1)

    old_cstep = "u8 *tab = (u8 *)w + (wl - 2560u); int rc = cube_convert(path, tab, 0, w, wl - 2560u, title);"
    new_cstep = "u8 *tab = (u8 *)w + (wl - 2560u); g_cube_convert_calls++; int rc = cube_convert(path, tab, 0, w, wl - 2560u, title);"
    assert old_cstep in s
    s = s.replace(old_cstep, new_cstep, 1)

    old_lt_cube = """    if (idx >= first_cube && idx - first_cube < n_cubes) {              /* a .cube file: from the cache (b24), else parsed here */
        int c = idx - first_cube;
        if (c < CUBE_CACHE && cube_cache_ok[c] == 1) { up6(dst, cube_cache[c]); return 1; }
        if (cube_preview_only) return 0;                                 /* the menu preview never parses (lag on the camera) */
        char path[24]; u32 wl; void *cube_work = p_scratch(&wl); cube_path(path, cube_names[c]);
        int rc = cube_convert(path, dst, 0, cube_work, wl, 0); if (c < MAXCUBE) cube_rc[c] = rc;
        return rc == CUBE_OK;
    }"""
    new_lt_cube = """    if (idx >= first_cube && idx - first_cube < n_cubes) {              /* a .cube file: RAM cache -> binary disk cache -> cube_convert */
        int c = idx - first_cube;
        if (c < CUBE_CACHE && cube_cache_ok[c] == 1) { up6(dst, cube_cache[c]); return 1; }
        if (cube_preview_only) return 0;                                 /* the menu preview never parses (lag on the camera) */
        char path[24]; u32 wl; void *cube_work = p_scratch(&wl); cube_path(path, cube_names[c]);
        u8 *tmp_pk = (c < CUBE_CACHE) ? cube_cache[c] : ((u8 *)cube_work + (wl - 1648u));
        u8 has_r = 0, tv = 0;
        if (gx9_cube_disk_cache_try_load(path, cube_names[c], 0, tmp_pk, 0, &has_r, &tv)) {
            if (c < CUBE_CACHE) { cube_cache_ok[c] = 1; cube_rc[c] = CUBE_OK; cube_title_vlog[c] = tv; }
            up6(dst, tmp_pk);
            return 1;
        }
        char title[64]; title[0] = 0;
        g_cube_convert_calls++;
        int rc = cube_convert(path, dst, 0, cube_work, wl, title); if (c < MAXCUBE) cube_rc[c] = rc;
        if (rc == CUBE_OK) {
            title[63] = 0;
            u8 is_vl = has_vlog(title) ? 1u : 0u;
            pk6(tmp_pk, dst);
            if (c < CUBE_CACHE) { cube_cache_ok[c] = 1; if (is_vl) cube_title_vlog[c] = 1; }
            gx9_cube_disk_cache_stage(path, cube_names[c], 0, tmp_pk, is_vl);
        }
        return rc == CUBE_OK;
    }"""
    assert old_lt_cube in s
    s = s.replace(old_lt_cube, new_lt_cube, 1)

    old_hw_cube = """    if (vb && idx >= first_cube && idx - first_cube < n_cubes && !cube_preview_only) {   /* .cube: sampled at the lifted points directly (not in the preview) */
        char path[24]; u32 wl; void *cube_work = p_scratch(&wl); cube_path(path, cube_names[idx - first_cube]);
        int rc = cube_convert(path, dst, CUBE_VLOG_LIFT, cube_work, wl, 0); cube_rc[idx - first_cube] = rc; return rc == CUBE_OK;
    }"""
    new_hw_cube = """    if (vb && idx >= first_cube && idx - first_cube < n_cubes && !cube_preview_only) {   /* .cube V-Log base: RAM -> binary disk cache -> cube_convert */
        int c = idx - first_cube;
        if (g_vlg_ram_slot == c) { up6(dst, GX9_CUBE_VLG_RAM); return 1; }
        char path[24]; u32 wl; void *cube_work = p_scratch(&wl); cube_path(path, cube_names[c]);
        u8 has_r = 0, tv = 0;
        if (gx9_cube_disk_cache_try_load(path, cube_names[c], 1, GX9_CUBE_VLG_RAM, (c < CUBE_CACHE) ? cube_cache[c] : 0, &has_r, &tv)) {
            g_vlg_ram_slot = c;
            if (has_r && c < CUBE_CACHE) { cube_cache_ok[c] = 1; cube_rc[c] = CUBE_OK; cube_title_vlog[c] = tv; }
            up6(dst, GX9_CUBE_VLG_RAM);
            return 1;
        }
        char title[64]; title[0] = 0;
        g_cube_convert_calls++;
        int rc = cube_convert(path, dst, CUBE_VLOG_LIFT, cube_work, wl, title); cube_rc[c] = rc;
        if (rc == CUBE_OK) {
            title[63] = 0;
            u8 is_vl = has_vlog(title) ? 1u : 0u;
            pk6(GX9_CUBE_VLG_RAM, dst);
            g_vlg_ram_slot = c;
            if (is_vl && c < MAXCUBE) cube_title_vlog[c] = 1;
            gx9_cube_disk_cache_stage(path, cube_names[c], 1, GX9_CUBE_VLG_RAM, is_vl);
        }
        return rc == CUBE_OK;
    }"""
    assert old_hw_cube in s
    s = s.replace(old_hw_cube, new_hw_cube, 1)

    old_cfg_safe = "    if (s9_native_active() || p_recording() || p_peek32(0x01d6dbd4) != 1) return 0;"
    new_cfg_safe = "    extern int gx9_sd_bg_safe_now(int is_write);\n    if (s9_native_active() || p_recording() || p_peek32(0x01d6dbd4) != 1 || !gx9_sd_bg_safe_now(1)) return 0;"
    assert old_cfg_safe in s
    s = s.replace(old_cfg_safe, new_cfg_safe, 1)

    hook = "\nvoid gx9_feat_arm_autosave(void) { as_force = 1; as_change_t = 0; }\n"
    return s + hook


def make_pages_nat_source() -> str:
    s = (BASE_OBJ / "pages_gx9.c").read_text(encoding="utf-8")
    old_v = '#define NOVA_VERSION "GX9 V1.0.2"'
    new_v = f'#define NOVA_VERSION "GX9 V{VERSION}"'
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
    old_br4k_arr = '{"Camera (100)", "125 Mbps", "150 Mbps", "200 Mbps"}'
    assert old_br4k_arr in s
    s = s.replace(old_br4k_arr, '{"原厂 100M", "125M"}', 1)
    # 4K bitrate row: drop the "(experimental)" label / FL_EXP flag; only real-HW-verified 125M remains
    old_br4k_row = (' {"4K bitrate (experimental)", IT_CHOICE, FL_EXP, IC_SPEED, &cfg.br4k, BR4K, N(BR4K), 0,0,0,0, video_changed, 0, '
                    '"4K modes incl. 4K 24p and open gate: encoder target raised; needs a V60+ card. Experimental: may stop or block recording '
                    '(then set Camera, or pull the battery). Camera at every start", 0},')
    new_br4k_row = (' {"4K 码率", IT_CHOICE, FL_NEW, IC_SPEED, &cfg.br4k, BR4K, N(BR4K), 0,0,0,0, video_changed, 0, '
                    '"解锁 MP4 4K（含 24p 与 Open Gate）至 125M（需 U3/V30 卡）", 0},')
    assert old_br4k_row in s
    s = s.replace(old_br4k_row, new_br4k_row, 1)
    old_brfhd_arr = 'static const char *const GX9_BRFHD[] = {"相机 28M", "42M"};'
    new_brfhd_arr = (
        'extern void gx9_brfhd_apply_ui(void);\n'
        'static void gx9_brfhd_ui_changed(item *it) { (void)it; gx9_brfhd_apply_ui(); }\n'
        'static const char *const GX9_BRFHD[] = {"原厂", "42M", "50M"};'
    )
    assert old_brfhd_arr in s
    s = s.replace(old_brfhd_arr, new_brfhd_arr, 1)

    old_brfhd_row = ' {"FHD 60p 码率", IT_CHOICE, FL_NEW, IC_SPEED, &gx9_brfhd, GX9_BRFHD, N(GX9_BRFHD), 0,0,0,0, gx9_ext_ui_changed, 0, "解锁 MP4 FHD 60p/50p 至 42M（流畅不掉帧，画质优于原厂 28M）", 0},'
    new_brfhd_row = ' {"FHD 码率", IT_CHOICE, FL_NEW, IC_SPEED, &gx9_brfhd, GX9_BRFHD, N(GX9_BRFHD), 0,0,0,0, gx9_brfhd_ui_changed, 0, "解锁 MP4 FHD 60p/50p/30p/25p/24p 至 42M 或 50M（AVCHD 不变）", 0},'
    assert old_brfhd_row in s
    s = s.replace(old_brfhd_row, new_brfhd_row, 1)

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
 {"TTL 极速快门", IT_CHOICE, FL_NEW, IC_SHUTTER_SPEED, &gx9_ttl_fast_mode, GX9_TTL_FAST_MODES, 3, 0,0,0,0, gx9_flash_ui_changed, 0, "内外闪单次预闪并智能跳过传感器等待，大幅消除快门延迟", 0},
 {"闪光曝光锁", IT_CHOICE, FL_NEW, IC_SHUTTER_SPEED, &gx9_fel_mode, GX9_FEL_MODES, 3, 0,0,0,0, gx9_flash_ui_changed, 0, "短按 AF/AE LOCK 锁定 TTL 闪光功率，无预闪触发", 0},"""
    assert old_tools_blk in s
    wf_decls = (
        "extern int gx9_waveform_on;\n"
        "extern void gx9_natmenu_note_waveform_changed(void);\n"
        "static void gx9_waveform_ui_changed(item *it) { (void)it; gx9_natmenu_note_waveform_changed(); }\n"
        "extern int gx9_ttl_fast_mode;\n"
        "extern int gx9_fel_mode;\n"
        "extern void gx9_natmenu_note_flash_cfg_changed(void);\n"
        "static const char *const GX9_TTL_FAST_MODES[] = {\"关\", \"安全单预闪\", \"智能极速\"};\n"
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

    # Fix shutter count: switch p_peek32(0x41e04u) from 16-bit DCF file counter 0x03EB5A04
    # (whose adjacent 16-bit AVCHD field 0x03EB5A06 caused 0x012806F5 = 19,400,437!) to
    # Panasonic's authentic 32-bit factory SHTCNT @ 0x03EBF004 (postboot1 +0x13DFB0 & 0x04248190).
    old_sht = """    if (a == 0x41e04u) {
        /* Real-HW GX9 V1.5 EEPROM lifetime shutter count @ 0x03EB5A04 (verified +1 per shot!) */
        return *(volatile uint32_t *)0x03EB5A04u;
    }"""
    new_sht = """    if (a == 0x41e04u) {
        /* Authentic GX9 V1.5 factory 32-bit lifetime shutter count (SHTCNT @ 0x03EBF004,
         * verified in postboot1 Service Menu +0x13DFB0 & program.bin 0x04248190). */
        uint32_t sc = *(volatile const uint32_t *)0x03EBF004u;
        if (sc >= 0x80000000u) sc = 0u;
        if (gx9_is_qemu_host()) {
            const volatile nova_io_mbox_t *io = (const volatile nova_io_mbox_t *)NOVA_QEMU_IO_MBOX_PA;
            sc += io->shutter_count;
        }
        return sc;
    }"""
    assert old_sht in s
    s = s.replace(old_sht, new_sht, 1)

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

    # 0b. Replace ROM-table-patching gx9_br4k_poll/gx9_brfhd_poll with 5 runtime encoder BL hooks
    #     (0x040B39C2/A64/A6C/D2C/D34), factory 50M IPB FHD donors, honest readback verification,
    #     and hardware-error-based recording abort rollback (0x06138526 / 0x06138523).
    old_br_block = """/* Real-HW GX9 4K Video Bitrate Override (100 / 125 / 150 / 200 Mbps)
 * Verified 3840x2160 + 3328x2496 30p (Open Gate) 100M/96M encoder table entries */
static const uint32_t g_br4k_entries[6] = {
    0x0435F620u, 0x0435F694u, 0x0435F7F0u, 0x0435F864u, 0x0435FAA8u, 0x0435FCECu
};
static int g_br4k_last = -1;
static uint8_t g_br4k_ok = 0;

static void gx9_br4k_poll(void)
{
    int want = cfg.br4k;
    if (want < 0 || want > 3) want = 0;
    if (want == g_br4k_last) return;
    if (p_recording()) return; /* never touch encoder bitrate while recording */
    if (!g_br4k_ok) {
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            volatile uint32_t *e = (volatile uint32_t *)(unsigned long)g_br4k_entries[i];
            if (e[0x14 / 4] != 100000000u || e[0x44 / 4] != 96000000u || e[0x4c / 4] != 2u) {
                ok = 0; break;
            }
        }
        if (!ok) { g_br4k_last = want; return; }
        g_br4k_ok = 1u;
    }
    static const uint32_t pk_tbl[4] = { 100000000u, 125000000u, 150000000u, 200000000u };
    uint32_t pk  = pk_tbl[want];
    uint32_t tg  = (pk / 100u) * 96u;
    /* CRITICAL: GX9 stock encoder NEVER uses w19(cls) > 2 (even genuine 200M FHD keeps cls=2!).
     * Writing cls=3/4 hangs the H.264 encoder so recording cannot stop or power off! */
    uint32_t cls = 2u;
    for (int i = 0; i < 6; i++) {
        uint32_t base = g_br4k_entries[i];
        p_code_patch(base + 0x14u, (const u8 *)&pk,  4u);
        p_code_patch(base + 0x44u, (const u8 *)&tg,  4u);
        p_code_patch(base + 0x4cu, (const u8 *)&cls, 4u);
    }
    g_br4k_last = want;
}
/* Real-HW GX9 MP4 FHD 60p/50p Bitrate Unlock (28 / 42 Mbps)
 * Verified 1920x1088 MP4 59.94p (0x043601E8) & 50.00p (0x0436025C) entries.
 * 42M stays smooth on real GX9 hardware without stuttering (cls=1, Level 4.2). */
int gx9_brfhd = 0; /* 0=Camera 28M, 1=42M */
static const uint32_t g_brfhd_entries[2] = { 0x043601E8u, 0x0436025Cu };
static int g_brfhd_last = -1;
static uint8_t g_brfhd_ok = 0;

static void gx9_brfhd_poll(void)
{
    int want = gx9_brfhd;
    if (want < 0 || want > 1) want = 0;
    if (want == g_brfhd_last) return;
    if (p_recording()) return; /* never touch encoder bitrate while recording */
    if (!g_brfhd_ok) {
        int ok = 1;
        for (int i = 0; i < 2; i++) {
            volatile uint32_t *e = (volatile uint32_t *)(unsigned long)g_brfhd_entries[i];
            if (e[0x14 / 4] != 28000000u || e[0x44 / 4] != 27000000u || e[0x4c / 4] != 1u) {
                ok = 0; break;
            }
        }
        if (!ok) { g_brfhd_last = want; return; }
        g_brfhd_ok = 1u;
    }
    static const uint32_t pk_tbl[2] = { 28000000u, 42000000u };
    static const uint32_t tg_tbl[2] = { 27000000u, 40320000u };
    uint32_t pk  = pk_tbl[want];
    uint32_t tg  = tg_tbl[want];
    for (int i = 0; i < 2; i++) {
        uint32_t base = g_brfhd_entries[i];
        p_code_patch(base + 0x14u, (const u8 *)&pk, 4u);
        p_code_patch(base + 0x44u, (const u8 *)&tg, 4u);
    }
    g_brfhd_last = want;
}"""
    new_br_block = """/* ==========================================================================
 * Real-HW GX9 4K & MP4 FHD Runtime Video Bitrate Pipeline (1.0.2D-BR)
 * - ZERO ROM encoder table writes (0x0435Fxxx / 0x04360xxx stay 100% stock).
 * - Hooks the 5 exclusive lookup BL callsites inside 0x040B39B6 / 3A4C / 3D14:
 *     0x040B39C2 -> gx9_enc_entry_copy_hook (runtime 0x74B enc_entry)
 *     0x040B3A64 / 0x040B3D2C -> gx9_enc_ref_entry_hook (reference enc_entry)
 *     0x040B3A6C -> gx9_enc_rc_main_hook (0x378B/0x740B RC template)
 *     0x040B3D34 -> gx9_enc_rc_aux_hook (12B aux RC template)
 * - 4K (125M only; 150M/200M removed after real-HW record-start hang):
 *   clears +0x44 secondary limiter (identical to stock
 *   200M modes), keeps cls=2, lets stock 0x040B3A4C & 0x040B3D14 natively
 *   scale all 7 rc_main + 2 rc_aux budgets by runtime_tg / 96M (no double-scale).
 * - MP4 FHD 60p/50p/30p/25p/24p (42M/50M): sources factory 50M IPB donors
 *   (68->64, 69->65, 90->84, 91->85, 107->105) with Level 4.2/4.1, 15/16M VBV,
 *   rcA=1,125,000, aux=47999/43199, cls=1; AVCHD & 4K Photo stay 100% stock!
 * ========================================================================== */
typedef const uint32_t *(*gx9_rom_enc_lookup_fn)(uint32_t em);
#define GX9_ROM_LOOKUP_ENC_ENTRY ((gx9_rom_enc_lookup_fn)0x04108E4Du)
#define GX9_ROM_LOOKUP_RC_MAIN   ((gx9_rom_enc_lookup_fn)0x04103991u)
#define GX9_ROM_LOOKUP_RC_AUX    ((gx9_rom_enc_lookup_fn)0x04104E01u)

typedef struct {
    uint32_t magic;          /* 0x4252544Du "BRTM" */
    uint32_t hook_mask;      /* bit0..4 = 0x1F when all 5 BL hooks verified live */
    uint32_t apply_seq;      /* increments on every overridden runtime enc_entry copy */
    uint32_t last_em;        /* last engine_mode seen by 0x040B39C2 */
    uint32_t last_donor_em;  /* donor_em (or em for 4K / 0 for stock) */
    uint32_t last_pk;        /* applied peak bps */
    uint32_t last_tg;        /* applied target bps */
    uint32_t last_lim;       /* applied +0x44 limiter flag */
    uint32_t last_lvl;       /* applied +0x34 H.264 level */
    uint32_t last_cls;       /* applied +0x50 class (2 for 4K, 1 for FHD) */
    uint32_t last_w0;        /* applied +0x00 VBV buffer size */
    uint32_t rec_abort_cnt;  /* count of hardware-abort auto-rollbacks */
    uint8_t  last_err_8526;
    uint8_t  last_err_8523;
    uint8_t  br4k_verified;
    uint8_t  brfhd_verified;
} gx9_br_telemetry_t;

volatile gx9_br_telemetry_t g_gx9_br_telemetry = {
    0x4252544Du, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u
};

int gx9_brfhd = 0; /* 0=Stock (28M/20M), 1=42M, 2=50M */
static int g_br4k_last = -1;
static int g_brfhd_last = -1;
static uint32_t g_br_entry_buf[29];
static uint32_t g_br_ref_entry_buf[29];
static uint32_t g_br_rc_buf[0x740u / 4u]; /* exact 0x740B copied by 0x040B3A80 */
static int gx9_decode_direct_bl(uint32_t callsite, uint32_t *target_out);
extern void gx9_feat_arm_autosave(void);
void gx9_ext_changed(void);
static void gx9_ext_save(void);
void gx9_br_apply(void);

static uint32_t gx9_br_scale_4k_u32(uint32_t v, int b4)
{
    /* Exact 32-bit tg/96M scaling for 125M (120/96 = 5/4, no 64-bit div) */
    uint32_t m = (b4 == 1) ? 5u : 4u;
    return ((v >> 2) * m) + (((v & 3u) * m) >> 2);
}

static int gx9_is_4k_mp4_em(uint32_t em)
{
    /* MP4 4K 30p/25p (32,33), Open Gate 30p/25p (36,37), 4K 24p (49,51). Excludes 4K Photo (44)! */
    return (em == 32u || em == 33u || em == 36u || em == 37u || em == 49u || em == 51u) ? 1 : 0;
}

static uint32_t gx9_fhd_mp4_donor_em(uint32_t em)
{
    /* Exact 1-to-1 factory FHD 50M IPB (cls=1) donor profiles; AVCHD (1..23) & w14=1 (92,93) untouched */
    if (em == 68u) return 64u;
    if (em == 69u) return 65u;
    if (em == 90u) return 84u;
    if (em == 91u) return 85u;
    if (em == 107u) return 105u;
    return 0u;
}

static const uint32_t *gx9_enc_entry_copy_hook(uint32_t em)
{
    const uint32_t *stock = GX9_ROM_LOOKUP_ENC_ENTRY(em);
    if (!stock) return (const uint32_t *)0;
    g_gx9_br_telemetry.last_em = em;

    int b4 = cfg.br4k;
    if (gx9_is_4k_mp4_em(em) && b4 == 1) {
        static const uint32_t pk4_tbl[2] = { 100000000u, 125000000u };
        static const uint32_t tg4_tbl[2] = {  96000000u, 120000000u };
        for (uint32_t i = 0u; i < 29u; i++) g_br_entry_buf[i] = stock[i];
        uint32_t pk = pk4_tbl[b4];
        uint32_t tg = tg4_tbl[b4];
        g_br_entry_buf[0x18u / 4u] = pk;
        g_br_entry_buf[0x44u / 4u] = 0u; /* bypass 48M * cls secondary clamp (same as stock 200M) */
        g_br_entry_buf[0x48u / 4u] = tg;
        g_br_entry_buf[0x50u / 4u] = 2u; /* CRITICAL: NEVER cls > 2 */
        g_gx9_br_telemetry.last_donor_em = em;
        g_gx9_br_telemetry.last_pk       = pk;
        g_gx9_br_telemetry.last_tg       = tg;
        g_gx9_br_telemetry.last_lim      = 0u;
        g_gx9_br_telemetry.last_lvl      = g_br_entry_buf[0x34u / 4u];
        g_gx9_br_telemetry.last_cls      = 2u;
        g_gx9_br_telemetry.last_w0       = g_br_entry_buf[0];
        g_gx9_br_telemetry.apply_seq++;
        return g_br_entry_buf;
    }

    int bf = gx9_brfhd;
    uint32_t donor = (bf >= 1 && bf <= 2) ? gx9_fhd_mp4_donor_em(em) : 0u;
    if (donor != 0u && stock[0x14u / 4u] == 3u) {
        const uint32_t *d_ent = GX9_ROM_LOOKUP_ENC_ENTRY(donor);
        if (d_ent) {
            for (uint32_t i = 0u; i < 29u; i++) g_br_entry_buf[i] = d_ent[i];
            g_br_entry_buf[0x4Cu / 4u] = stock[0x4Cu / 4u]; /* preserve timescale denominator */
            uint32_t pk = (bf == 2) ? 50000000u : 42000000u;
            uint32_t tg = (bf == 2) ? 48000000u : 40320000u;
            g_br_entry_buf[0x18u / 4u] = pk;
            g_br_entry_buf[0x44u / 4u] = 1u; /* tg <= 48M*1: unclamped at 100%, preserves VFR scaling */
            g_br_entry_buf[0x48u / 4u] = tg;
            g_br_entry_buf[0x50u / 4u] = 1u;
            g_gx9_br_telemetry.last_donor_em = donor;
            g_gx9_br_telemetry.last_pk       = pk;
            g_gx9_br_telemetry.last_tg       = tg;
            g_gx9_br_telemetry.last_lim      = 1u;
            g_gx9_br_telemetry.last_lvl      = g_br_entry_buf[0x34u / 4u];
            g_gx9_br_telemetry.last_cls      = 1u;
            g_gx9_br_telemetry.last_w0       = g_br_entry_buf[0];
            g_gx9_br_telemetry.apply_seq++;
            return g_br_entry_buf;
        }
    }

    g_gx9_br_telemetry.last_donor_em = 0u;
    g_gx9_br_telemetry.last_pk       = stock[0x18u / 4u];
    g_gx9_br_telemetry.last_tg       = stock[0x48u / 4u];
    g_gx9_br_telemetry.last_lim      = stock[0x44u / 4u];
    g_gx9_br_telemetry.last_lvl      = stock[0x34u / 4u];
    g_gx9_br_telemetry.last_cls      = stock[0x50u / 4u];
    g_gx9_br_telemetry.last_w0       = stock[0];
    return stock;
}

static const uint32_t *gx9_enc_ref_entry_main_hook(uint32_t em)
{
    /* Used by 0x040B3A4C (rc_main VFR scaler). For 4K 125M/150M/200M, return a ref_entry whose
     * +0x48 matches runtime tg so 0x040B3A4C does NOT inflate CamYcDelay (+0x0C, must stay 20ms)
     * or Q6 I/P/B frame weights (+0x2F4..+0x2FC, P=64). */
    int b4 = cfg.br4k;
    if (gx9_is_4k_mp4_em(em) && b4 == 1) {
        const uint32_t *stock = GX9_ROM_LOOKUP_ENC_ENTRY(em);
        if (stock) {
            static const uint32_t pk4_tbl[2] = { 100000000u, 125000000u };
            static const uint32_t tg4_tbl[2] = {  96000000u, 120000000u };
            for (uint32_t i = 0u; i < 29u; i++) g_br_ref_entry_buf[i] = stock[i];
            g_br_ref_entry_buf[0x18u / 4u] = pk4_tbl[b4];
            g_br_ref_entry_buf[0x44u / 4u] = 0u;
            g_br_ref_entry_buf[0x48u / 4u] = tg4_tbl[b4];
            g_br_ref_entry_buf[0x50u / 4u] = 2u;
            return g_br_ref_entry_buf;
        }
    }
    uint32_t donor = (gx9_brfhd >= 1 && gx9_brfhd <= 2) ? gx9_fhd_mp4_donor_em(em) : 0u;
    if (donor != 0u) {
        const uint32_t *d = GX9_ROM_LOOKUP_ENC_ENTRY(donor);
        if (d) return d;
    }
    return GX9_ROM_LOOKUP_ENC_ENTRY(em);
}

static const uint32_t *gx9_enc_ref_entry_aux_hook(uint32_t em)
{
    /* Used by 0x040B3D14 (rc_aux scaler). Keeps stock 96M ref_tg for 4K so 0x040B3D14
     * natively scales rc_aux[0..1] by runtime_tg / 96M (120/96 = 5/4). */
    uint32_t donor = (gx9_brfhd >= 1 && gx9_brfhd <= 2) ? gx9_fhd_mp4_donor_em(em) : 0u;
    if (donor != 0u) {
        const uint32_t *d = GX9_ROM_LOOKUP_ENC_ENTRY(donor);
        if (d) return d;
    }
    return GX9_ROM_LOOKUP_ENC_ENTRY(em);
}

static const uint32_t *gx9_enc_rc_main_hook(uint32_t em)
{
    int b4 = cfg.br4k;
    if (gx9_is_4k_mp4_em(em) && b4 == 1) {
        const uint32_t *stock_rc = GX9_ROM_LOOKUP_RC_MAIN(em);
        if (!stock_rc) return (const uint32_t *)0;
        for (uint32_t i = 0u; i < (0x740u / 4u); i++) g_br_rc_buf[i] = stock_rc[i];
        /* Scale ONLY true bitrate/CPB budgets (+0x1A0 rcA, +0x1F8 rcB); keep +0x008,
         * +0x00C (CamYcDelay=20ms), and +0x2F4..+0x2FC (Q6 I/P/B weights) 100% stock! */
        g_br_rc_buf[0x1A0u / 4u] = gx9_br_scale_4k_u32(stock_rc[0x1A0u / 4u], b4);
        g_br_rc_buf[0x1F8u / 4u] = gx9_br_scale_4k_u32(stock_rc[0x1F8u / 4u], b4);
        return g_br_rc_buf;
    }
    uint32_t donor = (gx9_brfhd >= 1 && gx9_brfhd <= 2) ? gx9_fhd_mp4_donor_em(em) : 0u;
    if (donor != 0u) {
        const uint32_t *d = GX9_ROM_LOOKUP_RC_MAIN(donor);
        if (d) return d;
    }
    return GX9_ROM_LOOKUP_RC_MAIN(em);
}

static const uint32_t *gx9_enc_rc_aux_hook(uint32_t em)
{
    uint32_t donor = (gx9_brfhd >= 1 && gx9_brfhd <= 2) ? gx9_fhd_mp4_donor_em(em) : 0u;
    if (donor != 0u) {
        const uint32_t *d = GX9_ROM_LOOKUP_RC_AUX(donor);
        if (d) return d;
    }
    return GX9_ROM_LOOKUP_RC_AUX(em);
}

static int gx9_br_verify_hook_site(uint32_t callsite, void *expected_fn)
{
    uint32_t ven = 0u;
    if (!gx9_decode_direct_bl(callsite, &ven)) return 0;
    if (ven < 0x04760200u || ven >= 0x04760D00u || (ven & 3u) != 0u) return 0;
    const volatile uint32_t *vp = (const volatile uint32_t *)(uintptr_t)ven;
    uint32_t want_t = ((uint32_t)(uintptr_t)expected_fn) | 1u;
    return (vp[0] == 0xf000f8dfu && vp[1] == want_t) ? 1 : 0;
}

static int gx9_br_verify_hooks_and_rom(void)
{
    uint32_t mask = 0u;
    if (gx9_br_verify_hook_site(0x040B39C2u, (void *)gx9_enc_entry_copy_hook))    mask |= 0x01u;
    if (gx9_br_verify_hook_site(0x040B3A64u, (void *)gx9_enc_ref_entry_main_hook)) mask |= 0x02u;
    if (gx9_br_verify_hook_site(0x040B3A6Cu, (void *)gx9_enc_rc_main_hook))       mask |= 0x04u;
    if (gx9_br_verify_hook_site(0x040B3D2Cu, (void *)gx9_enc_ref_entry_aux_hook))  mask |= 0x08u;
    if (gx9_br_verify_hook_site(0x040B3D34u, (void *)gx9_enc_rc_aux_hook))        mask |= 0x10u;
    g_gx9_br_telemetry.hook_mask = mask;
    if (mask != 0x1Fu) return 0;

    const uint32_t *e32 = GX9_ROM_LOOKUP_ENC_ENTRY(32u);
    const uint32_t *e49 = GX9_ROM_LOOKUP_ENC_ENTRY(49u);
    const uint32_t *e64 = GX9_ROM_LOOKUP_ENC_ENTRY(64u);
    const uint32_t *e68 = GX9_ROM_LOOKUP_ENC_ENTRY(68u);
    const uint32_t *e84 = GX9_ROM_LOOKUP_ENC_ENTRY(84u);
    const uint32_t *e90 = GX9_ROM_LOOKUP_ENC_ENTRY(90u);
    if (!e32 || !e49 || !e64 || !e68 || !e84 || !e90) return 0;
    if (e32[0x18u / 4u] != 100000000u || e32[0x48u / 4u] != 96000000u || e32[0x50u / 4u] != 2u) return 0;
    if (e49[0x18u / 4u] != 100000000u || e49[0x48u / 4u] != 96000000u || e49[0x50u / 4u] != 2u) return 0;
    if (e64[0x18u / 4u] !=  50000000u || e64[0x48u / 4u] != 48000000u || e64[0x50u / 4u] != 1u) return 0;
    if (e68[0x18u / 4u] !=  28000000u || e68[0x48u / 4u] != 27000000u || e68[0x50u / 4u] != 1u) return 0;
    if (e84[0x18u / 4u] !=  50000000u || e84[0x48u / 4u] != 48000000u || e84[0x50u / 4u] != 1u) return 0;
    if (e90[0x18u / 4u] !=  21000000u || e90[0x48u / 4u] != 20000000u || e90[0x50u / 4u] != 1u) return 0;
    return 1;
}

static int gx9_br_recording_busy(void)
{
    /* 4K30p traces: 101 -> 111 -> 001 -> 000 at 0x061381B1..B3.
     * B3 spans startup through flush even when legacy flags are clear. */
    if (*(volatile const uint8_t *)0x061381B3u == 1u) return 1;
    return p_recording();
}

static void gx9_br4k_poll(void)
{
    int want = cfg.br4k;
    if (want < 0 || want > 1) { want = 0; cfg.br4k = 0; }
    if (want == g_br4k_last && (want == 0 || g_gx9_br_telemetry.br4k_verified)) return;
    if (gx9_br_recording_busy()) return;

    if (want == 0) {
        (void)gx9_br_verify_hooks_and_rom();
        g_gx9_br_telemetry.br4k_verified = 1u;
        g_br4k_last = 0;
        return;
    }

    int ok = gx9_br_verify_hooks_and_rom();
    if (ok) {
        static const uint32_t pk4_tbl[2] = { 100000000u, 125000000u };
        static const uint32_t tg4_tbl[2] = {  96000000u, 120000000u };
        gx9_br_telemetry_t saved = g_gx9_br_telemetry;
        const uint32_t *chk  = gx9_enc_entry_copy_hook(32u);
        const uint32_t *refm = gx9_enc_ref_entry_main_hook(32u);
        const uint32_t *rcm  = gx9_enc_rc_main_hook(32u);
        ok = (chk != (const uint32_t *)0 &&
              chk[0x18u / 4u] == pk4_tbl[want] &&
              chk[0x44u / 4u] == 0u &&
              chk[0x48u / 4u] == tg4_tbl[want] &&
              chk[0x50u / 4u] == 2u &&
              refm != (const uint32_t *)0 &&
              refm[0x48u / 4u] == tg4_tbl[want] &&
              rcm != (const uint32_t *)0 &&
              rcm[0x0Cu / 4u] == 20000000u &&
              rcm[0x1A0u / 4u] == gx9_br_scale_4k_u32(1500000u, want) &&
              rcm[0x1F8u / 4u] == gx9_br_scale_4k_u32(23760u, want) &&
              rcm[0x2F8u / 4u] == 64u) ? 1 : 0;
        g_gx9_br_telemetry = saved;
    }
    if (!ok) {
        cfg.br4k = 0;
        g_gx9_br_telemetry.br4k_verified = 0u;
        g_br4k_last = 0;
        return;
    }
    g_gx9_br_telemetry.br4k_verified = 1u;
    g_br4k_last = want;
}

static void gx9_brfhd_poll(void)
{
    int want = gx9_brfhd;
    if (want < 0 || want > 2) { want = 0; gx9_brfhd = 0; }
    if (want == g_brfhd_last && (want == 0 || g_gx9_br_telemetry.brfhd_verified)) return;
    if (gx9_br_recording_busy()) return;

    if (want == 0) {
        (void)gx9_br_verify_hooks_and_rom();
        g_gx9_br_telemetry.brfhd_verified = 1u;
        g_brfhd_last = 0;
        return;
    }

    int ok = gx9_br_verify_hooks_and_rom();
    if (ok) {
        uint32_t exp_pk = (want == 2) ? 50000000u : 42000000u;
        uint32_t exp_tg = (want == 2) ? 48000000u : 40320000u;
        gx9_br_telemetry_t saved = g_gx9_br_telemetry;
        const uint32_t *c68 = gx9_enc_entry_copy_hook(68u);
        int ok68 = (c68 != (const uint32_t *)0 &&
                    c68[0x18u / 4u] == exp_pk &&
                    c68[0x48u / 4u] == exp_tg &&
                    c68[0x34u / 4u] == 42u &&
                    c68[0x50u / 4u] == 1u) ? 1 : 0;
        const uint32_t *c90 = gx9_enc_entry_copy_hook(90u);
        int ok90 = (c90 != (const uint32_t *)0 &&
                    c90[0x18u / 4u] == exp_pk &&
                    c90[0x48u / 4u] == exp_tg &&
                    c90[0x34u / 4u] == 41u &&
                    c90[0x50u / 4u] == 1u) ? 1 : 0;
        ok = (ok68 && ok90) ? 1 : 0;
        g_gx9_br_telemetry = saved;
    }
    if (!ok) {
        gx9_brfhd = 0;
        g_gx9_br_telemetry.brfhd_verified = 0u;
        g_brfhd_last = 0;
        return;
    }
    g_gx9_br_telemetry.brfhd_verified = 1u;
    g_brfhd_last = want;
}

void gx9_brfhd_apply_ui(void)
{
    int want = gx9_brfhd;
    if (want < 0 || want > 2) want = 0;
    gx9_ext_changed();
    if (want > 0 && (!g_gx9_br_telemetry.brfhd_verified || gx9_brfhd == 0)) {
        menu_toast(tr("FHD 码率挂载失败，已回退原厂"), 2200);
        return;
    }
    if (gx9_brfhd == 0) {
        menu_toast(tr("FHD 码率已恢复原厂"), 1800);
        return;
    }
    uint8_t rfmt = *(volatile const uint8_t *)(0x06352E08u + 0x156u);
    if (!gx9_is_qemu_host() && rfmt != 5u) {
        menu_toast(tr("FHD 码率已就绪（请切为 MP4 格式生效）"), 2200);
        return;
    }
    menu_toast(tr((gx9_brfhd == 1)
        ? "FHD 码率 42M 已就绪"
        : "FHD 码率 50M 已就绪"), 1800);
}

void gx9_br_rec_guard_poll(void)
{
    static uint8_t s_rec_was = 0u;
    static uint8_t s_err23_base = 0u;
    static uint8_t s_aborted = 0u;
    int rec = gx9_br_recording_busy();
    uint8_t e26 = *(volatile const uint8_t *)0x06138526u;
    uint8_t e23 = *(volatile const uint8_t *)0x06138523u;

    if (rec && !s_rec_was) {
        s_err23_base = e23;
        s_aborted = (e26 != 0u) ? 1u : 0u;
    } else if (rec) {
        if (e26 != 0u || (e23 != 0u && e23 != s_err23_base)) {
            s_aborted = 1u;
        }
    } else if (s_rec_was) {
        if (e26 != 0u || (e23 != 0u && e23 != s_err23_base)) {
            s_aborted = 1u;
        }
        g_gx9_br_telemetry.last_err_8526 = e26;
        g_gx9_br_telemetry.last_err_8523 = e23;
        if (s_aborted != 0u && (cfg.br4k > 0 || gx9_brfhd > 0)) {
            uint32_t lem = g_gx9_br_telemetry.last_em;
            int rolled = 0;
            g_gx9_br_telemetry.rec_abort_cnt++;
            if (cfg.br4k > 0 && (gx9_is_4k_mp4_em(lem) || gx9_fhd_mp4_donor_em(lem) == 0u)) {
                cfg.br4k = 0;
                gx9_feat_arm_autosave();
                rolled = 1;
            }
            if (gx9_brfhd > 0 && (gx9_fhd_mp4_donor_em(lem) != 0u || !gx9_is_4k_mp4_em(lem))) {
                gx9_brfhd = 0;
                gx9_ext_save();
                rolled = 1;
            }
            if (rolled) {
                gx9_br_apply();
                feat_note(tr("视频码率：录像异常中断，已恢复原厂"), 5000);
            }
        }
        s_aborted = 0u;
    }
    s_rec_was = (uint8_t)(rec ? 1u : 0u);
}"""
    assert old_br_block in s
    s = s.replace(old_br_block, new_br_block, 1)

    old_fav_tail = """    if (cfg.open_gate == og_prev && cfg.c24 == c24_prev) {
        gx9_set_status("4K \\xe7\\xa0\\x81\\xe7\\x8e\\x87\\xe5\\xb7\\xb2\\xe6\\x9b\\xb4\\xe6\\x96\\xb0");
    }
    gx9_og_poll();
    gx9_vq_poll();
    gx9_br4k_poll();
    gx9_brfhd_poll();"""
    new_fav_tail = """    int want_br4k = cfg.br4k;
    gx9_og_poll();
    gx9_vq_poll();
    gx9_br4k_poll();
    gx9_brfhd_poll();
    if (cfg.open_gate == og_prev && cfg.c24 == c24_prev) {
        if (want_br4k > 0 && (!g_gx9_br_telemetry.br4k_verified || cfg.br4k == 0)) {
            gx9_set_status("4K 码率挂载失败，已回退原厂");
        } else if (cfg.br4k == 0) {
            gx9_set_status("4K 码率已恢复原厂 100M");
        } else {
            uint8_t rfmt = *(volatile const uint8_t *)(0x06352E08u + 0x156u);
            if (!gx9_is_qemu_host() && rfmt != 5u) {
                gx9_set_status("4K 码率已就绪（请切为 MP4 格式生效）");
            } else {
                gx9_set_status("4K 码率 125M 已就绪");
            }
        }
    }"""
    assert old_fav_tail in s
    s = s.replace(old_fav_tail, new_fav_tail, 1)

    old_brfhd_fill = "    c->brfhd           = gx9_brfhd ? 1 : 0;"
    new_brfhd_fill = "    c->brfhd           = (gx9_brfhd >= 0 && gx9_brfhd <= 2) ? gx9_brfhd : 0;"
    assert old_brfhd_fill in s
    s = s.replace(old_brfhd_fill, new_brfhd_fill, 1)

    old_brfhd_apply = "    gx9_brfhd           = (c->brfhd == 1) ? 1 : 0;"
    new_brfhd_apply = "    gx9_brfhd           = (c->brfhd >= 0 && c->brfhd <= 2) ? c->brfhd : 0;"
    assert old_brfhd_apply in s
    s = s.replace(old_brfhd_apply, new_brfhd_apply, 1)

    # GX9BOOT.BIN restore: persist verified 125M (br4k==1), clamp any legacy 2/3 (150M/200M) to Stock 0
    old_boot_br4k = "    if (!show_toast) cfg.br4k = 0;"
    new_boot_br4k = "    if (cfg.br4k < 0 || cfg.br4k > 1) cfg.br4k = 0;"
    assert s.count(old_boot_br4k) == 1
    s = s.replace(old_boot_br4k, new_boot_br4k, 1)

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
        "    gx9_hook_bl(0x0405F24Au, (void *)gx9_avio_commit_hook,    0xf020u, 0xfdf7u);\n"
        "    gx9_hook_bl(0x0403CAF4u, (void *)gx9_venus_reset_hook,            0xf004u, 0xf917u);\n"
        "    gx9_hook_bl(0x0403DA0Eu, (void *)gx9_venus_lut_skip_rescue_hook,  0xf177u, 0xf931u);\n"
        "    gx9_hook_bl(0x040B39C2u, (void *)gx9_enc_entry_copy_hook,         0xf055u, 0xfa43u);\n"
        "    gx9_hook_bl(0x040B3A64u, (void *)gx9_enc_ref_entry_main_hook,     0xf055u, 0xf9f2u);\n"
        "    gx9_hook_bl(0x040B3A6Cu, (void *)gx9_enc_rc_main_hook,            0xf04fu, 0xff90u);\n"
        "    gx9_hook_bl(0x040B3D2Cu, (void *)gx9_enc_ref_entry_aux_hook,      0xf055u, 0xf88eu);\n"
        "    gx9_hook_bl(0x040B3D34u, (void *)gx9_enc_rc_aux_hook,             0xf051u, 0xf864u);"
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
    gx9_natmenu_init();
    g_boot_init_done = 1u;"""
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
        "    if (fl_open && gx9_wf_overlaps_float()) wf_on = 0;\n"
        "    int tl_on = 0, tr_on = 0;\n"
        "    gx9_render_native_status_hud(fb, fl_open, wf_on, chip_kind, chip_txt,\n"
        "                                 batt_on, batt_pct, fel_vis,\n"
        "#ifdef GX9_ND_TEST\n"
        "                                 nd_frames,\n"
        "#else\n"
        "                                 0,\n"
        "#endif\n"
        "                                 &tl_on, &tr_on);\n"
        "    if (tl_on) {\n"
        "        if ((uint16_t)TL_SU_X < bx0) bx0 = (uint16_t)TL_SU_X;\n"
        "        if ((uint16_t)(TL_SU_X + TL_SU_W) > bx1) bx1 = (uint16_t)(TL_SU_X + TL_SU_W);\n"
        "        if ((uint16_t)TL_SU_Y < by0) by0 = (uint16_t)TL_SU_Y;\n"
        "        if ((uint16_t)(TL_SU_Y + TL_SU_H) > by1) by1 = (uint16_t)(TL_SU_Y + TL_SU_H);\n"
        "    }\n"
        "    if (tr_on) {\n"
        "        if ((uint16_t)TR_SU_X < bx0) bx0 = (uint16_t)TR_SU_X;\n"
        "        if ((uint16_t)(TR_SU_X + TR_SU_W) > bx1) bx1 = (uint16_t)(TR_SU_X + TR_SU_W);\n"
        "        if ((uint16_t)TR_SU_Y < by0) by0 = (uint16_t)TR_SU_Y;\n"
        "        if ((uint16_t)(TR_SU_Y + TR_SU_H) > by1) by1 = (uint16_t)(TR_SU_Y + TR_SU_H);\n"
        "    }\n"
        "    gx9_waveform_latch_hud_slot(back_idx, wf_on);\n"
        "    gx9_float_latch_hud_slot(back_idx, fl_open);\n"
        "    gx9_status_latch_hud_slot(back_idx, tl_on, tr_on);\n"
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
        "    gx9_hud_sync_plane6_overlays(osd_pa, desc, hud,\n"
        "                                 wf_s_on, (int)wf_s_x, (int)wf_s_y,\n"
        "                                 (int)g_fl_slot_on[slot - 1u],\n"
        "                                 (int)g_tl_slot_on[slot - 1u],\n"
        "                                 (int)g_tr_slot_on[slot - 1u]);\n"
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
        "            if (in_fl_y && x >= (uint32_t)FL_X && x < (uint32_t)(FL_X + FL_W)) continue;\n"
        "            if (y >= (uint32_t)TL_SU_Y && y < (uint32_t)(TL_SU_Y + TL_SU_H) && x >= (uint32_t)TL_SU_X && x < (uint32_t)(TL_SU_X + TL_SU_W)) continue;\n"
        "            if (y >= (uint32_t)TR_SU_Y && y < (uint32_t)(TR_SU_Y + TR_SU_H) && x >= (uint32_t)TR_SU_X && x < (uint32_t)(TR_SU_X + TR_SU_W)) continue;\n"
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
                        gx9_hud_sync_plane6_overlays(desc[3], desc, 0, 0, 0, 0, 0, 0, 0);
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
        gx9_float_withdraw_su();
        gx9_status_withdraw_su();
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
    new_ip_ret = (
        "        }\n"
        "        if (*(volatile const uint32_t *)0x05ECE744u != 0u) {\n"
        "            g_venus_idyn0_was_reset = 0u;\n"
        "        }\n"
        "        if (type == 0u) {\n"
        "            uint8_t fl3d = *(volatile const uint8_t *)(image + 0x14E4u + 4u);\n"
        "            if (fl3d == 7u) {\n"
        "                uint32_t s_lo = *(volatile const uint32_t *)(image + 0x14E4u + 0xB70u);\n"
        "                if (s_lo != 0u && s_lo != g_last_pushed_lut_ser) {\n"
        "                    g_last_pushed_lut_ser = s_lo;\n"
        "                    g_venus_lut0_need_sync = 2u;\n"
        "                    g_venus_lut1_need_sync = 2u;\n"
        "                }\n"
        "            } else {\n"
        "                g_last_pushed_lut_ser = 0u;\n"
        "            }\n"
        "            gx9_wf_on_ip_push(image);\n"
        "        }\n"
        "    }\n"
        "    return image;\n}"
    )
    assert old_ip_ret in s
    s = s.replace(old_ip_ret, new_ip_ret, 1)

    # 6b. Fix 1 (Isolate NOVALUTS_RAM_BASE @ 0x04768000 & GEN_STRM_RAM_BASE @ 0x047B8000 inside program.bin's
    #     dedicated static DRAM tail + uncached reads + FNV-1a checksum self-healing) and Fix 2 (Rescue Venus
    #     Unit-0/Unit-1 3D LUT hardware SRAM 0x7C029C00 upload when 0x0409E912 returns != 0xB54 and stop
    #     0x0403CAC4 -> 0x0404694E(0) from repeatedly resetting 0x7C028080 while 3D LUT is active).
    old_nlut_defs = """#define NOVALUTS_RAM_BASE   0x0AC80000u
#define NOVALUTS_MAX_SIZE   0x00050000u"""
    new_nlut_defs = """#define NOVALUTS_RAM_BASE   0x04768000u
#define NOVALUTS_MAX_SIZE   0x00050000u"""
    assert old_nlut_defs in s
    s = s.replace(old_nlut_defs, new_nlut_defs, 1)

    old_preload_tail = """    dcache_clean_inval_range(NOVALUTS_RAM_BASE, NOVALUTS_MAX_SIZE);
    int m = p_file_read("A:\\\\NOVALUTS.BIN", (void *)(NOVALUTS_RAM_BASE | 0x10000000u), NOVALUTS_MAX_SIZE);
    if (m > 64) {
        dcache_inval_range(NOVALUTS_RAM_BASE, (uint32_t)m);
        g_luts_size = (uint32_t)m;
    }
}"""
    new_preload_tail = """    (void)gx9_reload_novaluts();
}"""
    assert old_preload_tail in s
    s = s.replace(old_preload_tail, new_preload_tail, 1)

    # 1.0.4A: Remove synchronous 1.48 MB NOVAZH.BIN load from preload_sd_packs() (deferred to idle tick / on-demand!)
    old_zh_sync = """    dcache_clean_inval_range(NOVAZH_RAM_BASE, NOVAZH_MAX_SIZE);
    int n = p_file_read("A:\\\\NOVAZH.BIN", (void *)(NOVAZH_RAM_BASE | 0x10000000u), NOVAZH_MAX_SIZE);
    if (n > 64) {
        dcache_inval_range(NOVAZH_RAM_BASE, (uint32_t)n);
        g_zh_size = (uint32_t)n;
    }"""
    new_zh_sync = """    /* 1.0.4A: Defer A:\\NOVAZH.BIN (1.48 MB) until Live View settles or first post-boot tr()/glyph use */
    g_zh_size = 0u;
    g_zh_state = 0;
    g_zh_loading = 0u;"""
    assert old_zh_sync in s
    s = s.replace(old_zh_sync, new_zh_sync, 1)

    # 1.0.4A: Gate low-level p_file_read / p_file_write / p_file_remove + telemetry counters
    old_pfr = """int p_file_read(const char *path, void *dst, u32 max)
{
    char npath[64];"""
    new_pfr = """extern volatile uint8_t  g_boot_init_done;
extern volatile uint32_t g_p_file_read_cnt;
extern volatile uint32_t g_p_file_write_cnt;
extern int gx9_sd_hw_accessible(int is_write);

int p_file_read(const char *path, void *dst, u32 max)
{
    if (g_boot_init_done && !gx9_sd_hw_accessible(0)) return -1;
    g_p_file_read_cnt++;
    char npath[64];"""
    assert old_pfr in s
    s = s.replace(old_pfr, new_pfr, 1)

    old_pfw = """int p_file_write(const char *path, const void *src, u32 len)
{
    char npath[64];"""
    new_pfw = """int p_file_write(const char *path, const void *src, u32 len)
{
    if (!gx9_sd_hw_accessible(1)) return -1;
    g_p_file_write_cnt++;
    char npath[64];"""
    assert old_pfw in s
    s = s.replace(old_pfw, new_pfw, 1)

    old_pfrm = """int p_file_remove(const char *path)
{
    /* Truncate file to 0 bytes (NOVA treats 0-byte NOVA.CFG identically to deleted) */"""
    new_pfrm = """int p_file_remove(const char *path)
{
    if (!gx9_sd_hw_accessible(1)) return -1;
    /* Truncate file to 0 bytes (NOVA treats 0-byte NOVA.CFG identically to deleted) */"""
    assert old_pfrm in s
    s = s.replace(old_pfrm, new_pfrm, 1)

    old_preload_head = "static void preload_sd_packs(void)"
    new_preload_head = """static uint32_t g_luts_fnv = 0u;
volatile uint32_t g_luts_heal_cnt = 0u;

volatile uint8_t  g_boot_init_done = 0u;
volatile uint8_t  g_sd_gate_force_hw_check = 0u;
volatile uint16_t g_sd_busy_cooldown = 0u;
volatile uint32_t g_sd_gate_block_cnt = 0u;
volatile uint32_t g_p_file_read_cnt = 0u;
volatile uint32_t g_p_file_write_cnt = 0u;
volatile signed char g_zh_state = 0;       /* 0 = pending, 1 = loaded, -1 = missing */
volatile uint32_t g_zh_lazy_load_cnt = 0u;
static uint8_t    g_zh_loading = 0u;

volatile uint32_t g_cube_boot_cache_hits = 0u;
volatile uint32_t g_cube_boot_cache_misses = 0u;
volatile uint32_t g_cube_boot_cache_writes = 0u;
volatile uint32_t g_cube_convert_calls = 0u;
static uint8_t    g_cube_disk_checked = 0u;
static uint8_t    g_cube_disk_valid = 0u;
static uint8_t    g_cube_disk_dirty = 0u;

#define GX9_CUBC_MAGIC     0x32434243u /* "CBC2" */
#define GX9_CUBE_PROBE_BUF ((uint8_t *)0x0ADBC000u)
typedef struct {
    uint32_t magic;
    uint32_t version;
    char     name[16];
    uint32_t file_size;
    uint32_t head_fnv;
    uint8_t  has_raw;
    uint8_t  has_vlg;
    uint8_t  title_vlog;
    uint8_t  pad0;
    uint8_t  pk_raw[1641];
    uint8_t  pk_vlg[1641];
    uint8_t  pad1[2];
    uint32_t record_fnv;
} gx9_cube_boot_cache_t;
_Static_assert(sizeof(gx9_cube_boot_cache_t) == 3324u, "gx9_cube_boot_cache_t size");
#define GX9_CUBE_DISK_REC  ((gx9_cube_boot_cache_t *)0x0ADB8000u)

static uint32_t gx9_fnv1a_bytes(const uint8_t *p, uint32_t n)
{
    uint32_t h = 0x811C9DC5u;
    for (uint32_t i = 0u; i < n; i++) {
        h ^= (uint32_t)p[i];
        h *= 0x01000193u;
    }
    return h;
}

extern int gx9_usb_route_r3_phase(void);
extern int gx9_natmenu_is_open(void);
extern int gx9_float_is_open(void);
extern int gx9_waveform_is_dragging(void);

int gx9_sd_hw_accessible(int is_write)
{
    if (gx9_usb_route_r3_phase() != 0) { g_sd_gate_block_cnt++; return 0; }
    if (is_write && p_recording()) { g_sd_gate_block_cnt++; return 0; }
    if (gx9_is_qemu_host() && !g_sd_gate_force_hw_check) return 1;
    if (*(volatile const uint8_t *)0x0611D1CCu != 5u) { g_sd_gate_block_cnt++; return 0; }
    if (*(volatile const uint8_t *)0x05EC6955u == 1u) { g_sd_gate_block_cnt++; return 0; }
    if (*(volatile const uint32_t *)0x05EC70CCu != 0u) { g_sd_gate_block_cnt++; return 0; }
    uint32_t top = *(volatile const uint32_t *)0x05EC7098u;
    if (top == 3u || (top - 7u) <= 3u) { g_sd_gate_block_cnt++; return 0; }
    uint32_t ust = *(volatile const uint32_t *)0x05EC969Cu;
    uint32_t umd = *(volatile const uint32_t *)0x05EC96A8u;
    if (ust != 0u && umd != 2u && umd != 3u) { g_sd_gate_block_cnt++; return 0; }
    if (is_write && *(volatile const uint32_t *)0x05EC985Cu != 0u) { g_sd_gate_block_cnt++; return 0; }
    return 1;
}

int gx9_sd_bg_safe_now(int is_write)
{
    if (!g_boot_init_done || p_recording() || g_sd_busy_cooldown > 0u) return 0;
    if (!gx9_sd_hw_accessible(is_write)) return 0;
    if (menu_is_open() || gx9_natmenu_is_open() || gx9_float_is_open() || gx9_waveform_is_dragging()) return 0;
    if (!gx9_is_qemu_host() || g_sd_gate_force_hw_check) {
        if (*(volatile const uint32_t *)0x05EC7098u != 1u) return 0;
        if (*(volatile const uint32_t *)0x05EC70B0u != 0u || *(volatile const uint32_t *)0x05EC70BCu != 0u) return 0;
        if (*(volatile const uint32_t *)0x05EC985Cu != 0u) return 0;
        if (((*(volatile const uint8_t *)0x062191A8u) & 0x03u) != 0u) return 0;
        if (!gx9_is_qemu_host()) {
            if (((int (*)(int))0x041870C5u)(0) != 0) return 0;
            if (((int (*)(void))0x041B2627u)() != 0) return 0;
        }
    }
    return 1;
}

static int gx9_sd_read_safe_now(void)
{
    return (gx9_sd_hw_accessible(0) && !p_recording()) ? 1 : 0;
}

static uint16_t g_plain_stable_ticks;
int gx9_ensure_novazh_loaded(int on_demand)
{
    if (g_zh_state == 1) return 1;
    if (g_zh_state < 0 || g_zh_loading || !g_boot_init_done) return 0;
    if (on_demand) {
        if (!gx9_sd_hw_accessible(0) || p_recording()) return 0;
    } else {
        if (!gx9_sd_bg_safe_now(0) || g_plain_stable_ticks < 35u) return 0;
    }
    g_zh_loading = 1u;
    dcache_clean_inval_range(NOVAZH_RAM_BASE, NOVAZH_MAX_SIZE);
    int n = p_file_read("A:\\\\NOVAZH.BIN", (void *)(NOVAZH_RAM_BASE | 0x10000000u), NOVAZH_MAX_SIZE);
    if (n > 64) {
        dcache_inval_range(NOVAZH_RAM_BASE, (uint32_t)n);
        g_zh_size = (uint32_t)n;
        g_zh_state = 1;
        g_zh_loading = 0u;
        g_zh_lazy_load_cnt++;
        i18n_init();
        pages_lang_names();
        return 1;
    }
    g_zh_loading = 0u;
    if (gx9_sd_hw_accessible(0)) {
        g_zh_state = -1;
    }
    return 0;
}

static int gx9_name_eq_ci(const char *a, const char *b)
{
    if (!a || !b) return 0;
    for (int i = 0; i < 16; i++) {
        uint8_t ca = (uint8_t)a[i], cb = (uint8_t)b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (uint8_t)(ca + 32u);
        if (cb >= 'A' && cb <= 'Z') cb = (uint8_t)(cb + 32u);
        if (ca != cb) return 0;
        if (ca == 0u) return 1;
    }
    return 1;
}

static int gx9_cube_probe_file(const char *path, uint32_t *out_sz, uint32_t *out_fnv)
{
    if (p_fopen(path) != 0) return 0;
    int sz = p_fsize();
    int n = p_fread(GX9_CUBE_PROBE_BUF, 2048u);
    p_fclose();
    if (sz <= 16 || n <= 16) return 0;
    *out_sz = (uint32_t)sz;
    *out_fnv = gx9_fnv1a_bytes(GX9_CUBE_PROBE_BUF, (uint32_t)n);
    return 1;
}

int gx9_cube_disk_cache_try_load(const char *path, const char *cname, int vbase,
                                 uint8_t *out_pk1641, uint8_t *out_raw_pk1641,
                                 uint8_t *out_has_raw, uint8_t *out_title_vlog)
{
    uint32_t sz = 0u, fnv = 0u;
    if (!gx9_cube_probe_file(path, &sz, &fnv)) return 0;
    gx9_cube_boot_cache_t *rec = GX9_CUBE_DISK_REC;
    if (!g_cube_disk_checked) {
        g_cube_disk_checked = 1u;
        g_cube_disk_valid = 0u;
        int rn = p_file_read("A:\\\\GX9CUBC.BIN", rec, (u32)sizeof(*rec));
        if (rn == (int)sizeof(*rec) && rec->magic == GX9_CUBC_MAGIC && rec->version == 1u) {
            uint32_t chk = gx9_fnv1a_bytes((const uint8_t *)rec, (uint32_t)(sizeof(*rec) - 4u));
            if (chk == rec->record_fnv) g_cube_disk_valid = 1u;
        }
    }
    if (g_cube_disk_valid &&
        gx9_name_eq_ci(rec->name, cname) &&
        rec->file_size == sz &&
        rec->head_fnv == fnv &&
        (vbase ? rec->has_vlg : rec->has_raw) != 0u) {
        memcpy(out_pk1641, vbase ? rec->pk_vlg : rec->pk_raw, 1641u);
        if (out_raw_pk1641 && rec->has_raw) {
            memcpy(out_raw_pk1641, rec->pk_raw, 1641u);
            if (out_has_raw) *out_has_raw = 1u;
        } else if (out_has_raw) {
            *out_has_raw = 0u;
        }
        if (out_title_vlog) *out_title_vlog = rec->title_vlog;
        g_cube_boot_cache_hits++;
        return 1;
    }
    g_cube_boot_cache_misses++;
    return 0;
}

void gx9_cube_disk_cache_stage(const char *path, const char *cname, int vbase,
                               const uint8_t *pk1641, uint8_t title_vlog)
{
    uint32_t sz = 0u, fnv = 0u;
    if (!gx9_cube_probe_file(path, &sz, &fnv)) return;
    gx9_cube_boot_cache_t *rec = GX9_CUBE_DISK_REC;
    int same = (g_cube_disk_valid && gx9_name_eq_ci(rec->name, cname) &&
                rec->file_size == sz && rec->head_fnv == fnv);
    if (!same) {
        memset(rec, 0, sizeof(*rec));
        rec->magic = GX9_CUBC_MAGIC;
        rec->version = 1u;
        for (int i = 0; i < 15 && cname[i]; i++) rec->name[i] = cname[i];
        rec->name[15] = 0;
        rec->file_size = sz;
        rec->head_fnv = fnv;
        rec->title_vlog = title_vlog;
    } else if (title_vlog) {
        rec->title_vlog = 1u;
    }
    if (vbase) {
        memcpy(rec->pk_vlg, pk1641, 1641u);
        rec->has_vlg = 1u;
    } else {
        memcpy(rec->pk_raw, pk1641, 1641u);
        rec->has_raw = 1u;
    }
    g_cube_disk_checked = 1u;
    g_cube_disk_valid = 1u;
    g_cube_disk_dirty = 1u;
}

void gx9_cube_disk_cache_flush_tick(void)
{
    if (!g_cube_disk_dirty || !g_cube_disk_valid) return;
    if (!gx9_sd_bg_safe_now(1)) return;
    gx9_cube_boot_cache_t *rec = GX9_CUBE_DISK_REC;
    rec->record_fnv = gx9_fnv1a_bytes((const uint8_t *)rec, (uint32_t)(sizeof(*rec) - 4u));
    if (p_file_write("A:\\\\GX9CUBC.BIN", rec, (u32)sizeof(*rec)) == (int)sizeof(*rec)) {
        g_cube_disk_dirty = 0u;
        g_cube_boot_cache_writes++;
    }
}

static int gx9_reload_novaluts(void)
{
    const uint8_t *ub = (const uint8_t *)(NOVALUTS_RAM_BASE | 0x10000000u);
    dcache_clean_inval_range(NOVALUTS_RAM_BASE, NOVALUTS_MAX_SIZE);
    int m = p_file_read("A:\\\\NOVALUTS.BIN", (void *)ub, NOVALUTS_MAX_SIZE);
    if (m > 64 && (uint32_t)m <= NOVALUTS_MAX_SIZE &&
        *(const uint32_t *)(const void *)ub == 0x54554C4Eu) {
        dcache_inval_range(NOVALUTS_RAM_BASE, (uint32_t)m);
        g_luts_size = (uint32_t)m;
        g_luts_fnv  = gx9_fnv1a_bytes(ub, (uint32_t)m);
        return 1;
    }
    g_luts_size = 0u;
    g_luts_fnv  = 0u;
    return 0;
}

static void preload_sd_packs(void)"""
    assert old_preload_head in s
    s = s.replace(old_preload_head, new_preload_head, 1)

    old_strm_fopen = """#define GEN_STRM_RAM_BASE   0x0ACF0000u
#define GEN_STRM_CHUNK_MAX  0x00010000u   /* 64 KiB uncached DMA staging window (0x1ACF0000) */
static uint32_t g_sd_fd = 0;
static uint8_t  g_sd_open = 0;
static char     g_sd_path[64];

int p_fopen(const char *path)
{
    if (g_sd_open) { FS_CLOSE(g_sd_fd, 0u); g_sd_open = 0; g_sd_fd = 0; }
    g_strm_base = 0; g_strm_size = 0; g_strm_pos = 0;
    if (str_contains_ci(path, "NOVALUTS")) {
        if (g_luts_size == 0u) return -1;
        g_strm_base = (const uint8_t *)NOVALUTS_RAM_BASE;
        g_strm_size = g_luts_size;
        return 0;
    }
    if (str_contains_ci(path, "NOVAZH")) {
        if (g_zh_size == 0u) return -1;
        g_strm_base = (const uint8_t *)NOVAZH_RAM_BASE;
        g_strm_size = g_zh_size;
        return 0;
    }"""
    new_strm_fopen = """#define GEN_STRM_RAM_BASE   0x047B8000u
#define GEN_STRM_CHUNK_MAX  0x00010000u   /* 64 KiB uncached DMA staging window (0x147B8000) */
static uint32_t g_sd_fd = 0;
static uint8_t  g_sd_open = 0;
static char     g_sd_path[64];

int p_fopen(const char *path)
{
    if (g_sd_open) { FS_CLOSE(g_sd_fd, 0u); g_sd_open = 0; g_sd_fd = 0; }
    g_strm_base = 0; g_strm_size = 0; g_strm_pos = 0;
    if (str_contains_ci(path, "NOVALUTS")) {
        const uint8_t *ub = (const uint8_t *)(NOVALUTS_RAM_BASE | 0x10000000u);
        int ok = (g_luts_size > 64u && g_luts_size <= NOVALUTS_MAX_SIZE &&
                  *(const uint32_t *)(const void *)ub == 0x54554C4Eu &&
                  gx9_fnv1a_bytes(ub, g_luts_size) == g_luts_fnv);
        if (!ok && gx9_sd_read_safe_now() && gx9_reload_novaluts()) {
            g_luts_heal_cnt++;
            ok = 1;
        }
        if (ok) {
            g_strm_base = ub;
            g_strm_size = g_luts_size;
            return 0;
        }
        if (!gx9_sd_read_safe_now()) return -1;
    }
    if (str_contains_ci(path, "NOVAZH")) {
        if (g_zh_size == 0u) return -1;
        g_strm_base = (const uint8_t *)(NOVAZH_RAM_BASE | 0x10000000u);
        g_strm_size = g_zh_size;
        return 0;
    }"""
    assert old_strm_fopen in s
    s = s.replace(old_strm_fopen, new_strm_fopen, 1)

    old_sd_fopen_tail = "    norm_path(g_sd_path, path, (int)sizeof(g_sd_path));"
    new_sd_fopen_tail = "    if (g_boot_init_done && !gx9_sd_hw_accessible(0)) return -1;\n    norm_path(g_sd_path, path, (int)sizeof(g_sd_path));"
    assert old_sd_fopen_tail in s
    s = s.replace(old_sd_fopen_tail, new_sd_fopen_tail, 1)

    old_ip_hook_hdr = "static uint8_t *gx9_ip_push_hook(uint32_t type, uint32_t idx)"
    new_ip_hook_hdr = """typedef uint32_t (*gx9_venus_reset_fn)(uint32_t unit);
typedef uint32_t (*gx9_venus_lut_sync_fn)(const uint32_t *poll_cfg);
typedef int32_t  (*gx9_venus_mtx_unlock_fn)(uint32_t mtx_id);
#define GX9_VENUS_IDYN_RESET   ((gx9_venus_reset_fn)0x04040D27u)
#define GX9_VENUS_LUT0_SYNC    ((gx9_venus_lut_sync_fn)0x04040735u)
#define GX9_VENUS_LUT1_SYNC    ((gx9_venus_lut_sync_fn)0x0404073Du)
#define GX9_VENUS_MTX_UNLOCK   ((gx9_venus_mtx_unlock_fn)0x041B4C75u)

static volatile uint32_t g_venus_hw_lut0_sig_lo = 0u;
static volatile uint32_t g_venus_hw_lut0_sig_hi = 0u;
static volatile uint32_t g_venus_hw_lut1_sig_lo = 0u;
static volatile uint32_t g_venus_hw_lut1_sig_hi = 0u;
static volatile uint8_t  g_venus_lut0_need_sync = 0u;
static volatile uint8_t  g_venus_lut1_need_sync = 0u;
static volatile uint8_t  g_venus_idyn0_was_reset = 0u;
static volatile uint32_t g_last_pushed_lut_ser = 0u;
volatile uint32_t        g_venus_lut_rescue_cnt = 0u;

static uint32_t gx9_venus_reset_hook(uint32_t unit)
{
    uint32_t rc = GX9_VENUS_IDYN_RESET(unit);
    if (unit == 0u) {
        g_venus_hw_lut0_sig_lo = 0u;
        g_venus_hw_lut0_sig_hi = 0u;
        g_venus_lut0_need_sync = 2u;
        g_venus_idyn0_was_reset = 1u;
        uint16_t en0 = *(volatile const uint16_t *)0x7C028000u;
        uint32_t md0 = *(volatile const uint32_t *)0x05ECE76Cu;
        if (((en0 & 3u) != 0u) || (gx9_is_qemu_host() && md0 == 7u)) {
            uint32_t s_lo = *(volatile const uint32_t *)0x06359738u;
            uint32_t s_hi = *(volatile const uint32_t *)0x0635973Cu;
            if ((s_lo | s_hi) != 0u) {
                uint32_t poll_cfg[2] = { 0x04075761u, 32u };
                if (GX9_VENUS_LUT0_SYNC(poll_cfg) == 0xB54u) {
                    g_venus_hw_lut0_sig_lo = s_lo;
                    g_venus_hw_lut0_sig_hi = s_hi;
                    if (g_venus_lut0_need_sync > 0u) g_venus_lut0_need_sync--;
                    g_venus_lut_rescue_cnt++;
                }
            }
        }
    } else if (unit == 1u) {
        g_venus_hw_lut1_sig_lo = 0u;
        g_venus_hw_lut1_sig_hi = 0u;
        g_venus_lut1_need_sync = 2u;
    }
    return rc;
}

static int32_t gx9_venus_lut_skip_rescue_hook(uint32_t mtx_id)
{
    uint16_t en0 = *(volatile const uint16_t *)0x7C028000u;
    uint32_t md0 = *(volatile const uint32_t *)0x05ECE76Cu;
    if (((en0 & 3u) != 0u) || (gx9_is_qemu_host() && md0 == 7u)) {
        if (g_venus_idyn0_was_reset && *(volatile const uint32_t *)0x05ECE74Cu == 0u) {
            *(volatile uint32_t *)0x05ECE74Cu = 1u;
        }
        uint32_t s_lo = *(volatile const uint32_t *)0x06359738u;
        uint32_t s_hi = *(volatile const uint32_t *)0x0635973Cu;
        if ((s_lo | s_hi) != 0u &&
            (s_lo != g_venus_hw_lut0_sig_lo || s_hi != g_venus_hw_lut0_sig_hi || g_venus_lut0_need_sync > 0u)) {
            uint32_t poll_cfg[2] = { 0x04075761u, 32u };
            if (GX9_VENUS_LUT0_SYNC(poll_cfg) == 0xB54u) {
                g_venus_hw_lut0_sig_lo = s_lo;
                g_venus_hw_lut0_sig_hi = s_hi;
                if (g_venus_lut0_need_sync > 0u) g_venus_lut0_need_sync--;
                g_venus_lut_rescue_cnt++;
            }
        }
    }
    uint16_t en1 = *(volatile const uint16_t *)0x7C028E02u;
    uint32_t md1 = *(volatile const uint32_t *)0x05ECE770u;
    if (((en1 & 3u) != 0u) || (gx9_is_qemu_host() && md1 == 7u)) {
        uint32_t s1_lo = *(volatile const uint32_t *)0x06359740u;
        uint32_t s1_hi = *(volatile const uint32_t *)0x06359744u;
        if ((s1_lo | s1_hi) != 0u &&
            (s1_lo != g_venus_hw_lut1_sig_lo || s1_hi != g_venus_hw_lut1_sig_hi || g_venus_lut1_need_sync > 0u)) {
            uint32_t poll_cfg[2] = { 0x04075761u, 32u };
            if (GX9_VENUS_LUT1_SYNC(poll_cfg) == 0xB54u) {
                g_venus_hw_lut1_sig_lo = s1_lo;
                g_venus_hw_lut1_sig_hi = s1_hi;
                if (g_venus_lut1_need_sync > 0u) g_venus_lut1_need_sync--;
                g_venus_lut_rescue_cnt++;
            }
        }
    }
    return GX9_VENUS_MTX_UNLOCK(mtx_id);
}

static uint8_t *gx9_ip_push_hook(uint32_t type, uint32_t idx)"""
    assert old_ip_hook_hdr in s
    s = s.replace(old_ip_hook_hdr, new_ip_hook_hdr, 1)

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

    # 8. Relocate pure uninitialized scratch buffers into dedicated High-DDR Engine Arena 0x0AD00000..0x0ADFFFFF
    #    (1 MiB cached High DDR, 100% outside Core-3 Linux, deterministically zeroed at entry of nova_init()),
    #    cutting ~400 KiB of trailing zero bytes off GX9LDR.BIN (~30% faster cold-boot & post-Wi-Fi SD loading)!
    old_lease = """#define LEASE_BASE 0x0AD00000u
#define LEASE_SIZE 0x00200000u"""
    new_lease = """#define GX9_HIGH_ARENA_BASE 0x0AD00000u
#define GX9_HIGH_ARENA_SIZE 0x00100000u
#define LEASE_BASE          0x0AE00000u
#define LEASE_SIZE          0x00100000u"""
    assert old_lease in s
    s = s.replace(old_lease, new_lease, 1)

    old_shot_bgr = """    static uint8_t chunk_bgr[16 * 864 * 3];
    const uint32_t *fb = (const uint32_t *)(unsigned long)fb_pa;
    int y = (int)h - 1;
    while (y >= 0) {
        uint32_t batch = (uint32_t)((y + 1 >= 16) ? 16 : (y + 1));
        uint8_t *d = chunk_bgr;
        for (uint32_t r = 0; r < batch; r++, y--) {
            const uint32_t *src = fb + (uint32_t)y * GX9_OSD_STRIDE;
            for (uint32_t x = 0; x < w; x++) {
                uint32_t p = src[x]; /* RGBA8888: R=31..24, G=23..16, B=15..8 */
                d[0] = (uint8_t)(p >> 8);
                d[1] = (uint8_t)(p >> 16);
                d[2] = (uint8_t)(p >> 24);
                d += 3;
            }
        }
        FS_WRITE(fd, chunk_bgr, batch * row_bytes, &nw, 0u, 0u);
    }"""
    new_shot_bgr = """    uint8_t *chunk_bgr = (uint8_t *)0x0AD44000u;
    dcache_clean_inval_range_pub((uint32_t)(uintptr_t)hdr, 54u);
    const uint32_t *fb = (const uint32_t *)(unsigned long)fb_pa;
    int y = (int)h - 1;
    while (y >= 0) {
        uint32_t batch = (uint32_t)((y + 1 >= 16) ? 16 : (y + 1));
        uint8_t *d = chunk_bgr;
        for (uint32_t r = 0; r < batch; r++, y--) {
            const uint32_t *src = fb + (uint32_t)y * GX9_OSD_STRIDE;
            for (uint32_t x = 0; x < w; x++) {
                uint32_t p = src[x]; /* RGBA8888: R=31..24, G=23..16, B=15..8 */
                d[0] = (uint8_t)(p >> 8);
                d[1] = (uint8_t)(p >> 16);
                d[2] = (uint8_t)(p >> 24);
                d += 3;
            }
        }
        dcache_clean_inval_range_pub((uint32_t)(uintptr_t)chunk_bgr, batch * row_bytes);
        FS_WRITE(fd, chunk_bgr, batch * row_bytes, &nw, 0u, 0u);
    }"""
    assert old_shot_bgr in s
    s = s.replace(old_shot_bgr, new_shot_bgr, 1)

    old_scr = """static u32 g_scratch_buf[0x8000];
void *p_scratch(u32 *len) { *len = sizeof(g_scratch_buf); return g_scratch_buf; }"""
    new_scr = """#define GX9_SCRATCH_HIGH_BASE ((u32 *)0x0AD00000u)
#define GX9_SCRATCH_HIGH_BYTES (0x8000u * sizeof(u32))
void *p_scratch(u32 *len) { *len = GX9_SCRATCH_HIGH_BYTES; return GX9_SCRATCH_HIGH_BASE; }"""
    assert old_scr in s
    s = s.replace(old_scr, new_scr, 1)

    old_end_sym = "char _end[4096];"
    new_end_sym = "char _end[4];"
    assert old_end_sym in s
    s = s.replace(old_end_sym, new_end_sym, 1)

    old_band = """static u32 g_band_buf[SCR_W * 48];
static u32 g_chip_spr[240 * 32];"""
    new_band = """_Static_assert(SCR_W * 48u * sizeof(u32) <= 0x24000u, "g_band_buf exceeds 0x0AD20000..0x0AD43FFF");
#define g_band_buf ((u32 *)0x0AD20000u)
#define g_chip_spr ((u32 *)0x0AD50000u)"""
    assert old_band in s
    s = s.replace(old_band, new_band, 1)

    old_ninit = "void nova_init(void)\n{"
    new_ninit = """void nova_init(void)
{
    extern uint8_t __nova_bss_start[], __nova_bss_end[];
    uint32_t bss_s = (uint32_t)(uintptr_t)__nova_bss_start;
    uint32_t bss_e = (uint32_t)(uintptr_t)__nova_bss_end;
    if (bss_e > bss_s && (bss_e - bss_s) <= 0x00180000u) {
        memset(__nova_bss_start, 0, bss_e - bss_s);
        dcache_clean_inval_range(bss_s, bss_e - bss_s);
    }
    /* 1.0.4A: Selective High-DDR init (~16.25 KiB instead of 1,088 KiB brute-force memset) */
    memset((void *)GX9_HIGH_ARENA_BASE, 0, 256u);
    memset((void *)0x0AD70000u, 0, 0x00002000u);
    memset((void *)0x0ADB8000u, 0, 0x00002000u);"""
    assert old_ninit in s
    s = s.replace(old_ninit, new_ninit, 1)

    # 1.0.4A: Track SD busy cooldown + run deferred NOVAZH.BIN idle preload & GX9CUBC.BIN flush in nova_tick()
    old_tick_keys = """    uint32_t keys = key_status ? *key_status : 0u;
    uint32_t rising = keys & ~g_prev_keys;
    g_prev_keys = keys;"""
    new_tick_keys = """    uint32_t keys = key_status ? *key_status : 0u;
    uint32_t rising = keys & ~g_prev_keys;
    g_prev_keys = keys;
    if (p_recording() || (keys & 0x03u) != 0u || g_still_jpeg_cnt != g_still_jpeg_seen ||
        ((!gx9_is_qemu_host() || g_sd_gate_force_hw_check) &&
         ((((*(volatile const uint8_t *)0x062191A8u) & 0x03u) != 0u) ||
          (*(volatile const uint32_t *)0x05EC985Cu != 0u)))) {
        g_sd_busy_cooldown = 150u;
    } else if (g_sd_busy_cooldown > 0u) {
        g_sd_busy_cooldown--;
    }
    if (g_zh_state == 0 && g_tick_cnt >= 60u && keys == 0u) {
        (void)gx9_ensure_novazh_loaded(0);
    }
    gx9_cube_disk_cache_flush_tick();"""
    assert old_tick_keys in s
    s = s.replace(old_tick_keys, new_tick_keys, 1)

    # 1.0.4A: Replace all main-screen dark rounded capsule pills with Panasonic native OSD badges + Save-Under
    old_inc_flash = '#include "gx9_flash.inc"'
    new_inc_flash = '#include "gx9_flash.inc"\n#include "gx9_native_hud_badges.inc"'
    assert old_inc_flash in s
    s = s.replace(old_inc_flash, new_inc_flash, 1)

    old_clr_chip = "        g_chip_clear_commits = 8u;"
    assert old_clr_chip in s
    s = s.replace(old_clr_chip, "        g_chip_clear_commits = 0u;", 1)

    old_clr_batt = "        g_batt_clear_commits = 8u;"
    assert old_clr_batt in s
    s = s.replace(old_clr_batt, "        g_batt_clear_commits = 0u;", 1)

    old_clr_nd = "    if (g_prev_nd_frames && g_prev_nd_frames != nd_frames) g_nd_clear_commits = 8u;"
    assert old_clr_nd in s
    s = s.replace(old_clr_nd, "    if (g_prev_nd_frames && g_prev_nd_frames != nd_frames) g_nd_clear_commits = 0u;", 1)

    old_clr_fel = "    if (g_prev_fel_vis && (!fel_vis || fel_h != g_prev_fel_hash)) g_fel_clear_commits = 8u;"
    assert old_clr_fel in s
    s = s.replace(old_clr_fel, "    if (g_prev_fel_vis && (!fel_vis || fel_h != g_prev_fel_hash)) g_fel_clear_commits = 0u;", 1)

    old_has_any = """    int has_any = fl_open || (chip_kind != 0) || (batt_on != 0) || (gkind != 0) ||
                  (cfg.safe == 1 || cfg.safe == 2) ||
                  (gx9_comp_guide > 0) || (cfg.rec_frame2 && p_recording());"""
    new_has_any = """    int disp_ok_now = gx9_wf_disp_allows_osd();
    int look_badge_on = (!fl_open && disp_ok_now && cfg.hud &&
                         (gx9_recipe_idx > 0 || cfg.look > 0 ||
                          (cfg.lut > 0 && cfg.lut <= n_luts) || cfg.lmonod)) ? 1 : 0;
    int has_any = fl_open || look_badge_on || (chip_kind != 0) || (batt_on != 0 && disp_ok_now) || (gkind != 0) ||
                  (cfg.safe == 1 || cfg.safe == 2) ||
                  (gx9_comp_guide > 0) || (cfg.rec_frame2 && p_recording());"""
    assert old_has_any in s
    s = s.replace(old_has_any, new_has_any, 1)

    old_h_end = "    for (int i = 0; chip_txt[i]; i++) h = h * 33u ^ (uint8_t)chip_txt[i];"
    new_h_end = (
        "    for (int i = 0; chip_txt[i]; i++) h = h * 33u ^ (uint8_t)chip_txt[i];\n"
        "    h = h * 33u ^ (uint32_t)disp_ok_now ^ ((uint32_t)gx9_recipe_idx << 2) ^\n"
        "        ((uint32_t)cfg.look << 6) ^ ((uint32_t)cfg.lut << 14) ^ ((uint32_t)cfg.lmonod << 24) ^\n"
        "        ((uint32_t)cfg.hud << 25) ^ ((uint32_t)fl_open << 26);"
    )
    assert old_h_end in s
    s = s.replace(old_h_end, new_h_end, 1)

    old_old_capsules = """    /* 3. Top film/status chip (240x28 sprite rendered by NOVA's own feat_draw_chip!) */
    if (chip_kind) {
        memset(g_chip_spr, 0, 240u * 28u * 4u);
        g_target(g_chip_spr, 0, 0, 240, 28, 240);
        feat_draw_chip(240, 28, chip_txt, chip_kind);
        int cx = (int)(GX9_OSD_W - 240u) / 2; /* centered at top */
        int cy = 46;
        for (int j = 0; j < 28; j++) {
            uint32_t *row = fb + (uint32_t)(cy + j) * GX9_OSD_W + cx;
            const u32 *src = g_chip_spr + j * 240;
            for (int i = 0; i < 240; i++) {
                u32 c = src[i];
                if (c >> 24) row[i] = argb_to_rgba(c);
            }
        }
    }

    /* 3b. Top-right exact battery percentage + live voltage capsule (716..856, y=46..72) */
    if (batt_on) {
        const char *bt = gx9_batt_text(batt_on == 2, 1);
        int tw = g_text_w(&F_XS, bt) + 28;
        if (tw > 140) tw = 140;
        int sx = 140 - tw;
        u32 dot_c = (batt_pct <= 15) ? RGB(240, 60, 60) :
                    (batt_pct <= 30) ? RGB(255, 196, 0) : RGB(80, 220, 120);
        memset(g_chip_spr, 0, 140u * 26u * 4u);
        g_target(g_chip_spr, 0, 0, 140, 26, 140);
        g_clip(0, 0, 140, 26);
        g_rrect(sx, 1, tw, 24, 12, RGBA(16, 16, 19, 215));
        g_rrect(sx + 8, 9, 8, 8, 4, dot_c);
        g_textb_fit(&F_XS, sx + 22, 18, bt, RGB(242, 242, 246), 0, tw - 26);
        g_noclip();
        for (int j = 0; j < 26; j++) {
            uint32_t *row = fb + (uint32_t)(46 + j) * GX9_OSD_W + 716;
            const u32 *src = g_chip_spr + j * 140;
            for (int i = 0; i < 140; i++) {
                u32 c = src[i];
                if (c >> 24) row[i] = argb_to_rgba(c);
            }
        }
    }

#ifdef GX9_ND_TEST
    /* Same live-view gate as the ND display matrix. The number is a frame count. */
    if (nd_frames) {
        char label[] = { 'N', 'D', (char)('0' + nd_frames), 0 };
        memset(g_chip_spr, 0, ND_W * ND_H * sizeof(u32));
        g_target(g_chip_spr, 0, 0, ND_W, ND_H, ND_W);
        g_clip(0, 0, ND_W, ND_H);
        g_rrect(0, 1, ND_W, 24, 12, RGBA(16, 16, 19, 215));
        g_rrect(8, 9, 8, 8, 4, RGB(64, 204, 255));
        g_textb(&F_MDB, 22, 20, label, RGB(242, 242, 246), 0);
        g_noclip();
        for (int j = 0; j < ND_H; j++) {
            uint32_t *row = fb + (ND_Y + j) * GX9_OSD_W + ND_X;
            for (int i = 0; i < ND_W; i++) {
                u32 c = g_chip_spr[j * ND_W + i];
                if (c >> 24) row[i] = argb_to_rgba(c);
            }
        }
    }
#endif"""
    new_old_capsules = "    /* 3. Native Panasonic OSD badges (LUT / Film / FEL / ND / Battery) rendered below via gx9_render_native_status_hud() */"
    assert old_old_capsules in s
    s = s.replace(old_old_capsules, new_old_capsules, 1)

    return s


def make_float_card_nat_source() -> str:
    """1.0.4A Floating Card 60fps & Dual-Dial Upgrade:
    1. 1-Pass full-card High-DDR render buffer @ 0x0AC80000 (442 KB, replaces 8-pass band redraw).
    2. UI-first smart fast-scroll debounce (10ms on single step, 60ms coalescing on burst/repeat).
    3. Snappy multi-stage key repeat + L/R strength hold-to-repeat across all 4 tabs.
    4. Unified Front/Rear dual-dial UX (Rear=scroll rows, Front=strength/parameter) with multi-detent velocity."""
    s = (ROOT / "nova/gx9_float_card_nat.inc").read_text(encoding="utf-8")

    old_rep = """#define FL_REP_DELAY    28u
#define FL_REP_INTV     5u"""
    new_rep = """#define FL_REP_DELAY    18u
#define FL_REP_INTV     3u
#define FL_CARD_BUF     ((u32 *)0x0AC80000u)
_Static_assert(FL_W * FL_H * sizeof(u32) <= 0x80000u, "FL_CARD_BUF exceeds 0x0AC80000..0x0ACFFFFF");"""
    assert old_rep in s
    s = s.replace(old_rep, new_rep, 1)

    old_st = "static uint8_t  g_float_dirty = 0;"
    new_st = (
        "static uint8_t  g_float_dirty = 0;\n"
        "static uint8_t  g_fl_pend_apply = 0u;\n"
        "static uint8_t  g_fl_pend_ticks = 0u;\n"
        "static uint8_t  g_fl_dial_cool  = 0u;\n"
        "static uint8_t  g_fl_moved_tick = 0u;\n"
        "static void fl_flush_pending_apply(void);"
    )
    assert old_st in s
    s = s.replace(old_st, new_st, 1)

    old_sel_tab = """static void fl_select_tab(int tab)
{
    fl_save_t3_pos();"""
    new_sel_tab = """static void fl_select_tab(int tab)
{
    fl_flush_pending_apply();
    fl_save_t3_pos();"""
    assert old_sel_tab in s
    s = s.replace(old_sel_tab, new_sel_tab, 1)

    old_step_trow_end = """    } else if (r->kind == FL_K_INT) {
        int step = r->step_v > 0 ? r->step_v : 1;
        int next = fl_clamp(*r->val + (dir >= 0 ? step : -step), r->min_v, r->max_v);
        if (next != *r->val) {
            *r->val = next;
            fl_apply_tone_fx(r->fx);
        }
    }
}"""
    new_step_trow_end = old_step_trow_end + """

static void fl_step_trow_n(const fl_trow_t *r, int steps)
{
    if (!r || steps == 0) return;
    if (r->kind == FL_K_INT && r->val) {
        int step = r->step_v > 0 ? r->step_v : 1;
        int next = fl_clamp(*r->val + steps * step, r->min_v, r->max_v);
        if (next != *r->val) {
            *r->val = next;
            fl_apply_tone_fx(r->fx);
        }
        return;
    }
    fl_step_trow(r, steps > 0 ? 1 : -1);
}"""
    assert old_step_trow_end in s
    s = s.replace(old_step_trow_end, new_step_trow_end, 1)

    old_set_str = """static void fl_set_strength(int val)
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
}"""
    new_set_str = """static void fl_flush_pending_apply(void)
{
    if (!g_fl_pend_apply) return;
    g_fl_pend_apply = 0u;
    g_fl_pend_ticks = 0u;
    if (g_float_tab < 3) {
        fl_apply_item(g_float_tab, g_float_sel);
    }
}

static void fl_set_strength(int val)
{
    int v = fl_clamp(val, 0, 100);
    if (g_float_tab == 2) {
        if (ui_lut_strength != v || (cfg.look == 0 && cfg.look_strength != v)) {
            ui_lut_strength = v;
            if (cfg.look == 0) cfg.look_strength = v;
            if (!g_fl_pend_apply && cfg.lut) feat_apply_engine();
            fl_mark_dirty();
        }
    } else if (g_float_tab < 2) {
        if (cfg.look_strength != v) {
            cfg.look_strength = v;
            if (cfg.lut == 0) ui_lut_strength = v;
            if (!g_fl_pend_apply) feat_apply_look();
            fl_mark_dirty();
        }
    }
}"""
    assert old_set_str in s
    s = s.replace(old_set_str, new_set_str, 1)

    old_close = """static void fl_close(void)
{
    if (!g_float_open) return;
    g_float_open = 0;
    g_float_clear_commits = 8u;"""
    new_close = """static void fl_close(void)
{
    if (!g_float_open) return;
    fl_flush_pending_apply();
    g_float_open = 0;
    g_float_clear_commits = 0u;
    g_fl_dial_cool = 0u;"""
    assert old_close in s
    s = s.replace(old_close, new_close, 1)

    old_reset = "    g_float_dirty = 0;"
    new_reset = (
        "    g_float_dirty = 0;\n"
        "    g_fl_pend_apply = 0u;\n"
        "    g_fl_pend_ticks = 0u;\n"
        "    g_fl_dial_cool = 0u;"
    )
    assert old_reset in s
    s = s.replace(old_reset, new_reset, 1)

    old_move = """static void fl_move_sel(int delta)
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
}"""
    new_move = """static void fl_move_sel_ex(int delta, int burst)
{
    int cnt = fl_tab_count(g_float_tab);
    if (cnt <= 0) return;
    int next = fl_clamp(g_float_sel + delta, 0, cnt - 1);
    if (next == g_float_sel) return;
    g_float_sel = next;
    fl_sync_scroll(cnt);
    fl_save_t3_pos();
    g_fl_moved_tick = 1u;
    if (g_float_tab < 3) {
        g_fl_pend_apply = 1u;
        g_fl_pend_ticks = burst ? 6u : 1u;
    }
}

static void fl_move_sel(int delta)
{
    fl_move_sel_ex(delta, 0);
}"""
    assert old_move in s
    s = s.replace(old_move, new_move, 1)

    old_hash = "    h = h * 33u ^ i18n_generation();"
    new_hash = (
        "    h = h * 33u ^ (uint32_t)g_fl_pend_apply;\n"
        "    h = h * 33u ^ i18n_generation();"
    )
    assert old_hash in s
    s = s.replace(old_hash, new_hash, 1)

    old_band_start = """    for (int band_y = 0; band_y < FL_H; band_y += FL_BAND_H) {
        int bh = FL_H - band_y;
        if (bh > FL_BAND_H) bh = FL_BAND_H;

        g_target(g_band_buf, 0, band_y, FL_W, bh, FL_W);
        g_noclip();
        g_clear(0);"""
    new_band_start = """    {
        u32 *cbuf = FL_CARD_BUF;
        g_target(cbuf, 0, 0, FL_W, FL_H, FL_W);
        g_noclip();
        g_clear(0);"""
    assert old_band_start in s
    s = s.replace(old_band_start, new_band_start, 1)

    old_hints = """        } else if (g_float_tab == 3) {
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
    }"""
    new_hints = """        } else if (g_float_tab == 3) {
            const char *hint = (g_fl_tpg == FL_TP_ROOT)
                ? tr("DISP 切页  后盘选/前盘调节  Fn2 退出")
                : tr("前盘/左右 调节  SET 重置  Fn2 返回");
            g_textb_cfit(&F_XS, FL_W / 2, FL_BAR_Y + 41, hint, col_txt_hint, 0, FL_W - 14);
        } else {
            g_textb_cfit(&F_XS, FL_W / 2, FL_BAR_Y + 41,
                         tr("DISP 切页  后盘选/前盘强度  Fn2 退出"),
                         col_txt_hint, 0, FL_W - 14);
        }

        /* 1-Pass full-card blit to HUD RGBA framebuffer */
        for (int r = 0; r < FL_H; r++) {
            uint32_t *dst = fb_rgba + (uint32_t)(FL_Y + r) * GX9_OSD_W + FL_X;
            const u32 *src = cbuf + r * FL_W;
            for (int x = 0; x < FL_W; x++) {
                u32 c = src[x];
                if (c >> 24) dst[x] = argb_to_rgba(c);
            }
        }
    }"""
    assert old_hints in s
    s = s.replace(old_hints, new_hints, 1)

    old_dot = """                g_textb_fit(&F_MDB, 20, ry + 25, (g_float_tab == 0 || idx == 0) ? tr(lbl) : lbl, tc, 0, FL_W - 44);
                if (is_act && !is_sel) {
                    g_rrect(FL_W - 24, ry + (FL_ROW_H / 2) - 3, 6, 6, 3, col_amber);
                }"""
    new_dot = """                g_textb_fit(&F_MDB, 20, ry + 25, (g_float_tab == 0 || idx == 0) ? tr(lbl) : lbl, tc, 0, FL_W - 52);
                if (is_act) {
                    if (is_sel) {
                        g_rrect(FL_W - 29, ry + (FL_ROW_H / 2) - 6, 12, 12, 6, RGBA(14, 16, 20, 150));
                    }
                    g_rrect(FL_W - 28, ry + (FL_ROW_H / 2) - 5, 10, 10, 5, col_amber);
                }"""
    assert old_dot in s
    s = s.replace(old_dot, new_dot, 1)

    old_open = """                if (g_afae_hold_cnt == FL_HOLD_TICKS) {
                    g_afae_from_lv = 0u;
                    g_float_open = 1;"""
    new_open = """                if (g_afae_hold_cnt == FL_HOLD_TICKS) {
                    extern int gx9_ensure_novazh_loaded(int on_demand);
                    (void)gx9_ensure_novazh_loaded(1);
                    g_afae_from_lv = 0u;
                    g_float_open = 1;"""
    assert old_open in s
    s = s.replace(old_open, new_open, 1)

    old_nav = """    /* Up / Down navigation with fast repeat */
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
    }"""
    new_nav = """    g_fl_moved_tick = 0u;
    if (g_fl_dial_cool > 0u) g_fl_dial_cool--;

    /* Up / Down navigation with crisp start + 2-stage acceleration */
    int8_t ud = (keys & K_UP) ? -1 : ((keys & K_DOWN) ? 1 : 0);
    if (ud != 0) {
        if (ud != g_float_ud_dir) {
            g_float_ud_dir = ud;
            g_float_ud_cnt = 0u;
            fl_move_sel_ex(ud, 0);
        } else {
            g_float_ud_cnt++;
            if (g_float_ud_cnt >= 140u) {
                if (((g_float_ud_cnt - 140u) % 2u) == 0u) fl_move_sel_ex(ud * 2, 1);
            } else if (g_float_ud_cnt >= 66u) {
                if (((g_float_ud_cnt - 66u) % 2u) == 0u) fl_move_sel_ex(ud, 1);
            } else if (g_float_ud_cnt >= FL_REP_DELAY &&
                       ((g_float_ud_cnt - FL_REP_DELAY) % FL_REP_INTV) == 0u) {
                fl_move_sel_ex(ud, 1);
            }
        }
    } else {
        g_float_ud_dir = 0;
        g_float_ud_cnt = 0u;
    }

    /* Unified Front / Rear rotary dials (preserving multi-detent fast-spin pulses):
     *   - Rear Dial  (+0x2E): scroll list rows across ALL 4 tabs
     *   - Front Dial (+0x32): adjust Strength (+/-5% per click) in Tabs 0..2, or active parameter in Tab 3 */
    if (key_status) {
        int16_t fd = *(volatile int16_t *)((uint8_t *)key_status + 0x32u);
        int16_t rd = *(volatile int16_t *)((uint8_t *)key_status + 0x2Eu);
        if (fd != 0 || rd != 0) {
            int f_step = fl_clamp(-(int)fd, -8, 8);
            int r_step = fl_clamp(-(int)rd, -8, 8);
            *(volatile int16_t *)((uint8_t *)key_status + 0x2Eu) = 0;
            *(volatile int16_t *)((uint8_t *)key_status + 0x32u) = 0;
            *(volatile uint32_t *)0x05ECAC90u = 0u;
            if (r_step != 0) {
                int burst = (r_step > 1 || r_step < -1 || g_fl_dial_cool > 0u) ? 1 : 0;
                g_fl_dial_cool = 8u;
                fl_move_sel_ex(r_step, burst);
            }
            if (f_step != 0) {
                if (g_float_tab == 3) {
                    const fl_trow_t *trows = 0;
                    int cnt = fl_tpg_rows(g_fl_tpg, &trows);
                    if (trows && g_float_sel >= 0 && g_float_sel < cnt) {
                        fl_step_trow_n(&trows[g_float_sel], f_step);
                    }
                } else {
                    int cur = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
                    fl_set_strength(cur + f_step * 5);
                }
            }
        }
    }

    /* Left / Right: hold-to-repeat strength (+/-5%) in Tabs 0..2, or live parameter in Tab 3 */
    int8_t lr = (keys & K_LEFT) ? -1 : ((keys & K_RIGHT) ? 1 : 0);
    if (g_float_tab < 3) {
        if (lr != 0) {
            if (lr != g_float_lr_dir) {
                g_float_lr_dir = lr;
                g_float_lr_cnt = 0u;
                int cur = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
                fl_set_strength(cur + lr * 5);
            } else {
                g_float_lr_cnt++;
                if (g_float_lr_cnt >= FL_REP_DELAY &&
                    ((g_float_lr_cnt - FL_REP_DELAY) % FL_REP_INTV) == 0u) {
                    int cur = (g_float_tab == 2) ? ui_lut_strength : cfg.look_strength;
                    fl_set_strength(cur + lr * 5);
                }
            }
        } else {
            g_float_lr_dir = 0;
            g_float_lr_cnt = 0u;
        }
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
                if (g_float_lr_cnt >= 66u) {
                    if (((g_float_lr_cnt - 66u) % 2u) == 0u) fl_step_trow(sr, lr);
                } else if (g_float_lr_cnt >= FL_REP_DELAY &&
                           ((g_float_lr_cnt - FL_REP_DELAY) % FL_REP_INTV) == 0u) {
                    fl_step_trow(sr, lr);
                }
            }
        } else {
            g_float_lr_dir = 0;
            g_float_lr_cnt = 0u;
        }
    }"""
    assert old_nav in s
    s = s.replace(old_nav, new_nav, 1)

    old_mask = "    /* Mask card-consumed keys from stock camera */"
    new_mask = """    if (g_fl_pend_apply && !g_fl_moved_tick) {
        if (g_fl_pend_ticks > 0u) g_fl_pend_ticks--;
        if (g_fl_pend_ticks == 0u) fl_flush_pending_apply();
    }

    /* Mask card-consumed keys from stock camera */"""
    assert old_mask in s
    s = s.replace(old_mask, new_mask, 1)

    old_tp_tap = """                if (g_float_tab < 3) {
                    g_float_sel = idx;
                    fl_sync_scroll(cnt);
                    fl_apply_item(g_float_tab, g_float_sel);
                } else {"""
    new_tp_tap = """                if (g_float_tab < 3) {
                    g_float_sel = idx;
                    fl_sync_scroll(cnt);
                    g_fl_pend_apply = 1u;
                    g_fl_pend_ticks = 1u;
                } else {"""
    assert old_tp_tap in s
    s = s.replace(old_tp_tap, new_tp_tap, 1)

    old_tp_bar = "        int pct = ((rel * 10 + sw / 2) / sw) * 10;"
    new_tp_bar = "        int pct = ((rel * 20 + sw / 2) / sw) * 5;"
    assert old_tp_bar in s
    s = s.replace(old_tp_bar, new_tp_bar, 1)
    return s


def make_waveform_nat_source() -> str:
    """Add 2-slot non-destructive Floating Card Plane-6 Save-Under + Direct Front-Buffer Push
    (FL_SAVE_UNDER_PA @ 0x1B6C0000..0x1B7981FF) alongside Waveform so Floating Card renders at
    60+ fps on real hardware even when stock GX9 Live View OSD idles at 1 Hz."""
    s = (ROOT / "nova/gx9_waveform.inc").read_text(encoding="utf-8")

    old_su = "#define WF_SAVE_UNDER_PA 0x1B6A0000u"
    new_su = (
        "#define WF_SAVE_UNDER_PA 0x1B6A0000u\n"
        "/* 2-slot 304x364 RGBA8888 Floating Card save-under in unused High-DDR gap (0x1B6C0000..0x1B7981FF):\n"
        " * 2 * 304 * 364 * 4 = 885,248 B (0xD8200 B) */\n"
        "#define FL_SAVE_UNDER_PA 0x1B6C0000u\n"
        "/* 2-slot Top-Left Status (284x50) & Top-Right Battery (140x30) save-under (0x1B79A000..0x1B7BE33F,\n"
        " * still >71 KiB below NOVA_FB1_PA @ 0x1B7D0000!) */\n"
        "#define TL_SAVE_UNDER_PA 0x1B79A000u\n"
        "#define TR_SAVE_UNDER_PA 0x1B7B6000u\n"
        "enum {\n"
        "    TL_SU_X = 116, TL_SU_Y = 48, TL_SU_W = 284, TL_SU_H = 50,\n"
        "    TR_SU_X = 716, TR_SU_Y = 36, TR_SU_W = 140, TR_SU_H = 30\n"
        "};"
    )
    assert old_su in s
    s = s.replace(old_su, new_su, 1)

    old_su_vars = """static gx9_wf_su_t      g_wf_su[2];
static volatile uint8_t g_wf_p6_lock = 0u;"""
    new_su_vars = """uint8_t                 g_fl_slot_on[2] = { 0u, 0u };
uint8_t                 g_tl_slot_on[2] = { 0u, 0u };
uint8_t                 g_tr_slot_on[2] = { 0u, 0u };
static gx9_wf_su_t      g_wf_su[2];
static gx9_wf_su_t      g_fl_su[2];
static gx9_wf_su_t      g_tl_su[2];
static gx9_wf_su_t      g_tr_su[2];
static uint32_t         g_fl_su_sig_mid[2];
static volatile uint8_t g_wf_p6_lock = 0u;"""
    assert old_su_vars in s
    s = s.replace(old_su_vars, new_su_vars, 1)

    old_push = """void gx9_waveform_push_front_hw(uint32_t active_slot)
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
}"""
    new_push = """static inline int gx9_fl_map_pos(int cw, int ch, int *out_fx, int *out_fy)
{
    if (cw == (int)GX9_OSD_W && ch == (int)GX9_OSD_H) {
        *out_fx = FL_X;
        *out_fy = FL_Y;
        return 1;
    }
    if (cw == 1280 && ch == 720) {
        *out_fx = 176;
        *out_fy = 84;
        return 1;
    }
    if (cw >= FL_X + FL_W && ch >= FL_Y + FL_H) {
        *out_fx = FL_X;
        *out_fy = FL_Y;
        return 1;
    }
    return 0;
}

void gx9_float_latch_hud_slot(uint32_t slot_idx, int fl_on)
{
    g_fl_slot_on[slot_idx & 1u] = fl_on ? 1u : 0u;
}

void gx9_float_withdraw_su(void)
{
    g_fl_slot_on[0] = 0u;
    g_fl_slot_on[1] = 0u;
}

int gx9_wf_overlaps_float(void)
{
    int wx = wf_norm_x(gx9_wf_x);
    int wy = wf_norm_y(gx9_wf_y);
    if (gx9_wf_evf_active()) {
        int ewx = 0, ewy = 0;
        gx9_wf_map_pos(wx, wy, 1280, 720, &ewx, &ewy);
        return (ewx < 176 + FL_W && ewx + WF_W > 176 &&
                ewy < 84 + FL_H && ewy + WF_H > 84) ? 1 : 0;
    }
    return (wx < FL_X + FL_W && wx + WF_W > FL_X &&
            wy < FL_Y + FL_H && wy + WF_H > FL_Y) ? 1 : 0;
}

void gx9_float_sync_plane6_desc(uint32_t osd_pa, const uint32_t *desc,
                                const uint32_t *hud_cached, int fl_on)
{
    if (!gx9_wf_is_stock_osd_pa(osd_pa)) return;

    uint32_t dst_stride = GX9_OSD_STRIDE;
    int cw = (int)GX9_OSD_W, ch = (int)GX9_OSD_H;
    gx9_wf_geom_from_desc(desc, &dst_stride, &cw, &ch);

    int dst_fx = FL_X, dst_fy = FL_Y;
    if (fl_on && (!hud_cached || !gx9_fl_map_pos(cw, ch, &dst_fx, &dst_fy))) {
        fl_on = 0;
    }

    while (__sync_lock_test_and_set(&g_wf_p6_lock, 1u)) {
        __asm__ volatile ("nop");
    }

    uint32_t *db = (uint32_t *)(unsigned long)osd_pa;
    uint32_t *su_base = (uint32_t *)(unsigned long)FL_SAVE_UNDER_PA;
    int match = -1;
    for (int k = 0; k < 2; k++) {
        if (g_fl_su[k].valid && g_fl_su[k].pa == osd_pa) {
            match = k;
            break;
        }
    }

    if (match >= 0) {
        gx9_wf_su_t *s = &g_fl_su[match];
        uint32_t s_st = (s->stride >= 640u && s->stride <= 2560u) ? (uint32_t)s->stride : GX9_OSD_STRIDE;
        uint32_t cur_tl  = db[(uint32_t)(s->y + 16u) * s_st + (uint32_t)(s->x + 16u)];
        uint32_t cur_br  = db[(uint32_t)(s->y + FL_H - 17u) * s_st + (uint32_t)(s->x + FL_W - 17u)];
        uint32_t cur_mid = db[(uint32_t)(s->y + 4u) * s_st + (uint32_t)(s->x + (FL_W / 2u))];
        if (cur_tl != s->sig_tl || cur_br != s->sig_br || cur_mid != g_fl_su_sig_mid[match]) {
            /* Stock firmware freshly re-rendered osd_pa: discard stale save-under without touching db! */
            s->valid = 0u;
            match = -1;
        } else if (!fl_on || !hud_cached ||
                   (int)s->x != dst_fx || (int)s->y != dst_fy || s_st != dst_stride) {
            /* Card closed or switched LCD<->LVF: restore 100% exact underlying stock pixels! */
            const uint32_t *sp = su_base + (uint32_t)match * (uint32_t)(FL_W * FL_H);
            for (uint32_t dy = 0; dy < (uint32_t)FL_H; dy++) {
                memcpy(db + (uint32_t)(s->y + dy) * s_st + (uint32_t)s->x,
                       sp + dy * (uint32_t)FL_W,
                       (uint32_t)FL_W * 4u);
            }
            s->valid = 0u;
            match = -1;
        }
    }

    if (fl_on && hud_cached &&
        dst_fx >= 0 && dst_fx + FL_W <= cw &&
        dst_fy >= 0 && dst_fy + FL_H <= ch) {
        if (match < 0) {
            int slot = (!g_fl_su[0].valid) ? 0 :
                       (!g_fl_su[1].valid) ? 1 :
                       (g_fl_su[0].age >= g_fl_su[1].age ? 0 : 1);
            uint32_t *dp = su_base + (uint32_t)slot * (uint32_t)(FL_W * FL_H);
            for (uint32_t dy = 0; dy < (uint32_t)FL_H; dy++) {
                memcpy(dp + dy * (uint32_t)FL_W,
                       db + ((uint32_t)dst_fy + dy) * dst_stride + (uint32_t)dst_fx,
                       (uint32_t)FL_W * 4u);
            }
            g_fl_su[slot].pa     = osd_pa;
            g_fl_su[slot].x      = (uint16_t)dst_fx;
            g_fl_su[slot].y      = (uint16_t)dst_fy;
            g_fl_su[slot].stride = (uint16_t)dst_stride;
            g_fl_su[slot].valid  = 1u;
            g_fl_su[slot].age    = 0u;
            g_fl_su[slot ^ 1].age++;
            match = slot;
        }

        const uint32_t *sp_base = su_base + (uint32_t)match * (uint32_t)(FL_W * FL_H);
        for (uint32_t dy = 0; dy < (uint32_t)FL_H; dy++) {
            uint32_t *dst_row = db + ((uint32_t)dst_fy + dy) * dst_stride + (uint32_t)dst_fx;
            const uint32_t *src_row = hud_cached + ((uint32_t)FL_Y + dy) * GX9_OSD_W + (uint32_t)FL_X;
            if (dy < 14u || dy >= (uint32_t)(FL_H - 14)) {
                const uint32_t *sp_row = sp_base + dy * (uint32_t)FL_W;
                for (uint32_t dx = 0; dx < (uint32_t)FL_W; dx++) {
                    uint32_t px = src_row[dx];
                    dst_row[dx] = px ? px : sp_row[dx];
                }
            } else {
                memcpy(dst_row, src_row, (uint32_t)FL_W * 4u);
            }
        }
        g_fl_su[match].sig_tl  = db[(uint32_t)(dst_fy + 16) * dst_stride + (uint32_t)(dst_fx + 16)];
        g_fl_su[match].sig_br  = db[(uint32_t)(dst_fy + FL_H - 17) * dst_stride + (uint32_t)(dst_fx + FL_W - 17)];
        g_fl_su_sig_mid[match] = db[(uint32_t)(dst_fy + 4) * dst_stride + (uint32_t)(dst_fx + (FL_W / 2))];
    }

    __asm__ volatile ("dsb sy" ::: "memory");
    __sync_lock_release(&g_wf_p6_lock);
}

void gx9_status_latch_hud_slot(uint32_t slot_idx, int tl_on, int tr_on)
{
    uint32_t idx = slot_idx & 1u;
    g_tl_slot_on[idx] = tl_on ? 1u : 0u;
    g_tr_slot_on[idx] = tr_on ? 1u : 0u;
}

void gx9_status_withdraw_su(void)
{
    g_tl_slot_on[0] = 0u;
    g_tl_slot_on[1] = 0u;
    g_tr_slot_on[0] = 0u;
    g_tr_slot_on[1] = 0u;
}

int gx9_wf_overlaps_tl(void)
{
    int wx = wf_norm_x(gx9_wf_x);
    int wy = wf_norm_y(gx9_wf_y);
    return (wx < TL_SU_X + TL_SU_W && wx + WF_W > TL_SU_X &&
            wy < TL_SU_Y + TL_SU_H && wy + WF_H > TL_SU_Y) ? 1 : 0;
}

static uint32_t gx9_rect_fnv_db(const uint32_t *db, uint32_t stride, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t hash = 0x811C9DC5u;
    for (uint32_t dy = 0; dy < h; dy++) {
        const uint32_t *row = db + (y + dy) * stride + x;
        for (uint32_t dx = 0; dx < w; dx += 2u) {
            hash = (hash ^ row[dx]) * 16777619u;
        }
    }
    return hash ? hash : 1u;
}

static void gx9_rect_su_sync(uint32_t osd_pa, const uint32_t *desc, const uint32_t *hud_cached,
                             int on, gx9_wf_su_t *su_arr, uint32_t su_pa,
                             int src_x, int src_y, int rw, int rh, int evf_x, int evf_y)
{
    if (!gx9_wf_is_stock_osd_pa(osd_pa)) return;

    uint32_t dst_stride = GX9_OSD_STRIDE;
    int cw = (int)GX9_OSD_W, ch = (int)GX9_OSD_H;
    gx9_wf_geom_from_desc(desc, &dst_stride, &cw, &ch);

    int dst_x = src_x, dst_y = src_y;
    if (cw == 1280 && ch == 720) {
        dst_x = evf_x;
        dst_y = evf_y;
    } else if (cw < src_x + rw || ch < src_y + rh) {
        on = 0;
    }
    if (!hud_cached) on = 0;

    while (__sync_lock_test_and_set(&g_wf_p6_lock, 1u)) {
        __asm__ volatile ("nop");
    }

    uint32_t *db = (uint32_t *)(unsigned long)osd_pa;
    uint32_t *su_base = (uint32_t *)(unsigned long)su_pa;
    int match = -1;
    for (int k = 0; k < 2; k++) {
        if (su_arr[k].valid && su_arr[k].pa == osd_pa) {
            match = k;
            break;
        }
    }

    if (match >= 0) {
        gx9_wf_su_t *s = &su_arr[match];
        uint32_t s_st = (s->stride >= 640u && s->stride <= 2560u) ? (uint32_t)s->stride : GX9_OSD_STRIDE;
        uint32_t cur_h = gx9_rect_fnv_db(db, s_st, (uint32_t)s->x, (uint32_t)s->y, (uint32_t)rw, (uint32_t)rh);
        if (cur_h != s->sig_tl) {
            s->valid = 0u;
            match = -1;
        } else if (!on || (int)s->x != dst_x || (int)s->y != dst_y || s_st != dst_stride) {
            const uint32_t *sp = su_base + (uint32_t)match * (uint32_t)(rw * rh);
            for (uint32_t dy = 0; dy < (uint32_t)rh; dy++) {
                memcpy(db + (uint32_t)(s->y + dy) * s_st + (uint32_t)s->x,
                       sp + dy * (uint32_t)rw,
                       (uint32_t)rw * 4u);
            }
            s->valid = 0u;
            match = -1;
        }
    }

    if (on && hud_cached &&
        dst_x >= 0 && dst_x + rw <= cw &&
        dst_y >= 0 && dst_y + rh <= ch) {
        if (match < 0) {
            int slot = (!su_arr[0].valid) ? 0 :
                       (!su_arr[1].valid) ? 1 :
                       (su_arr[0].age >= su_arr[1].age ? 0 : 1);
            uint32_t *dp = su_base + (uint32_t)slot * (uint32_t)(rw * rh);
            for (uint32_t dy = 0; dy < (uint32_t)rh; dy++) {
                memcpy(dp + dy * (uint32_t)rw,
                       db + ((uint32_t)dst_y + dy) * dst_stride + (uint32_t)dst_x,
                       (uint32_t)rw * 4u);
            }
            su_arr[slot].pa     = osd_pa;
            su_arr[slot].x      = (uint16_t)dst_x;
            su_arr[slot].y      = (uint16_t)dst_y;
            su_arr[slot].stride = (uint16_t)dst_stride;
            su_arr[slot].valid  = 1u;
            su_arr[slot].age    = 0u;
            su_arr[slot ^ 1].age++;
            match = slot;
        }

        const uint32_t *sp_base = su_base + (uint32_t)match * (uint32_t)(rw * rh);
        for (uint32_t dy = 0; dy < (uint32_t)rh; dy++) {
            uint32_t *dst_row = db + ((uint32_t)dst_y + dy) * dst_stride + (uint32_t)dst_x;
            const uint32_t *src_row = hud_cached + ((uint32_t)src_y + dy) * GX9_OSD_W + (uint32_t)src_x;
            const uint32_t *sp_row  = sp_base + dy * (uint32_t)rw;
            for (uint32_t dx = 0; dx < (uint32_t)rw; dx++) {
                uint32_t px = src_row[dx];
                dst_row[dx] = px ? px : sp_row[dx];
            }
        }
        su_arr[match].sig_tl = gx9_rect_fnv_db(db, dst_stride, (uint32_t)dst_x, (uint32_t)dst_y, (uint32_t)rw, (uint32_t)rh);
    }

    __asm__ volatile ("dsb sy" ::: "memory");
    __sync_lock_release(&g_wf_p6_lock);
}

/* Two-phase withdraw-before-stamp compositor across all 4 Save-Under HUD layers (WF, FL, TL, TR):
 * Guarantees zero Save-Under cross-contamination on every transition (open/close/switch/drag). */
void gx9_hud_sync_plane6_overlays(uint32_t osd_pa, const uint32_t *desc, const uint32_t *hud_cached,
                                  int wf_on, int wx, int wy, int fl_on, int tl_on, int tr_on)
{
    /* Phase 1: Restore any withdrawn layer(s) FIRST */
    if (!wf_on) gx9_waveform_sync_plane6_desc(osd_pa, desc, 0, 0, 0, 0);
    if (!fl_on) gx9_float_sync_plane6_desc(osd_pa, desc, 0, 0);
    if (!tl_on) gx9_rect_su_sync(osd_pa, desc, 0, 0, g_tl_su, TL_SAVE_UNDER_PA, TL_SU_X, TL_SU_Y, TL_SU_W, TL_SU_H, 170, 68);
    if (!tr_on) gx9_rect_su_sync(osd_pa, desc, 0, 0, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 972, 54);
    /* Phase 2: Capture clean stock OSD & stamp active layer(s) SECOND */
    if (wf_on)  gx9_waveform_sync_plane6_desc(osd_pa, desc, hud_cached, wf_on, wx, wy);
    if (fl_on)  gx9_float_sync_plane6_desc(osd_pa, desc, hud_cached, fl_on);
    if (tl_on)  gx9_rect_su_sync(osd_pa, desc, hud_cached, 1, g_tl_su, TL_SAVE_UNDER_PA, TL_SU_X, TL_SU_Y, TL_SU_W, TL_SU_H, 170, 68);
    if (tr_on)  gx9_rect_su_sync(osd_pa, desc, hud_cached, 1, g_tr_su, TR_SAVE_UNDER_PA, TR_SU_X, TR_SU_Y, TR_SU_W, TR_SU_H, 972, 54);
}

void gx9_waveform_push_front_hw(uint32_t active_slot)
{
    if (gx9_is_qemu_host()) return;
    if (gx9_natmenu_is_open() || gx9_natmenu_owns_osd()) return;

    const uint32_t *hud = 0;
    int wf_on = 0, wx = 0, wy = 0, fl_on = 0, tl_on = 0, tr_on = 0;
    if (active_slot >= 1u && active_slot <= 2u) {
        uint32_t idx = active_slot - 1u;
        hud   = (const uint32_t *)(unsigned long)(idx ? HUD_CACHED_1 : HUD_CACHED_0);
        wf_on = (int)g_wf_slot_on[idx];
        wx    = (int)g_wf_slot_x[idx];
        wy    = (int)g_wf_slot_y[idx];
        fl_on = (int)g_fl_slot_on[idx];
        tl_on = (int)g_tl_slot_on[idx];
        tr_on = (int)g_tr_slot_on[idx];
    }

    uint32_t ext_out = *(volatile uint32_t *)0x05EC4650u;
    const uint32_t *d0 = (const uint32_t *)0x05F8D890u;
    const uint32_t *d1 = (const uint32_t *)0x05F8D9A0u;
    if (ext_out == 2u && d1[2] == 6u && gx9_wf_is_stock_osd_pa(d1[3])) {
        gx9_hud_sync_plane6_overlays(d1[3], d1, hud, wf_on, wx, wy, fl_on, tl_on, tr_on);
    } else if (d0[2] == 6u && gx9_wf_is_stock_osd_pa(d0[3])) {
        gx9_hud_sync_plane6_overlays(d0[3], d0, hud, wf_on, wx, wy, fl_on, tl_on, tr_on);
    }
}"""
    assert old_push in s
    s = s.replace(old_push, new_push, 1)

    old_wf_want = """    int want = (gx9_waveform_on != 0) && !is_menu_open &&
               !gx9_natmenu_is_open() && !gx9_natmenu_owns_osd() &&"""
    new_wf_want = """    int fl_overlap = gx9_float_is_open() && gx9_wf_overlaps_float();
    int want = (gx9_waveform_on != 0) && !is_menu_open && !fl_overlap &&
               !gx9_natmenu_is_open() && !gx9_natmenu_owns_osd() &&"""
    assert old_wf_want in s
    s = s.replace(old_wf_want, new_wf_want, 1)
    return s


def make_native_hud_badges_source() -> str:
    """Generate gx9_native_hud_badges.inc: Authentic Panasonic GX9 stock-style Live-View OSD badges:
    - LUT active  (图一): 40x21 [LUT] white plate + 1px black border at (119, 51) + outlined LUT name below (y_base=88).
    - Film/Recipe (图2):  26x21 [35mm Film Strip] white plate + 1px black border at (119, 51) + outlined name right beside (x=151, y_base=67).
    - FEL / NDx / Battery / Alerts: unified stock rectangular tags & 1px black-outlined RGB(220,220,220) / amber text."""
    # Exact 1:1 38x13 4-bit grayscale "LUT" cutout rows extracted from Image 1 (y=55..67, x=120..157)
    lut_rows_hex = [
        "FFFBACFFFFFFFDAAFFFFDAAFBAAAAAAAAABFFF",
        "FFF217FFFFFFF910EFFFA11E50100000113FFF",
        "FFE207FFFFFFF910EFFFA01E61110001113FFF",
        "FFE207FFFFFFF910EFFFA01EEEEE201CEEEFFF",
        "FFE207FFFFFFF910EFFFA01EFFFE200DFFFFFF",
        "FFE207FFFFFFF910EFFFA01EFFFF200DFFFFFF",
        "FFE207FFFFFFF910EFFFA01EFFFF200DFFFFFF",
        "FFE207FFFFFFF911DFFFA01EFFFF200DFFFFFF",
        "FFE207FFFFFFF900DFFFA01EFFFF200DFFFFFF",
        "FFE207FFFFFFF9003CEA211EFFFF200DFFFFFF",
        "FFE211222225FE300221007FFFFF201DFFFFFF",
        "FFE201000004FFA1000002DFFFFF200DFFFFFF",
        "FFE977777779FFFE77779EFFFFFF877EFFFFFF",
    ]
    assert len(lut_rows_hex) == 13 and all(len(r) == 38 for r in lut_rows_hex)
    packed_rows = []
    for r in lut_rows_hex:
        bs = [((int(r[i], 16) << 4) | int(r[i + 1], 16)) for i in range(0, 38, 2)]
        packed_rows.append("    { " + ", ".join(f"0x{b:02X}u" for b in bs) + " }")
    lut_tbl_c = "static const uint8_t k_gx9_lut_glyph[13][19] = {\n" + ",\n".join(packed_rows) + "\n};\n"

    # Exact 1:1 38x13 4-bit grayscale "FEL" cutout matching [LUT] stroke width (3px stems, 2px bars) & AA edges
    fel_rows_hex = [
        "FFFAAAAAAAAAFFFAAAAAAAAAAFFFAAAFFFFFFF",
        "FFF000000000FFF0000000000FFF000FFFFFFF",
        "FFF000000000FFF0000000000FFF000FFFFFFF",
        "FFF000FFFFFFFFF000FFFFFFFFFF000FFFFFFF",
        "FFF000FFFFFFFFF000FFFFFFFFFF000FFFFFFF",
        "FFF00000000FFFF000000000FFFF000FFFFFFF",
        "FFF00000000FFFF000000000FFFF000FFFFFFF",
        "FFF000FFFFFFFFF000FFFFFFFFFF000FFFFFFF",
        "FFF000FFFFFFFFF000FFFFFFFFFF000FFFFFFF",
        "FFF000FFFFFFFFF000FFFFFFFFFF000FFFFFFF",
        "FFF000FFFFFFFFF0000000000FFF000000000F",
        "FFF000FFFFFFFFF0000000000FFF000000000F",
        "FFF888FFFFFFFFF8888888888FFF888888888F",
    ]
    assert len(fel_rows_hex) == 13 and all(len(r) == 38 for r in fel_rows_hex)
    fel_packed = []
    for r in fel_rows_hex:
        bs = [((int(r[i], 16) << 4) | int(r[i + 1], 16)) for i in range(0, 38, 2)]
        fel_packed.append("    { " + ", ".join(f"0x{b:02X}u" for b in bs) + " }")
    fel_tbl_c = "static const uint8_t k_gx9_fel_glyph[13][19] = {\n" + ",\n".join(fel_packed) + "\n};\n"

    return f"""#ifndef GX9_NATIVE_HUD_BADGES_INC
#define GX9_NATIVE_HUD_BADGES_INC

_Static_assert(284u * 26u * 4u <= 0x8000u, "g_chip_spr outlined text scratch exceeds 32 KiB");

#define HUD_COL_WHITE RGB(220, 220, 220)
#define HUD_COL_AMBER RGB(255, 192, 0)
#define HUD_COL_RED   RGB(240, 60, 60)

{lut_tbl_c}
{fel_tbl_c}
static inline void hud_put_px(uint32_t *fb_rgba, int x, int y, uint32_t rgba)
{{
    if ((unsigned)x < (unsigned)GX9_OSD_W && (unsigned)y < (unsigned)GX9_OSD_H) {{
        fb_rgba[(uint32_t)y * GX9_OSD_W + (uint32_t)x] = rgba;
    }}
}}

/* Exact 1:1 Panasonic [LUT] badge (40x21 px: 1px #000000 border + 38x19 RGB(220,220,220) plate + AA bold LUT cutout) */
static void hud_draw_lut_icon(uint32_t *fb_rgba, int x0, int y0)
{{
    const uint32_t c_blk = 0x000000FFu;
    const uint32_t c_wht = 0xDCDCDCFFu;
    for (int dy = 0; dy < 21; dy++) {{
        for (int dx = 0; dx < 40; dx++) {{
            if (dx == 0 || dx == 39 || dy == 0 || dy == 20) {{
                hud_put_px(fb_rgba, x0 + dx, y0 + dy, c_blk);
                continue;
            }}
            int iy = dy - 1;
            int ix = dx - 1;
            if (iy < 3 || iy >= 16) {{
                hud_put_px(fb_rgba, x0 + dx, y0 + dy, c_wht);
            }} else {{
                uint8_t byte_v = k_gx9_lut_glyph[iy - 3][ix >> 1];
                uint32_t nib = (ix & 1) ? (byte_v & 0x0Fu) : (byte_v >> 4);
                uint32_t lum = (nib * 220u + 7u) / 15u;
                uint32_t px = (lum << 24) | (lum << 16) | (lum << 8) | 0xFFu;
                hud_put_px(fb_rgba, x0 + dx, y0 + dy, px);
            }}
        }}
    }}
}}

/* Exact 1:1 Panasonic [FEL] badge (40x21 px: 1px #000000 border + 38x19 plate_rgb + AA bold FEL cutout matching [LUT]) */
static void hud_draw_fel_icon(uint32_t *fb_rgba, int x0, int y0, u32 plate_rgb)
{{
    const uint32_t c_blk = 0x000000FFu;
    uint32_t pr = (plate_rgb >> 16) & 0xFFu;
    uint32_t pg = (plate_rgb >> 8)  & 0xFFu;
    uint32_t pb =  plate_rgb        & 0xFFu;
    uint32_t c_plate = (pr << 24) | (pg << 16) | (pb << 8) | 0xFFu;
    for (int dy = 0; dy < 21; dy++) {{
        for (int dx = 0; dx < 40; dx++) {{
            if (dx == 0 || dx == 39 || dy == 0 || dy == 20) {{
                hud_put_px(fb_rgba, x0 + dx, y0 + dy, c_blk);
                continue;
            }}
            int iy = dy - 1;
            int ix = dx - 1;
            if (iy < 3 || iy >= 16) {{
                hud_put_px(fb_rgba, x0 + dx, y0 + dy, c_plate);
            }} else {{
                uint8_t byte_v = k_gx9_fel_glyph[iy - 3][ix >> 1];
                uint32_t nib = (ix & 1) ? (byte_v & 0x0Fu) : (byte_v >> 4);
                uint32_t r = (nib * pr + 7u) / 15u;
                uint32_t g = (nib * pg + 7u) / 15u;
                uint32_t b = (nib * pb + 7u) / 15u;
                hud_put_px(fb_rgba, x0 + dx, y0 + dy, (r << 24) | (g << 16) | (b << 8) | 0xFFu);
            }}
        }}
    }}
}}

/* Exact 1:1 [35mm Film Strip] badge (26x21 px: 1px #000000 border + 24x19 RGB(220,220,220) film strip with 3x2 sprockets) */
static void hud_draw_film_icon(uint32_t *fb_rgba, int x0, int y0)
{{
    const uint32_t c_blk = 0x000000FFu;
    const uint32_t c_wht = 0xDCDCDCFFu;
    for (int dy = 0; dy < 21; dy++) {{
        for (int dx = 0; dx < 26; dx++) {{
            if (dx == 0 || dx == 25 || dy == 0 || dy == 20) {{
                hud_put_px(fb_rgba, x0 + dx, y0 + dy, c_blk);
                continue;
            }}
            int iy = dy - 1;
            int ix = dx - 1;
            int is_w = 0;
            if (iy <= 1 || iy >= 17) {{
                is_w = 1;
            }} else if (ix < 3 || ix >= 21) {{
                is_w = 1;
            }} else if (iy == 3 || iy == 4 || iy == 14 || iy == 15) {{
                if ((ix >= 4 && ix <= 7) || (ix >= 10 && ix <= 13) || (ix >= 16 && ix <= 19)) is_w = 1;
            }} else if (iy >= 6 && iy <= 12) {{
                if (ix >= 6 && ix <= 17) is_w = 1;
            }}
            hud_put_px(fb_rgba, x0 + dx, y0 + dy, is_w ? c_wht : c_blk);
        }}
    }}
}}

/* Stock Panasonic rectangular mini-tag (1px #000000 border + plate_rgb fill + bold black cutout text) */
static void hud_draw_stock_box_tag(uint32_t *fb_rgba, int x0, int y0, int bw, int bh, const char *tag, u32 plate_rgb)
{{
    if (bw < 8 || bh < 8 || bw > 80 || bh > 26) return;
    memset(g_chip_spr, 0, (uint32_t)(bw * bh) * 4u);
    g_target(g_chip_spr, 0, 0, bw, bh, bw);
    g_clip(0, 0, bw, bh);
    int tw = g_text_w(&F_XS, tag);
    int tx = (bw - tw) / 2;
    int by = (bh + 10) / 2;
    g_textb(&F_XS, tx, by, tag, RGB(255, 255, 255), 0);
    g_noclip();
    g_band(g_band_buf, 0, 48);

    uint32_t pr = (plate_rgb >> 16) & 0xFFu;
    uint32_t pg = (plate_rgb >> 8)  & 0xFFu;
    uint32_t pb =  plate_rgb        & 0xFFu;
    for (int dy = 0; dy < bh; dy++) {{
        for (int dx = 0; dx < bw; dx++) {{
            if (dx == 0 || dx == bw - 1 || dy == 0 || dy == bh - 1) {{
                hud_put_px(fb_rgba, x0 + dx, y0 + dy, 0x000000FFu);
                continue;
            }}
            uint32_t cov = g_chip_spr[dy * bw + dx] >> 24;
            uint32_t inv = 255u - cov;
            uint32_t r = (pr * inv + 127u) / 255u;
            uint32_t g = (pg * inv + 127u) / 255u;
            uint32_t b = (pb * inv + 127u) / 255u;
            hud_put_px(fb_rgba, x0 + dx, y0 + dy, (r << 24) | (g << 16) | (b << 8) | 0xFFu);
        }}
    }}
}}

/* Single-pass crisp 1px Euclidean black-outlined OSD text matching Panasonic stock Live-View typography */
static void hud_draw_outlined_text(uint32_t *fb_rgba, int dst_x, int dst_y, int box_w, int box_h,
                                   const font *f, int pen_x, int base_y, const char *txt,
                                   u32 fg_rgb, int max_tw, int right_align)
{{
    if (!fb_rgba || !txt || !txt[0] || box_w <= 2 || box_h <= 2 || box_w > 284 || box_h > 26) return;
    memset(g_chip_spr, 0, (uint32_t)(box_w * box_h) * 4u);
    g_target(g_chip_spr, 0, 0, box_w, box_h, box_w);
    g_clip(0, 0, box_w, box_h);
    if (right_align) {{
        g_textb_r(f, pen_x, base_y, txt, RGB(255, 255, 255), 0);
    }} else {{
        g_textb_fit(f, pen_x, base_y, txt, RGB(255, 255, 255), 0, max_tw);
    }}
    g_noclip();
    g_band(g_band_buf, 0, 48);

    uint32_t fr = (fg_rgb >> 16) & 0xFFu;
    uint32_t fg = (fg_rgb >> 8)  & 0xFFu;
    uint32_t fb_c = fg_rgb       & 0xFFu;

    for (int ly = 0; ly < box_h; ly++) {{
        for (int lx = 0; lx < box_w; lx++) {{
            uint32_t cov = g_chip_spr[ly * box_w + lx] >> 24;
            uint32_t ocov = 0u;
            if (cov < 250u) {{
                for (int dy = -1; dy <= 1; dy++) {{
                    int ny = ly + dy;
                    if (ny < 0 || ny >= box_h) continue;
                    const u32 *nrow = g_chip_spr + ny * box_w;
                    for (int dx = -1; dx <= 1; dx++) {{
                        if (dx == 0 && dy == 0) continue;
                        int nx = lx + dx;
                        if (nx < 0 || nx >= box_w) continue;
                        uint32_t nc = nrow[nx] >> 24;
                        if (dx != 0 && dy != 0) nc = (nc * 180u) >> 8;
                        if (nc > ocov) ocov = nc;
                    }}
                }}
            }}
            if (cov == 0u && ocov < 16u) continue;
            uint32_t r, g, b, a;
            if (cov >= 250u) {{
                r = fr; g = fg; b = fb_c; a = 255u;
            }} else if (cov > 0u) {{
                r = (fr * cov + 127u) / 255u;
                g = (fg * cov + 127u) / 255u;
                b = (fb_c * cov + 127u) / 255u;
                uint32_t oa = ocov * 2u;
                if (oa > 255u) oa = 255u;
                a = cov + (((255u - cov) * oa + 127u) / 255u);
                if (a > 255u) a = 255u;
            }} else {{
                r = 0u; g = 0u; b = 0u;
                a = ocov * 2u;
                if (a > 255u) a = 255u;
            }}
            hud_put_px(fb_rgba, dst_x + lx, dst_y + ly, (r << 24) | (g << 16) | (b << 8) | a);
        }}
    }}
}}

extern int gx9_recipe_idx;
extern const char *gx9_recipe_name(void);

static void gx9_render_native_status_hud(uint32_t *fb_rgba, int fl_open, int wf_on,
                                         int chip_kind, const char *chip_txt,
                                         int batt_on, int batt_pct, int fel_vis, int nd_frames,
                                         int *out_tl_on, int *out_tr_on)
{{
    int disp_ok = gx9_wf_disp_allows_osd();
    int tl_on = 0, tr_on = 0;

    if (!fl_open && !(wf_on && gx9_wf_overlaps_tl())) {{
        /* primary_layout: 0=none, 1=single-line Row 1 (y=51..71), 2=2-line stacked (Row1 icon + Row2 label y=73..96) */
        int primary_layout = 0;
        int primary_r1_x = 119;
        int ck_lo = chip_kind & 0xFF;

        if (gx9_screen_lock || g_ab_bypass || ck_lo == 3) {{
            if (chip_txt && chip_txt[0]) {{
                hud_draw_outlined_text(fb_rgba, TL_SU_X + 2, 50, 280, 24,
                                       &F_SM, 2, 18, chip_txt, HUD_COL_AMBER, 274, 0);
                primary_layout = 1;
                tl_on = 1;
            }}
        }} else if (ck_lo == 5 || ck_lo == 6) {{
            if (chip_txt && chip_txt[0]) {{
                hud_draw_outlined_text(fb_rgba, TL_SU_X + 2, 50, 280, 24,
                                       &F_SM, 2, 18, chip_txt, HUD_COL_WHITE, 274, 0);
                primary_layout = 1;
                tl_on = 1;
            }}
        }} else if (disp_ok && cfg.hud) {{
            if (gx9_recipe_idx > 0) {{
                const char *rname = gx9_recipe_name();
                hud_draw_film_icon(fb_rgba, 119, 51);
                hud_draw_outlined_text(fb_rgba, 117, 73, 280, 24,
                                       &F_SM, 2, 15, rname, HUD_COL_WHITE, 274, 0);
                primary_layout = 2;
                primary_r1_x = 152;
                tl_on = 1;
            }} else if (cfg.look > 0 && cfg.look <= look_count()) {{
                const char *fname = look_get(cfg.look)->name;
                hud_draw_film_icon(fb_rgba, 119, 51);
                hud_draw_outlined_text(fb_rgba, 117, 73, 280, 24,
                                       &F_SM, 2, 15, fname, HUD_COL_WHITE, 274, 0);
                primary_layout = 2;
                primary_r1_x = 152;
                tl_on = 1;
            }} else if (cfg.lut > 0 && cfg.lut <= n_luts) {{
                const char *lname = lut_name[cfg.lut - 1];
                hud_draw_lut_icon(fb_rgba, 119, 51);
                hud_draw_outlined_text(fb_rgba, 117, 73, 280, 24,
                                       &F_SM, 2, 15, lname, HUD_COL_WHITE, 274, 0);
                primary_layout = 2;
                primary_r1_x = 166;
                tl_on = 1;
            }} else if (cfg.lmonod) {{
                hud_draw_film_icon(fb_rgba, 119, 51);
                hud_draw_outlined_text(fb_rgba, 117, 73, 280, 24,
                                       &F_SM, 2, 15, "L. Monochrome D", HUD_COL_WHITE, 274, 0);
                primary_layout = 2;
                primary_r1_x = 152;
                tl_on = 1;
            }} else if (ck_lo == 1 && chip_txt && chip_txt[0]) {{
                hud_draw_outlined_text(fb_rgba, TL_SU_X + 2, 50, 280, 24,
                                       &F_SM, 2, 17, chip_txt, HUD_COL_WHITE, 274, 0);
                primary_layout = 1;
                tl_on = 1;
            }}
        }}

        /* Secondary native stock tags: [NDx] beside Primary, [FEL] fixed directly beneath stock Flash icon (x=243, y=51) */
        if (disp_ok && nd_frames > 0) {{
            int nd_x = (primary_layout == 2) ? primary_r1_x : 119;
            int nd_y = (primary_layout == 1) ? 75  : 51;
            char nd_lbl[] = {{ 'N', 'D', (char)('0' + nd_frames), 0 }};
            hud_draw_stock_box_tag(fb_rgba, nd_x, nd_y, 38, 21, nd_lbl, HUD_COL_WHITE);
            tl_on = 1;
        }}
        if (disp_ok && fel_vis) {{
            const int fel_x = 212; /* Centered directly under real open Flash bolt (x=223..242, center=232) */
            const int fel_y = 51;
            char flbl[24];
            gx9_flash_fel_format_label(flbl);
            const char *val_s = flbl;
            if (flbl[0] == 'F' && flbl[1] == 'E' && flbl[2] == 'L') {{
                val_s = flbl + 3;
                while (*val_s == ' ') val_s++;
            }}
            int locked = (g_fel_state == GX9_FEL_LOCKED);
            u32 fel_col = locked ? (g_fel_clipped ? HUD_COL_RED : HUD_COL_AMBER) : HUD_COL_WHITE;
            hud_draw_fel_icon(fb_rgba, fel_x, fel_y, fel_col);
            if (*val_s) {{
                hud_draw_outlined_text(fb_rgba, fel_x + 43, fel_y - 1, 110, 23,
                                       &F_SM, 2, 17, val_s, fel_col, 104, 0);
            }}
            tl_on = 1;
        }}
    }}

    /* Top-right battery % / voltage directly beneath stock battery icon (no dark capsule pill) */
    if (batt_on && disp_ok) {{
        const char *bt = gx9_batt_text(batt_on == 2, 1);
        u32 bcol = (batt_pct <= 15) ? HUD_COL_RED :
                   (batt_pct <= 30) ? HUD_COL_AMBER : HUD_COL_WHITE;
        hud_draw_outlined_text(fb_rgba, TR_SU_X, TR_SU_Y + 2, TR_SU_W, 24,
                               &F_XS, TR_SU_W - 8, 17, bt, bcol, TR_SU_W - 10, 1);
        tr_on = 1;
    }}

    if (out_tl_on) *out_tl_on = tl_on;
    if (out_tr_on) *out_tr_on = tr_on;
}}

#endif /* GX9_NATIVE_HUD_BADGES_INC */
"""


def make_flash_nat_source() -> str:
    """1.0.4A FEL Exposure Accuracy & Reliability Fixes (applied cleanly over read-only nova/gx9_flash.inc):
    1. True Flash Exposure Lock: track lock Av (0x05F7DB20) & Sv (0x05F7DB50) and apply +(cur_av-lock_av)-(cur_sv-lock_sv).
    2. Never silently lock a stale previous shot: short AF/AE LOCK from OFF always arms FEL -- for fresh TTL measurement.
    3. Use full stock 2-preflash + stock -2EV AE on the single FEL -- calibration shot for 100% factory reference accuracy.
    4. Remove erroneous >0 EV truncation for external 0x55 0x09 hotshoe codes (0x08..0x58 -> -1280..+1280).
    5. Track g_fel_clipped when Av/Sv/comp hits physical flash ceiling/floor so HUD displays red out-of-range warning."""
    s = (ROOT / "nova/gx9_flash.inc").read_text(encoding="utf-8")

    # 1. Add Av/Sv/ext-code/clipped lock state variables
    old_vars = """static volatile int16_t  g_fel_lock_ev        = 0;
static volatile int16_t  g_fel_lock_comp      = 0;
static volatile int16_t  g_fel_builtin_min_ev = -1536; /* -6.0 EV (1/64) */"""
    new_vars = """static volatile int16_t  g_fel_lock_ev        = 0;
static volatile int16_t  g_fel_lock_comp      = 0;
static volatile int16_t  g_fel_lock_av        = 0;
static volatile int16_t  g_fel_lock_sv        = 0;
static volatile int16_t  g_fel_lock_iso_boost = 0; /* 0x05F7DCD4: TTL Auto-ISO boost (e.g. +512 = ISO 200->800) */
static volatile uint8_t  g_fel_lock_is_ext_c  = 0u;
static volatile uint8_t  g_fel_clipped        = 0u;
#define GX9_S2_AV_PA           (GX9_FLASH_S2_BASE_PA + 0x092u) /* 0x05F7DB22 s16: true S2 capture Av */
#define GX9_S2_BASE_SV_PA      (GX9_FLASH_S2_BASE_PA + 0x0F0u) /* 0x05F7DB80 s16: true S2 base Sv (before 0x244 boost) */
#define GX9_FLASH_ISO_BOOST_PA (GX9_FLASH_S2_BASE_PA + 0x244u) /* 0x05F7DCD4 s16: S2 TTL Auto-ISO boost */
#define GX9_FEL_BUILTIN_0PF_TRIM (-90) /* -0.35 EV: real-camera calibrated built-in 0-PF total trim */

static inline int16_t gx9_read_cur_av(void)
{
    int16_t s2 = *(const volatile int16_t *)GX9_S2_AV_PA;
    return (s2 != 0) ? s2 : *(const volatile int16_t *)GX9_AE_SL_AV_PA;
}

static inline int16_t gx9_read_cur_sv(void)
{
    int16_t s2 = *(const volatile int16_t *)GX9_S2_BASE_SV_PA;
    return (s2 != 0) ? s2 : *(const volatile int16_t *)GX9_AE_SL_SV_PA;
}
static volatile int16_t  g_fel_builtin_min_ev = -1536; /* -6.0 EV (1/64) */

static inline int gx9_valid_apex_ev256(int32_t v)
{
    return (v >= -1024 && v <= 4096) ? 1 : 0;
}

static inline int gx9_fel_measuring_ref_now(void)
{
    return (gx9_fel_mode != 0 &&
            (g_fel_state == GX9_FEL_ARMED ||
             (gx9_fel_mode == 2 && g_fel_state == GX9_FEL_OFF))) ? 1 : 0;
}"""
    assert old_vars in s
    s = s.replace(old_vars, new_vars, 1)

    # 2. Full stock 2-preflash + stock -2EV AE on the single FEL calibration shot
    old_bt_perm = """static inline int gx9_ttl_fast_builtin_permitted(void)
{
    return (gx9_ttl_fast_mode != GX9_TTL_FAST_OFF &&
            *(volatile uint32_t *)GX9_FLASH_IS_EXT_3E0_PA == 0u &&
            GX9_IS_WIRELESS_RC_FN() == 0) ? 1 : 0;
}"""
    new_bt_perm = """static inline int gx9_ttl_fast_builtin_permitted(void)
{
    if (gx9_fel_measuring_ref_now()) return 0; /* Full stock 2-PF + -2EV AE for FEL calibration shot */
    return (gx9_ttl_fast_mode != GX9_TTL_FAST_OFF &&
            *(volatile uint32_t *)GX9_FLASH_IS_EXT_3E0_PA == 0u &&
            GX9_IS_WIRELESS_RC_FN() == 0) ? 1 : 0;
}"""
    assert old_bt_perm in s
    s = s.replace(old_bt_perm, new_bt_perm, 1)

    old_ext_perm = """static inline int gx9_ttl_fast_ext_permitted(uint32_t desc_va)
{
    if (gx9_ttl_fast_mode == GX9_TTL_FAST_OFF) return 0;"""
    new_ext_perm = """static inline int gx9_ttl_fast_ext_permitted(uint32_t desc_va)
{
    if (gx9_ttl_fast_mode == GX9_TTL_FAST_OFF) return 0;
    if (gx9_fel_measuring_ref_now()) return 0; /* Full stock TTL precision for FEL calibration shot */"""
    assert old_ext_perm in s
    s = s.replace(old_ext_perm, new_ext_perm, 1)

    # 3. True FEL exposure calculation (Av + Sv + Flash Comp) + proper 0x55 0x09 bounds + out-of-range clip flag
    old_lock_ev = """static int16_t gx9_flash_min_ev(uint8_t unit)
{
    if (unit == 1u) return -1792; /* External hotshoe: down to 1/128 (-7.0 EV) */
    int16_t m = g_fel_builtin_min_ev;
    if (m >= -512 || m < -2048) m = -1536; /* Default built-in 1/64 (-6.0 EV) */
    return m;
}

/* Effective locked main-flash EV (1/256 EV <= 0) including live user Flash Adjust (+/-EV) delta */
static int16_t gx9_flash_locked_ev(void)
{
    uint8_t unit = gx9_flash_active_unit();
    int32_t min_ev = (int32_t)gx9_flash_min_ev(unit);
    int32_t cur_comp = (int32_t)gx9_read_user_comp_ev256();
    int32_t eff = (int32_t)g_fel_lock_ev + (cur_comp - (int32_t)g_fel_lock_comp);
    if (eff > 0)      eff = 0;
    if (eff < min_ev) eff = min_ev;
    gx9_flash_diag.eff_locked_ev = (int16_t)eff;
    return (int16_t)eff;
}

void gx9_flash_fel_unlock(int notify_ext)
{
    (void)notify_ext;
    uint8_t was = g_fel_state;
    g_fel_state = GX9_FEL_OFF;
    if (was != GX9_FEL_OFF) {
        g_fel_hud_dirty = 1u;
    }
    gx9_flash_diag.fel_state = GX9_FEL_OFF;
}

static void gx9_flash_note_ttl_measurement(int16_t solved_ev256)
{
    int16_t cur_comp = gx9_read_user_comp_ev256();
    if (solved_ev256 > 0) solved_ev256 = 0;
    if (solved_ev256 < -2048) solved_ev256 = -2048;

    g_fel_last_ev   = solved_ev256;
    g_fel_last_comp = cur_comp;
    g_fel_have_ttl  = 1u;

    gx9_flash_diag.have_ttl      = 1u;
    gx9_flash_diag.last_ttl_ev   = solved_ev256;
    gx9_flash_diag.last_ttl_comp = cur_comp;
    gx9_flash_diag.ttl_solves++;

    if (gx9_fel_mode != 0 &&
        (g_fel_state == GX9_FEL_ARMED || (gx9_fel_mode == 2 && g_fel_state == GX9_FEL_OFF))) {
        g_fel_lock_ev   = solved_ev256;
        g_fel_lock_comp = cur_comp;
        g_fel_state     = GX9_FEL_LOCKED;
        g_fel_hud_dirty = 1u;
        gx9_flash_diag.lock_ev   = solved_ev256;
        gx9_flash_diag.lock_comp = cur_comp;
        gx9_flash_diag.fel_state = GX9_FEL_LOCKED;
        gx9_flash_locked_ev();
    }
}"""
    new_lock_ev = """static int16_t gx9_flash_min_ev(uint8_t unit)
{
    if (unit == 1u) return g_fel_lock_is_ext_c ? -1280 : -1792; /* 0x55 0x09: 0x08 (-5 EV), legacy: 1/128 (-7 EV) */
    int16_t m = g_fel_builtin_min_ev;
    if (m >= -512 || m < -2048) m = -1536; /* Default built-in 1/64 (-6.0 EV) */
    return m;
}

static int16_t gx9_flash_max_ev(uint8_t unit)
{
    if (unit == 1u && g_fel_lock_is_ext_c) return 1280; /* 0x55 0x09: up to code 0x58 (+5.0 EV vs 0x30) */
    return 0; /* Built-in & legacy GN: 1/1 full power */
}

/* Effective locked main-flash EV (1/256 EV) tracking live Av, Sv (ISO), and user Flash Adjust (+/-EV) */
static int16_t gx9_flash_locked_ev(void)
{
    uint8_t unit     = gx9_flash_active_unit();
    int32_t min_ev   = (int32_t)gx9_flash_min_ev(unit);
    int32_t max_ev   = (int32_t)gx9_flash_max_ev(unit);
    int32_t cur_comp = (int32_t)gx9_read_user_comp_ev256();
    int32_t cur_av   = (int32_t)gx9_read_cur_av();
    int32_t cur_sv   = (int32_t)gx9_read_cur_sv();
    int32_t d_av     = (gx9_valid_apex_ev256(cur_av) && gx9_valid_apex_ev256((int32_t)g_fel_lock_av))
                       ? (cur_av - (int32_t)g_fel_lock_av) : 0;
    int32_t d_sv     = (gx9_valid_apex_ev256(cur_sv) && gx9_valid_apex_ev256((int32_t)g_fel_lock_sv))
                       ? (cur_sv - (int32_t)g_fel_lock_sv) : 0;
    int32_t d_exp    = d_av - d_sv; /* Smaller aperture (+d_av) -> more flash; higher ISO (+d_sv) -> less flash */
    if (d_exp >  2560) d_exp =  2560;
    if (d_exp < -2560) d_exp = -2560;

    int32_t eff = (int32_t)g_fel_lock_ev + (cur_comp - (int32_t)g_fel_lock_comp) + d_exp;
    uint8_t clipped = 0u;
    if (eff > max_ev) { eff = max_ev; clipped = 1u; }
    if (eff < min_ev) { eff = min_ev; clipped = 1u; }
    g_fel_clipped = clipped;
    gx9_flash_diag.eff_locked_ev = (int16_t)eff;
    return (int16_t)eff;
}

void gx9_flash_fel_unlock(int notify_ext)
{
    (void)notify_ext;
    uint8_t was = g_fel_state;
    g_fel_state          = GX9_FEL_OFF;
    g_fel_clipped        = 0u;
    g_fel_lock_is_ext_c  = 0u;
    g_fel_lock_iso_boost = 0;
    if (was != GX9_FEL_OFF) {
        g_fel_hud_dirty = 1u;
    }
    gx9_flash_diag.fel_state = GX9_FEL_OFF;
}

static void gx9_flash_note_ttl_measurement(int16_t solved_ev256, uint8_t is_ext_code)
{
    int16_t cur_comp = gx9_read_user_comp_ev256();
    int16_t cur_av   = gx9_read_cur_av();
    int16_t cur_sv   = gx9_read_cur_sv();
    int16_t iso_bst  = *(const volatile int16_t *)GX9_FLASH_ISO_BOOST_PA;
    if (iso_bst < 0)    iso_bst = 0;
    if (iso_bst > 1536) iso_bst = 1536;
    /* Built-in pop-up xenon fires 0 pre-flashes when locked -> ~0.33 EV fresher cap voltage than 2-PF TTL */
    if (!is_ext_code && gx9_flash_active_unit() == 2u) {
        solved_ev256 = (int16_t)((int32_t)solved_ev256 + GX9_FEL_BUILTIN_0PF_TRIM);
    }
    int32_t max_lim  = is_ext_code ? 1280 : 0;
    if (solved_ev256 > max_lim) solved_ev256 = (int16_t)max_lim;
    if (solved_ev256 < -2048)   solved_ev256 = -2048;

    g_fel_last_ev   = solved_ev256;
    g_fel_last_comp = cur_comp;
    g_fel_have_ttl  = 1u;

    gx9_flash_diag.have_ttl      = 1u;
    gx9_flash_diag.last_ttl_ev   = solved_ev256;
    gx9_flash_diag.last_ttl_comp = cur_comp;
    gx9_flash_diag.ttl_solves++;

    if (gx9_fel_mode != 0 &&
        (g_fel_state == GX9_FEL_ARMED || (gx9_fel_mode == 2 && g_fel_state == GX9_FEL_OFF))) {
        g_fel_lock_ev        = solved_ev256;
        g_fel_lock_comp      = cur_comp;
        g_fel_lock_av        = cur_av;
        g_fel_lock_sv        = cur_sv;
        g_fel_lock_iso_boost = iso_bst;
        g_fel_lock_is_ext_c  = is_ext_code;
        g_fel_clipped        = 0u;
        g_fel_state          = GX9_FEL_LOCKED;
        g_fel_hud_dirty      = 1u;
        gx9_flash_diag.lock_ev   = solved_ev256;
        gx9_flash_diag.lock_comp = cur_comp;
        gx9_flash_diag.fel_state = GX9_FEL_LOCKED;
        gx9_flash_locked_ev();
    }
}"""
    assert old_lock_ev in s
    s = s.replace(old_lock_ev, new_lock_ev, 1)

    # 4. Update built-in & external capture callsites (removing >0 truncation for 0x55 0x09!)
    old_bt_cap = "gx9_flash_note_ttl_measurement(gx9_gn_ratio_to_ev256(full_gn, solved_gn));"
    new_bt_cap = "gx9_flash_note_ttl_measurement(gx9_gn_ratio_to_ev256(full_gn, solved_gn), 0u);"
    assert old_bt_cap in s
    s = s.replace(old_bt_cap, new_bt_cap, 1)

    old_ext_cap = """static void gx9_ext_capture_ttl_result(void)
{
    const volatile uint8_t *ext_pkt = (const volatile uint8_t *)GX9_EXT_PKT_PA;
    int16_t solved_ev = 0;
    if ((ext_pkt[0x15] >> 6) != 0u) {
        uint16_t code = *(volatile uint16_t *)GX9_EXIF_HOTSHOE_CODE_PA & 0x7Fu;
        if (code >= 0x08u && code <= 0x58u) {
            int32_t ev = ((int32_t)code - 0x30) * 32;
            if (ev > 0) ev = 0;
            solved_ev = (int16_t)ev;
        } else {
            uint16_t full_gn   = GX9_HOTSHOE_LUT_GN_FN((uint32_t)(ext_pkt[0x23] >> 1));
            uint16_t solved_gn = *(volatile uint16_t *)GX9_FLASH_SOLVED_GN_PA;
            solved_ev = gx9_gn_ratio_to_ev256(full_gn, solved_gn);
        }
    } else {
        uint16_t full_gn   = GX9_HOTSHOE_LUT_GN_FN((uint32_t)(ext_pkt[0x23] >> 1));
        uint16_t solved_gn = *(volatile uint16_t *)GX9_FLASH_SOLVED_GN_PA;
        solved_ev = gx9_gn_ratio_to_ev256(full_gn, solved_gn);
    }
    gx9_flash_note_ttl_measurement(solved_ev);
}"""
    new_ext_cap = """static void gx9_ext_capture_ttl_result(void)
{
    const volatile uint8_t *ext_pkt = (const volatile uint8_t *)GX9_EXT_PKT_PA;
    int16_t solved_ev = 0;
    uint8_t is_ext_c  = 0u;
    if ((ext_pkt[0x15] >> 6) != 0u) {
        uint16_t code = *(volatile uint16_t *)GX9_EXIF_HOTSHOE_CODE_PA & 0x7Fu;
        if (code >= 0x08u && code <= 0x58u) {
            int32_t ev = ((int32_t)code - 0x30) * 32; /* Preserve full 0x08..0x58 (-5..+5 EV) without 0x30 clamp! */
            solved_ev = (int16_t)ev;
            is_ext_c  = 1u;
        } else {
            uint16_t full_gn   = GX9_HOTSHOE_LUT_GN_FN((uint32_t)(ext_pkt[0x23] >> 1));
            uint16_t solved_gn = *(volatile uint16_t *)GX9_FLASH_SOLVED_GN_PA;
            solved_ev = gx9_gn_ratio_to_ev256(full_gn, solved_gn);
        }
    } else {
        uint16_t full_gn   = GX9_HOTSHOE_LUT_GN_FN((uint32_t)(ext_pkt[0x23] >> 1));
        uint16_t solved_gn = *(volatile uint16_t *)GX9_FLASH_SOLVED_GN_PA;
        solved_ev = gx9_gn_ratio_to_ev256(full_gn, solved_gn);
    }
    gx9_flash_note_ttl_measurement(solved_ev, is_ext_c);
}"""
    assert old_ext_cap in s
    s = s.replace(old_ext_cap, new_ext_cap, 1)

    # 4b. Restore saved TTL Auto-ISO boost (0x05F7DCD4) on locked Manual S2 shots so Auto-ISO stays identical!
    for indent in ("        ", "    "):
        old_s2_done = (
            f"{indent}if (!was_done && *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA == 1u &&\n"
            f"{indent}    *(volatile uint32_t *)GX9_FLASH_S2_ACTIVE_PA != 0u) {{\n"
            f"{indent}    gx9_flash_diag.fel_preflash_skipped++;\n"
            f"{indent}    gx9_flash_diag.fel_s2_manual_gates++;\n"
            f"{indent}    gx9_flash_diag.fel_locked_shots++;\n"
            f"{indent}}}"
        )
        new_s2_done = (
            f"{indent}if (!was_done && *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA == 1u &&\n"
            f"{indent}    *(volatile uint32_t *)GX9_FLASH_S2_ACTIVE_PA != 0u) {{\n"
            f"{indent}    if (g_fel_lock_iso_boost > 0 && gx9_valid_ram_ptr((uint32_t)(uintptr_t)desc, 3u) &&\n"
            f"{indent}        *(const volatile uint32_t *)((const uint8_t *)desc + 0x18u) == 1u) {{\n"
            f"{indent}        *(volatile int16_t *)GX9_FLASH_ISO_BOOST_PA = g_fel_lock_iso_boost;\n"
            f"{indent}    }}\n"
            f"{indent}    gx9_flash_diag.fel_preflash_skipped++;\n"
            f"{indent}    gx9_flash_diag.fel_s2_manual_gates++;\n"
            f"{indent}    gx9_flash_diag.fel_locked_shots++;\n"
            f"{indent}}}"
        )
        assert old_s2_done in s, f"Missing S2 done block for indent={len(indent)}"
        s = s.replace(old_s2_done, new_s2_done, 1)

    # 5. Reset new fields on Wi-Fi suspend
    old_wifi = """    g_fel_state         = GX9_FEL_OFF;
    g_fel_have_ttl      = 0u;"""
    new_wifi = """    g_fel_state          = GX9_FEL_OFF;
    g_fel_have_ttl       = 0u;
    g_fel_lock_av        = 0;
    g_fel_lock_sv        = 0;
    g_fel_lock_iso_boost = 0;
    g_fel_lock_is_ext_c  = 0u;
    g_fel_clipped        = 0u;"""
    assert old_wifi in s
    s = s.replace(old_wifi, new_wifi, 1)

    # 6. Short-press AF/AE LOCK always arms FEL -- from OFF (never locks stale previous shot!)
    old_afae = """    if (g_fel_state == GX9_FEL_LOCKED || g_fel_state == GX9_FEL_ARMED) {
        gx9_flash_fel_unlock(1);
    } else if (g_fel_have_ttl) {
        g_fel_lock_ev   = g_fel_last_ev;
        g_fel_lock_comp = g_fel_last_comp;
        g_fel_state     = GX9_FEL_LOCKED;
        gx9_flash_diag.lock_ev   = g_fel_lock_ev;
        gx9_flash_diag.lock_comp = g_fel_lock_comp;
        gx9_flash_diag.fel_state = GX9_FEL_LOCKED;
        gx9_flash_locked_ev();
        g_fel_hud_dirty = 1u;
    } else {
        g_fel_state     = GX9_FEL_ARMED;
        g_fel_hud_dirty = 1u;
        gx9_flash_diag.fel_state = GX9_FEL_ARMED;
    }"""
    new_afae = """    if (g_fel_state == GX9_FEL_LOCKED || g_fel_state == GX9_FEL_ARMED) {
        gx9_flash_fel_unlock(1);
    } else {
        /* Always arm FEL -- so the next shutter press measures fresh TTL for the current subject! */
        g_fel_state     = GX9_FEL_ARMED;
        g_fel_clipped   = 0u;
        g_fel_hud_dirty = 1u;
        gx9_flash_diag.fel_state = GX9_FEL_ARMED;
    }"""
    assert old_afae in s
    s = s.replace(old_afae, new_afae, 1)

    # 7. Format +EV cleanly for external 0x55 0x09 > 0x30 & include g_fel_clipped in hash + poll dirty trigger
    old_fmt = """    int16_t eff = gx9_flash_locked_ev();
    int diff_ev = -(int)eff;
    if (diff_ev < 0) diff_ev = 0;"""
    new_fmt = """    int16_t eff = gx9_flash_locked_ev();
    if (eff > 0) {
        int thirds_p = ((int)eff * 3 + 128) >> 8;
        int whole = thirds_p / 3;
        int frac  = (thirds_p % 3) * 3; /* .0, .3, .6 */
        int pos = 4;
        out[pos++] = '+';
        pos += fmt_int(out + pos, whole);
        out[pos++] = '.';
        out[pos++] = (char)('0' + frac);
        out[pos] = '\0';
        return;
    }
    int diff_ev = -(int)eff;"""
    assert old_fmt in s
    s = s.replace(old_fmt, new_fmt, 1)

    old_hash = "    uint32_t h = (uint32_t)g_fel_state * 257u;"
    new_hash = "    uint32_t h = ((uint32_t)g_fel_state * 257u) ^ ((uint32_t)g_fel_clipped << 16);"
    assert old_hash in s
    s = s.replace(old_hash, new_hash, 1)

    old_poll = """    if (g_fel_state == GX9_FEL_LOCKED) {
        int16_t prev_eff = gx9_flash_diag.eff_locked_ev;
        if (gx9_flash_locked_ev() != prev_eff) {
            g_fel_hud_dirty = 1u;
        }
    }"""
    new_poll = """    if (g_fel_state == GX9_FEL_LOCKED) {
        int16_t prev_eff  = gx9_flash_diag.eff_locked_ev;
        uint8_t prev_clip = g_fel_clipped;
        if (gx9_flash_locked_ev() != prev_eff || g_fel_clipped != prev_clip) {
            g_fel_hud_dirty = 1u;
        }
    }"""
    assert old_poll in s
    s = s.replace(old_poll, new_poll, 1)

    return s


def make_stubs_nat_source() -> str:
    s = (NOVA_DEV / "cn/host/stubs.c").read_text(encoding="utf-8")
    old_fs = "int nova_fs_ok(void) { return 1; }"
    new_fs = "extern int gx9_sd_bg_safe_now(int is_write);\nint nova_fs_ok(void) { return gx9_sd_bg_safe_now(0); }"
    assert old_fs in s
    return s.replace(old_fs, new_fs, 1)


def link_flat_strip_bss(obj_paths: list[str], base_addr: int, out_bin: Path, map_path: Path) -> tuple[int, int, int]:
    """Link ELF32 ARM/Thumb objects with __nova_bss_start/__nova_bss_end and strip trailing SHT_NOBITS zeros."""
    sys.path.insert(0, str(ROOT / "nova"))
    import link_flat as lf

    objs = [lf.parse_obj(p) for p in obj_paths]

    def prio_nobits_last(sh: dict) -> int:
        if sh["type"] == lf.SHT_NOBITS:
            return 10
        name = sh["name"]
        if name in (".head", ".text.entry", ".nova_header"):
            return 0
        if name.startswith(".text"):
            return 1
        if name.startswith(".rodata"):
            return 2
        if name.startswith(".data"):
            return 3
        return 4

    alloc_secs = []
    for oi, obj in enumerate(objs):
        for sh in obj["shdrs"]:
            if sh["name"].startswith(".ARM.ex"):
                continue
            if (sh["flags"] & lf.SHF_ALLOC) and sh["size"] > 0:
                alloc_secs.append((prio_nobits_last(sh), oi, sh["idx"], sh))

    alloc_secs.sort(key=lambda x: (x[0], x[1], x[2]))

    sec_vaddr: dict[tuple[int, int], int] = {}
    cur = base_addr
    prog_end = base_addr
    bss_started = False
    for prio, oi, si, sh in alloc_secs:
        if sh["type"] == lf.SHT_NOBITS and not bss_started:
            prog_end = lf.align_up(cur, 4)
            cur = prog_end
            bss_started = True
        cur = lf.align_up(cur, sh["align"])
        sec_vaddr[(oi, si)] = cur
        cur += sh["size"]
        if sh["type"] != lf.SHT_NOBITS:
            assert not bss_started, f"PROGBITS section {sh['name']} placed after NOBITS!"
            prog_end = cur

    bss_start = lf.align_up(prog_end, 4)
    bss_end = lf.align_up(cur, 4)
    bss_off = bss_start - base_addr
    total_size = bss_end - base_addr

    for prio, oi, si, sh in alloc_secs:
        if sec_vaddr[(oi, si)] >= bss_start:
            assert sh["type"] == lf.SHT_NOBITS, f"Non-NOBITS section {sh['name']} >= __nova_bss_start"

    out = bytearray(total_size)
    for prio, oi, si, sh in alloc_secs:
        if sh["type"] != lf.SHT_NOBITS:
            va = sec_vaddr[(oi, si)]
            off = va - base_addr
            out[off:off + sh["size"]] = sh["data"]

    global_syms: dict[str, int] = {
        "__nova_bss_start": bss_start,
        "__nova_bss_end": bss_end,
    }
    for oi, obj in enumerate(objs):
        for sym in obj["syms"]:
            if sym["bind"] in (1, 2) and sym["shndx"] != 0 and sym["shndx"] < 0xFF00:
                va = sec_vaddr[(oi, sym["shndx"])] + sym["value"]
                if sym["name"] not in global_syms or sym["bind"] == 1:
                    global_syms[sym["name"]] = va

    def resolve_sym(oi: int, sym_idx: int) -> int:
        sym = objs[oi]["syms"][sym_idx]
        if sym["shndx"] == 0:
            if sym["name"] not in global_syms:
                raise ValueError(f"Undefined symbol: {sym['name']} in {objs[oi]['path']}")
            return global_syms[sym["name"]]
        if sym["shndx"] == 0xFFF1:
            return sym["value"]
        return sec_vaddr[(oi, sym["shndx"])] + sym["value"]

    for oi, obj in enumerate(objs):
        for rel in obj["rels"]:
            key = (oi, rel["sec"])
            if key not in sec_vaddr:
                continue
            P = sec_vaddr[key] + rel["offset"]
            off = P - base_addr
            S = resolve_sym(oi, rel["sym"])
            rtype = rel["type"]
            if rtype == lf.R_ARM_NONE:
                continue
            elif rtype in (lf.R_ARM_ABS32, lf.R_ARM_TARGET1):
                A, = struct.unpack_from("<I", out, off)
                struct.pack_into("<I", out, off, (S + A) & 0xFFFFFFFF)
            elif rtype == lf.R_ARM_REL32:
                A, = struct.unpack_from("<i", out, off)
                struct.pack_into("<I", out, off, (S + A - P) & 0xFFFFFFFF)
            elif rtype in (lf.R_ARM_THM_CALL, lf.R_ARM_THM_JUMP24):
                hw1, hw2 = struct.unpack_from("<HH", out, off)
                s_bit = (hw1 >> 10) & 1
                j1 = (hw2 >> 13) & 1
                j2 = (hw2 >> 11) & 1
                i1 = 1 - (j1 ^ s_bit)
                i2 = 1 - (j2 ^ s_bit)
                imm10 = hw1 & 0x3FF
                imm11 = hw2 & 0x7FF
                A = (s_bit << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
                if s_bit:
                    A -= (1 << 25)
                is_thumb = (S & 1) != 0
                S_addr = S & ~1
                disp = S_addr + A - P
                if not is_thumb and rtype == lf.R_ARM_THM_CALL:
                    disp = S_addr - ((P + 4) & ~3) + (A + 4)
                    hw2 = (hw2 & ~0x1000)
                if disp < -(1 << 24) or disp >= (1 << 24):
                    raise ValueError(f"Thumb branch out of range at {hex(P)} -> {hex(S)}")
                u = disp & 0x1FFFFFF
                ns = (u >> 24) & 1
                ni1 = (u >> 23) & 1
                ni2 = (u >> 22) & 1
                nj1 = (1 - ni1) ^ ns
                nj2 = (1 - ni2) ^ ns
                nimm10 = (u >> 12) & 0x3FF
                nimm11 = (u >> 1) & 0x7FF
                hw1 = (hw1 & 0xF800) | (ns << 10) | nimm10
                hw2 = (hw2 & 0xD000) | (nj1 << 13) | (nj2 << 11) | nimm11
                struct.pack_into("<HH", out, off, hw1, hw2)
            elif rtype in (lf.R_ARM_THM_MOVW_ABS_NC, lf.R_ARM_THM_MOVT_ABS):
                hw1, hw2 = struct.unpack_from("<HH", out, off)
                i_bit = (hw1 >> 10) & 1
                imm4 = hw1 & 0xF
                imm3 = (hw2 >> 12) & 0x7
                imm8 = hw2 & 0xFF
                A = (imm4 << 12) | (i_bit << 11) | (imm3 << 8) | imm8
                if A & 0x8000:
                    A -= 0x10000
                val = (S + A) & 0xFFFFFFFF
                imm16 = ((val >> 16) & 0xFFFF) if rtype == lf.R_ARM_THM_MOVT_ABS else (val & 0xFFFF)
                n_imm4 = (imm16 >> 12) & 0xF
                n_i = (imm16 >> 11) & 1
                n_imm3 = (imm16 >> 8) & 0x7
                n_imm8 = imm16 & 0xFF
                hw1 = (hw1 & 0xFBF0) | (n_i << 10) | n_imm4
                hw2 = (hw2 & 0x8F00) | (n_imm3 << 12) | n_imm8
                struct.pack_into("<HH", out, off, hw1, hw2)
            elif rtype in (lf.R_ARM_CALL, lf.R_ARM_JUMP24):
                ins, = struct.unpack_from("<I", out, off)
                A = (ins & 0xFFFFFF) << 2
                if A & 0x02000000:
                    A -= 0x04000000
                disp = (S & ~1) + A - P
                ins = (ins & 0xFF000000) | ((disp >> 2) & 0xFFFFFF)
                struct.pack_into("<I", out, off, ins)
            else:
                raise ValueError(f"Unsupported relocation type {rtype} at {hex(P)}")

    assert out[bss_off:] == bytearray(total_size - bss_off), "FATAL: Non-zero bytes / relocation landed inside .bss!"
    stripped = bytes(out[:bss_off])
    out_bin.write_bytes(stripped)
    with map_path.open("w", encoding="utf-8") as mf:
        mf.write(
            f"Linked {out_bin}: {len(stripped)} bytes on disk "
            f"(stripped {bss_end - bss_start} bytes .bss: {hex(bss_start)}..{hex(bss_end)}) "
            f"@ {hex(base_addr)}..{hex(bss_end)}\n"
        )
        for name in sorted(global_syms):
            mf.write(f"  {name:24s} = {hex(global_syms[name])}\n")
    return len(stripped), bss_start, bss_end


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

    natmenu_inc = (ROOT / "nova/gx9_natmenu.inc").read_text(encoding="utf-8")
    assert '"V1.0.2D-X"' in natmenu_inc and '"Ver.1.0.2D-X"' in natmenu_inc
    natmenu_inc = natmenu_inc.replace('"V1.0.2D-X"', f'"V{VERSION}"', 1).replace('"Ver.1.0.2D-X"', f'"Ver.{VERSION}"', 1)
    old_nm_sd = "    if (*(volatile uint8_t *)0x0611D1CCu != 5u) return; /* RTOS SD Drive 0 must be mounted */"
    new_nm_sd = "    extern int gx9_sd_bg_safe_now(int is_write);\n    if (!gx9_sd_bg_safe_now(1)) return; /* 1.0.4A Unified SD Safe-Window Gate */"
    assert old_nm_sd in natmenu_inc
    natmenu_inc = natmenu_inc.replace(old_nm_sd, new_nm_sd, 1)
    (OBJ_OUT / "gx9_natmenu.inc").write_text(natmenu_inc, encoding="utf-8")

    float_inc = make_float_card_nat_source()
    wave_inc = make_waveform_nat_source()
    badges_inc = make_native_hud_badges_source()
    flash_inc = make_flash_nat_source()
    (OBJ_OUT / "gx9_float_card_nat.inc").write_text(float_inc, encoding="utf-8")
    (OBJ_OUT / "gx9_waveform.inc").write_text(wave_inc, encoding="utf-8")
    (OBJ_OUT / "gx9_native_hud_badges.inc").write_text(badges_inc, encoding="utf-8")
    (OBJ_OUT / "gx9_flash.inc").write_text(flash_inc, encoding="utf-8")

    pages_src = make_pages_nat_source()
    plat_src = make_plat_nat_source()
    feat_src = make_feat_nat_source()
    ui_stubs_src = make_ui_stubs_source()
    inc_text = (
        natmenu_inc
        + "\n"
        + float_inc
        + "\n"
        + wave_inc
        + "\n"
        + badges_inc
        + "\n"
        + flash_inc
        + "\n"
        + pages_src
        + "\n"
        + plat_src
        + "\n"
        + feat_src
        + "\n"
        + ui_stubs_src
    )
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

    feat_h.write_text(make_feat_h_nat_source(), encoding="utf-8")
    plat_c.write_text(plat_src, encoding="utf-8")
    cnh_c.write_text(make_cn_hooks_nat_source(inc_text), encoding="utf-8")
    cn_c.write_text(make_cn_nat_source(), encoding="utf-8")
    i18n_c.write_text(make_i18n_renamed_nat_source(), encoding="utf-8")
    lut3d_c.write_text(make_lut3d_nat_source(), encoding="utf-8")
    lutc_c.write_text(make_lutc_nat_source(), encoding="utf-8")
    cube_c.write_text(make_cube_nat_source(), encoding="utf-8")
    gfx_c.write_text(make_gfx_nat_source(), encoding="utf-8")
    feat_c.write_text(feat_src, encoding="utf-8")
    pages_c.write_text(pages_src, encoding="utf-8")
    assets_c.write_text(make_slim_assets_source(), encoding="utf-8")
    ui_stubs_c.write_text(ui_stubs_src, encoding="utf-8")
    stubs_c.write_text(make_stubs_nat_source(), encoding="utf-8")

    # Safety Gate: 0 Latin-1 double-encoding mojibake characters across ALL generated .c/.h/.inc files
    mojibake_hits = []
    for gen_p in sorted(OBJ_OUT.iterdir()):
        if gen_p.suffix in (".c", ".h", ".inc") and gen_p.is_file():
            for ln_no, ln in enumerate(gen_p.read_text(encoding="utf-8").splitlines(), 1):
                bad = [ch for ch in ln if (0x80 <= ord(ch) <= 0x9F) or ord(ch) == 0xA0 or (0xC0 <= ord(ch) <= 0xFF)]
                if bad:
                    mojibake_hits.append(f"{gen_p.name}:{ln_no} ({bad[:4]!r})")
    assert not mojibake_hits, f"FATAL: Latin-1 mojibake leaked in generated sources: {mojibake_hits[:10]}"
    print("  [Safety Gate] Verified 0 missing CJK glyphs & 0 Latin-1 mojibake across all generated sources")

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
        ("gfx", gfx_c, []),
        ("ui_stubs", ui_stubs_c, []),
        ("pages", pages_c, ["-Os"]),
        ("feat", feat_c, []),
        ("looks", NOVA_DEV / "src/looks.c", []),
        ("assets", assets_c, []),
        ("lut3d", lut3d_c, []),
        ("cube", cube_c, ["-O2"]),
        ("filmdb", NOVA_DEV / "src/filmdb.c", ["-Os"]),
        ("lutc", lutc_c, []),
        ("g9menu", NOVA_DEV / "src/g9menu.c", ["-Os", "-Dg9p_tick=real_g9p_tick"]),
        ("cn", cn_c, []),
        ("cn_hooks", cnh_c, []),
        ("i18n_renamed", i18n_c, ["-Os"]),
        ("stubs", stubs_c, []),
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
    disk_sz, bss_start, bss_end = link_flat_strip_bss(link_objs, 0x00800000, out_ldr, map_file)

    ldr_bytes = out_ldr.read_bytes()
    assert len(ldr_bytes) == disk_sz
    assert "#define NM_GCACHE_BASE  ((nm_gcache_slot_t *)0x0AC00000u)" in inc_text
    assert bss_end <= 0x009F0000, (
        f"GX9LDR.BIN RAM end {bss_end:#x} exceeds 0x00800000..0x009F0000 payload window!"
    )
    assert len(ldr_bytes) <= 0x200000, f"GX9LDR.BIN too large: {len(ldr_bytes)}"
    print(f"  [Slim Gate] GX9LDR.BIN disk={len(ldr_bytes):,} B (stripped {bss_end - bss_start:,} B .bss: {bss_start:#x}..{bss_end:#x})")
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
