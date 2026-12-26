#!/bin/bash
# Build clean-room GX9 V1.5 SD-card loader stub (@ 0x04762000) and enforce ARMv7 disassembly safety gate.
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OBJ_DIR="/tmp/gx9_stub_build_$$"
OUT_BIN="$ROOT/payload/loader_stub_perm.bin"
mkdir -p "$OBJ_DIR" "$ROOT/payload"
trap 'rm -rf "$OBJ_DIR"' EXIT

clang --target=armv7a-none-eabi -mcpu=cortex-a7 -mthumb \
  -mfloat-abi=soft -mno-implicit-float -mno-unaligned-access \
  -O2 -ffreestanding -nostdlib -fno-builtin -fno-stack-protector \
  -fno-jump-tables -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-pic \
  -Wall -Wextra -Werror \
  -c "$HERE/loader_stub.c" -o "$OBJ_DIR/loader_stub_perm.o"

python3 "$HERE/link_flat.py" 0x04762000 "$OUT_BIN" "$OBJ_DIR/loader_stub_perm.o"

OBJDUMP_BIN=$(command -v llvm-objdump || command -v arm-none-eabi-objdump || echo /usr/bin/objdump)
if [ -x "$OBJDUMP_BIN" ]; then
  "$OBJDUMP_BIN" -d --triple=thumbv7-none-eabi "$OBJ_DIR/loader_stub_perm.o" > "$OBJ_DIR/disasm.txt" 2>/dev/null || \
  "$OBJDUMP_BIN" -d "$OBJ_DIR/loader_stub_perm.o" > "$OBJ_DIR/disasm.txt"
  python3 - "$OBJ_DIR/disasm.txt" "$OUT_BIN" <<'PY'
import hashlib, pathlib, sys
dis = pathlib.Path(sys.argv[1]).read_text()
raw = pathlib.Path(sys.argv[2]).read_bytes()
bad = []
for line in dis.splitlines():
    parts = line.split("\t")
    if len(parts) >= 3:
        mnem = parts[2].strip()
        if mnem.startswith(("v", "f")) and not mnem.startswith(("uxth",)):
            bad.append(line)
assert not bad, "FATAL: VFP/NEON instructions leaked into RTOS stub:\n" + "\n".join(bad)
assert "c7, c14" in dis, "Missing pre-DMA DCCIMVAC"
assert "c7, c6" in dis, "Missing post-DMA DCIMVAC"
assert "10800000" in dis.lower() or "276824064" in dis, "Missing uncached 0x10800000 DMA address"
print(f"[DISASM GATE PASS] {len(raw)} B @ 0x04762000, 0 VFP/NEON insns, sha256={hashlib.sha256(raw).hexdigest()}")
PY
fi
