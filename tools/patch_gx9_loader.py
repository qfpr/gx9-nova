#!/usr/bin/env python3
"""Patch a COPY of GX9 V1.5 program.bin and gx9_flash_full.bin with the tiny NOVA SD-loader stub.

NEVER modifies stock _build/gx9_full/program.bin or _build/gx9_flash_full.bin.
"""
import os
import shutil
import struct
import sys

PROG_BASE = 0x03E80000
HOOK_ADDR = 0x041B5C12     # original: f7ff fe48 (bl 0x041B58A6)
STUB_ADDR = 0x04760000     # inside unused 0xFF tail padding of program.bin
ORIG_INSN = bytes.fromhex("fff748fe")  # little-endian halfwords: f7ff fe48

NAND_PAGE_DATA = 2048
NAND_PAGE_TOTAL = 2112
PROG_FLASH_OFFSET = 0x80000


def encode_thumb_bl(pc_addr: int, target_addr: int) -> bytes:
    disp = target_addr - (pc_addr + 4)
    if disp < -(1 << 24) or disp >= (1 << 24) or (disp & 1):
        raise ValueError(f"BL out of range: {hex(pc_addr)} -> {hex(target_addr)}")
    u = disp & 0x1FFFFFF
    s = (u >> 24) & 1
    i1 = (u >> 23) & 1
    i2 = (u >> 22) & 1
    j1 = (1 - i1) ^ s
    j2 = (1 - i2) ^ s
    imm10 = (u >> 12) & 0x3FF
    imm11 = (u >> 1) & 0x7FF
    hw1 = 0xF000 | (s << 10) | imm10
    hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | imm11
    return struct.pack("<HH", hw1, hw2)


def patch_nand_bytes(flash_path: str, prog_off: int, payload: bytes) -> None:
    with open(flash_path, "r+b") as f:
        pos = 0
        while pos < len(payload):
            cur = prog_off + pos
            page_idx = (PROG_FLASH_OFFSET // NAND_PAGE_DATA) + (cur // NAND_PAGE_DATA)
            in_page = cur % NAND_PAGE_DATA
            take = min(len(payload) - pos, NAND_PAGE_DATA - in_page)
            f.seek(page_idx * NAND_PAGE_TOTAL + in_page)
            f.write(payload[pos:pos + take])
            pos += take


def main() -> int:
    if len(sys.argv) != 6:
        print("Usage: patch_gx9_loader.py <stub.bin> <in_program.bin> <in_flash.bin> <out_program.bin> <out_flash.bin>")
        return 1

    stub_path, in_prog, in_flash, out_prog, out_flash = sys.argv[1:6]
    stub = open(stub_path, "rb").read()
    if len(stub) > 0xE000:
        raise ValueError(f"Stub too large: {len(stub)} bytes")

    prog = bytearray(open(in_prog, "rb").read())
    hook_off = HOOK_ADDR - PROG_BASE
    stub_off = STUB_ADDR - PROG_BASE

    if bytes(prog[hook_off:hook_off + 4]) != ORIG_INSN:
        raise ValueError(
            f"Unexpected bytes at {hex(HOOK_ADDR)}: {prog[hook_off:hook_off+4].hex()} "
            f"(expected {ORIG_INSN.hex()})"
        )

    bl_bytes = encode_thumb_bl(HOOK_ADDR, STUB_ADDR)
    prog[hook_off:hook_off + 4] = bl_bytes
    prog[stub_off:stub_off + len(stub)] = stub

    os.makedirs(os.path.dirname(out_prog) or ".", exist_ok=True)
    open(out_prog, "wb").write(prog)
    print(f"Wrote patched program: {out_prog} (hook @ {hex(HOOK_ADDR)} -> {hex(STUB_ADDR)}, stub={len(stub)}B)")

    os.makedirs(os.path.dirname(out_flash) or ".", exist_ok=True)
    if not os.path.exists(out_flash) or os.path.getsize(out_flash) != os.path.getsize(in_flash):
        shutil.copyfile(in_flash, out_flash)
    else:
        # Ensure we start from clean stock pages at hook & stub
        stock = open(in_prog, "rb").read()
        patch_nand_bytes(out_flash, stub_off, stock[stub_off:stub_off + 0x4000])
    patch_nand_bytes(out_flash, hook_off, bl_bytes)
    patch_nand_bytes(out_flash, stub_off, stub)
    print(f"Wrote patched NAND flash: {out_flash}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
