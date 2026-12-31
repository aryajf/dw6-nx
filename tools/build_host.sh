#!/usr/bin/bash
# Build the PC test host (real Direct3D 9) from the same translated code. usage: tools/build_host.sh [jobs]
cd "$(dirname "$0")/.." || exit 1
export PATH=$PWD/toolchain/msys64/ucrt64/bin:$PATH TMP=$(cygpath -m "${TEMP:-/tmp}"); mkdir -p build/host/code build/host/rt
one() { d=$1; f=$2; o=build/host/$d/$(basename "$f" .cpp).o; shift 2; [ "$o" -nt "$f" ] && [ "$o" -nt runtime/include/guest.h ] && [ "$o" -nt runtime/include/guest_code.h ] && { [ "$o" -nt runtime/include/native.h ] || ! grep -q native.h "$f"; } && { [ $d = code ] || [ "$o" -nt runtime/include/host.h -a "$o" -nt runtime/include/gpu.h -a "$o" -nt VERSION -a "$o" -nt runtime/include/launcher.h -a "$o" -nt runtime/include/options.h -a "$o" -nt runtime/src/post.h ]; } ||
  clang++ -std=gnu++20 -g1 -fno-strict-aliasing -fwrapv -ffp-contract=off -Iruntime/include -Ibuild/gen "$@" -c "$f" -o "$o" || { rm -f "$o"; echo "FAIL $f"; }; }
export -f one; s=$SECONDS
rm -f build/host/rt/null_gpu.o; export V=$(tr -d "\r\n" < VERSION)
mkdir -p build/romfs; cp assets/launcher/{*.jpg,*.png,*.txt} assets/main-menu.mp3 build/romfs/   # what the launcher reads
for o in build/host/code/*.o; do [ -e "build/gen/$(basename "$o" .o).cpp" ] || rm -f "$o"; done
ls runtime/src/{core,win32,d3d9,input,dsound,movie,patches,overlay,overhaul,detail,options,lang,mods,render_thread,buttons,launcher,updater,d3d9_gpu,plat_win}.cpp | xargs -P "${1:-4}" -I{} bash -c 'one rt {} -O1 -DDW6_VERSION=\"$V\" -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers'
ls build/gen/*.cpp | xargs -P "${1:-4}" -I{} bash -c 'one code {} -O1 -w -DGUEST_CHECK_RET'
clang++ -static -fuse-ld=lld build/host/rt/*.o build/host/code/*.o -Wl,--stack,8388608 -o build/host/dw6host.exe -ld3d9 -lgdi32 -luser32 -lwinmm toolchain/msys64/ucrt64/lib/lib{avformat,avcodec,swscale,swresample,avutil,curl}.dll.a && echo "dw6host.exe ready, $((SECONDS - s)) s"
