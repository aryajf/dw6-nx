#!/usr/bin/bash
# Run one scripted session on the PC (build first with build_host.sh); several can run at the same time.
# usage: tools/play.sh <name> <seconds> "<pad script, see plat_win.cpp>" [screenshot every ms]     results: build/play/<name>/
cd "$(dirname "$0")/.." || exit 1
export PATH=$PWD/toolchain/msys64/ucrt64/bin:$PATH   # FFmpeg for the movies
W=build/play/$1; mkdir -p "$W/save" "$W/shaders" "$W/shots"; rm -f "$W"/shots/*.bmp
[ -z "$DW6_INI" ] || { rm -rf "$W/save"; mkdir "$W/save"; tr " " "\n" <<< "$DW6_INI" > "$W/dw6-nx.ini"; }   # DW6_INI="name=value ...": fresh settings
DW6_PAD="$3" DW6_SHOT=${4:-0} timeout $(($2 + 15)) build/host/dw6host.exe "${GAME_DIR:-GAME/Dynasty Warriors 6}" "$2" "$W" >/dev/null
echo "$1: exit $?, $(ls "$W/shaders" | wc -l) shaders, last: $(tail -1 "$W/dw6-nx.log" | cut -c1-150)"
grep -E "TRAP|host fault|failed" "$W/dw6-nx.log" | head -5 | cut -c1-300
[ "${4:-0}" = 0 ] || toolchain/venv/Scripts/python.exe tools/contact.py "$W" 6 4
