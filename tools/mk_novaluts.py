#!/usr/bin/env python3
"""Build _build/gx9_nova/NOVALUTS.BIN covering every film look in nova-zh-cn/developer/src/looks.c.

Format matches nova-zh-cn/developer/gen/mkluts.py & src/feat.c:
  Header (8B): b'NLUT', u16 count, u16 rec_size (2212)
  Record (2212B): char name[20], u8 group, u8 flags, u8 pad[2], u8 table[2187], u8 pad[1]
  Table: 9x9x9 YCbCr (729 * {Y, Cb, Cr}, 0..63), index = (iy*9 + icb)*9 + icr
"""
import os
import re
import struct
import sys
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
NOVA_DEV = os.path.join(REPO, "nova-zh-cn", "developer")
sys.path.insert(0, os.path.join(NOVA_DEV, "tools"))
sys.path.insert(0, os.path.join(NOVA_DEV, "gen"))

import cube2gx3 as C


def parse_looks_lutnames(looks_c_path: str):
    txt = open(looks_c_path, "r", encoding="utf-8").read()
    # Match lines like: {"Name","desc",{42 bytes}, ..., lut_idx, grain, nvar, {v0..v3}, "lutname"}
    entries = []
    seen = set()
    for m in re.finditer(r'\{\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*\{[^}]+\}[^}]*\{[^}]+\}\s*,\s*"([^"]+)"\s*\}', txt):
        title, desc, lutname = m.group(1), m.group(2), m.group(3)
        key = lutname[:19]
        if key not in seen:
            seen.add(key)
            entries.append((key, title, desc))
    return entries


def make_ycc_lut(rgb_fn):
    Y, CB, CR = C.lattice_inputs()
    rgb = C.ycc_to_rgb(Y, CB, CR)
    rgbc = np.clip(rgb, 0.0, 255.0)
    out_rgb = rgb + (np.clip(rgb_fn(rgbc / 255.0), 0.0, 1.0) * 255.0 - rgbc)
    ycc = C.rgb_to_ycc(out_rgb)
    return np.clip(np.floor(ycc / 4.0 + 0.5), 0, 63).astype(np.uint8)


def s_curve(x, strength=0.18, lift=0.0, gamma=1.0):
    x = np.clip(x, 0.0, 1.0)
    if gamma != 1.0:
        x = np.power(x, gamma)
    if strength != 0.0:
        # Smooth cubic S-curve
        x = x + strength * (x * (1.0 - x) * (2.0 * x - 1.0) * 2.0)
    if lift != 0.0:
        x = lift + x * (1.0 - lift * 0.85)
    return np.clip(x, 0.0, 1.0)


def film_grade(rgb, *, sat=1.0, contrast=0.15, lift=0.0, gamma=1.0,
               r_gain=1.0, g_gain=1.0, b_gain=1.0,
               sh_tint=(0.0, 0.0, 0.0), hi_tint=(0.0, 0.0, 0.0),
               bw=None, cross=False, aero=False):
    x = s_curve(rgb, strength=contrast, lift=lift, gamma=gamma)
    if aero:
        # Kodak Aerochrome infrared false-color: green foliage -> vivid crimson/magenta
        r, g, b = x[..., 0], x[..., 1], x[..., 2]
        nr = np.clip(g * 1.15 + r * 0.35 - b * 0.2, 0, 1)
        ng = np.clip(r * 0.85 + b * 0.15, 0, 1)
        nb = np.clip(b * 0.90 + g * 0.10, 0, 1)
        return np.stack([nr, ng, nb], axis=-1)
    if bw is not None:
        wr, wg, wb = bw
        l = np.clip(wr * x[..., 0] + wg * x[..., 1] + wb * x[..., 2], 0.0, 1.0)
        l = s_curve(l, strength=contrast * 0.8, lift=lift)
        out = np.stack([l, l, l], axis=-1)
        if any(sh_tint) or any(hi_tint):
            sh = np.clip(1.0 - l * 1.8, 0.0, 1.0)[..., None]
            hi = np.clip((l - 0.45) * 1.8, 0.0, 1.0)[..., None]
            out = out + sh * np.array(sh_tint) + hi * np.array(hi_tint)
        return np.clip(out, 0.0, 1.0)

    # Color channel gains
    gains = np.array([r_gain, g_gain, b_gain])
    x = np.clip(x * gains, 0.0, 1.0)

    # Saturation
    l = (0.299 * x[..., 0] + 0.587 * x[..., 1] + 0.114 * x[..., 2])[..., None]
    x = np.clip(l + (x - l) * sat, 0.0, 1.0)

    # Split toning (shadows + highlights)
    sh = np.clip(1.0 - l * 2.0, 0.0, 1.0)
    hi = np.clip((l - 0.5) * 2.0, 0.0, 1.0)
    x = x + sh * np.array(sh_tint) + hi * np.array(hi_tint)

    if cross:
        # Cross-process: cyan/green shadows, warm magenta/yellow highlights
        x[..., 0] = s_curve(x[..., 0], 0.25, 0.02)
        x[..., 1] = s_curve(x[..., 1], 0.10, 0.03)
        x[..., 2] = np.clip(x[..., 2] * 0.92 + 0.04, 0, 1)

    return np.clip(x, 0.0, 1.0)


def profile_for_name(name: str):
    n = name.lower()
    if "aero" in n:
        return dict(aero=True, contrast=0.22)
    # B&W films
    if any(k in n for k in ["tri-x", "hp5", "fp4", "delta", "pan", "acros", "tmax", "t-max",
                            "neopan", "apx", "rollei", "fomapan", "bw", "b&w", "mono", "scala",
                            "sfx", "double-x", "5222", "orth", "ir ", "infrared"]):
        if "acros" in n:
            return dict(bw=(0.24, 0.62, 0.14), contrast=0.28, lift=0.01)
        if "tri-x" in n or "double-x" in n or "5222" in n:
            return dict(bw=(0.35, 0.52, 0.13), contrast=0.35, lift=0.03, sh_tint=(0.01, 0.01, 0.0))
        if "hp5" in n:
            return dict(bw=(0.30, 0.56, 0.14), contrast=0.16, lift=0.04)
        if "sepia" in n or "warm" in n:
            return dict(bw=(0.30, 0.55, 0.15), contrast=0.20, lift=0.02, hi_tint=(0.06, 0.03, -0.04))
        return dict(bw=(0.28, 0.58, 0.14), contrast=0.24, lift=0.02)
    # Iconic color profiles
    if "ektar" in n:
        return dict(sat=1.34, contrast=0.26, r_gain=1.06, g_gain=1.00, b_gain=0.96, sh_tint=(-0.02, 0.0, 0.03), hi_tint=(0.04, 0.01, -0.02))
    if "velvia" in n:
        return dict(sat=1.42, contrast=0.32, r_gain=1.05, g_gain=1.04, b_gain=1.02, sh_tint=(0.01, -0.02, 0.03))
    if "provia" in n:
        return dict(sat=1.16, contrast=0.20, r_gain=1.00, g_gain=1.01, b_gain=1.03, sh_tint=(-0.01, 0.0, 0.02))
    if "astia" in n or "sensia" in n:
        return dict(sat=1.08, contrast=0.12, lift=0.02, r_gain=1.02, g_gain=1.00, b_gain=0.99)
    if "portra" in n:
        vc = "vc" in n or "uc" in n or "800" in n
        return dict(sat=1.12 if vc else 0.94, contrast=0.16 if vc else 0.08, lift=0.03,
                    r_gain=1.04, g_gain=1.01, b_gain=0.95, hi_tint=(0.03, 0.015, -0.02), sh_tint=(0.01, 0.01, 0.0))
    if "gold" in n or "ultramax" in n or "max" in n:
        return dict(sat=1.18, contrast=0.20, lift=0.02, r_gain=1.07, g_gain=1.02, b_gain=0.91,
                    hi_tint=(0.05, 0.03, -0.04), sh_tint=(-0.01, 0.01, 0.02))
    if "elite" in n:
        return dict(sat=1.22, contrast=0.22, r_gain=1.04, g_gain=1.01, b_gain=0.95, hi_tint=(0.03, 0.02, -0.02))
    if "800t" in n or "500t" in n or "tungsten" in n:
        return dict(sat=1.14, contrast=0.24, lift=0.02, r_gain=0.95, g_gain=1.01, b_gain=1.12,
                    sh_tint=(-0.04, 0.02, 0.07), hi_tint=(0.05, 0.02, -0.03))
    if "50d" in n or "250d" in n or "vision" in n:
        return dict(sat=1.10, contrast=0.18, lift=0.02, r_gain=1.03, g_gain=1.01, b_gain=0.96,
                    sh_tint=(-0.02, 0.01, 0.02), hi_tint=(0.03, 0.02, -0.02))
    if "eterna" in n:
        return dict(sat=0.78, contrast=0.06, lift=0.04, r_gain=0.99, g_gain=1.01, b_gain=1.02,
                    sh_tint=(-0.02, 0.01, 0.02))
    if "cl. chrome" in n or "classic chrome" in n:
        return dict(sat=0.80, contrast=0.26, lift=0.02, r_gain=1.02, g_gain=0.99, b_gain=0.96,
                    sh_tint=(-0.02, 0.01, 0.02), hi_tint=(0.02, 0.01, -0.01))
    if "classic neg" in n:
        return dict(sat=0.92, contrast=0.30, lift=0.02, r_gain=1.05, g_gain=0.98, b_gain=0.94,
                    sh_tint=(-0.03, 0.02, 0.03), hi_tint=(0.04, 0.01, -0.03))
    if "kodachrome" in n:
        return dict(sat=1.14, contrast=0.30, r_gain=1.06, g_gain=1.00, b_gain=0.93,
                    sh_tint=(0.02, -0.01, -0.01), hi_tint=(0.04, 0.02, -0.03))
    if "superia" in n or "400h" in n or "160c" in n or "800z" in n or "reala" in n:
        return dict(sat=1.08, contrast=0.16, lift=0.03, r_gain=0.98, g_gain=1.04, b_gain=1.00,
                    sh_tint=(-0.02, 0.03, 0.01), hi_tint=(0.02, 0.01, -0.01))
    if "bleach" in n:
        return dict(sat=0.45, contrast=0.38, lift=0.01, r_gain=1.00, g_gain=1.00, b_gain=1.02)
    if "teal" in n:
        return dict(sat=1.18, contrast=0.22, sh_tint=(-0.05, 0.03, 0.06), hi_tint=(0.06, 0.02, -0.05))
    if "cross" in n or "lomo" in n or "polaroid" in n or "px-" in n or "fp-" in n:
        return dict(sat=1.12, contrast=0.20, lift=0.04, cross=True, sh_tint=(-0.02, 0.03, 0.02), hi_tint=(0.04, 0.01, -0.03))
    return dict(sat=1.10, contrast=0.18, lift=0.02, r_gain=1.02, g_gain=1.00, b_gain=0.98)


def main() -> int:
    out_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, "_build", "gx9_nova", "NOVALUTS.BIN")
    looks_c = os.path.join(NOVA_DEV, "src", "looks.c")
    entries = parse_looks_lutnames(looks_c)

    # Also add handy creative LUTs at the top of Live LUT menu
    extra = [
        ("Teal & Orange", "Teal & Orange", ""),
        ("Bleach Bypass", "Bleach Bypass", ""),
        ("Kodak Ektar 100", "Ektar 100", ""),
        ("Fuji Velvia 50", "Velvia 50", ""),
        ("Classic Chrome", "Classic Chrome", ""),
        ("CineStill 800T", "CineStill 800T", ""),
        ("Acros B&W", "Acros", ""),
    ]
    seen = {e[0] for e in entries}
    for e in extra:
        if e[0] not in seen:
            entries.append(e)
            seen.add(e[0])

    recs = []
    for name, title, desc in entries:
        kw = profile_for_name(name)
        tab = make_ycc_lut(lambda rgb, kw=kw: film_grade(rgb, **kw))
        grp = 9 if kw.get("bw") else (5 if any(k in name.lower() for k in ["velvia", "provia", "astia", "chrome", "e100", "slide"]) else 2)
        recs.append((name[:19], grp, tab))

    rec_size = 2212
    buf = bytearray()
    buf += struct.pack("<4sHH", b"NLUT", len(recs), rec_size)
    for name, grp, tab in recs:
        nb = name.encode("ascii", errors="replace")[:19].ljust(20, b"\x00")
        rec = bytearray(rec_size)
        rec[0:20] = nb
        rec[20] = grp
        rec[21] = 0
        rec[24:24 + 2187] = tab.tobytes()
        buf += rec

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    open(out_path, "wb").write(buf)
    print(f"Built {out_path}: {len(recs)} LUT records, {len(buf)} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
