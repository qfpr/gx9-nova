#!/bin/bash
# Launch GX9 QEMU virtual camera with the NOVA SD-card loader enabled.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT="$HERE/_build/gx9_nova"

if [ ! -f "$OUT/program_nova.bin" ] || [ ! -f "$OUT/gx9_sdcard_nova.img" ]; then
  bash "$HERE/nova/build_nova.sh"
fi

# Allow --stock-sd to test boot with patched Flash but WITHOUT GX9LDR.BIN on SD card
ARGS=()
SD_IMG="$OUT/gx9_sdcard_nova.img"
STOCK_SD=0
for arg in "$@"; do
  if [ "$arg" = "--stock-sd" ]; then
    SD_IMG="$HERE/_build/gx9_sdcard.img"
    STOCK_SD=1
  else
    ARGS+=("$arg")
  fi
done

# Auto-repair SD image if in-camera Format wiped A:\GX9LDR.BIN
if [ "$STOCK_SD" = "0" ] && ! grep -qab "GX9LDR  BIN" "$SD_IMG" 2>/dev/null; then
  echo "[nova] SD card missing A:\\GX9LDR.BIN (e.g. after format) -> re-injecting NOVA files..."
  python3 "$HERE/nova/mk_nova_sdcard.py" \
    "$HERE/_build/gx9_sdcard.img" \
    "$SD_IMG" \
    "$OUT/GX9LDR.BIN" \
    "$OUT/NOVAZH.BIN" \
    "$OUT/NOVALUTS.BIN"
fi

Q=${QEMU:-$HERE/_build/qemu-8.2.2/build/qemu-system-arm}
D="$HERE/_build/gx9_full"
export PVC02V_FLASH="$OUT/gx9_flash_nova.bin"

SD_ARGS=()
if [ "${PVC02V_SD:-1}" != "0" ]; then
  SD_ARGS=(-drive "if=sd,format=raw,file=$SD_IMG")
fi

# Auto-append show-cursor=on for -display cocoa
FINAL_ARGS=()
PREV_DISPLAY=0
for arg in "${ARGS[@]}"; do
  if [ "$PREV_DISPLAY" = "1" ]; then
    if [ "$arg" = "cocoa" ]; then arg="cocoa,show-cursor=on"; fi
    FINAL_ARGS+=("$arg")
    PREV_DISPLAY=0
  elif [ "$arg" = "-display" ]; then
    FINAL_ARGS+=("$arg")
    PREV_DISPLAY=1
  elif [ "$arg" = "-display=cocoa" ]; then
    FINAL_ARGS+=("-display=cocoa,show-cursor=on")
  else
    FINAL_ARGS+=("$arg")
  fi
done

exec "$Q" -M pvc02v -smp 4 -cpu cortex-a7 -m 1024 \
  -accel tcg,thread=multi,tb-size=512 \
  "${SD_ARGS[@]}" \
  -device "loader,file=$D/loader1_patched.bin,addr=0x0" \
  -device "loader,file=$D/loader2.bin,addr=0x60000000" \
  -device "loader,file=$D/dram_sleep.bin,addr=0x60008000" \
  -device "loader,file=$D/loader3.bin,addr=0x6000a000" \
  -device "loader,file=$OUT/program_nova.bin,addr=0x03e80000" \
  "${FINAL_ARGS[@]}"
