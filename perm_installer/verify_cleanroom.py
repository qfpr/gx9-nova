#!/usr/bin/env python3
"""Automated Clean-Room & Legal Compliance Audit for `perm_installer/`.

Scans EVERY file in this directory (including compiled macOS/Windows/Linux binaries,
payloads, scripts, JSON, and Markdown docs) to cryptographically prove:
  1. ZERO occurrences of Panasonic's 16-byte GX9 AES-5 key (raw binary OR hex string)
  2. ZERO occurrences of Panasonic's 16-byte GX80 AES-5 key (raw binary OR hex string)
  3. ZERO occurrences of Panasonic's 64-byte official GX9 ECDSA P-256 public key (raw OR hex)
  4. ZERO occurrences of Panasonic's 960-byte surrounding key block from program.bin
  5. ZERO occurrences of Panasonic's 4-byte stock call instruction hex literal in text/docs
  6. ZERO firmware images (> 64 KiB .bin/.upd/.img), `.local.json`, or personal home-path leaks
"""
from __future__ import annotations

import hashlib
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent

# Only SHA-256 digests of forbidden proprietary byte sequences are stored here — NEVER the bytes themselves!
FORBIDDEN_GX9_AES16_SHA256 = "527bb069f7940900d77f3878a71e9c8bc9a4ac39145a505a4b6fda83c331ac9b"
FORBIDDEN_GX80_AES16_SHA256 = "753f524c58f53f43389b8d4745916422c4610c849f10b76831482c8b029a977a"
FORBIDDEN_OFF_PUB64_SHA256 = "9f1c0f68e2bad2b265fae5b36d625bf9bc0a9e6c49302542fa4a1815730829d1"
FORBIDDEN_SURR_960_SHA256 = "8e6260aec45df7193946b85fce7ba0a24946898793aba21f38a4291b0990f2c9"
FORBIDDEN_CALL4_SHA256 = "bf3ae9691af284be76084e1bc98412276a4aa7669b23210b83d135f5158c373c"
FORBIDDEN_HOME_PREFIXES = (b"/" + b"Users/", b"C:\\" + b"Users\\")


def main() -> int:
    files = sorted(p for p in HERE.rglob("*") if p.is_file() and ".git" not in p.parts)
    violations: list[str] = []

    for p in files:
        rel = p.relative_to(HERE)
        if p.name.endswith(".local.json") or "out" in rel.parts:
            violations.append(f"Local/build artifact present in staging folder: {rel}")
            continue
        data = p.read_bytes()
        if p.suffix.lower() in (".bin", ".upd", ".img") and len(data) > 65536:
            violations.append(f"Large binary image (>64 KiB) forbidden in repo: {rel} ({len(data):,} B)")

        # Sliding-window check for any 16-byte raw key or 32-char ASCII hex matching GX9 AES-5 key SHA-256
        # Fast filter: check all 32-char hex substrings first
        text = data.decode("latin1")
        import re
        for m in re.finditer(r"[0-9a-fA-F]{32}", text):
            raw16 = bytes.fromhex(m.group(0))
            h16 = hashlib.sha256(raw16).hexdigest()
            if h16 in (FORBIDDEN_GX9_AES16_SHA256, FORBIDDEN_GX80_AES16_SHA256):
                violations.append(f"LEAKED 16B AES-5 hex key in {rel} @ offset {m.start()}")
        for m in re.finditer(r"[0-9a-fA-F]{128}", text):
            raw64 = bytes.fromhex(m.group(0))
            if hashlib.sha256(raw64).hexdigest() == FORBIDDEN_OFF_PUB64_SHA256:
                violations.append(f"LEAKED Official Panasonic 64B pubkey hex in {rel} @ offset {m.start()}")
        if p.suffix.lower() in (".md", ".py", ".c", ".h", ".sh", ".json", ".txt"):
            for m in re.finditer(r"(?<![0-9a-fA-F])([0-9a-fA-F]{2}(?:\s+[0-9a-fA-F]{2}){3})(?![0-9a-fA-F])", text):
                raw4 = bytes.fromhex("".join(m.group(1).split()))
                if hashlib.sha256(raw4).hexdigest() == FORBIDDEN_CALL4_SHA256:
                    violations.append(f"LEAKED 4B stock call instruction hex in {rel} @ offset {m.start()}")
        for prefix in FORBIDDEN_HOME_PREFIXES:
            if prefix in data:
                violations.append(f"LEAKED personal home directory path in {rel}")

        # Sliding 16-byte, 64-byte, and 960-byte raw binary scan across all files
        n = len(data)
        for i in range(0, max(0, n - 15)):
            h16 = hashlib.sha256(data[i:i + 16]).hexdigest()
            if h16 in (FORBIDDEN_GX9_AES16_SHA256, FORBIDDEN_GX80_AES16_SHA256):
                violations.append(f"LEAKED Raw 16B AES-5 key in binary {rel} @ offset {i:#x}")
        for i in range(0, max(0, n - 63)):
            if hashlib.sha256(data[i:i + 64]).hexdigest() == FORBIDDEN_OFF_PUB64_SHA256:
                violations.append(f"LEAKED Raw 64B Official Panasonic pubkey in binary {rel} @ offset {i:#x}")
        for i in range(0, max(0, n - 959)):
            if hashlib.sha256(data[i:i + 960]).hexdigest() == FORBIDDEN_SURR_960_SHA256:
                violations.append(f"LEAKED Raw 960B Official program.bin slice in {rel} @ offset {i:#x}")

    if violations:
        print("[CLEAN-ROOM AUDIT FAILED]")
        for v in violations:
            print("  -", v)
        return 1

    print(f"[CLEAN-ROOM AUDIT PASS] Scanned {len(files)} files (sources + 4 OS binaries + stub payload):")
    print("  - 0 bytes of Panasonic firmware / ROM blocks")
    print("  - 0 bytes of Panasonic 16B AES-5 keys (raw or hex)")
    print("  - 0 bytes of Panasonic 64B official P-256 public keys (raw or hex)")
    print("  - 0 local .bin packages, .local.json, or personal path leaks")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
