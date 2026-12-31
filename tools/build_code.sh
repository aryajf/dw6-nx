#!/usr/bin/bash
# Compile the translated game code for the Switch (Cortex-A57). Only changed shards are rebuilt.
# usage: tools/build_code.sh [jobs]
cd "$(dirname "$0")/.." || exit 1
export CXX=$PWD/toolchain/msys64/opt/devkitpro/devkitA64/bin/aarch64-none-elf-g++.exe TMP=$(cygpath -m "${TEMP:-/tmp}")
export FLAGS="-DGUEST_PINNED -std=gnu++20 -O2 -mcpu=cortex-a57+crc+crypto -mtp=soft -fPIE -fno-strict-aliasing -fwrapv -ffp-contract=off -fno-exceptions -fno-rtti -fno-asynchronous-unwind-tables -w -Iruntime/include -Ibuild/gen"
mkdir -p build/a64/code
one() { o=build/a64/code/$(basename "$1" .cpp).o
  [ "$o" -nt "$1" ] && [ "$o" -nt runtime/include/guest.h ] && [ "$o" -nt runtime/include/guest_code.h ] && { [ "$o" -nt runtime/include/native.h ] || ! grep -q native.h "$1"; } || "$CXX" $FLAGS -c "$1" -o "$o" || { rm -f "$o"; echo "FAIL $1"; }; }
export -f one
for o in build/a64/code/*.o; do [ -e "build/gen/$(basename "$o" .o).cpp" ] || rm -f "$o"; done
s=$SECONDS; ls build/gen/*.cpp | xargs -P "${1:-4}" -I{} bash -c 'one {}'
echo "objects $(ls build/a64/code/*.o | wc -l) of $(ls build/gen/*.cpp | wc -l), $((SECONDS - s)) s"
