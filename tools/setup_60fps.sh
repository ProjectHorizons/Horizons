#!/bin/bash
# Native 45, 60 and 120 FPS for ACNH 3.0.3: the game's logic at that many updates a second with every per-update amount
# rescaled, so it plays at its normal speed (Settings > Video > Frame rate).
#
# The rescaling is tmouh's "ACNH 60 FPS + SpeedFix" (https://github.com/tmouh/acnh-60fps, CC BY-NC 4.0), one per rate:
# code and data words for main 3.0.3 (prepare/recomp/acnh/speedfix<rate>.pchtxt), values in romfs/Pack/StaticParam.pack
# and three villager tables (speedfix<rate>.romfs), each measured against the 30 FPS game. This script builds the
# parameter files from your own dump into mods/speedfix<rate>/, as the preparation does, and recompiles main with the
# three patches, each a body of its own of every function it changes (recomp --variant): one build plays at 30, 45, 60
# or 120, picked in the settings.
#
# usage: tools/setup_60fps.sh            (needs the game set up by tools/setup_acnh.py first)
cd "$(dirname "$0")/.." || exit 1
set -e
P=private
G=$P/acnh
PY=$P/venv/bin/python
[ -x "$P/venv/Scripts/python.exe" ] && PY=$P/venv/Scripts/python.exe  # Windows (Git Bash)
A=prepare/recomp/acnh
say() { printf '\n== %s\n' "$*"; }

[ -f "$G/exefs/main" ] && [ -d "$G/extract/romfs" ] || { echo "run tools/setup_acnh.py first"; exit 1; }
id=$("$PY" -c "print(open('$G/exefs/main','rb').read(0x50)[0x40:0x50].hex().upper())")
[ "$id" = FF1D1C05670DB6021C85B624A710B963 ] || { echo "main is not 3.0.3's (build id $id)"; exit 1; }

rm -f "$G/speedfix_main.pchtxt"  # the 60 FPS patch's name before the other rates
for rate in 45 60 120; do
  say "$rate FPS: parameter files (from your dump) -> $G/mods/speedfix$rate/romfs"
  rm -rf "$G/mods/speedfix$rate"
  # prepare.cpp speedfix_romfs: "@file <path> <size> <sha256>", then "<offset> <bytes>"
  "$PY" -I - "$A/speedfix$rate.romfs" "$G/extract/romfs" "$G/mods/speedfix$rate/romfs" <<'PY'
import hashlib, os, sys
text, romfs, out = sys.argv[1:]
files, cur = {}, None
for line in open(text, encoding="utf-8"):
    w = line.split("//")[0].split()
    if not w:
        continue
    if w[0] == "@file":
        cur = bytearray(open(os.path.join(romfs, w[1]), "rb").read())
        if len(cur) != int(w[2]) or hashlib.sha256(cur).hexdigest() != w[3]:
            sys.exit(f"{w[1]} is not the file the SpeedFix was made for")
        files[w[1]] = cur
    else:
        at, data = int(w[0], 16), bytes.fromhex(w[1])
        cur[at:at + len(data)] = data
for rel, data in files.items():
    os.makedirs(os.path.dirname(os.path.join(out, rel)), exist_ok=True)
    open(os.path.join(out, rel), "wb").write(data)
PY
  cp "$A/speedfix$rate.pchtxt" "$G/speedfix$rate.pchtxt"
done

say "recompile main with the 45, 60 and 120 FPS variants, then build"
FORCE=recomp "$PY" tools/setup_acnh.py  # it passes the variants to the recompiler when speedfix<rate>.pchtxt are there
echo
echo "Done. Settings > Video > Frame rate > 45, 60 or 120 (video.frame_rate in $G/config.ini), then restart the game."
