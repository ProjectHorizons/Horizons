#!/bin/bash
# The mods every package carries (runtime/src/mod_fetch.cpp): the pt-BR fan translation (shipped in assets/mods/, with
# its author's permission) and tmouh's SpeedFix (assets/mods/speedfix60: NookKit patches of only the values it changes,
# docs/NATIVE60.md). Each zip is checked against its SHA-256 below and extracted into <dest>/mods/<name>/, each folder
# copied there, and <dest>/mods/bundle.txt lists them: the bundle's version (the zips' and folders' hashes), then every
# file. Downloaded zips are kept in private/mods_cache/.
#
# usage: tools/bundle_mods.sh <dest>      (a package's folder: beside the player, the app's Resources, the APK's assets)
# To change a mod: replace its zip in assets/mods/ (or upload it to the "mods" release) and put its SHA-256 here, or
# change its folder in assets/mods/.
cd "$(dirname "$0")/.." || exit 1
set -e
DEST=${1:?usage: tools/bundle_mods.sh <dest>}
URL=https://github.com/Nycolazs/ACNHRecomp/releases/download/mods
MODS="ptbr:ACNHRecomp-ptbr-mod.zip:804a7d85e06afcc4af69025f37266dc86e3ff95e7ebef11a6edbf7a34b3528f4"
FOLDERS="speedfix60"
CACHE=private/mods_cache
mkdir -p "$CACHE" "$DEST/mods"
sha() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi | cut -d' ' -f1; }
VERSION=
for m in $MODS; do
  IFS=: read -r name zip sum <<<"$m"
  src=assets/mods/$zip
  if [ ! -f "$src" ]; then
    src=$CACHE/$zip
    if [ ! -f "$src" ] || [ "$(sha "$src")" != "$sum" ]; then
      curl -fsSL --retry 3 -o "$src.part" "$URL/$zip"
      mv "$src.part" "$src"
    fi
  fi
  [ "$(sha "$src")" = "$sum" ] || { echo "$src: not the expected file (SHA-256 $(sha "$src"))"; exit 1; }
  rm -rf "${DEST:?}/mods/$name"
  if command -v unzip >/dev/null; then unzip -q -o "$src" -d "$DEST/mods"
  else 7z x -y -bso0 -o"$DEST/mods" "$src"; fi  # Git for Windows 2.56 no longer ships unzip
  [ -d "$DEST/mods/$name/romfs" ] || { echo "$zip: no $name/romfs inside"; exit 1; }
  VERSION="$VERSION${sum:0:8}"
done
for name in $FOLDERS; do
  [ -d "assets/mods/$name/romfs" ] || { echo "assets/mods/$name: no romfs inside"; exit 1; }
  rm -rf "${DEST:?}/mods/$name"
  cp -R "assets/mods/$name" "$DEST/mods/"
  sum=$(cd assets/mods && find "$name" -type f | LC_ALL=C sort | while read -r f; do echo "$(sha "$f") $f"; done | sha)
  VERSION="$VERSION${sum:0:8}"
done
find "$DEST/mods" -name .DS_Store -delete
{
  echo "$VERSION"
  (cd "$DEST/mods" && find . -type f ! -name bundle.txt | sed 's|^\./||' | LC_ALL=C sort)
} > "$DEST/mods/bundle.txt"
echo "mods: $(($(wc -l < "$DEST/mods/bundle.txt") - 1)) files in $DEST/mods (bundle $VERSION)"
