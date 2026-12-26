#!/bin/bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT_DIR="$ROOT/_build/gx9_nova"
STAGE="$OUT_DIR/android_build"

export JAVA_HOME="${JAVA_HOME:-/opt/homebrew/opt/openjdk@17}"
export PATH="$JAVA_HOME/bin:$PATH"

ANDROID_SDK="${ANDROID_SDK:-$HOME/Library/Android/sdk}"
BUILD_TOOLS="${BUILD_TOOLS:-$ANDROID_SDK/build-tools/36.0.0}"
PLATFORM_JAR="${PLATFORM_JAR:-$ANDROID_SDK/platforms/android-36/android.jar}"

AAPT2="$BUILD_TOOLS/aapt2"
D8="$BUILD_TOOLS/d8"
ZIPALIGN="$BUILD_TOOLS/zipalign"
APKSIGNER="$BUILD_TOOLS/apksigner"

for tool in "$JAVA_HOME/bin/javac" "$JAVA_HOME/bin/java" "$JAVA_HOME/bin/keytool" "$AAPT2" "$D8" "$ZIPALIGN" "$APKSIGNER" "$PLATFORM_JAR"; do
  if [ ! -e "$tool" ]; then
    echo "ERROR: missing required build tool: $tool" >&2
    exit 1
  fi
done

STUB_BIN="$HERE/firmware_bins/loader_stub_perm.bin"
if [ ! -f "$STUB_BIN" ] && [ -f "$ROOT/_build/gx9_perm_install/loader_stub_perm.bin" ]; then
  STUB_BIN="$ROOT/_build/gx9_perm_install/loader_stub_perm.bin"
fi
if [ ! -f "$STUB_BIN" ] && [ -f "$HERE/../perm_installer/payload/loader_stub_perm.bin" ]; then
  STUB_BIN="$HERE/../perm_installer/payload/loader_stub_perm.bin"
fi
COLD_BIN="$HERE/firmware_bins/cold_boot.bin"
if [ ! -f "$STUB_BIN" ]; then
  echo "ERROR: V2 loader_stub_perm.bin not found." >&2
  exit 1
fi
if [ ! -f "$COLD_BIN" ]; then
  echo "ERROR: $COLD_BIN not found." >&2
  exit 1
fi

rm -rf "$STAGE"
mkdir -p "$STAGE/test" "$STAGE/assets" "$STAGE/res_comp" "$STAGE/gen" "$STAGE/classes" "$STAGE/dex"

echo "==> [1/5] Cross-verifying Java Gx9Protocol against Python reference byte-for-byte..."
javac -d "$STAGE/test" \
  "$HERE/src/com/lumix/gx9novaloader/Gx9Protocol.java" \
  "$HERE/test/Gx9ProtocolSelfTest.java"

JAVA_OUT=$(java -cp "$STAGE/test" Gx9ProtocolSelfTest)
python3 - <<'PYEOF' "$ROOT" "$JAVA_OUT" "$STUB_BIN" "$COLD_BIN"
import hashlib, sys
from pathlib import Path

root = Path(sys.argv[1])
java_out = dict(line.split("=", 1) for line in sys.argv[2].strip().splitlines())
stub_b = Path(sys.argv[3]).read_bytes()
cold_b = Path(sys.argv[4]).read_bytes()

assert len(stub_b) == 1016 and hashlib.sha256(stub_b).hexdigest() == "5cd5f9bfa6137c4a88aac871a339ed43f07d7cdf44696748c13f3eaae71f1080", (
    f"Refusing non-V2 loader_stub_perm.bin (len={len(stub_b)}, sha256={hashlib.sha256(stub_b).hexdigest()})"
)
assert len(cold_b) == 136 and hashlib.sha256(cold_b).hexdigest() == "d2d07eb522b7b0e35eea02de134120bccb8fabf3b13bfe20e804c7b1e90bacab", (
    f"Unexpected cold_boot.bin (len={len(cold_b)})"
)

sys.path.insert(0, str(root / "nova-zh-cn" / "installer" / "project"))
sys.path.insert(0, str(root / "nova"))
from gx80_usb_probe import read_packet
from gx80_policy_probe import packet
from gx9_ram_inject import encode_thumb_bl, COLD_HOOK_ADDR, COLD_BOOT_ADDR, KEY_HOOK_ADDR, SERVICE

exp_bl = encode_thumb_bl(COLD_HOOK_ADDR, COLD_BOOT_ADDR).hex()
exp_perm_bl = encode_thumb_bl(KEY_HOOK_ADDR, 0x04762000).hex()
exp_rd = read_packet(SERVICE + 0x03F6D000).hex()
exp_wr = packet(SERVICE + 0x04762000, 0xB5F8).hex()

assert java_out["COLD_BL"] == exp_bl, f"COLD_BL mismatch: {java_out['COLD_BL']} != {exp_bl}"
assert java_out["PERM_BL_V2"] == exp_perm_bl and exp_perm_bl == "acf1f5f1", f"PERM_BL_V2 mismatch: {java_out['PERM_BL_V2']}"
assert java_out["STUB_JUMP_V2"] == "dff800f001207604", f"STUB_JUMP_V2 mismatch: {java_out['STUB_JUMP_V2']}"
assert java_out["READ_PKT"] == exp_rd, f"READ_PKT mismatch!"
assert java_out["WRITE_PKT"] == exp_wr, f"WRITE_PKT mismatch: {java_out['WRITE_PKT']} != {exp_wr}"
print("  [Protocol & V2 Payload Gate] Verified 100% V2 (0x04762000, 1016B, sha256=5cd5f9bf...) & protocol parity")
PYEOF

echo "==> [2/5] Generating app icon & staging firmware assets..."
mkdir -p "$HERE/res/drawable"
python3 - <<'PYEOF' "$HERE/res/drawable/ic_launcher.png"
import struct, sys, zlib

W = H = 192
rows = []
for y in range(H):
    row = bytearray([0])
    for x in range(W):
        dx = abs(x - W // 2)
        dy = abs(y - H // 2)
        # Rounded dark square with amber border and centered lens ring
        in_box = max(dx, dy) <= 84 and (dx <= 60 or dy <= 60 or (dx - 60)**2 + (dy - 60)**2 <= 24**2)
        border = in_box and (max(dx, dy) >= 77 or (dx > 60 and dy > 60 and (dx - 60)**2 + (dy - 60)**2 >= 18**2))
        r2 = (x - W // 2)**2 + (y - H // 2)**2
        ring = (34**2 <= r2 <= 43**2) or (r2 <= 14**2)
        if not in_box:
            row.extend((0, 0, 0, 0))
        elif border or ring:
            row.extend((255, 196, 0, 255))
        else:
            row.extend((20, 20, 26, 255))
    rows.append(bytes(row))

def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

png = (
    b"\x89PNG\r\n\x1a\n"
    + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0))
    + chunk(b"IDAT", zlib.compress(b"".join(rows), 9))
    + chunk(b"IEND", b"")
)
open(sys.argv[1], "wb").write(png)
PYEOF

cp "$STUB_BIN" "$STAGE/assets/loader_stub_perm.bin"
cp "$COLD_BIN" "$STAGE/assets/cold_boot.bin"

echo "==> [3/5] Compiling resources & Java sources..."
"$AAPT2" compile --dir "$HERE/res" -o "$STAGE/res_comp/res.zip"
"$AAPT2" link \
  -I "$PLATFORM_JAR" \
  --manifest "$HERE/AndroidManifest.xml" \
  -A "$STAGE/assets" \
  --java "$STAGE/gen" \
  -o "$STAGE/unaligned.apk" \
  "$STAGE/res_comp/res.zip"

javac --release 11 -encoding UTF-8 -cp "$PLATFORM_JAR" -d "$STAGE/classes" \
  "$STAGE/gen/com/lumix/gx9novaloader/R.java" \
  "$HERE/src/com/lumix/gx9novaloader/Gx9Protocol.java" \
  "$HERE/src/com/lumix/gx9novaloader/Gx9UsbTransport.java" \
  "$HERE/src/com/lumix/gx9novaloader/MainActivity.java"

echo "==> [4/5] Building classes.dex & packaging APK..."
"$D8" --min-api 24 --lib "$PLATFORM_JAR" --output "$STAGE/dex" $(find "$STAGE/classes" -name "*.class")

python3 - <<'PYEOF' "$STAGE/unaligned.apk" "$STAGE/dex/classes.dex"
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "a", compression=zipfile.ZIP_DEFLATED) as zf:
    zf.write(sys.argv[2], "classes.dex")
PYEOF

"$ZIPALIGN" -f -p 4 "$STAGE/unaligned.apk" "$STAGE/aligned.apk"

echo "==> [5/5] Signing & verifying GX9_NOVA_Loader.apk..."
KS="$OUT_DIR/gx9_loader_debug.jks"
if [ ! -f "$KS" ]; then
  keytool -genkeypair -noprompt \
    -keystore "$KS" -storepass android -keypass android \
    -alias gx9loader -keyalg RSA -keysize 2048 -validity 10000 \
    -dname "CN=GX9 NOVA Loader, OU=Community, O=LUMIX, L=Local, S=Local, C=CN"
fi

APK_OUT="$OUT_DIR/GX9_NOVA_Loader.apk"
"$APKSIGNER" sign \
  --ks "$KS" --ks-key-alias gx9loader --ks-pass pass:android --key-pass pass:android \
  --out "$APK_OUT" "$STAGE/aligned.apk"

"$APKSIGNER" verify --verbose "$APK_OUT"
"$AAPT2" dump badging "$APK_OUT" | head -n 6
ls -lh "$APK_OUT"
echo "APK_BUILD_SUCCESS: $APK_OUT"
