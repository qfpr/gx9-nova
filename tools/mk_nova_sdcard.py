#!/usr/bin/env python3
"""Create a FAT16 SD card image (matching tools/mk_gx9_sdcard.py) and inject GX9LDR.BIN into root."""
import os
import shutil
import struct
import sys

BYTES_PER_SEC = 512


def inject_root_file(img_path: str, filename_83: bytes, payload: bytes) -> None:
    if len(filename_83) != 11:
        raise ValueError("filename_83 must be 11 bytes (e.g. b'GX9LDR  BIN')")

    with open(img_path, "r+b") as f:
        mbr = f.read(512)
        part_start, = struct.unpack_from("<I", mbr, 0x1BE + 8)
        f.seek(part_start * BYTES_PER_SEC)
        vbr = f.read(512)

        bps, = struct.unpack_from("<H", vbr, 11)
        spc = vbr[13]
        rsvd, = struct.unpack_from("<H", vbr, 14)
        nfats = vbr[16]
        root_ent, = struct.unpack_from("<H", vbr, 17)
        fatsz, = struct.unpack_from("<H", vbr, 22)
        if bps != 512:
            raise ValueError(f"Unsupported sector size: {bps}")

        fat1_off = (part_start + rsvd) * 512
        fat_bytes = fatsz * 512
        root_off = (part_start + rsvd + nfats * fatsz) * 512
        root_bytes = root_ent * 32
        data_off = root_off + root_bytes
        clus_bytes = spc * 512

        f.seek(fat1_off)
        fat = bytearray(f.read(fat_bytes))
        f.seek(root_off)
        root = bytearray(f.read(root_bytes))

        # Check if file already exists; if so, free its old cluster chain
        slot = -1
        for i in range(root_ent):
            ent = root[i * 32:(i + 1) * 32]
            if ent[0] == 0x00 or ent[0] == 0xE5:
                if slot < 0:
                    slot = i
                if ent[0] == 0x00:
                    break
            elif ent[0:11] == filename_83:
                slot = i
                old_c, = struct.unpack_from("<H", ent, 26)
                while 2 <= old_c < 0xFFF8:
                    nxt, = struct.unpack_from("<H", fat, old_c * 2)
                    struct.pack_into("<H", fat, old_c * 2, 0)
                    old_c = nxt
                break

        if slot < 0:
            raise RuntimeError("Root directory full")

        # Allocate clusters
        need = max(1, (len(payload) + clus_bytes - 1) // clus_bytes)
        max_clus = fat_bytes // 2
        alloc = []
        for c in range(2, max_clus):
            val, = struct.unpack_from("<H", fat, c * 2)
            if val == 0:
                alloc.append(c)
                if len(alloc) == need:
                    break
        if len(alloc) < need:
            raise RuntimeError("Not enough free clusters on SD image")

        for idx, c in enumerate(alloc):
            nxt = alloc[idx + 1] if idx + 1 < len(alloc) else 0xFFFF
            struct.pack_into("<H", fat, c * 2, nxt)
            chunk = payload[idx * clus_bytes:(idx + 1) * clus_bytes]
            if len(chunk) < clus_bytes:
                chunk = chunk + b"\x00" * (clus_bytes - len(chunk))
            f.seek(data_off + (c - 2) * clus_bytes)
            f.write(chunk)

        # Write FAT1 & FAT2
        for fi in range(nfats):
            f.seek(fat1_off + fi * fat_bytes)
            f.write(fat)

        # Write root dir entry
        ent = bytearray(32)
        ent[0:11] = filename_83
        ent[11] = 0x20  # ARCHIVE
        struct.pack_into("<H", ent, 26, alloc[0])
        struct.pack_into("<I", ent, 28, len(payload))
        root[slot * 32:(slot + 1) * 32] = ent
        f.seek(root_off)
        f.write(root)

    print(f"Injected {filename_83.decode().strip()} ({len(payload)} bytes, {len(alloc)} clusters) into {img_path}")


def to_83(name: str) -> bytes:
    base = os.path.basename(name).upper()
    if "." in base:
        stem, ext = base.split(".", 1)
    else:
        stem, ext = base, ""
    return (stem[:8].ljust(8) + ext[:3].ljust(3)).encode("ascii")


def main() -> int:
    if len(sys.argv) < 4:
        print("Usage: mk_nova_sdcard.py <base_sdcard.img> <out_sdcard.img> <file1> [...] [--cube <a.cube> ...]")
        return 1
    base_img, out_img = sys.argv[1], sys.argv[2]
    os.makedirs(os.path.dirname(out_img) or ".", exist_ok=True)
    shutil.copyfile(base_img, out_img)

    raw_files = []
    cube_files = []
    i = 3
    while i < len(sys.argv):
        if sys.argv[i] == "--cube" and i + 1 < len(sys.argv):
            cube_files.append(sys.argv[i + 1])
            i += 2
        else:
            raw_files.append(sys.argv[i])
            i += 1

    for fp in raw_files:
        payload = open(fp, "rb").read()
        inject_root_file(out_img, to_83(fp), payload)

    if cube_files:
        repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        sys.path.insert(0, os.path.join(repo, "nova-zh-cn", "developer", "tools"))
        import cube2gx3 as C
        for idx, cpath in enumerate(cube_files[:16], start=1):
            cube, dmin, dmax = C.read_cube(cpath)
            tab = C.build_table(cube, dmin, dmax)
            label = os.path.splitext(os.path.basename(cpath))[0].encode("ascii", errors="ignore")[:10]
            if not label:
                label = f"USERLUT{idx:02d}".encode("ascii")
            hdr = b"GX3L\x09\x00" + label.ljust(10, b"\x00")
            gx3_name = f"LUT{idx:02d}   GX3".encode("ascii")
            inject_root_file(out_img, gx3_name, hdr + tab.tobytes())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
