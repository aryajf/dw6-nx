#!/usr/bin/bash
# Link the Switch NRO into output/switch/dw6-nx/. Run tools/build_code.sh first. usage: [DEKO=deko3d] tools/build_nro.sh [null|deko]   (default library: deko3dd, which checks every call and logs mistakes)
cd "$(dirname "$0")/.." || exit 1
D=$PWD/toolchain/msys64/opt/devkitpro; B=$D/devkitA64/bin/aarch64-none-elf; T=$D/tools/bin; GPU=${1:-null}
export DEVKITPRO=$(cygpath -m "$D"); export TMP=$(cygpath -m "${TEMP:-/tmp}"); mkdir -p build/a64/rt output/switch/dw6-nx; rm -f build/a64/rt/*.o
ARCH="-mcpu=cortex-a57+crc+crypto -mtp=soft -fPIE"
V=$(tr -d "\r\n" < VERSION); S=$(date +%m%d-%H%M)   # the ELF of every build is kept: prof/*.txt and crash addresses from the console need the one they came from
for f in bridge_a64 core win32 d3d9 input dsound movie patches overlay overhaul detail options lang mods render_thread buttons launcher updater ${GPU}_gpu plat_nx; do
  P=; [ $f = bridge_a64 ] && P=-DGUEST_PINNED; "$B-g++.exe" $P -DBUILD_STAMP="\"$S\"" -DDW6_VERSION="\"$V\"" -std=gnu++20 -O2 -g1 $ARCH -D__SWITCH__ -fno-strict-aliasing -fwrapv -ffp-contract=off -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers -Iruntime/include -I"$D/libnx/include" -I"$D/portlibs/switch/include" -c runtime/src/$f.cpp -o build/a64/rt/$f.o || { echo "FAIL $f"; touch build/a64/rt/failed; } &
done; wait; [ -e build/a64/rt/failed ] && { rm build/a64/rt/failed; exit 1; }
"$B-g++.exe" -specs="$(cygpath -m "$D")/libnx/switch.specs" $ARCH -Wl,-Map,build/a64/dw6-nx.map build/a64/rt/*.o build/a64/code/*.o -L"$D/libnx/lib" -L"$D/portlibs/switch/lib" -lcurl -lavformat -lavcodec -lswscale -lswresample -lavutil -ldav1d -lbz2 -lz -l${DEKO:-deko3dd} -lnx -lm -o build/a64/dw6-nx.elf || exit 1
mkdir -p build/a64/elf; cp build/a64/dw6-nx.elf "build/a64/elf/$S.elf"
R=build/a64/romfs; rm -rf $R; mkdir -p $R; cp assets/launcher/{menu.jpg,menu_blank.jpg,splash.jpg,*.png,*.txt} assets/main-menu.mp3 output/switch/dw6-nx/shaders.pak $R/ || exit 1
"$T/nacptool.exe" --create "Dynasty Warriors 6" "Javscode" "$V" build/a64/dw6-nx.nacp
"$T/elf2nro.exe" build/a64/dw6-nx.elf output/switch/dw6-nx/dw6-nx.nro --nacp=build/a64/dw6-nx.nacp --icon=assets/launcher/icon.jpg --romfsdir=$R && ls -la output/switch/dw6-nx/dw6-nx.nro && "$B-size.exe" build/a64/dw6-nx.elf
