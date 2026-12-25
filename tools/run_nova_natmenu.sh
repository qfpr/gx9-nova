#!/bin/bash
# Launch GX9 QEMU virtual camera with the Native Panasonic Stock-Menu Fused NOVA build.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
NAT="$HERE/_build/gx9_natmenu_test"
BASE="$HERE/_build/gx9_nova"
D="$HERE/_build/gx9_full"

if [ ! -f "$NAT/GX9LDR.BIN" ] || [ ! -f "$NAT/gx9_sdcard_natmenu.img" ] || [ ! -f "$NAT/program_natmenu.bin" ] || [ ! -f "$NAT/gx9_flash_natmenu_clean.bin" ]; then
  python3 "$HERE/tools/build_gx9_natmenu.py"
fi

Q=${QEMU:-$HERE/_build/qemu-8.2.2/build/qemu-system-arm}
TMP_FLASH="$NAT/gx9_flash_natmenu_run.bin"
# Always refresh runtime NAND flash from clean image so force-closing QEMU mid-write
# can never corrupt eep_ow_a/b on subsequent launches (NOVA settings live on SD card).
cp -f "$NAT/gx9_flash_natmenu_clean.bin" "$TMP_FLASH"
export PVC02V_FLASH="$TMP_FLASH"

FINAL_ARGS=()
PREV_DISPLAY=0
for arg in "$@"; do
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
if [ "${#FINAL_ARGS[@]}" -eq 0 ]; then
  FINAL_ARGS=(-display "cocoa,show-cursor=on")
fi

exec "$Q" -M pvc02v -smp 3 -cpu cortex-a7 -m 1024 \
  -accel tcg,thread=multi,tb-size=512 \
  -drive "if=sd,format=raw,file=$NAT/gx9_sdcard_natmenu.img" \
  -device "loader,file=$D/loader1_patched.bin,addr=0x0" \
  -device "loader,file=$D/loader2.bin,addr=0x60000000" \
  -device "loader,file=$D/dram_sleep.bin,addr=0x60008000" \
  -device "loader,file=$D/loader3.bin,addr=0x6000a000" \
  -device "loader,file=$NAT/program_natmenu.bin,addr=0x03e80000" \
  "${FINAL_ARGS[@]}"
