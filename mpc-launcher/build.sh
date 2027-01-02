#!/bin/sh
# Builds the ECHOSCAPE Store launcher for MPC OS 3.11.
#   sh build.sh            -> dist/Launchers/ECHOSCAPE Store/ and dist/ECHOSCAPE-Store-Launcher-<version>.zip
#   STORE_BASE=<https address ending in /> VERSION=1.0.4-test sh build.sh   a trial build that reads another copy of the store
#   sh build.sh --test     also builds the x86-64 program that test/run.py uses (never in the zip)
# Needs: zig 0.13 (pip install ziglang==0.13.0), python3 with cairocffi and Pillow, git (fetches mbedTLS once).
# One static program per processor: arm64 (Live III, XL, One G2, Key 37 G2) and arm32 (the other models).
set -e
cd "$(dirname "$0")"
ZIG=${ZIG:-python3 -m ziglang}
VERSION=${VERSION:-1.0.4}
P=../mpc-plugin; MB=$P/third_party/mbedtls; G=build/gen
OUT="dist/Launchers/ECHOSCAPE Store"
[ -d $MB/library ] || {
  git clone -q -c advice.detachedHead=false --depth 1 --branch v3.6.8 https://github.com/Mbed-TLS/mbedtls $MB.src
  mkdir -p $MB && cp -r $MB.src/include $MB.src/library $MB.src/LICENSE $MB/ && rm -rf $MB.src
}
rm -rf dist $G && mkdir -p "$OUT/bin" "$OUT/tiles" $G/skin
printf '<?xml version="1.0"?><fontconfig><dir>%s/fonts</dir><cachedir>%s/build/fc</cachedir></fontconfig>' "$PWD" "$PWD" > $G/fonts.conf
FONTCONFIG_FILE=$PWD/$G/fonts.conf THUMBS_H=$PWD/$G/store_thumbs.h python3 $P/skin/gen_skin.py ../catalog.json ../plugins $G/skin
python3 tools/gen_assets.py "$G/skin/Plugin Skins" fonts "$OUT/bin/store.dat" $G/skin_gen.h
python3 tools/gen_tiles.py $P/skin/assets/logo-128.png fonts/TitilliumWeb-Bold.ttf "$OUT/tiles"
build() {   # $1 target  $2 cpu  $3 output
  obj="build/$1"; mkdir -p "$obj"
  for f in $MB/library/*.c; do
    o="$obj/$(basename "$f" .c).o"
    [ "$o" -nt "$f" ] || echo "$f $o"
  done | xargs -r -n 2 -P "$(nproc)" sh -c "$ZIG cc -target $1 -mcpu=$2 -O2 -ffunction-sections -fdata-sections -I$MB/include -c \"\$0\" -o \"\$1\""
  $ZIG cc -target "$1" -mcpu="$2" -O2 -c $P/third_party/puff/puff.c -o "$obj/puff.o"
  $ZIG c++ -target "$1" -mcpu="$2" -std=c++17 ${STORE_BASE:+-DECHOSCAPE_STORE_BASE="\"$STORE_BASE\""} -O2 -static -ffunction-sections -fdata-sections -Wall -DVERSION="\"$VERSION\"" -DECHOSCAPE_THUMBS_H='"store_thumbs.h"' \
    -I$G -Isrc -I$P/src -I$P/third_party/puff -I$MB/include src/app.cpp "$obj"/*.o -o "$3" -Wl,--gc-sections -Wl,-s -pthread
}
build arm-linux-musleabihf cortex_a17 "$OUT/bin/store-arm32"
build aarch64-linux-musl   cortex_a55 "$OUT/bin/store-arm64"
[ "$1" != --test ] || build x86_64-linux-musl x86_64 build/store-x86_64
cp tile/launch.sh "$OUT/"; cp tile/idle.json tile/armed.json "$OUT/tiles/"; cp tile/idle.json "$OUT/launcher.json"; cp "$OUT/tiles/idle.png" "$OUT/button.png"
cp ../LICENSE "$OUT/LICENSE.txt"; cp LICENSES.txt fonts/OFL.txt "$OUT/"; cp INSTALL.txt dist/
(cd dist && zip -qr "ECHOSCAPE-Store-Launcher-$VERSION.zip" Launchers INSTALL.txt)
ls -la "$OUT/bin" dist
