#!/bin/bash
# Sync latest clean open-source files and release assets from the parent workspace
# into this GitHub repository directory ("gx9-nova").
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
WS=$(cd "$HERE/.." && pwd)

echo "==> Syncing NOVA GX9 port sources..."
cp "$WS/nova/gx9_plat.c" \
   "$WS/nova/gx9_usb_route_r3.c" \
   "$WS/nova/gx9_steady_1a.inc" \
   "$WS/nova/gx9_float_card.inc" \
   "$WS/nova/gx9_float_card_nat.inc" \
   "$WS/nova/gx9_osd_clean.inc" \
   "$WS/nova/gx9_is_trace.inc" \
   "$WS/nova/gx9_nd.inc" \
   "$WS/nova/gx9_nd_aperture.inc" \
   "$WS/nova/gx9_nd_audio.inc" \
   "$WS/nova/gx9_nd_frames.inc" \
   "$WS/nova/gx9_nd_progress.inc" \
   "$WS/nova/gx9_nd_still.inc" \
   "$WS/nova/gx9_natmenu.inc" \
   "$WS/nova/gx9_natmenu_font.inc" \
   "$WS/nova/gx9_waveform.inc" \
   "$WS/nova/gx9_flash.inc" \
   "$HERE/src/"
cp "$WS/nova/inc/stdio.h" "$WS/nova/inc/string.h" "$WS/nova/inc/wifi_guard_shared.h" "$HERE/src/inc/"
cp "$WS/nova/stub/loader_stub.c" "$WS/nova/stub/og_usb_patch.c" "$WS/nova/stub/wifi_guard.c" "$HERE/src/stub/"

echo "==> Syncing build & host tools..."
cp "$WS/nova/build_nova.sh" \
   "$WS/nova/gx9_ram_inject.py" \
   "$WS/nova/link_flat.py" \
   "$WS/nova/mk_novaluts.py" \
   "$WS/nova/mk_nova_sdcard.py" \
   "$WS/nova/patch_gx9_loader.py" \
   "$WS/nova/run_nova.sh" \
   "$WS/nova/run_nova_natmenu.sh" \
   "$WS/tools/build_gx9_natmenu.py" \
   "$WS/tools/build_gx9_v104a.py" \
   "$WS/tools/build_gx9_v105a.py" \
   "$WS/tools/build_gx9_v106a.py" \
   "$WS/tools/"*gx9_nd*.py \
   "$WS/tools/"*gx9_is*.py \
   "$WS/tools/check_gx9_v102_steady_usb.py" \
   "$HERE/tools/"

echo "==> Syncing Android USB-OTG Loader App..."
cp "$WS/nova/android_loader/AndroidManifest.xml" "$WS/nova/android_loader/build_apk.sh" "$HERE/android_loader/"
rm -rf "$HERE/android_loader/src" "$HERE/android_loader/res" "$HERE/android_loader/test" "$HERE/android_loader/firmware_bins"
cp -R "$WS/nova/android_loader/src" "$WS/nova/android_loader/res" "$WS/nova/android_loader/test" "$WS/nova/android_loader/firmware_bins" "$HERE/android_loader/"

echo "==> Syncing Standalone Desktop RAM Loaders (macOS / Windows / Linux)..."
mkdir -p "$HERE/desktop_loader"
cp "$WS/nova/desktop_loader/gx9_usb.h" \
   "$WS/nova/desktop_loader/gx9_loader_main.c" \
   "$WS/nova/desktop_loader/usb_macos.c" \
   "$WS/nova/desktop_loader/usb_linux.c" \
   "$WS/nova/desktop_loader/usb_windows.c" \
   "$WS/nova/desktop_loader/build_desktop.sh" \
   "$HERE/desktop_loader/"

echo "==> Syncing GX9 QEMU Virtual Camera Emulator..."
cp "$WS/vcam/pvc02v.c" "$WS/vcam/"pvc02v_*.inc "$WS/vcam/run_pvc02v.sh" "$HERE/emulator/"
cp "$WS/tools/mk_gx9_flash_full.py" \
   "$WS/tools/mk_gx9_sdcard.py" \
   "$WS/tools/set_liveview_image.py" \
   "$WS/tools/inspect_sdcard_dcim.py" \
   "$HERE/emulator/scripts/"

echo "==> Refreshing gitignored release_assets/ (for GitHub Releases upload)..."
mkdir -p "$HERE/release_assets"
for f in GX9LDR.BIN NOVAZH.BIN NOVALUTS.BIN GX9_NOVA_Loader.apk \
         gx9-nova-loader-macos-universal gx9-nova-loader-windows-x64.exe \
         gx9-nova-loader-linux-x64 gx9-nova-loader-linux-arm64; do
  if [ -f "$WS/_build/gx9_nova/$f" ]; then
    cp "$WS/_build/gx9_nova/$f" "$HERE/release_assets/"
  fi
done
for f in GX9-NOVA-v1.0.2.zip GX9-NOVA-v1.0.2.zip.sha256 \
         GX9-NOVA-v1.0.2A.zip GX9-NOVA-v1.0.2A.zip.sha256 \
         GX9-NOVA-v1.0.2C.zip GX9-NOVA-v1.0.2C.zip.sha256 \
         GX9-NOVA-v1.0.2D.zip GX9-NOVA-v1.0.2D.zip.sha256 \
         GX9-NOVA-v1.0.5A.zip GX9-NOVA-v1.0.5A.zip.sha256 \
         GX9-NOVA-v1.0.6A.zip GX9-NOVA-v1.0.6A.zip.sha256; do
  if [ -f "$WS/dist/$f" ]; then
    cp "$WS/dist/$f" "$HERE/release_assets/"
  fi
done
if [ -f "$WS/_build/gx9_nova/releases/1.0.2A/GX9LDR.BIN" ]; then
  cp "$WS/_build/gx9_nova/releases/1.0.2A/GX9LDR.BIN" "$HERE/release_assets/GX9LDR-v1.0.2A.BIN"
fi
if [ -f "$WS/_build/gx9_nova/releases/1.0.2C/GX9LDR.BIN" ]; then
  cp "$WS/_build/gx9_nova/releases/1.0.2C/GX9LDR.BIN" "$HERE/release_assets/GX9LDR-v1.0.2C.BIN"
fi
if [ -f "$WS/_build/gx9_nova/releases/1.0.2D/GX9LDR.BIN" ]; then
  cp "$WS/_build/gx9_nova/releases/1.0.2D/GX9LDR.BIN" "$HERE/release_assets/GX9LDR-v1.0.2D.BIN"
fi
if [ -f "$WS/_build/gx9_nova/releases/1.0.5A/GX9LDR.BIN" ]; then
  cp "$WS/_build/gx9_nova/releases/1.0.5A/GX9LDR.BIN" "$HERE/release_assets/GX9LDR-v1.0.5A.BIN"
fi
if [ -f "$WS/_build/gx9_nova/releases/1.0.6A/GX9LDR.BIN" ]; then
  cp "$WS/_build/gx9_nova/releases/1.0.6A/GX9LDR.BIN" "$HERE/release_assets/GX9LDR-v1.0.6A.BIN"
fi

echo "==> Running clean-room pre-push audit (checking for unexpected binaries)..."
BAD=$(find "$HERE" -path "$HERE/release_assets" -prune -o -path "$HERE/.git" -prune -o -type f \( -name "GX9__*.bin" -o -name "program*.bin" -o -name "*.img" -o -name "*.RW2" -o -name "*.keystore" -o -name "*.key" -o -name "*.pem" \) -print)
if [ -n "$BAD" ]; then
  echo "FATAL: Refusing sync — restricted file(s) detected:" >&2
  echo "$BAD" >&2
  exit 1
fi
echo "  [Clean-Room Gate] Verified 0 proprietary firmware, media, or key files in tracked paths."
echo "==> Done! Ready to review with 'git status' inside: $HERE"
