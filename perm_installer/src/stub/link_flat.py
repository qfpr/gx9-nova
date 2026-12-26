#!/usr/bin/env python3
"""Minimal pure-Python ARM/Thumb ELF32 static linker -> flat binary.

Links one or more relocatable ELF32-ARM (.o) files compiled with:
    clang -target armv7-none-eabi -mcpu=cortex-a7 -mthumb -O2 -ffreestanding -nostdlib -c

Places the section containing the entry symbol (or .text.entry / .head) first at
base_addr, followed by .text*, .rodata*, .data*, and zero-initialized .bss*.
"""
import struct
import sys
from typing import Dict, List, Tuple

SHT_PROGBITS = 1
SHT_SYMTAB = 2
SHT_STRTAB = 3
SHT_NOBITS = 8
SHT_REL = 9
SHF_ALLOC = 2

R_ARM_NONE = 0
R_ARM_ABS32 = 2
R_ARM_REL32 = 3
R_ARM_THM_CALL = 10
R_ARM_CALL = 28
R_ARM_JUMP24 = 29
R_ARM_THM_JUMP24 = 30
R_ARM_TARGET1 = 38
R_ARM_THM_MOVW_ABS_NC = 47
R_ARM_THM_MOVT_ABS = 48
R_ARM_THM_JUMP19 = 51
R_ARM_PREL31 = 42


def align_up(v: int, a: int) -> int:
    if a <= 1:
        return v
    return (v + a - 1) & ~(a - 1)


def read_cstr(blob: bytes, off: int) -> str:
    end = blob.find(b"\x00", off)
    if end < 0:
        end = len(blob)
    return blob[off:end].decode("utf-8", errors="replace")


def parse_obj(path: str):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise ValueError(f"{path}: not ELF32 little-endian")
    e_shoff, = struct.unpack_from("<I", data, 32)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 46)

    shdrs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        fields = struct.unpack_from("<IIIIIIIIII", data, off)
        shdrs.append({
            "idx": i,
            "name_off": fields[0],
            "type": fields[1],
            "flags": fields[2],
            "addr": fields[3],
            "offset": fields[4],
            "size": fields[5],
            "link": fields[6],
            "info": fields[7],
            "align": max(1, fields[8]),
            "entsize": fields[9],
        })

    shstr_sh = shdrs[e_shstrndx]
    shstr = data[shstr_sh["offset"]:shstr_sh["offset"] + shstr_sh["size"]]
    for sh in shdrs:
        sh["name"] = read_cstr(shstr, sh["name_off"])
        if sh["type"] == SHT_NOBITS:
            sh["data"] = b"\x00" * sh["size"]
        else:
            sh["data"] = data[sh["offset"]:sh["offset"] + sh["size"]]

    syms = []
    sym_sh = next((s for s in shdrs if s["type"] == SHT_SYMTAB), None)
    if sym_sh:
        str_sh = shdrs[sym_sh["link"]]
        strtab = str_sh["data"]
        n = sym_sh["size"] // 16
        for i in range(n):
            st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from(
                "<IIIBBH", sym_sh["data"], i * 16
            )
            syms.append({
                "idx": i,
                "name": read_cstr(strtab, st_name),
                "value": st_value,
                "size": st_size,
                "bind": st_info >> 4,
                "type": st_info & 0xF,
                "shndx": st_shndx,
            })

    rels = []
    for sh in shdrs:
        if sh["type"] == SHT_REL:
            target_sec = sh["info"]
            n = sh["size"] // 8
            for i in range(n):
                r_offset, r_info = struct.unpack_from("<II", sh["data"], i * 8)
                rels.append({
                    "sec": target_sec,
                    "offset": r_offset,
                    "sym": r_info >> 8,
                    "type": r_info & 0xFF,
                })

    return {"path": path, "shdrs": shdrs, "syms": syms, "rels": rels}


def sec_priority(name: str) -> int:
    if name in (".head", ".text.entry", ".nova_header"):
        return 0
    if name.startswith(".text"):
        return 1
    if name.startswith(".rodata"):
        return 2
    if name.startswith(".data"):
        return 3
    if name.startswith(".bss"):
        return 4
    return 5


def link_flat(obj_paths: List[str], base_addr: int, out_bin: str) -> None:
    objs = [parse_obj(p) for p in obj_paths]

    # Collect allocatable sections (skip ARM unwind metadata)
    alloc_secs = []
    for oi, obj in enumerate(objs):
        for sh in obj["shdrs"]:
            if sh["name"].startswith(".ARM.ex"):
                continue
            if (sh["flags"] & SHF_ALLOC) and sh["size"] > 0:
                alloc_secs.append((sec_priority(sh["name"]), oi, sh["idx"], sh))

    alloc_secs.sort(key=lambda x: (x[0], x[1], x[2]))

    sec_vaddr: Dict[Tuple[int, int], int] = {}
    cur = base_addr
    prog_end = base_addr
    for prio, oi, si, sh in alloc_secs:
        cur = align_up(cur, sh["align"])
        sec_vaddr[(oi, si)] = cur
        cur += sh["size"]
        if sh["type"] != SHT_NOBITS:
            prog_end = cur

    total_size = align_up(cur - base_addr, 4)
    # Emit full image including zeroed BSS so loader can simply memcpy/read entire flat binary
    out = bytearray(total_size)
    for prio, oi, si, sh in alloc_secs:
        if sh["type"] != SHT_NOBITS:
            va = sec_vaddr[(oi, si)]
            off = va - base_addr
            out[off:off + sh["size"]] = sh["data"]

    # Build global symbol table
    global_syms: Dict[str, int] = {}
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
        if sym["shndx"] == 0xFFF1:  # SHN_ABS
            return sym["value"]
        return sec_vaddr[(oi, sym["shndx"])] + sym["value"]

    # Apply relocations
    for oi, obj in enumerate(objs):
        for rel in obj["rels"]:
            key = (oi, rel["sec"])
            if key not in sec_vaddr:
                continue
            P = sec_vaddr[key] + rel["offset"]
            off = P - base_addr
            S = resolve_sym(oi, rel["sym"])
            rtype = rel["type"]

            if rtype == R_ARM_NONE:
                continue
            elif rtype in (R_ARM_ABS32, R_ARM_TARGET1):
                A, = struct.unpack_from("<I", out, off)
                struct.pack_into("<I", out, off, (S + A) & 0xFFFFFFFF)
            elif rtype == R_ARM_REL32:
                A, = struct.unpack_from("<i", out, off)
                struct.pack_into("<I", out, off, (S + A - P) & 0xFFFFFFFF)
            elif rtype in (R_ARM_THM_CALL, R_ARM_THM_JUMP24):
                hw1, hw2 = struct.unpack_from("<HH", out, off)
                # Decode existing Thumb2 branch addend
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
                # S has bit 0 = 1 for Thumb target
                is_thumb = (S & 1) != 0
                S_addr = S & ~1
                disp = S_addr + A - P
                if not is_thumb and rtype == R_ARM_THM_CALL:
                    # Convert BL -> BLX (align P+4 down to 4)
                    disp = S_addr - ((P + 4) & ~3) + (A + 4)
                    hw2 = (hw2 & ~0x1000)  # clear bit 12 for BLX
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
            elif rtype in (R_ARM_THM_MOVW_ABS_NC, R_ARM_THM_MOVT_ABS):
                hw1, hw2 = struct.unpack_from("<HH", out, off)
                i_bit = (hw1 >> 10) & 1
                imm4 = hw1 & 0xF
                imm3 = (hw2 >> 12) & 0x7
                imm8 = hw2 & 0xFF
                A = (imm4 << 12) | (i_bit << 11) | (imm3 << 8) | imm8
                if A & 0x8000:
                    A -= 0x10000
                val = (S + A) & 0xFFFFFFFF
                if rtype == R_ARM_THM_MOVT_ABS:
                    imm16 = (val >> 16) & 0xFFFF
                else:
                    imm16 = val & 0xFFFF
                n_imm4 = (imm16 >> 12) & 0xF
                n_i = (imm16 >> 11) & 1
                n_imm3 = (imm16 >> 8) & 0x7
                n_imm8 = imm16 & 0xFF
                hw1 = (hw1 & 0xFBF0) | (n_i << 10) | n_imm4
                hw2 = (hw2 & 0x8F00) | (n_imm3 << 12) | n_imm8
                struct.pack_into("<HH", out, off, hw1, hw2)
            elif rtype in (R_ARM_CALL, R_ARM_JUMP24):
                ins, = struct.unpack_from("<I", out, off)
                A = (ins & 0xFFFFFF) << 2
                if A & 0x02000000:
                    A -= 0x04000000
                disp = (S & ~1) + A - P
                ins = (ins & 0xFF000000) | ((disp >> 2) & 0xFFFFFF)
                struct.pack_into("<I", out, off, ins)
            else:
                raise ValueError(f"Unsupported relocation type {rtype} at {hex(P)}")

    open(out_bin, "wb").write(out)
    print(f"Linked {out_bin}: {len(out)} bytes @ {hex(base_addr)}..{hex(base_addr + len(out))}")
    for name in sorted(global_syms):
        print(f"  {name:24s} = {hex(global_syms[name])}")


if __name__ == "__main__":
    if len(sys.argv) < 4:
        print("Usage: link_flat.py <base_addr> <out.bin> <in1.o> [in2.o ...]")
        sys.exit(1)
    link_flat(sys.argv[3:], int(sys.argv[1], 0), sys.argv[2])
