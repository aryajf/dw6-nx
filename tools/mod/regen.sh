#!/usr/bin/bash
# Everything from the mod's sources to the translated code. usage: tools/mod/regen.sh [content folder, default output/switch/dw6-nx]
# 1. the features are ported and compiled to build/mod/ovl.dll; 2. the unpatched game is translated with it and its start runs once on the PC,
# which records every change to the game's code (build/mod/snapshot.txt); 3. the patched game is translated. The mods folder must be complete.
cd "$(dirname "$0")/../.." || exit 1
export PATH=$PWD/toolchain/msys64/ucrt64/bin:$PATH TMP=$(cygpath -m "${TEMP:-/tmp}"); PY=toolchain/venv/Scripts/python.exe; G="GAME/Dynasty Warriors 6/DW6_WIN.exe"; O=${1:-output/switch/dw6-nx}; S=build/mod/snapshot.txt
gen() { "$PY" tools/recomp/analyze.py "$G" build/analysis.json | grep -E '^functions' && "$PY" tools/recomp/emit.py "$G" build/analysis.json build/gen | head -2 && bash tools/build_host.sh 7 | tail -4; }
"$PY" tools/mod/port.py && bash tools/mod/build.sh 7 || exit 1
[ -e "$O/mods/ui/outfit_diamonds.g1t" ] || { mkdir -p "$O/mods/ui"; clang++ -std=gnu++20 -DUNICODE build/mod/diamonds.cpp -o build/mod/diamonds.exe -static -lgdiplus -lgdi32 -lole32 && build/mod/diamonds.exe "$O/mods/ui/outfit_diamonds.g1t"; } || exit 1
D=$(sha1sum build/mod/ovl.dll | cut -c1-40); [ "$(cat $S.for 2>/dev/null)" = "$D" ] && { echo "snapshot is current"; gen; exit; }
gen; mkdir -p build/play/snap/save; mv -f $S $S.old 2>/dev/null
DW6_SNAP=$S timeout 60 build/host/dw6host.exe "$O" 10 build/play/snap; [ -s $S ] || { tail -20 build/play/snap/dw6-nx.log; exit 1; }
echo "$D" > $S.for; gen
"$PY" tools/mod/check.py
