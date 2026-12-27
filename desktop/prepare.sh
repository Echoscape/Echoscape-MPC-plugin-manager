#!/bin/sh
# Copies the store page into the desktop app (catalog, art and screenshots; zips are downloaded live).
set -e
cd "$(dirname "$0")"
rm -rf app/web && mkdir -p app/web
cp ../index.html ../catalog.json app/web/
cp -r ../assets app/web/
mkdir -p app/web/plugins
for d in ../plugins/*/; do id=$(basename "$d"); mkdir -p "app/web/plugins/$id"; cp "$d"/*.png "$d"/*.jpg "app/web/plugins/$id/" 2>/dev/null || true; done
for d in ../android/*/; do id=$(basename "$d"); mkdir -p "app/web/android/$id"; cp "$d"/*.jpg "app/web/android/$id/" 2>/dev/null || true; done
echo "app/web ready"
