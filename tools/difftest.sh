#!/usr/bin/bash
# Compare translated functions with Unicorn. usage: tools/difftest.sh [functions] [seed] [rounds] [a64]
# "native" instead of a number tests the hand-written functions of native.h, with fitting arguments: tools/difftest.sh native 1 200 [a64]
cd "$(dirname "$0")/.." || exit 1
export PATH=$PWD/toolchain/msys64/ucrt64/bin:$PATH TMP=$(cygpath -m "${TEMP:-/tmp}")
PY=toolchain/venv/Scripts/python.exe; EXE="GAME/Dynasty Warriors 6/DW6_WIN.exe"; D=build/difftest_$2$4; PLAIN=--plain; [ "$1" != native ] || { D=${D}_native; PLAIN=; export NATIVE_TEST=1; }; rm -rf "$D"; mkdir -p "$D/gen"
"$PY" tools/recomp/difftest.py pick "$EXE" build/analysis.json "${1:-400}" "${2:-1}" > "$D/f.txt" || exit 1
PYTHONPATH=tools/recomp "$PY" "${EMIT:-tools/recomp/emit.py}" "$EXE" build/analysis.json "$D/gen" --only "$("$PY" -c "import json,sys;print(','.join('%x'%x for x in json.load(open(sys.argv[1]))['emit']),end='')" "$D/f.txt")" --span 0x20000 $PLAIN | head -2
if [ "$1" = native ]; then                 # what the originals would call is never reached
  { echo '#include "guest_code.h"'; grep -oh "^void f_[0-9a-f]*(CPU);" "$D"/gen/code_*.cpp | sort -u | while read -r l; do n=${l#void f_}; n=${n%%(*}; grep -q "f_$n}" "$D/gen/table.cpp" || echo "void f_$n(CPU) { guest_trap(c, 0x$n, \"stub\"); }"; done; } > "$D/gen/stubs.cpp"
fi
if [ "$4" = a64 ]; then                    # the Switch build of the code, with the flags of build_code.sh, run in Unicorn's AArch64
  B=$PWD/toolchain/msys64/opt/devkitpro; export DEVKITPRO=$(cygpath -m "$B"); X=$B/devkitA64/bin/aarch64-none-elf-g++.exe
  F="-std=gnu++20 -O2 -mcpu=cortex-a57+crc+crypto -mtp=soft -fno-strict-aliasing -fwrapv -ffp-contract=off -fno-exceptions -fno-rtti -fno-asynchronous-unwind-tables -w -I${INC:-runtime/include}"; GEN=-DGUEST_PINNED; H="runtime/test/difftest_host.cpp runtime/src/bridge_a64.cpp"; [ -z "$INC" ] || { GEN=; H=$INC/difftest_host.cpp; }
  ls "$D"/gen/*.cpp $H | xargs -P 4 -I{} bash -c 'case {} in *difftest_host*) G=;; *) G='$GEN';; esac; "'"$X"'" '"$F"' $G -c "{}" -o "'"$D"'/$(basename "{}" .cpp).o"'
  "$X" -static -nostartfiles -Wl,-e,test_call,-Ttext=0x10000000 "$D"/*.o -lm -lc -o "$D/t.elf" || exit 1; L=$D/t.elf
else
  ls "$D"/gen/*.cpp runtime/test/difftest_host.cpp | xargs -P 4 -I{} bash -c 'clang++ -std=gnu++20 -O1 -w -fno-strict-aliasing -fwrapv -ffp-contract=off -Iruntime/include -c "{}" -o "'"$D"'/$(basename "{}" .cpp).o"'
  clang++ -shared -static -fuse-ld=lld "$D"/*.o -o "$D/t.dll" || exit 1; L=$D/t.dll
fi
"$PY" tools/recomp/difftest.py run "$EXE" build/analysis.json "$L" "$D/f.txt" "${3:-3}" | tail -"${LINES_MAX:-14}"
