#!/usr/bin/bash
# Boot test on the PC. usage: tools/cycle.sh [seconds] [gen]   gen = redo analysis and translation first
cd "$(dirname "$0")/.." || exit 1
PY=toolchain/venv/Scripts/python.exe; G="GAME/Dynasty Warriors 6"; mkdir -p build/run/save build/run/shaders build/run/shots; rm -f build/run/shots/*.bmp
if [ "$2" = gen ]; then
  "$PY" tools/recomp/analyze.py "$G/DW6_WIN.exe" build/analysis.json | grep -E '^(functions|unexplained|empty)' || exit 1
  "$PY" tools/recomp/emit.py "$G/DW6_WIN.exe" build/analysis.json build/gen | head -2; [ "${PIPESTATUS[0]}" = 0 ] || exit 1
fi
bash tools/build_host.sh 6 | tail -4; [ "${PIPESTATUS[0]}" = 0 ] || exit 1
timeout $((${1:-15} + 15)) build/host/dw6host.exe "$G" "${1:-15}" build/run; echo "exit $?, $(wc -l < build/run/dw6-nx.log) log lines, $(ls build/run/shaders | wc -l) shaders seen"
grep -vE 'GetProcAddress|open failed: .*inputmap' build/run/dw6-nx.log | tail -n +4 | awk '{k=$0; sub(/^\[[^]]*\] /,"",k)} !s[k]++' | head -"${LINES_MAX:-55}" | cut -c1-250
grep -q 'host backtrace' build/run/dw6-nx.log && "$PY" tools/symbolize.py | grep -v '^ <' | tail -1 | cut -c1-600
true
