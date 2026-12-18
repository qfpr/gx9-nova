#!/usr/bin/env python3
"""构建 GX9 完整 NAND 镜像：boot 链 + BBT + program + 资源分区。

背景：/tmp/gx9_flash_boot.bin 只有 loader（页 0-43），RTOS 资源加载读空 flash
卡死（0x03FB1962）。本脚本在引导镜像上叠加 program 与资源分区，产出完整镜像。

布局（2112B/页，packed quarter {0,520,1040,1560}，每 quarter 512 数据+8 spare）：
  - 页 0-43   : 保留引导镜像原样（loader1/2、dram_sleep、工厂块、loader3，
                spare C9 FF 30 00 ...，spare[2..3]=0x30=48 为扫描块数上限）
  - 页 43     : spare[5]=spare[6]=1 → BBT 哨兵页 64（同 patch_gx9_bbt.py）
  - 页 64     : spare[0]=0xBB（BBT 哨兵，data 全 FF 即无坏块）
  - program   : 按 UPD flash_addr=0x80000 → 页 256 起，spare 59 FF 00 00
                （spare[2..3] BE16=0 → loader3 载入 0x03E80000+0*0x20000）
  - 资源      : flash_addr >= storage 锚点（UPD 中 size=0 的 storage 组件，
                GX9=0xC40000，S5=0x1240000 同构）。128KiB 逻辑块
                L=(flash_addr-基址)//0x20000，恒等放物理块 基址//0x20000+L，
                spare DD FF hi(L) lo(L)（BE16，参照 S5 mk_flash_from_upd.py）。
                无解密文件的分区（history/fileinfo 等用户数据区）保持擦除态。

用法: python3 tools/mk_gx9_flash_full.py [UPD] [解密目录] [引导镜像] [输出]
默认: GX9__V15.bin /tmp/gx9_full /tmp/gx9_flash_boot.bin /tmp/gx9_flash_full.bin
"""
import os
import struct
import sys

UPD = sys.argv[1] if len(sys.argv) > 1 else "GX9__V15.bin"
SRC = sys.argv[2] if len(sys.argv) > 2 else "/tmp/gx9_full"
BOOT = sys.argv[3] if len(sys.argv) > 3 else "/tmp/gx9_flash_boot.bin"
OUT = sys.argv[4] if len(sys.argv) > 4 else "/tmp/gx9_flash_full.bin"

PAGE = 2112
PAGE_DATA = 2048
QOFF = (0, 520, 1040, 1560)
PAGES_PER_BLK = 64
BLK_DATA = PAGES_PER_BLK * PAGE_DATA  # 0x20000 = 128KiB

# ---- 解析 UPD 组件表（内层头 @0x200，count @0x2E8，36×92B 表 @0x2EC）----
raw = open(UPD, "rb").read()
base = 0x200
count = struct.unpack_from("<I", raw, base + 0xE8)[0]
parts = []
for i in range(count):
  b = base + 0xEC + i * 92
  name = raw[b:b + 12].split(b"\0")[0].decode("latin1")
  roff, size, flash = struct.unpack_from("<III", raw, b + 12)
  parts.append((name, roff, size, flash))

# storage 锚点：size=0 的 storage 组件定义资源区逻辑基址（S5 同构）
resBase = next(fl for name, _, sz, fl in parts if name == "storage" and sz == 0)
progFlash = next(fl for name, _, sz, fl in parts if name == "program")
print(f"资源基址(storage)={resBase:#x} 块{resBase // BLK_DATA}, "
      f"program flash={progFlash:#x} 页{progFlash // PAGE_DATA}")

img = bytearray(open(BOOT, "rb").read())
assert len(img) % PAGE == 0


def writePage(pg, data2k, sp0):
  """写一个物理页：4 quarter 各 512 数据+8 spare（spare 四份相同）。"""
  if len(data2k) < PAGE_DATA:
    data2k = data2k + b"\xff" * (PAGE_DATA - len(data2k))
  spare = sp0 + b"\xff" * (8 - len(sp0))
  off = pg * PAGE
  for q in range(4):
    o = off + QOFF[q]
    img[o:o + 512] = data2k[q * 512:(q + 1) * 512]
    img[o + 512:o + 520] = spare


# ---- BBT 补丁（同 tools/patch_gx9_bbt.py，幂等）+ 分区边界 spare[2..3] ----
# 页 43 的 spare[2..3] (LE16) 是 loader3 与 RTOS FTL 的 program/storage 分界块号；
# 设为 physBase (98=0x62)，使 loader3 扫描块 2..97 载入全部 program，且 RTOS FTL
# 从块 98 (L=0) 起扫描资源，彻底消除 FTL map[44..75] 污染（无需 RES_SHIM）。
physBase = resBase // BLK_DATA
assert img[43 * PAGE + 512] == 0xC9, "页 43 不是 0xC9 好页"
for q in range(4):
  sp = 43 * PAGE + QOFF[q] + 512
  img[sp + 2] = physBase & 0xFF
  img[sp + 3] = (physBase >> 8) & 0xFF
  img[sp + 5] = 1
  img[sp + 6] = 1
img[64 * PAGE + 512] = 0xBB

# ---- program：按 UPD flash_addr 放置，spare 59 FF hi lo（连续块号） ----
# 通过将页 43 spare[2..3] 设为 LE16(physBase=98)，loader3 与 RTOS FTL 均干净地
# 将 program (4..79) 与 storage (98+) 隔离开。
progSize = next(sz for name, _, sz, _ in parts if name == "program")
prog = open(os.path.join(SRC, "program.bin"), "rb").read()[:progSize]
progPages = (len(prog) + PAGE_DATA - 1) // PAGE_DATA
for i in range(progPages):
  blk = i // PAGES_PER_BLK
  writePage(progFlash // PAGE_DATA + i, prog[i * PAGE_DATA:(i + 1) * PAGE_DATA],
            bytes([0x59, 0xFF, (blk >> 8) & 0xFF, blk & 0xFF]))

# ---- 自动从 rom_backup/GX9U.TXT & GX9A.TXT 生成 eep_ow_a/b & eep_adj（若存在） ----
def _maybe_seed_eep(txt_rel, dst_names):
  repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
  txt_path = os.path.join(repo, txt_rel)
  if not os.path.exists(txt_path):
    return
  need = [n for n in dst_names if not os.path.exists(os.path.join(SRC, n))]
  if not need:
    return
  buf = bytearray(BLK_DATA)
  idx = 0
  with open(txt_path, "r", encoding="latin1") as f:
    for line in f:
      if line.startswith("H"):
        for p in line.split()[1].split(","):
          if len(p) == 4 and idx + 2 <= BLK_DATA:
            v = int(p, 16)
            buf[idx] = v & 0xFF
            buf[idx + 1] = (v >> 8) & 0xFF
            idx += 2
  if idx == BLK_DATA:
    for n in need:
      open(os.path.join(SRC, n), "wb").write(buf)


_maybe_seed_eep("rom_backup/GX9U.TXT", ["eep_ow_a.bin", "eep_ow_b.bin"])
_maybe_seed_eep("rom_backup/GX9A.TXT", ["eep_adj.bin"])

# ---- 资源：flash_addr >= resBase 且有解密文件的组件 ----
# 先按 128KiB 逻辑块聚合（处理 dtb 这类块内非对齐分区）
lData = {}
resParts = []
for name, _, size, flash in parts:
  if size == 0 or flash < resBase:
    continue
  p = os.path.join(SRC, name + ".bin")
  if not os.path.exists(p):
    continue  # 用户数据/空白分区保持擦除态
  blob = open(p, "rb").read()[:size]
  resParts.append((name, size, flash))
  rel = flash - resBase
  curL, inBlk = rel // BLK_DATA, rel % BLK_DATA
  pos = 0
  while pos < len(blob):
    buf = lData.setdefault(curL, bytearray(b"\xff" * BLK_DATA))
    take = min(BLK_DATA - inBlk, len(blob) - pos)
    buf[inBlk:inBlk + take] = blob[pos:pos + take]
    pos += take
    inBlk = 0
    curL += 1

physBase = resBase // BLK_DATA
for L, buf in sorted(lData.items()):
  pblk = physBase + L
  assert (pblk + 1) * PAGES_PER_BLK * PAGE <= len(img), \
      f"资源物理块 {pblk} 超出镜像（{len(img) // PAGE} 页）"
  sp0 = bytes([0xDD, 0xFF, (L >> 8) & 0xFF, L & 0xFF])
  for pg in range(PAGES_PER_BLK):
    writePage(pblk * PAGES_PER_BLK + pg,
              bytes(buf[pg * PAGE_DATA:(pg + 1) * PAGE_DATA]), sp0)

open(OUT, "wb").write(bytes(img))
print(f"built {OUT}: {len(img)} B, {len(img) // PAGE} 页")
print(f"  program: 页 {progFlash // PAGE_DATA}..{progFlash // PAGE_DATA + progPages - 1}"
      f" ({progPages} 页, spare 59 FF 00 00)")
print(f"  资源: {len(resParts)} 个分区, {len(lData)} 个逻辑块 "
      f"L=0..{max(lData)} → 物理块 {physBase}..{physBase + max(lData)}")
for name, size, flash in resParts:
  L = (flash - resBase) // BLK_DATA
  print(f"    {name:12s} flash={flash:#09x} size={size:#09x} L={L}")