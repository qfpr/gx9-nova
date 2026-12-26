#!/bin/bash
# Build zero-dependency, zero-Panasonic-byte USB tools for all 4 desktop platforms:
#   1. macOS Universal 2 (arm64 + x86_64, native IOKit)
#   2. Windows x64 (.exe, native WinUSB + SetupAPI)
#   3. Linux x64 (static musl ELF, native usbdevfs)
#   4. Linux ARM64 (static musl ELF, native usbdevfs)
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
BIN_DIR="$ROOT/bin"
mkdir -p "$BIN_DIR"

echo "==> [1/4] Building macOS Universal 2 (arm64 + x86_64, native IOKit)..."
MAC_BIN="$BIN_DIR/gx9-perm-tool-macos-universal"
clang -O2 -Wall -Wextra -Werror -std=c99 \
  -arch arm64 -arch x86_64 -mmacosx-version-min=11.0 \
  -I"$HERE" \
  "$HERE/gx9_perm_tool.c" "$HERE/usb_macos.c" \
  -framework IOKit -framework CoreFoundation \
  -o "$MAC_BIN"
strip -x "$MAC_BIN" 2>/dev/null || true
lipo -info "$MAC_BIN"
"$MAC_BIN" --self-test

ZIG=${ZIG:-$(command -v zig || true)}
if [ -z "$ZIG" ] && [ -x /opt/homebrew/bin/zig ]; then
  ZIG=/opt/homebrew/bin/zig
fi

if [ -z "$ZIG" ]; then
  echo "ERROR: 'zig' is required to cross-compile Windows/Linux static binaries." >&2
  exit 1
fi

export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-/tmp/zig-cache}"
export ZIG_LOCAL_CACHE_DIR="${ZIG_LOCAL_CACHE_DIR:-/tmp/zig-local-cache}"

echo "==> [2/4] Building Windows x64 (.exe, native WinUSB + SetupAPI)..."
WIN_BIN="$BIN_DIR/gx9-perm-tool-windows-x64.exe"
"$ZIG" cc -target x86_64-windows-gnu -O2 -Wall -Wextra -Werror -std=c99 -s \
  -I"$HERE" \
  "$HERE/gx9_perm_tool.c" "$HERE/usb_windows.c" \
  -lsetupapi -lwinusb \
  -o "$WIN_BIN"

echo "==> [3/4] Building Linux x64 (static musl ELF, native usbdevfs)..."
LIN64_BIN="$BIN_DIR/gx9-perm-tool-linux-x64"
"$ZIG" cc -target x86_64-linux-musl -O2 -Wall -Wextra -Werror -std=c99 -static -s \
  -I"$HERE" \
  "$HERE/gx9_perm_tool.c" "$HERE/usb_linux.c" \
  -o "$LIN64_BIN"

echo "==> [4/4] Building Linux ARM64 (static musl ELF, native usbdevfs)..."
LINARM_BIN="$BIN_DIR/gx9-perm-tool-linux-arm64"
"$ZIG" cc -target aarch64-linux-musl -O2 -Wall -Wextra -Werror -std=c99 -static -s \
  -I"$HERE" \
  "$HERE/gx9_perm_tool.c" "$HERE/usb_linux.c" \
  -o "$LINARM_BIN"

ls -lh "$MAC_BIN" "$WIN_BIN" "$LIN64_BIN" "$LINARM_BIN"
