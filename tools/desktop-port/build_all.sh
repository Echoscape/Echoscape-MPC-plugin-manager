#!/bin/sh
# Builds CLAP + VST3 for every plugin in plugins.json.
#   sh build_all.sh <plugsrc> <out> [windows|linux]
# plugsrc: the folder holding the plugin repos. Windows builds need mingw-w64 (x86_64-w64-mingw32-g++).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$1" && pwd); OUT=$2; TARGET=${3:-windows}
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
export CPM_SOURCE_CACHE=${CPM_SOURCE_CACHE:-$OUT/.cpm}
python3 - "$HERE/plugins.json" "$SRC" <<'PY' > "$OUT/.list"
import json, sys
for p in json.load(open(sys.argv[1]))["plugins"]:
    inc = ";".join(sys.argv[2] + "/" + i for i in p.get("include", []))
    print("\t".join([p["slug"], p["name"], sys.argv[2] + "/" + p["src"], str(p["instrument"]), p["features"], p.get("description", ""), p.get("content", "Content"), inc]))
PY
while IFS="$(printf '\t')" read -r slug name src inst feat desc content inc; do
  ver=$(python3 -c "import json,os,sys;d=os.path.dirname(sys.argv[1]);[print(json.load(open(os.path.join(c,'plugin.json')))['version']) or exit() for c in (d, os.path.dirname(d), os.path.dirname(os.path.dirname(d))) if os.path.exists(os.path.join(c,'plugin.json'))]" "$src")
  B="$OUT/build-$TARGET/$slug"; mkdir -p "$OUT/build-$TARGET"
  TC=""; [ "$TARGET" = windows ] && TC="-DCMAKE_TOOLCHAIN_FILE=$HERE/cmake/mingw-w64-x86_64.cmake"
  echo "== $name $ver ($TARGET)"
  cmake -S "$HERE" -B "$B" $TC -DCMAKE_BUILD_TYPE=Release -DPLUGIN_SRC="$src" -DPRODUCT_NAME="$name" -DPLUGIN_SLUG="$slug" \
    -DPLUGIN_VERSION="$ver" -DECHO_IS_INSTRUMENT="$inst" -DECHO_FEATURES="$feat" -DECHO_DESCRIPTION="$desc" -DECHO_CONTENT_DIRS="$content" \
    -DPLUGIN_INCLUDES="$inc" > "$B.cfg.log" 2>&1 || { echo "   configure failed: $B.cfg.log"; continue; }
  cmake --build "$B" -j"$(nproc)" > "$B.build.log" 2>&1 && echo "   ok" || echo "   build failed: $B.build.log"
done < "$OUT/.list"
