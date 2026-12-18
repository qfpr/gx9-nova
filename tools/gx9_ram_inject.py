#!/usr/bin/env python3
"""Pure-RAM tear-free NOVA injector for real LUMIX DC-GX9 V1.5 (04da:2370).

Uses the 0-Hz cold touchscreen entry (0x03F6D3E8) so USB 16-bit writes NEVER
race against the 100-Hz key-scan loop. When you unplug USB and tap the screen
once, cold_boot.bin (0x04760E00) restores 0x03F6D3E8, atomically installs the
0x041B5C12 key-scan hook with full Cortex-A7 D/I-cache maintenance, and
loader_stub.bin (0x04760000) loads A:\\GX9LDR.BIN from SD card.

NEVER writes, erases, or saves to NAND Flash. Powering off restores 100% stock.

Usage:
    DYLD_LIBRARY_PATH=/opt/homebrew/lib python3 nova/gx9_ram_inject.py --check
    DYLD_LIBRARY_PATH=/opt/homebrew/lib python3 nova/gx9_ram_inject.py --inject
    DYLD_LIBRARY_PATH=/opt/homebrew/lib python3 nova/gx9_ram_inject.py --status
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "nova-zh-cn" / "installer" / "project"))

from gx80_usb_probe import LibUSB, check_reply, read_packet  # noqa: E402
from gx80_policy_probe import write_word  # noqa: E402

SERVICE = 0x80000000
COLD_HOOK_ADDR = 0x03F6D3E8                 # 0-Hz when untouched: bl 0x0427FEAA
COLD_ORIG_INSN = bytes.fromhex("12f35ffd")
KEY_HOOK_ADDR  = 0x041B5C12                 # 100-Hz key scan: bl 0x041B58A6
KEY_ORIG_INSN  = bytes.fromhex("fff748fe")
STUB_ADDR      = 0x04760000
COLD_BOOT_ADDR = 0x04760E00
STUB_BIN       = ROOT / "_build" / "gx9_nova" / "loader_stub.bin"
COLD_BOOT_BIN  = ROOT / "_build" / "gx9_nova" / "cold_boot.bin"
OG_USB_BIN     = ROOT / "_build" / "gx9_nova" / "og_usb_patch.bin"
OG_USB_MODE_ADDR = 0x047609F0
OG_USB_ADDR      = 0x04760A00

OG_PATCH_SITES = [
    (0x04445F30, bytes.fromhex("08000000"), bytes.fromhex("06000000")),
    (0x04445F3C, bytes.fromhex("20000000"), bytes.fromhex("24000000")),
    (0x04445F40, bytes.fromhex("21000000"), bytes.fromhex("25000000")),
    (0x041AE94E, bytes.fromhex("2d27"),     bytes.fromhex("3327")),
    (0x041AE952, bytes.fromhex("0b27"),     bytes.fromhex("1127")),
    (0x041AEC4C, bytes.fromhex("3428"),     bytes.fromhex("3328")),
    (0x041AEC52, bytes.fromhex("1328"),     bytes.fromhex("1128")),
    (0x04030662, bytes.fromhex("0220"),     bytes.fromhex("0020")),
    (0x0402F70C, bytes.fromhex("80b3"),     bytes.fromhex("00bf")),
]


def encode_thumb_bl(pc_addr: int, target_addr: int) -> bytes:
    disp = target_addr - (pc_addr + 4)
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


def ram_read(usb, addr: int, n: int) -> bytes:
    out = b""
    a = (SERVICE + addr) & ~0x3FF
    while a < SERVICE + addr + n:
        out += check_reply(usb.exchange(read_packet(a), 1, 1030, 0.05))
        a += 1024
    off = (SERVICE + addr) & 0x3FF
    return out[off:off + n]


def ram_write_bytes(usb, addr: int, data: bytes) -> None:
    if (addr & 1) or (len(data) & 1):
        raise ValueError("address and length must be even")
    for i in range(0, len(data), 2):
        val = struct.unpack_from("<H", data, i)[0]
        write_word(usb, SERVICE + addr + i, val)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--check", action="store_true", help="Read-only check of GX9 V1.5 RAM")
    g.add_argument("--inject", action="store_true", help="Tear-free pure-RAM inject")
    g.add_argument("--status", action="store_true", help="Read NOVA live mailboxes & hook counters")
    g.add_argument("--scan-ram", action="store_true", help="Read-only scan of 0x08000000..0x0FFFFFFF usage")
    g.add_argument("--probe-og", action="store_true", help="Read-only dump of live Open Gate / ISP / Video registers")
    g.add_argument("--live-og-on", action="store_true", help="Arm CPU-cached Open Gate 30p patch over USB (tap screen to apply)")
    g.add_argument("--live-og-off", action="store_true", help="Arm CPU-cached Open Gate 30p restore over USB (tap screen to restore)")
    args = ap.parse_args()

    stub = STUB_BIN.read_bytes()
    if len(stub) & 1:
        stub += b"\x00"
    cold = COLD_BOOT_BIN.read_bytes()
    if len(cold) & 1:
        cold += b"\x00"
    cold_bl = encode_thumb_bl(COLD_HOOK_ADDR, COLD_BOOT_ADDR)

    usb = LibUSB()
    usb.open(0x04DA, 0x2370)
    try:
        if args.scan_ram:
            scr = struct.unpack("<I", ram_read(usb, 0x05EC0B4C, 4))[0]
            osd = struct.unpack("<I", ram_read(usb, 0x05F8D89C, 4))[0]
            print(f"screen(0x05EC0B4C)=0x{scr:08x}  osd(0x05F8D89C)=0x{osd:08x}")
            for mb in range(0x080, 0x100, 2):
                addr = mb << 20
                b = ram_read(usb, addr, 16)
                nz = any(x != 0 for x in b)
                w0, w1 = struct.unpack("<2I", b[:8])
                tag = f"USED ({w0:08x} {w1:08x})" if nz else "FREE (0)"
                print(f"  0x{addr:08x}: {tag}")
            return 0

        if args.status:
            io = struct.unpack("<20I", ram_read(usb, 0x11518000, 80))
            exc = struct.unpack("<4I", ram_read(usb, 0x047601F0, 16))
            print(f"NTCH magic=0x{io[0]:08x} nova_osd_pa=0x{io[5]:08x} nova_hud_pa=0x{io[6]:08x}")
            print(f"AVIO hook: calls={io[10]} last_fb=0x{io[11]:08x} plane={io[12]}")
            print(f"ISP  hook: calls={io[13]} last_img=0x{io[14]:08x} types=0x{io[15]:x}")
            print(f"TP   hook: total={io[16]} intercepted={io[17]} last=0x{io[18]:08x}")
            print(f"GX9EXC   : 0x{exc[3]:08x}")
            return 0

        if args.probe_og:
            scr = struct.unpack("<I", ram_read(usb, 0x05EC0B4C, 4))[0]
            res_mode, mov_act = struct.unpack("<2I", ram_read(usb, 0x062DE094 + 0xA34, 8))
            res_h9e4 = struct.unpack("<H", ram_read(usb, 0x062DE094 + 0x9E4, 2))[0]
            c84 = ram_read(usb, 0x06352C84, 0x160)
            asp_0a = struct.unpack_from("<H", c84, 0x0A)[0]
            lv_190 = struct.unpack("<H", ram_read(usb, 0x0634FCB8 + 0x190, 2))[0]
            lv_68c = struct.unpack("<H", ram_read(usb, 0x0634FCB8 + 0x68C, 2))[0]
            e08 = ram_read(usb, 0x06352E08, 0x1C0)
            still_asp = struct.unpack_from("<H", e08, 0x12)[0]
            minfo = struct.unpack("<4H3I", ram_read(usb, 0x062ED980, 20))
            ctx = ram_read(usb, 0x061AF574, 0x2F0)
            cap_w, cap_h = struct.unpack_from("<2I", ctx, 0x44)
            ctx_asp = struct.unpack_from("<I", ctx, 0x114)[0]
            mkey = struct.unpack_from("<I", ctx, 0x16C)[0]
            crop_idx = struct.unpack_from("<I", ctx, 0x1AC)[0]
            ctx_rmode = struct.unpack_from("<I", ctx, 0x2E0)[0]
            cam_insn = ram_read(usb, 0x041AE952, 2)
            cam_tag = "ACTIVE (0x11)" if cam_insn == b"\x11\x27" else "STOCK (0x0b)" if cam_insn == b"\x0b\x27" else cam_insn.hex()
            ana_insn = ram_read(usb, 0x041AEC52, 2)
            ana_tag = "ACTIVE (0x11)" if ana_insn == b"\x11\x28" else "STOCK (0x13)" if ana_insn == b"\x13\x28" else ana_insn.hex()
            assert_w = struct.unpack("<2I", ram_read(usb, 0x06294290, 8))
            assert_h = struct.unpack("<4H", ram_read(usb, 0x05ECCB1C, 8))
            io = struct.unpack("<20I", ram_read(usb, 0x11518000, 80))
            print(f"screen=0x{scr:08x}  ISP_resizer_mode(+0xa34)={res_mode} (2=FHD,3=3840x2160,5=3328x2496)  act={mov_act}  h9e4=0x{res_h9e4:04x}")
            print(f"aspect: c84[+0x0a]=0x{asp_0a:04x}  lv[+0x190]=0x{lv_190:04x}  lv[+0x68c]=0x{lv_68c:04x}  still[+0x12]=0x{still_asp:04x}")
            print(f"c84 flags: +108={c84[0x108]} +131={c84[0x131]} +148(4KP)={c84[0x148]} +149={c84[0x149]} +14e={c84[0x14E]} +15c(rec)={c84[0x15C]}")
            print(f"e08 settings: +82={e08[0x82]} +12c={e08[0x12C]} +155..158={list(e08[0x155:0x159])} +1b2={e08[0x1B2]}")
            print(f"movie_info(0x062ED980): aspect={minfo[0]}:{minfo[1]}  wh={minfo[2]}x{minfo[3]}  state={minfo[6]}")
            print(f"0x061AF574: cap_in={cap_w}x{cap_h}  aspect=0x{ctx_asp:03x}  movie_key=0x{mkey:02x}  crop_idx={crop_idx}  ctx_resizer={ctx_rmode}")
            print(f"Open Gate 30p (Approach A): cam_id={cam_tag}  anamorphic_isp={ana_tag}")
            print(f"Assert log: 0x06294290=[0x{assert_w[0]:08x}, 0x{assert_w[1]:08x}]  0x05ECCB1C={[hex(x) for x in assert_h]}")
            print(f"NOVA mbox: magic=0x{io[0]:08x} avio_fb=0x{io[11]:08x} isp_calls={io[13]} last_img=0x{io[14]:08x}")
            img = io[14]
            if 0x08000000 <= img <= 0x1F000000:
                for row in (100, 1000, 2100, 2200, 2400, 2480):
                    sample = ram_read(usb, img + row * 4096 + 1600, 16)
                    print(f"  Y[row={row:4d}, x=1600]: {sample.hex()}")
            return 0

        if args.live_og_on or args.live_og_off:
            want_on = bool(args.live_og_on)
            rec_a = ram_read(usb, 0x061381B6, 1)[0]
            rec_b = ram_read(usb, 0x05EC984A, 1)[0]
            rec_flag = ram_read(usb, 0x06352C84 + 0x15C, 1)[0]
            if rec_a != 0 or rec_b != 0 or rec_flag != 0:
                print(f"REFUSING: camera is currently recording (0x061381B6={rec_a}, 0x05EC984A={rec_b}, rec={rec_flag}). Stop recording first!", file=sys.stderr)
                return 2
            cold_cur = ram_read(usb, COLD_HOOK_ADDR, 4)
            if cold_cur != COLD_ORIG_INSN:
                print(f"REFUSING: 0x{COLD_HOOK_ADDR:08x} is {cold_cur.hex()} (expected stock {COLD_ORIG_INSN.hex()}).", file=sys.stderr)
                return 2
            for addr, orig, val in OG_PATCH_SITES:
                cur = ram_read(usb, addr, len(orig))
                if cur not in (orig, val):
                    print(f"REFUSING: unexpected bytes at 0x{addr:08x}: {cur.hex()} (expected {orig.hex()} or {val.hex()})", file=sys.stderr)
                    return 2
            og_bin = OG_USB_BIN.read_bytes()
            if len(og_bin) & 1:
                og_bin += b"\x00"
            if len(og_bin) > (COLD_BOOT_ADDR - OG_USB_ADDR):
                print(f"REFUSING: og_usb_patch.bin too large ({len(og_bin)}B)", file=sys.stderr)
                return 2
            mode_bytes = struct.pack("<I", 1 if want_on else 0)
            og_bl = encode_thumb_bl(COLD_HOOK_ADDR, OG_USB_ADDR)
            ram_write_bytes(usb, OG_USB_MODE_ADDR, mode_bytes)
            ram_write_bytes(usb, OG_USB_ADDR, og_bin)
            assert ram_read(usb, OG_USB_ADDR, len(og_bin)) == og_bin, "og_usb_patch readback mismatch!"
            ram_write_bytes(usb, COLD_HOOK_ADDR, og_bl)
            assert ram_read(usb, COLD_HOOK_ADDR, 4) == og_bl, "cold hook readback mismatch!"
            action = "ENABLE Open Gate 30p (3328x2496)" if want_on else "RESTORE stock 4K 30p"
            print(f"SUCCESS! Armed CPU-cache-synced {action}.")
            print(">>> 请在相机屏幕上轻点一下，再拨动模式转盘一次（如 A->P->A）即可立即生效！")
            return 0

        key_cur  = ram_read(usb, KEY_HOOK_ADDR, 4)
        cold_cur = ram_read(usb, COLD_HOOK_ADDR, 4)
        stub_cur = ram_read(usb, STUB_ADDR, len(stub))
        cbt_cur  = ram_read(usb, COLD_BOOT_ADDR, len(cold))

        print(f"0x{KEY_HOOK_ADDR:08x} (key ) : {'ORIG' if key_cur == KEY_ORIG_INSN else key_cur.hex()}")
        print(f"0x{COLD_HOOK_ADDR:08x} (cold) : {'ORIG' if cold_cur == COLD_ORIG_INSN else 'ARMED' if cold_cur == cold_bl else cold_cur.hex()}")
        print(f"0x{STUB_ADDR:08x} ({len(stub):3d}B) : {'EMPTY(0xFF)' if all(b == 0xFF for b in stub_cur) else 'LOADED' if stub_cur == stub else 'OTHER'}")
        print(f"0x{COLD_BOOT_ADDR:08x} ({len(cold):3d}B) : {'EMPTY(0xFF)' if all(b == 0xFF for b in cbt_cur) else 'LOADED' if cbt_cur == cold else 'OTHER'}")

        if args.check:
            return 0

        if args.inject:
            if key_cur != KEY_ORIG_INSN or cold_cur != COLD_ORIG_INSN:
                print("REFUSING: target instructions do not match stock GX9 V1.5!", file=sys.stderr)
                return 2

            print(f"[1/4] Writing {len(stub)} B loader_stub.bin -> RAM 0x{STUB_ADDR:08x} ...")
            ram_write_bytes(usb, STUB_ADDR, stub)
            assert ram_read(usb, STUB_ADDR, len(stub)) == stub, "loader_stub readback mismatch!"

            print(f"[2/4] Writing {len(cold)} B cold_boot.bin -> RAM 0x{COLD_BOOT_ADDR:08x} ...")
            ram_write_bytes(usb, COLD_BOOT_ADDR, cold)
            assert ram_read(usb, COLD_BOOT_ADDR, len(cold)) == cold, "cold_boot readback mismatch!"

            print(f"[3/4] Arming 0-Hz cold touch entry 0x{COLD_HOOK_ADDR:08x} ({cold_bl.hex()}) ...")
            ram_write_bytes(usb, COLD_HOOK_ADDR, cold_bl)
            assert ram_read(usb, COLD_HOOK_ADDR, 4) == cold_bl, "cold hook readback mismatch!"

            print("[4/4] SUCCESS! Pure-RAM tear-free injection complete (Flash untouched).")
            print(">>> 现在可以拔掉 USB 线，在相机屏幕上轻点一下即可启动 NOVA！")
            return 0
    finally:
        usb.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
