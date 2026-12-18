#!/usr/bin/env python3
"""Create a clean 64 MiB MBR + FAT16 SDSC image (SD Association Part 2 spec) for virtual GX9."""
import os
import struct
import sys

IMG_PATH = sys.argv[1] if len(sys.argv) > 1 else "/tmp/gx9_sdcard.img"
TOTAL_SECTORS = 524288          # 256 MiB sparse (512B sectors, SDSC <= 2 GiB -> FAT16!)
PART_START = 128                # 64 KiB aligned partition start
PART_SECTORS = TOTAL_SECTORS - PART_START
BYTES_PER_SEC = 512
SEC_PER_CLUS = 16               # 8 KiB clusters -> ~32735 clusters (valid FAT16: 4085..65524)
RESERVED_SECS = 1
NUM_FATS = 2
ROOT_ENT_CNT = 512              # 512 * 32B = 32 sectors
ROOT_DIR_SECS = (ROOT_ENT_CNT * 32) // BYTES_PER_SEC
# FAT16: 2 bytes/entry -> 256 entries/sector. 32768 / 256 = 128 sectors per FAT (64 KiB).
FAT_SECS = 128


def make_sdcard(path: str) -> None:
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as f:
        f.truncate(TOTAL_SECTORS * BYTES_PER_SEC)

        # 1. MBR at sector 0 (Partition type 0x06 = FAT16 >= 32MB)
        mbr = bytearray(512)
        struct.pack_into(
            "<BBBBBBBBII",
            mbr,
            0x1BE,
            0x00, 0x04, 0x03, 0x00,
            0x06, 0xFE, 0xFF, 0xFF,
            PART_START,
            PART_SECTORS,
        )
        mbr[510] = 0x55
        mbr[511] = 0xAA
        f.seek(0)
        f.write(mbr)

        # 2. FAT16 Boot Sector (VBR) at PART_START
        vbr = bytearray(512)
        vbr[0:3] = b"\xEB\x3C\x90"
        vbr[3:11] = b"MSDOS5.0"
        struct.pack_into("<H", vbr, 11, BYTES_PER_SEC)
        vbr[13] = SEC_PER_CLUS
        struct.pack_into("<H", vbr, 14, RESERVED_SECS)
        vbr[16] = NUM_FATS
        struct.pack_into("<H", vbr, 17, ROOT_ENT_CNT)
        struct.pack_into("<H", vbr, 19, 0)              # TotSec16 = 0 (use TotSec32)
        vbr[21] = 0xF8                                  # Media
        struct.pack_into("<H", vbr, 22, FAT_SECS)       # FATSz16
        struct.pack_into("<H", vbr, 24, 63)             # SecPerTrk
        struct.pack_into("<H", vbr, 26, 255)            # NumHeads
        struct.pack_into("<I", vbr, 28, PART_START)     # HiddSec
        struct.pack_into("<I", vbr, 32, PART_SECTORS)   # TotSec32
        vbr[36] = 0x80                                  # DrvNum
        vbr[38] = 0x29                                  # BootSig
        struct.pack_into("<I", vbr, 39, 0x20261210)     # VolID
        vbr[43:54] = b"LUMIX_GX9  "                     # VolLab (11 bytes)
        vbr[54:62] = b"FAT16   "                        # FilSysType (8 bytes)
        vbr[510] = 0x55
        vbr[511] = 0xAA
        f.seek(PART_START * BYTES_PER_SEC)
        f.write(vbr)

        # 3. FAT1 & FAT2 (cluster 0=0xFFF8, cluster 1=0xFFFF, cluster 2=DCIM EOF=0xFFFF)
        fat0 = bytearray(512)
        struct.pack_into("<HHH", fat0, 0, 0xFFF8, 0xFFFF, 0xFFFF)
        for fi in range(NUM_FATS):
            sec = PART_START + RESERVED_SECS + fi * FAT_SECS
            f.seek(sec * BYTES_PER_SEC)
            f.write(fat0)

        # 4. Root directory (fixed region right after FAT2)
        root_start = PART_START + RESERVED_SECS + NUM_FATS * FAT_SECS
        root = bytearray(512)
        # Entry 0: Volume label
        root[0:11] = b"LUMIX_GX9  "
        root[11] = 0x08
        # Entry 1: DCIM directory at cluster 2
        root[32:43] = b"DCIM       "
        root[43] = 0x10
        struct.pack_into("<H", root, 32 + 26, 2)
        f.seek(root_start * BYTES_PER_SEC)
        f.write(root)

        # 5. DCIM directory (cluster 2)
        data_start = root_start + ROOT_DIR_SECS
        dcim = bytearray(512)
        dcim[0:11] = b".          "
        dcim[11] = 0x10
        struct.pack_into("<H", dcim, 26, 2)
        dcim[32:43] = b"..         "
        dcim[43] = 0x10
        struct.pack_into("<H", dcim, 32 + 26, 0)
        f.seek(data_start * BYTES_PER_SEC)
        f.write(dcim)

    data_secs = PART_SECTORS - RESERVED_SECS - NUM_FATS * FAT_SECS - ROOT_DIR_SECS
    clusters = data_secs // SEC_PER_CLUS
    print(f"Created 256 MiB FAT16 SDSC image at {path} ({clusters} clusters)")


if __name__ == "__main__":
    make_sdcard(IMG_PATH)
