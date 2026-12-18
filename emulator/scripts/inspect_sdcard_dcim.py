#!/usr/bin/env python3
"""Pure-Python FAT16/FAT32 SD card DCIM inspector & JPEG extractor (no root mount).

Usage:
    python3 tools/inspect_sdcard_dcim.py /tmp/gx9_sdcard.img
    python3 tools/inspect_sdcard_dcim.py /tmp/gx9_sdcard.img --extract /tmp/out_dir
"""

import argparse
import os
import struct
import sys
from typing import Dict, List, Optional, Tuple


class FatVolume:
    """Read-only FAT16 / FAT32 filesystem reader supporting MBR & superfloppy images."""

    def __init__(self, img_path: str) -> None:
        self.img_path = img_path
        self.fp = open(img_path, "rb")
        self.part_offset = 0
        self.fat_type = ""
        self.bytes_per_sec = 512
        self.sec_per_clus = 1
        self.rsvd_sec_cnt = 0
        self.num_fats = 2
        self.root_ent_cnt = 0
        self.fat_sz = 0
        self.tot_sec = 0
        self.root_clus = 0
        self.fat_offset = 0
        self.root_dir_offset = 0
        self.root_dir_secs = 0
        self.data_offset = 0
        self.cluster_size = 0
        self.cluster_count = 0
        self._mount()

    def close(self) -> None:
        if self.fp:
            self.fp.close()
            self.fp = None

    def __enter__(self) -> "FatVolume":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    @staticmethod
    def _is_valid_bpb(sec: bytes) -> bool:
        if len(sec) < 512:
            return False
        if sec[510] != 0x55 or sec[511] != 0xAA:
            return False
        if sec[0] not in (0xEB, 0xE9):
            return False
        bps = struct.unpack_from("<H", sec, 11)[0]
        spc = sec[13]
        rsvd = struct.unpack_from("<H", sec, 14)[0]
        nfats = sec[16]
        if bps not in (512, 1024, 2048, 4096):
            return False
        if spc == 0 or (spc & (spc - 1)) != 0:
            return False
        if rsvd == 0 or nfats not in (1, 2):
            return False
        fat16_sz = struct.unpack_from("<H", sec, 22)[0]
        fat32_sz = struct.unpack_from("<I", sec, 36)[0]
        if fat16_sz == 0 and fat32_sz == 0:
            return False
        return True

    def _mount(self) -> None:
        self.fp.seek(0)
        sec0 = self.fp.read(512)
        if len(sec0) < 512:
            raise ValueError(f"Image too small ({len(sec0)} bytes): {self.img_path}")

        vbr = None
        if self._is_valid_bpb(sec0):
            # Superfloppy (BPB at sector 0)
            self.part_offset = 0
            vbr = sec0
        else:
            # Partitioned MBR: inspect 4 partition entries at 0x1BE..0x1FD
            if sec0[510] != 0x55 or sec0[511] != 0xAA:
                raise ValueError("Missing 0x55AA signature in sector 0")
            for idx in range(4):
                off = 0x1BE + idx * 16
                ptype = sec0[off + 4]
                lba_start, lba_count = struct.unpack_from("<II", sec0, off + 8)
                if ptype != 0 and lba_start > 0 and lba_count > 0:
                    cand_off = lba_start * 512
                    self.fp.seek(cand_off)
                    cand_vbr = self.fp.read(512)
                    if self._is_valid_bpb(cand_vbr):
                        self.part_offset = cand_off
                        vbr = cand_vbr
                        break
            if vbr is None:
                raise ValueError("No valid FAT16/FAT32 partition or superfloppy BPB found")

        self.bytes_per_sec = struct.unpack_from("<H", vbr, 11)[0]
        self.sec_per_clus = vbr[13]
        self.rsvd_sec_cnt = struct.unpack_from("<H", vbr, 14)[0]
        self.num_fats = vbr[16]
        self.root_ent_cnt = struct.unpack_from("<H", vbr, 17)[0]
        tot_sec_16 = struct.unpack_from("<H", vbr, 19)[0]
        fat_sz_16 = struct.unpack_from("<H", vbr, 22)[0]
        tot_sec_32 = struct.unpack_from("<I", vbr, 32)[0]

        self.tot_sec = tot_sec_16 if tot_sec_16 != 0 else tot_sec_32
        self.fat_sz = fat_sz_16 if fat_sz_16 != 0 else struct.unpack_from("<I", vbr, 36)[0]
        self.root_dir_secs = (
            (self.root_ent_cnt * 32) + (self.bytes_per_sec - 1)
        ) // self.bytes_per_sec

        first_data_sec = self.rsvd_sec_cnt + self.num_fats * self.fat_sz + self.root_dir_secs
        data_secs = self.tot_sec - first_data_sec
        self.cluster_count = data_secs // self.sec_per_clus

        if self.cluster_count < 4085:
            raise ValueError(f"Unsupported FAT12 volume ({self.cluster_count} clusters)")
        elif self.cluster_count < 65525:
            self.fat_type = "FAT16"
            self.root_clus = 0
        else:
            self.fat_type = "FAT32"
            self.root_clus = struct.unpack_from("<I", vbr, 44)[0] & 0x0FFFFFFF

        self.fat_offset = self.part_offset + self.rsvd_sec_cnt * self.bytes_per_sec
        self.root_dir_offset = (
            self.part_offset
            + (self.rsvd_sec_cnt + self.num_fats * self.fat_sz) * self.bytes_per_sec
        )
        self.data_offset = self.part_offset + first_data_sec * self.bytes_per_sec
        self.cluster_size = self.sec_per_clus * self.bytes_per_sec

    def _next_cluster(self, clus: int) -> Optional[int]:
        if clus < 2 or clus >= self.cluster_count + 2:
            return None
        if self.fat_type == "FAT16":
            self.fp.seek(self.fat_offset + clus * 2)
            raw = self.fp.read(2)
            if len(raw) < 2:
                return None
            val = struct.unpack("<H", raw)[0]
            if val >= 0xFFF8 or val < 2:
                return None
            return val
        else:
            self.fp.seek(self.fat_offset + clus * 4)
            raw = self.fp.read(4)
            if len(raw) < 4:
                return None
            val = struct.unpack("<I", raw)[0] & 0x0FFFFFFF
            if val >= 0x0FFFFFF8 or val < 2:
                return None
            return val

    def read_cluster_chain(self, start_clus: int, max_bytes: Optional[int] = None) -> bytes:
        if start_clus < 2:
            return b""
        chunks: List[bytes] = []
        visited = set()
        clus: Optional[int] = start_clus
        total = 0
        while clus is not None and clus >= 2 and clus not in visited:
            visited.add(clus)
            off = self.data_offset + (clus - 2) * self.cluster_size
            self.fp.seek(off)
            to_read = self.cluster_size
            if max_bytes is not None:
                rem = max_bytes - total
                if rem <= 0:
                    break
                to_read = min(to_read, rem)
            data = self.fp.read(to_read)
            if not data:
                break
            chunks.append(data)
            total += len(data)
            if max_bytes is not None and total >= max_bytes:
                break
            clus = self._next_cluster(clus)
        return b"".join(chunks)

    @staticmethod
    def _decode_sfn(raw_name: bytes) -> str:
        name = raw_name[0:8].decode("ascii", errors="replace").rstrip(" ")
        ext = raw_name[8:11].decode("ascii", errors="replace").rstrip(" ")
        return f"{name}.{ext}" if ext else name

    @staticmethod
    def _decode_lfn_part(entry: bytes) -> str:
        chars = entry[1:11] + entry[14:26] + entry[28:32]
        out = []
        for i in range(0, len(chars), 2):
            code = struct.unpack_from("<H", chars, i)[0]
            if code == 0x0000 or code == 0xFFFF:
                break
            out.append(chr(code))
        return "".join(out)

    def _parse_dir_bytes(self, data: bytes) -> List[Dict]:
        entries: List[Dict] = []
        lfn_parts: List[str] = []

        for off in range(0, len(data) - 31, 32):
            ent = data[off : off + 32]
            first = ent[0]
            if first == 0x00:
                break
            if first == 0xE5:
                lfn_parts.clear()
                continue
            attr = ent[11]
            if attr == 0x0F:
                lfn_parts.append(self._decode_lfn_part(ent))
                continue
            if attr & 0x08:
                # Volume label
                lfn_parts.clear()
                continue

            sfn = self._decode_sfn(ent[0:11])
            if lfn_parts:
                name = "".join(reversed(lfn_parts))
                lfn_parts.clear()
            else:
                name = sfn

            if name in (".", ".."):
                continue

            clus_hi = struct.unpack_from("<H", ent, 20)[0] if self.fat_type == "FAT32" else 0
            clus_lo = struct.unpack_from("<H", ent, 26)[0]
            start_clus = (clus_hi << 16) | clus_lo
            file_size = struct.unpack_from("<I", ent, 28)[0]
            is_dir = bool(attr & 0x10)

            entries.append(
                {
                    "name": name,
                    "sfn": sfn,
                    "is_dir": is_dir,
                    "start_clus": start_clus,
                    "size": file_size,
                }
            )
        return entries

    def list_root(self) -> List[Dict]:
        if self.fat_type == "FAT16":
            self.fp.seek(self.root_dir_offset)
            data = self.fp.read(self.root_dir_secs * self.bytes_per_sec)
        else:
            data = self.read_cluster_chain(self.root_clus)
        return self._parse_dir_bytes(data)

    def list_dir(self, start_clus: int) -> List[Dict]:
        data = self.read_cluster_chain(start_clus)
        return self._parse_dir_bytes(data)

    def read_file(self, entry: Dict) -> bytes:
        if entry["size"] == 0:
            return b""
        return self.read_cluster_chain(entry["start_clus"], max_bytes=entry["size"])

    def walk_dcim(self) -> List[Tuple[str, Dict]]:
        root_entries = self.list_root()
        dcim_ent = None
        for ent in root_entries:
            if ent["is_dir"] and ent["name"].upper() == "DCIM":
                dcim_ent = ent
                break
        if dcim_ent is None:
            return []

        results: List[Tuple[str, Dict]] = []

        def _recurse(prefix: str, clus: int) -> None:
            for ent in self.list_dir(clus):
                rel = f"{prefix}/{ent['name']}"
                if ent["is_dir"]:
                    if ent["start_clus"] >= 2:
                        _recurse(rel, ent["start_clus"])
                else:
                    results.append((rel, ent))

        _recurse("DCIM", dcim_ent["start_clus"])
        return results


def inspect_jpeg_header(data: bytes) -> str:
    """Return a concise JPEG header sanity string (SOI / EXIF / WxH / EOI)."""
    n = len(data)
    if n < 4 or data[0] != 0xFF or data[1] != 0xD8:
        return "NOT_JPEG(no SOI)"

    has_exif = False
    has_jfif = False
    dims: Optional[Tuple[int, int]] = None
    sof_type = ""
    pos = 2

    while pos + 1 < n:
        if data[pos] != 0xFF:
            pos += 1
            continue
        while pos < n and data[pos] == 0xFF:
            pos += 1
        if pos >= n:
            break
        marker = data[pos]
        pos += 1
        if marker in (0x00, 0x01) or (0xD0 <= marker <= 0xD7):
            continue
        if marker == 0xD9:
            break
        if marker == 0xDA:
            # Start of Scan — headers done
            break
        if pos + 2 > n:
            break
        seglen = struct.unpack_from(">H", data, pos)[0]
        if seglen < 2 or pos + seglen > n:
            break
        payload = data[pos + 2 : pos + seglen]
        if marker == 0xE0 and payload.startswith(b"JFIF\x00"):
            has_jfif = True
        elif marker == 0xE1 and payload.startswith(b"Exif\x00\x00"):
            has_exif = True
        elif marker in (0xC0, 0xC1, 0xC2) and len(payload) >= 6:
            h, w = struct.unpack_from(">HH", payload, 1)
            dims = (w, h)
            sof_type = {0xC0: "SOF0", 0xC1: "SOF1", 0xC2: "SOF2"}[marker]
        pos += seglen

    has_eoi = b"\xFF\xD9" in data[-64:] if n >= 2 else False
    parts = ["SOI"]
    if has_exif:
        parts.append("EXIF")
    elif has_jfif:
        parts.append("JFIF")
    if dims is not None:
        parts.append(f"{dims[0]}x{dims[1]}({sof_type})")
    else:
        parts.append("no-SOF")
    if has_eoi:
        parts.append("EOI")
    return " ".join(parts)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Inspect and extract DCIM files from a FAT16/FAT32 SD card image."
    )
    parser.add_argument("image", help="Path to raw SD card image (e.g. /tmp/gx9_sdcard.img)")
    parser.add_argument(
        "--extract",
        metavar="OUT_DIR",
        help="Extract all DCIM/*/*.JPG files into OUT_DIR preserving filenames",
    )
    args = parser.parse_args()

    if not os.path.isfile(args.image):
        print(f"Error: image not found: {args.image}", file=sys.stderr)
        return 1

    with FatVolume(args.image) as vol:
        layout = f"MBR@0x{vol.part_offset:X}" if vol.part_offset else "superfloppy"
        print(
            f"Image: {args.image} ({vol.fat_type}, {layout}, "
            f"{vol.cluster_size}B/cluster, {vol.cluster_count} clusters)"
        )
        files = vol.walk_dcim()
        if not files:
            print("DCIM/: (no files found)")
            return 0

        if args.extract:
            os.makedirs(args.extract, exist_ok=True)

        extracted = 0
        for rel_path, ent in files:
            data = vol.read_file(ent)
            info = inspect_jpeg_header(data)
            print(f"  {rel_path:<32} {ent['size']:>10} bytes   {info}")

            if args.extract and rel_path.upper().endswith((".JPG", ".JPEG")):
                out_name = os.path.basename(rel_path)
                out_path = os.path.join(args.extract, out_name)
                with open(out_path, "wb") as out_f:
                    out_f.write(data)
                extracted += 1

        if args.extract:
            print(f"Extracted {extracted} JPEG file(s) to {args.extract}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
