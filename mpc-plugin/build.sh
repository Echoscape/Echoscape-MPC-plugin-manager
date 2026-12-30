#!/bin/sh
# Builds the ECHOSCAPE Plugin Store MPC plugin.
#   sh build.sh              -> dist/ECHOSCAPE - VST - Plugin Store/ and dist/plugin-store-<version>-mpc.zip
# Needs: zig (pip install ziglang, or ZIG=/path/to/zig), python3 with cairocffi and Pillow,
#        git (fetches mbedTLS 3.6 into third_party/ the first time).
# The skin's thumbnails come from the store's catalog: ../catalog.json and ../plugins/<id>/tile.png.
set -e
cd "$(dirname "$0")"
ZIG=${ZIG:-zig}
VERSION=1.1.3
OUT="dist/ECHOSCAPE - VST - Plugin Store"
CATALOG=${CATALOG:-../catalog.json}; TILES=${TILES:-../plugins}
[ -d third_party/mbedtls/library ] || {
  git clone -q -c advice.detachedHead=false --depth 1 --branch v3.6.8 https://github.com/Mbed-TLS/mbedtls third_party/mbedtls.src
  mkdir -p third_party/mbedtls && cp -r third_party/mbedtls.src/include third_party/mbedtls.src/library third_party/mbedtls.src/LICENSE third_party/mbedtls/
  rm -rf third_party/mbedtls.src
}
rm -rf "$OUT" && mkdir -p "$OUT/VST" "$OUT/Plugin Skins/browser_images" "$OUT/Content"
python3 skin/gen_skin.py "$CATALOG" "$TILES" "$OUT"
cp skin/assets/tile.png "$OUT/Plugin Skins/browser_images/soundsmode.png"
cp skin/assets/icon.png "$OUT/Plugin Skins/browser_images/trackedit.png"
cp plugin.json "$OUT/"
build() {   # $1 target  $2 cpu  $3 output name
  obj="build/$1"; mkdir -p "$obj"
  for f in third_party/mbedtls/library/*.c; do
    o="$obj/$(basename "$f" .c).o"
    [ "$o" -nt "$f" ] || $ZIG cc -target "$1" -mcpu="$2" -O2 -fPIC -ffunction-sections -fdata-sections -Ithird_party/mbedtls/include -c "$f" -o "$o"
  done
  $ZIG cc -target "$1" -mcpu="$2" -O2 -fPIC -c third_party/puff/puff.c -o "$obj/puff.o"
  $ZIG c++ -target "$1" -mcpu="$2" -std=c++17 -O2 -D_FILE_OFFSET_BITS=64 -fPIC -shared -fvisibility=hidden -fvisibility-inlines-hidden \
    -ffunction-sections -fdata-sections -Iframework -Isrc -Ithird_party/puff -Ithird_party/mbedtls/include \
    src/PluginStore.cpp "$obj"/*.o -o "$OUT/VST/$3" \
    -Wl,--gc-sections -Wl,-s -Wl,--version-script=exports.map -pthread
}
build arm-linux-gnueabihf.2.31 cortex_a17 plugin-store-arm32.so
build aarch64-linux-gnu.2.31   cortex_a55 plugin-store-arm64.so
cp INSTALL.txt dist/ 2>/dev/null || true
(cd dist && rm -f "plugin-store-$VERSION-mpc.zip" && zip -qr "plugin-store-$VERSION-mpc.zip" "ECHOSCAPE - VST - Plugin Store")
echo "Built dist/plugin-store-$VERSION-mpc.zip"
