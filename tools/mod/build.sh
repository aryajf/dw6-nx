#!/usr/bin/bash
# Compile the game features of the DW6 Overhaul mod to a 32-bit x86 module (build/mod/ovl.dll) that is translated together with the game.
cd "$(dirname "$0")/../.." || exit 1
export PATH=$PWD/toolchain/msys64/ucrt64/bin:$PATH TMP=$(cygpath -m "${TEMP:-/tmp}"); mkdir -p build/mod/src build/mod/o
FILES=$(toolchain/venv/Scripts/python.exe -I tools/mod/port.py third_party/DW6-Overhaul build/mod/src | tr -d '\r') || exit 1
export X86="--target=i686-w64-mingw32 --sysroot=$PWD/toolchain/msys64/mingw32"
export CXXF="$X86 -std=gnu++20 -O2 -march=pentium4 -fno-vectorize -fno-slp-vectorize -fms-extensions -fno-exceptions -fno-rtti -fno-asynchronous-unwind-tables -fno-stack-protector -fno-threadsafe-statics -fno-jump-tables -w -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D__USE_MINGW_ANSI_STDIO=1 -D_GLIBCXX_EXTERN_TEMPLATE=0 -include runtime/mod/ovl.h -Ibuild/mod/src -Iruntime/mod -Ithird_party/DW6-Overhaul/include"
export NEW=$(ls -t runtime/mod/*.h build/mod/src/*/*.h build/mod/src/*/*.inc | head -1)
one() { o=build/mod/o/$(basename "$1" .cpp).o; [ "$o" -nt "$1" ] && [ "$o" -nt "$NEW" ] && [ "$o" -nt tools/mod/build.sh ] || clang++ $CXXF -c "$1" -o "$o" 2>"${o%.o}.err" || { : > "$o"; touch -d 2000-01-01 "$o"; echo "FAIL $1"; grep -m${E:-3} error: "${o%.o}.err" | cut -c1-260; }; }
export -f one
{ for f in $FILES; do echo build/mod/src/game/$f.cpp; done; ls runtime/mod/*.cpp 2>/dev/null; } | xargs -P "${1:-6}" -I{} bash -c 'one {}'
cat > build/mod/host.def <<'D'
LIBRARY HOST.dll
EXPORTS
D
grep -ohE '(HOST\([a-z0-9_*]+\)|__stdcall) Mod[A-Za-z]+\([^;]*;' runtime/mod/support.cpp runtime/mod/ovl.h | toolchain/venv/Scripts/python.exe -I -c '
import re,sys
for l in sys.stdin:
    m=re.search(r"(Mod\w+)\((.*)\);",l); a=m[2].strip(); d=0; n=0 if not a else 1
    for ch in a: d+=ch=="("; d-=ch==")"; n+=ch=="," and not d
    print("%s@%d"%(m[1],4*n))' | sort -u >> build/mod/host.def
llvm-dlltool -m i386 -k -d build/mod/host.def -l build/mod/libhost.a 2>/dev/null || dlltool -m i386 --as-flags=--32 -k -d build/mod/host.def -l build/mod/libhost.a
E=build/mod/ovl.dll; clang++ $X86 -shared -nostdlib -nostartfiles -fuse-ld=lld build/mod/o/*.o -Wl,--image-base=0x00C00000,--disable-dynamicbase,--disable-reloc-section,--disable-nxcompat,--entry=_OvlInit,-Map=build/mod/ovl.map -L toolchain/msys64/mingw32/lib -lkernel32 -lshell32 build/mod/libhost.a -lgcc -o $E 2>&1 | grep -v LNK4217 | head -${L:-40} | cut -c1-240; nm $E > build/mod/ovl.sym; ls -la $E
