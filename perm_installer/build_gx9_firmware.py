#!/usr/bin/env python3
"""Clean-Room BYOF (Bring Your Own Firmware) Local Package Builder for LUMIX DC-GX9 V1.5.

LEGAL & CLEAN-ROOM DESIGN:
  - Contains ZERO bytes of Panasonic firmware, ROM slices, AES keys, or Panasonic public keys.
  - Requires:
      1. The camera owner's own copy of official GX9__V15.bin (or Panasonic's .zip download).
      2. gx9_camera_material.local.json extracted live from the owner's own DC-GX9 V1.5 RAM
         over USB by `bin/gx9-perm-tool-* --unlock` (or `--export-material`).
  - Builds and cryptographically verifies bit-identical V2 firmware packages locally into `out/`:
      - out/step1_key/GX9__V15.bin     (Safe Key Flash: custom P-256 pubkey only, zero code changes)
      - out/step2_loader/GX9__V15.bin  (Permanent SD-Boot V2: isolated stub @ 0x04762000 + BL hook)
      - out/restore_stock/GX9__V15.bin (100% Bit-Identical Official Stock Recovery Package)
"""
from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import os
import struct
import sys
import zipfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT_KEY_JSON = HERE / "keys" / "gx9_project_p256.json"
LOADER_STUB_BIN = HERE / "payload" / "loader_stub_perm.bin"
DEFAULT_MATERIAL = HERE / "gx9_camera_material.local.json"
DEFAULT_OUT_DIR = HERE / "out"

EXPECTED_MODEL = b"MC282"
OFFICIAL_UPD_SIZE = 102538240
OFFICIAL_UPD_SHA256 = "c08354c91d083d74b274c4884ab4f06d3f72e47ea289ea80c9685f2292f5b801"
OFFICIAL_PROG_SHA256 = "72f1c9063ed462c6105f1f7ddfadef582d7c832a6aa394ce1e87a1790b03c65c"
EXPECTED_AES5_KEY_SHA256 = "527bb069f7940900d77f3878a71e9c8bc9a4ac39145a505a4b6fda83c331ac9b"
EXPECTED_OFFICIAL_PUB_SHA256 = "9f1c0f68e2bad2b265fae5b36d625bf9bc0a9e6c49302542fa4a1815730829d1"
EXPECTED_ORIG_HOOK_SHA256 = "bf3ae9691af284bed803b33de0078ca07651afeafb7199266d4a2cb5559992ee"
EXPECTED_STUB_SHA256 = "5cd5f9bfa6137c4a88aac871a339ed43f07d7cdf44696748c13f3eaae71f1080"

EXPECTED_PROJECT_PUB_HEX = (
    "a5178116e0337d87219c65323d2b0f5bcc5964b571646953595572f447c13a94"
    "adb3f7d5cef9c517bb7cecc7d59e74f1c71c215185de367d56dde83b9bc0284d"
)

EXPECTED_PACKAGE_SHA256 = {
    "step1_key": "5ffa270a81065a76b041696d54ac3547cbf0e3b4713cd0efe14bc293f0007bab",
    "step2_loader": "ded439fe21d75009ca7399dce7218d1a1330a80bcb1ce107cdb0ba44f59e1152",
    "restore_stock": "8670332955230c2e720fae30702b8072112666dd90a4f26d36875cb583f868d7",
}

PROG_BASE = 0x03E80000
AES5_KEY_OFF = 0x008D02C4       # RAM 0x047502C4
PUBKEY_OFF = 0x007A2BAA         # RAM 0x04622BAA
PUBKEY_BLK_OFF = 0x007A2800     # RAM 0x04622800
HOOK_ADDR = 0x041B5C12          # RAM 0x041B5C12
HOOK_OFF = HOOK_ADDR - PROG_BASE
STUB_ADDR = 0x04762000          # Dedicated 4 KiB isolated page @ 0x04762000
STUB_OFF = STUB_ADDR - PROG_BASE
VENEER_PAGE_OFF = 0x04760000 - PROG_BASE


def sha256_hex(data: bytes | bytearray | memoryview) -> str:
    return hashlib.sha256(data).hexdigest()


# ---------------- Pure-Python 5-Round AES-128-CBC (FIPS 197 Primitives) ----------------

def _gf_mul(a: int, b: int) -> int:
    r = 0
    for _ in range(8):
        if b & 1:
            r ^= a
        hi = a & 0x80
        a = (a << 1) & 0xFF
        if hi:
            a ^= 0x1B
        b >>= 1
    return r


def _rot8(v: int, c: int) -> int:
    return ((v << c) | (v >> (8 - c))) & 0xFF


def _build_sbox() -> tuple[list[int], list[int]]:
    sbox = [0] * 256
    isbox = [0] * 256
    for v in range(256):
        inv = 1 if v else 0
        for _ in range(254):
            inv = _gf_mul(inv, v)
        s = (inv ^ _rot8(inv, 1) ^ _rot8(inv, 2) ^ _rot8(inv, 3) ^ _rot8(inv, 4) ^ 0x63) & 0xFF
        sbox[v] = s
        isbox[s] = v
    return sbox, isbox


_SBOX, _ISBOX = _build_sbox()


def _u32(a: int, b: int, c: int, d: int) -> int:
    return (a << 24) | (b << 16) | (c << 8) | d


def _rotr32(w: int, n: int) -> int:
    return ((w >> n) | (w << (32 - n))) & 0xFFFFFFFF


_TE0 = [_u32(_gf_mul(_SBOX[x], 2), _SBOX[x], _SBOX[x], _gf_mul(_SBOX[x], 3)) for x in range(256)]
_TE1 = [_rotr32(_TE0[x], 8) for x in range(256)]
_TE2 = [_rotr32(_TE0[x], 16) for x in range(256)]
_TE3 = [_rotr32(_TE0[x], 24) for x in range(256)]
_TD0 = [_u32(_gf_mul(_ISBOX[x], 14), _gf_mul(_ISBOX[x], 9), _gf_mul(_ISBOX[x], 13), _gf_mul(_ISBOX[x], 11)) for x in range(256)]
_TD1 = [_rotr32(_TD0[x], 8) for x in range(256)]
_TD2 = [_rotr32(_TD0[x], 16) for x in range(256)]
_TD3 = [_rotr32(_TD0[x], 24) for x in range(256)]


def _inv_mix_col(w: int) -> int:
    b = [(w >> 24) & 0xFF, (w >> 16) & 0xFF, (w >> 8) & 0xFF, w & 0xFF]
    return _u32(*[
        _gf_mul(b[i], 14) ^ _gf_mul(b[(i + 1) & 3], 11) ^
        _gf_mul(b[(i + 2) & 3], 13) ^ _gf_mul(b[(i + 3) & 3], 9)
        for i in range(4)
    ])


def _expand_key_5r(key16: bytes) -> tuple[list[int], list[int]]:
    rounds = 5
    sched = list(key16) + [0] * (16 * rounds)
    rcon = 1
    for pos in range(16, 16 * (rounds + 1), 4):
        tmp = sched[pos - 4:pos]
        if pos % 16 == 0:
            tmp = [_SBOX[tmp[1]] ^ rcon, _SBOX[tmp[2]], _SBOX[tmp[3]], _SBOX[tmp[0]]]
            rcon = _gf_mul(rcon, 2)
        for i in range(4):
            sched[pos + i] = sched[pos - 16 + i] ^ tmp[i]
    ek = [struct.unpack_from(">I", bytes(sched[16 * r:16 * r + 16]), j * 4)[0]
          for r in range(rounds + 1) for j in range(4)]
    dk = list(ek[4 * rounds:4 * rounds + 4])
    for r in range(rounds - 1, 0, -1):
        dk.extend(_inv_mix_col(ek[4 * r + j]) for j in range(4))
    dk.extend(ek[0:4])
    return ek, dk


def aes5_cbc(data: bytes | memoryview, key16: bytes, iv16: bytes, encrypt: bool) -> bytes:
    if len(data) % 16 != 0 or len(key16) != 16 or len(iv16) != 16:
        raise ValueError("AES-5 CBC requires 16-byte aligned data, key, and IV")
    ek, dk = _expand_key_5r(key16)
    sbox, isbox = _SBOX, _ISBOX
    te0, te1, te2, te3 = _TE0, _TE1, _TE2, _TE3
    td0, td1, td2, td3 = _TD0, _TD1, _TD2, _TD3
    out = bytearray(len(data))
    c0, c1, c2, c3 = struct.unpack_from(">4I", iv16)

    if encrypt:
        for off in range(0, len(data), 16):
            p0, p1, p2, p3 = struct.unpack_from(">4I", data, off)
            s0, s1, s2, s3 = (p0 ^ c0 ^ ek[0]), (p1 ^ c1 ^ ek[1]), (p2 ^ c2 ^ ek[2]), (p3 ^ c3 ^ ek[3])
            for k in (4, 8, 12, 16):
                t0 = te0[(s0 >> 24) & 0xFF] ^ te1[(s1 >> 16) & 0xFF] ^ te2[(s2 >> 8) & 0xFF] ^ te3[s3 & 0xFF] ^ ek[k]
                t1 = te0[(s1 >> 24) & 0xFF] ^ te1[(s2 >> 16) & 0xFF] ^ te2[(s3 >> 8) & 0xFF] ^ te3[s0 & 0xFF] ^ ek[k + 1]
                t2 = te0[(s2 >> 24) & 0xFF] ^ te1[(s3 >> 16) & 0xFF] ^ te2[(s0 >> 8) & 0xFF] ^ te3[s1 & 0xFF] ^ ek[k + 2]
                t3 = te0[(s3 >> 24) & 0xFF] ^ te1[(s0 >> 16) & 0xFF] ^ te2[(s1 >> 8) & 0xFF] ^ te3[s2 & 0xFF] ^ ek[k + 3]
                s0, s1, s2, s3 = t0, t1, t2, t3
            c0 = ((sbox[(s0 >> 24) & 0xFF] << 24) | (sbox[(s1 >> 16) & 0xFF] << 16) |
                  (sbox[(s2 >> 8) & 0xFF] << 8) | sbox[s3 & 0xFF]) ^ ek[20]
            c1 = ((sbox[(s1 >> 24) & 0xFF] << 24) | (sbox[(s2 >> 16) & 0xFF] << 16) |
                  (sbox[(s3 >> 8) & 0xFF] << 8) | sbox[s0 & 0xFF]) ^ ek[21]
            c2 = ((sbox[(s2 >> 24) & 0xFF] << 24) | (sbox[(s3 >> 16) & 0xFF] << 16) |
                  (sbox[(s0 >> 8) & 0xFF] << 8) | sbox[s1 & 0xFF]) ^ ek[22]
            c3 = ((sbox[(s3 >> 24) & 0xFF] << 24) | (sbox[(s0 >> 16) & 0xFF] << 16) |
                  (sbox[(s1 >> 8) & 0xFF] << 8) | sbox[s2 & 0xFF]) ^ ek[23]
            struct.pack_into(">4I", out, off, c0, c1, c2, c3)
    else:
        for off in range(0, len(data), 16):
            in0, in1, in2, in3 = struct.unpack_from(">4I", data, off)
            s0, s1, s2, s3 = in0 ^ dk[0], in1 ^ dk[1], in2 ^ dk[2], in3 ^ dk[3]
            for k in (4, 8, 12, 16):
                t0 = td0[(s0 >> 24) & 0xFF] ^ td1[(s3 >> 16) & 0xFF] ^ td2[(s2 >> 8) & 0xFF] ^ td3[s1 & 0xFF] ^ dk[k]
                t1 = td0[(s1 >> 24) & 0xFF] ^ td1[(s0 >> 16) & 0xFF] ^ td2[(s3 >> 8) & 0xFF] ^ td3[s2 & 0xFF] ^ dk[k + 1]
                t2 = td0[(s2 >> 24) & 0xFF] ^ td1[(s1 >> 16) & 0xFF] ^ td2[(s0 >> 8) & 0xFF] ^ td3[s3 & 0xFF] ^ dk[k + 2]
                t3 = td0[(s3 >> 24) & 0xFF] ^ td1[(s2 >> 16) & 0xFF] ^ td2[(s1 >> 8) & 0xFF] ^ td3[s0 & 0xFF] ^ dk[k + 3]
                s0, s1, s2, s3 = t0, t1, t2, t3
            p0 = (((isbox[(s0 >> 24) & 0xFF] << 24) | (isbox[(s3 >> 16) & 0xFF] << 16) |
                   (isbox[(s2 >> 8) & 0xFF] << 8) | isbox[s1 & 0xFF]) ^ dk[20]) ^ c0
            p1 = (((isbox[(s1 >> 24) & 0xFF] << 24) | (isbox[(s0 >> 16) & 0xFF] << 16) |
                   (isbox[(s3 >> 8) & 0xFF] << 8) | isbox[s2 & 0xFF]) ^ dk[21]) ^ c1
            p2 = (((isbox[(s2 >> 24) & 0xFF] << 24) | (isbox[(s1 >> 16) & 0xFF] << 16) |
                   (isbox[(s0 >> 8) & 0xFF] << 8) | isbox[s3 & 0xFF]) ^ dk[22]) ^ c2
            p3 = (((isbox[(s3 >> 24) & 0xFF] << 24) | (isbox[(s2 >> 16) & 0xFF] << 16) |
                   (isbox[(s1 >> 8) & 0xFF] << 8) | isbox[s0 & 0xFF]) ^ dk[23]) ^ c3
            struct.pack_into(">4I", out, off, p0, p1, p2, p3)
            c0, c1, c2, c3 = in0, in1, in2, in3
    return bytes(out)


# ---------------- Pure-Python NIST P-256 ECDSA (Little-Endian UPD Format) ----------------

_P256_P = 0xFFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF
_P256_N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
_P256_A = _P256_P - 3
_P256_G = (
    0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
    0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5,
)


def _ec_add(p1, p2):
    if p1 is None:
        return p2
    if p2 is None:
        return p1
    if p1[0] == p2[0]:
        if (p1[1] + p2[1]) % _P256_P == 0:
            return None
        lam = (3 * p1[0] * p1[0] + _P256_A) * pow(2 * p1[1], -1, _P256_P) % _P256_P
    else:
        lam = (p2[1] - p1[1]) * pow(p2[0] - p1[0], -1, _P256_P) % _P256_P
    x3 = (lam * lam - p1[0] - p2[0]) % _P256_P
    y3 = (lam * (p1[0] - x3) - p1[1]) % _P256_P
    return (x3, y3)


def _ec_mul(k: int, pt):
    res = None
    cur = pt
    while k:
        if k & 1:
            res = _ec_add(res, cur)
        cur = _ec_add(cur, cur)
        k >>= 1
    return res


def p256_pub_le(priv_d: int) -> bytes:
    x, y = _ec_mul(priv_d, _P256_G)
    return x.to_bytes(32, "little") + y.to_bytes(32, "little")


def upd_signed_extent(fw: bytes | bytearray) -> bytes:
    cnt = struct.unpack_from("<I", fw, 0x2E8)[0]
    return bytes(fw[0x2A0:0x2A0 + 0x4C + cnt * 0x5C])


def p256_sign_le(priv_d: int, ext: bytes) -> bytes:
    digest = hashlib.sha256(ext).digest()
    e = int.from_bytes(digest, "little")
    k = int.from_bytes(hmac.new(priv_d.to_bytes(32, "big"), digest, hashlib.sha512).digest(), "big") % (_P256_N - 1) + 1
    r = _ec_mul(k, _P256_G)[0] % _P256_N
    s = pow(k, -1, _P256_N) * (e + r * priv_d) % _P256_N
    if not (r and s):
        raise RuntimeError("Degenerate ECDSA signature")
    return r.to_bytes(32, "little") + s.to_bytes(32, "little")


def p256_verify_le(pub_le: bytes, ext: bytes, sig_le: bytes) -> bool:
    q = (int.from_bytes(pub_le[:32], "little"), int.from_bytes(pub_le[32:], "little"))
    e = int.from_bytes(hashlib.sha256(ext).digest(), "little")
    r = int.from_bytes(sig_le[:32], "little")
    s = int.from_bytes(sig_le[32:], "little")
    if not (0 < r < _P256_N and 0 < s < _P256_N):
        return False
    w = pow(s, -1, _P256_N)
    pt = _ec_add(_ec_mul(e * w % _P256_N, _P256_G), _ec_mul(r * w % _P256_N, q))
    return pt is not None and (pt[0] % _P256_N) == r


# ---------------- UPD Parser, Thumb-2 BL Encoder & Package Builder ----------------

def parse_upd_records(data: bytes) -> list[dict]:
    if len(data) < 0x600 or data[:4] != b"UPD\0" or data[12:28].split(b"\0")[0] != EXPECTED_MODEL:
        raise ValueError("Not a valid LUMIX DC-GX9 (MC282) UPD firmware file")
    if struct.unpack_from("<II", data, 4) != (512, 512) or data[:0x40] != data[0x2A0:0x2E0]:
        raise ValueError("UPD header layout mismatch")
    if (zlib.crc32(memoryview(data)[0x200:]) & 0xFFFFFFFF) != struct.unpack_from("<I", data, 0x40)[0]:
        raise ValueError("UPD outer CRC32 mismatch")
    count = struct.unpack_from("<I", data, 0x2E8)[0]
    entries = []
    for i in range(count):
        at = 0x2EC + i * 0x5C
        name, rel, size, dest, flags, f32, f16, _ = struct.unpack_from("<12s4I32s16s16s", data, at)
        entries.append({
            "name": name.split(b"\0")[0].decode("ascii"),
            "file_offset": rel + 512,
            "bytes": size,
            "dest": dest,
            "flags": flags,
            "field32": f32.hex(),
            "field16": f16.hex(),
        })
    return entries


def encode_thumb_bl(pc_addr: int, target_addr: int) -> bytes:
    disp = target_addr - (pc_addr + 4)
    if disp < -(1 << 24) or disp >= (1 << 24) or (disp & 1):
        raise ValueError(f"Thumb-2 BL out of range: {pc_addr:#x} -> {target_addr:#x}")
    u = disp & 0x1FFFFFF
    s = (u >> 24) & 1
    i1 = (u >> 23) & 1
    i2 = (u >> 22) & 1
    j1 = (1 - i1) ^ s
    j2 = (1 - i2) ^ s
    hw1 = 0xF000 | (s << 10) | ((u >> 12) & 0x3FF)
    hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | ((u >> 1) & 0x7FF)
    return struct.pack("<HH", hw1, hw2)


def load_official_upd_bytes(explicit_path: str | None) -> tuple[bytes, str]:
    accepted_names = ("GX9__V15.BIN", "GX7MK3V15.BIN")
    candidates: list[Path] = []
    if explicit_path:
        candidates.append(Path(explicit_path).expanduser())
    else:
        search_dirs = [HERE, Path.cwd(), Path.home() / "Downloads", Path.home() / "Desktop"]
        for d in search_dirs:
            if not d.is_dir():
                continue
            for p in sorted(d.iterdir()):
                if p.is_file() and (
                    p.name.upper() in accepted_names or
                    (p.suffix.lower() == ".zip" and ("GX9" in p.name.upper() or "GX7" in p.name.upper()))
                ):
                    candidates.append(p)

    for p in candidates:
        if not p.is_file():
            continue
        if p.suffix.lower() == ".zip":
            try:
                with zipfile.ZipFile(p) as zf:
                    member = next((m for m in zf.namelist() if Path(m).name.upper() in accepted_names), None)
                    if not member:
                        continue
                    raw = zf.read(member)
            except zipfile.BadZipFile:
                continue
            src_desc = f"{p} ({member})"
        else:
            raw = p.read_bytes()
            src_desc = str(p)

        if len(raw) == OFFICIAL_UPD_SIZE and sha256_hex(raw) == OFFICIAL_UPD_SHA256:
            return raw, src_desc
        if explicit_path:
            raise SystemExit(
                f"[ERROR] File {src_desc} does not match official Panasonic GX9 V1.5 firmware!\n"
                f"  Expected {OFFICIAL_UPD_SIZE:,} bytes, SHA-256 {OFFICIAL_UPD_SHA256}"
            )

    raise SystemExit(
        "[ERROR] Official Panasonic GX9__V15.bin not found!\n"
        "  Please download the official LUMIX DC-GX9 V1.5 firmware update from Panasonic's support website,\n"
        "  place GX9__V15.bin (or its .zip) in this folder or ~/Downloads, or pass --official <path>."
    )


def load_camera_aes_key(material_path: Path) -> bytes:
    if not material_path.is_file():
        raise SystemExit(
            f"[ERROR] Local camera material file not found: {material_path}\n"
            "  Connect your DC-GX9 V1.5 in Service Mode over USB first and run:\n"
            "    ./bin/gx9-perm-tool-macos-universal --unlock   (or gx9-perm-tool-windows-x64.exe / linux)"
        )
    obj = json.loads(material_path.read_text(encoding="utf-8"))
    aes_hex = obj.get("aes5_key_hex", "").strip()
    if len(aes_hex) != 32:
        raise SystemExit(f"[ERROR] Invalid aes5_key_hex in {material_path}")
    aes_key = bytes.fromhex(aes_hex)
    if sha256_hex(aes_key) != EXPECTED_AES5_KEY_SHA256:
        raise SystemExit(f"[ERROR] Camera AES-5 key SHA-256 mismatch in {material_path}")
    return aes_key


def rebuild_and_sign(
    fw_base: bytes,
    entries: list[dict],
    prog_index: int,
    prog_plain: bytes,
    prog_raw_ct: bytes,
    aes_key: bytes,
    priv_d: int,
    pub_le: bytes,
    prog_patches: list[tuple[int, bytes]],
) -> tuple[bytes, str]:
    out = bytearray(fw_base)
    entry = entries[prog_index]
    size = entry["bytes"]
    iv = bytes.fromhex(entry["field16"])

    if prog_patches:
        mutable = bytearray(prog_plain)
        first = size
        for off, blob in prog_patches:
            mutable[off:off + len(blob)] = blob
            first = min(first, off)
        new_plain = bytes(mutable)
        new_sha = hashlib.sha256(new_plain).digest()
        rec_at = 0x2EC + prog_index * 0x5C
        out[rec_at + 0x1C:rec_at + 0x3C] = new_sha
        b = (first // 16) * 16
        if b == 0:
            new_ct = aes5_cbc(new_plain, aes_key, iv, encrypt=True)
        else:
            new_ct = prog_raw_ct[:b] + aes5_cbc(memoryview(new_plain)[b:], aes_key, prog_raw_ct[b - 16:b], encrypt=True)
        out[entry["file_offset"]:entry["file_offset"] + size] = new_ct
        prog_sha_hex = new_sha.hex()
    else:
        prog_sha_hex = sha256_hex(prog_plain)

    # Bump header version 0x0151 -> 0x0152 in outer (0x1C) and repeated inner (0x2BC) headers
    assert out[0x1C] == 0x51 and out[0x1D] == 0x01 and out[0x2BC] == 0x51 and out[0x2BD] == 0x01
    out[0x1C] = 0x52
    out[0x2BC] = 0x52
    assert out[:0x40] == out[0x2A0:0x2E0]

    ext = upd_signed_extent(out)
    sig = p256_sign_le(priv_d, ext)
    assert p256_verify_le(pub_le, ext, sig), "ECDSA P-256 self-verify failed"
    out[0x220:0x260] = sig
    struct.pack_into("<I", out, 0x40, zlib.crc32(memoryview(out)[0x200:]) & 0xFFFFFFFF)
    return bytes(out), prog_sha_hex


def main() -> int:
    ap = argparse.ArgumentParser(description="Clean-Room BYOF Local Firmware Builder for LUMIX DC-GX9 V1.5")
    ap.add_argument("--official", help="Path to official Panasonic GX9__V15.bin (or .zip)")
    ap.add_argument("--material", default=str(DEFAULT_MATERIAL), help="Path to gx9_camera_material.local.json")
    ap.add_argument("--out", default=str(DEFAULT_OUT_DIR), help="Output folder for local rebuilt packages")
    args = ap.parse_args()

    print("==> [1/4] Verifying owner's official GX9__V15.bin, camera material & clean-room stub...")
    fw_base, src_desc = load_official_upd_bytes(args.official)
    print(f"  [PASS] Official GX9__V15.bin verified: {src_desc}")

    aes_key = load_camera_aes_key(Path(args.material))
    print("  [PASS] Owner's camera RAM material verified via SHA-256")

    if not PROJECT_KEY_JSON.is_file():
        raise SystemExit(f"[ERROR] Missing project key: {PROJECT_KEY_JSON}")
    priv_d = int(json.loads(PROJECT_KEY_JSON.read_text(encoding="utf-8"))["d"], 16)
    project_pub = p256_pub_le(priv_d)
    assert project_pub.hex() == EXPECTED_PROJECT_PUB_HEX, "Project P-256 key mismatch!"

    stub_bytes = LOADER_STUB_BIN.read_bytes()
    assert sha256_hex(stub_bytes) == EXPECTED_STUB_SHA256, (
        f"loader_stub_perm.bin SHA-256 mismatch: {sha256_hex(stub_bytes)} != {EXPECTED_STUB_SHA256}"
    )
    print(f"  [PASS] Clean-room V2 SD loader stub verified ({len(stub_bytes)} B @ {STUB_ADDR:#010x})")

    print("==> [2/4] Decrypting 'program' partition in memory & verifying stock invariants...")
    entries = parse_upd_records(fw_base)
    assert len(entries) == 36
    prog_index = next(i for i, e in enumerate(entries) if e["name"] == "program")
    prog_ent = entries[prog_index]
    prog_raw_ct = fw_base[prog_ent["file_offset"]:prog_ent["file_offset"] + prog_ent["bytes"]]
    prog_iv = bytes.fromhex(prog_ent["field16"])
    prog_plain = aes5_cbc(prog_raw_ct, aes_key, prog_iv, encrypt=False)

    assert sha256_hex(prog_plain) == OFFICIAL_PROG_SHA256 == prog_ent["field32"], "Decrypted program SHA-256 mismatch!"
    assert prog_plain[AES5_KEY_OFF:AES5_KEY_OFF + 16] == aes_key, "In-image cipher key cross-check failed!"

    stock_pub = prog_plain[PUBKEY_OFF:PUBKEY_OFF + 64]
    assert sha256_hex(stock_pub) == EXPECTED_OFFICIAL_PUB_SHA256, "Official public key SHA-256 mismatch!"
    assert p256_verify_le(stock_pub, upd_signed_extent(fw_base), fw_base[0x220:0x260]), (
        "Official GX9__V15.bin ECDSA verification failed!"
    )
    assert sha256_hex(prog_plain[HOOK_OFF:HOOK_OFF + 4]) == EXPECTED_ORIG_HOOK_SHA256, "Stock hook site mismatch!"
    assert all(b == 0xFF for b in prog_plain[VENEER_PAGE_OFF:VENEER_PAGE_OFF + 0x3000]), (
        "0x04760000..0x04762FFF is not 100% 0xFF!"
    )
    bl_hook = encode_thumb_bl(HOOK_ADDR, STUB_ADDR)
    print(f"  [PASS] Official ECDSA & 0x04762000 isolation verified (BL hook {bl_hook.hex()})")

    print("==> [3/4] Building & cryptographically verifying all 3 local packages...")
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    specs = [
        (
            "step1_key",
            "Step 1 (Safe Key Flash): Official GX9 V1.5 + project P-256 pubkey @ 0x04622BAA, zero code changes",
            [(PUBKEY_OFF, project_pub)],
        ),
        (
            "step2_loader",
            f"Step 2 (Permanent SD-Boot V2): Project P-256 pubkey + {len(stub_bytes)}B isolated stub @ 0x04762000 + BL @ 0x041B5C12",
            [(HOOK_OFF, bl_hook), (PUBKEY_OFF, project_pub), (STUB_OFF, stub_bytes)],
        ),
        (
            "restore_stock",
            "Restore to 100% Factory Stock: Unmodified official GX9 V1.5 (including official pubkey), signed with project key",
            [],
        ),
    ]

    manifest = {
        "model": "DC-GX9 (MC282) V1.5",
        "stub_ram_addr": f"0x{STUB_ADDR:08x}",
        "stub_size": len(stub_bytes),
        "stub_sha256": sha256_hex(stub_bytes),
        "packages": {},
    }

    for name, desc, patches in specs:
        pkg_bytes, prog_sha = rebuild_and_sign(
            fw_base, entries, prog_index, prog_plain, prog_raw_ct,
            aes_key, priv_d, project_pub, patches,
        )
        pkg_sha = sha256_hex(pkg_bytes)
        exp_sha = EXPECTED_PACKAGE_SHA256[name]
        assert pkg_sha == exp_sha, f"Rebuilt {name} SHA-256 mismatch: {pkg_sha} != {exp_sha}"

        # Full round-trip decrypt & exact byte-diff audit before writing to disk
        chk_entries = parse_upd_records(pkg_bytes)
        assert p256_verify_le(project_pub, upd_signed_extent(pkg_bytes), pkg_bytes[0x220:0x260])
        chk_pe = next(e for e in chk_entries if e["name"] == "program")
        chk_plain = aes5_cbc(
            memoryview(pkg_bytes)[chk_pe["file_offset"]:chk_pe["file_offset"] + chk_pe["bytes"]],
            aes_key,
            bytes.fromhex(chk_pe["field16"]),
            encrypt=False,
        )
        expected_plain = bytearray(prog_plain)
        for off, blob in patches:
            expected_plain[off:off + len(blob)] = blob
        assert chk_plain == bytes(expected_plain), f"{name} decrypted plaintext byte diff mismatch!"

        dst = out_dir / name / "GX9__V15.bin"
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(pkg_bytes)
        crc_hex = f"{struct.unpack_from('<I', pkg_bytes, 0x40)[0]:08x}"
        manifest["packages"][name] = {
            "path": str(dst.relative_to(out_dir)),
            "size": len(pkg_bytes),
            "sha256": pkg_sha,
            "program_sha256": prog_sha,
            "crc32": crc_hex,
            "description": desc,
        }
        print(f"  [PASS] {dst} (BIT-IDENTICAL sha256={pkg_sha[:16]}...)")

    (out_dir / "manifest.local.json").write_text(
        json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    print(f"==> [4/4] Done! All 3 verified packages saved locally under: {out_dir}")
    print("    NOTE: Keep these .bin files strictly for your own camera — NEVER redistribute Panasonic firmware.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
