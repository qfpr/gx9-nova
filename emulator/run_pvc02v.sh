#!/bin/bash
# Run the GX9 (pvc02v) virtual camera boot chain in QEMU.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
Q=${QEMU:-$HERE/_build/qemu-8.2.2/build/qemu-system-arm}
D=${GX9_FULL:-$HERE/_build/gx9_full}

# 完整 NAND 镜像：boot 链 + BBT + program + 资源分区（RTOS 资源加载必需）。
# 由 mk_gx9_flash_full.py 从 UPD + 解密组件 + 引导镜像构建（含 BBT，无需再补丁）。
FLASH=${PVC02V_FLASH:-$HERE/_build/gx9_flash_full.bin}
if [ ! -f "$FLASH" ]; then
  python3 "$HERE/tools/mk_gx9_flash_full.py" "$HERE/GX9__V15.bin" "$D" \
      "$HERE/_build/gx9_flash_boot.bin" "$FLASH"
fi
export PVC02V_FLASH="$FLASH"

SD_ARGS=()
if [ "${PVC02V_SD:-1}" != "0" ]; then
  SDCARD=${PVC02V_SDCARD:-$HERE/_build/gx9_sdcard.img}
  if [ ! -f "$SDCARD" ]; then
    python3 "$HERE/tools/mk_gx9_sdcard.py" "$SDCARD"
  fi
  SD_ARGS=(-drive "if=sd,format=raw,file=$SDCARD")
fi

# 自动为 -display cocoa 附加 show-cursor=on（相机触摸屏不绘制软件指针，避免鼠标进窗后消失）
# 支持 --ae=native / --ae=apex（或 --ae native / --ae apex）切换曝光模式
# 支持 --lut=<file.cube>（或 --lut <file.cube>）加载 3D LUT（四面体插值）
ARGS=()
PREV_DISPLAY=0
PREV_AE=0
PREV_LUT=0
for arg in "$@"; do
  if [ "$PREV_AE" = "1" ]; then
    case "$arg" in
      native|apex) export PVC02V_AE_MODE="$arg" ;;
      *)
        echo "Usage error: --ae expects 'native' or 'apex' (got '$arg')" >&2
        exit 1
        ;;
    esac
    PREV_AE=0
  elif [ "$PREV_LUT" = "1" ]; then
    if [ ! -f "$arg" ]; then
      echo "Usage error: --lut file not found: '$arg'" >&2
      exit 1
    fi
    export PVC02V_LUT="$arg"
    PREV_LUT=0
  elif [ "$PREV_DISPLAY" = "1" ]; then
    if [ "$arg" = "cocoa" ]; then
      arg="cocoa,show-cursor=on"
    fi
    ARGS+=("$arg")
    PREV_DISPLAY=0
  elif [ "$arg" = "--ae" ]; then
    PREV_AE=1
  elif [[ "$arg" == --ae=* ]]; then
    AE_VAL="${arg#--ae=}"
    case "$AE_VAL" in
      native|apex) export PVC02V_AE_MODE="$AE_VAL" ;;
      *)
        echo "Usage error: --ae= expects 'native' or 'apex' (got '$AE_VAL')" >&2
        exit 1
        ;;
    esac
  elif [ "$arg" = "--lut" ]; then
    PREV_LUT=1
  elif [[ "$arg" == --lut=* ]]; then
    LUT_VAL="${arg#--lut=}"
    if [ ! -f "$LUT_VAL" ]; then
      echo "Usage error: --lut= file not found: '$LUT_VAL'" >&2
      exit 1
    fi
    export PVC02V_LUT="$LUT_VAL"
  elif [ "$arg" = "-display" ]; then
    ARGS+=("$arg")
    PREV_DISPLAY=1
  elif [ "$arg" = "-display=cocoa" ]; then
    ARGS+=("-display=cocoa,show-cursor=on")
  else
    ARGS+=("$arg")
  fi
done
if [ "$PREV_AE" = "1" ]; then
  echo "Usage error: --ae requires an argument ('native' or 'apex')" >&2
  exit 1
fi
if [ "$PREV_LUT" = "1" ]; then
  echo "Usage error: --lut requires a .cube file path" >&2
  exit 1
fi

exec "$Q" -M pvc02v -smp 4 -cpu cortex-a7 -m 1024 \
  -accel tcg,thread=multi,tb-size=512 \
  "${SD_ARGS[@]}" \
  -device "loader,file=$D/loader1_patched.bin,addr=0x0" \
  -device "loader,file=$D/loader2.bin,addr=0x60000000" \
  -device "loader,file=$D/dram_sleep.bin,addr=0x60008000" \
  -device "loader,file=$D/loader3.bin,addr=0x6000a000" \
  -device "loader,file=$D/program.bin,addr=0x03e80000" \
  "${ARGS[@]}"
