#!/bin/bash
# third_party/tcc/libtcc.dll again (2026-12-06), from TinyCC 0.9.27's own sources (the release tarball,
# download.savannah.gnu.org/releases/tinycc/tcc-0.9.27.tar.bz2, unpacked) as its win32/build-tcc.bat makes it (its
# config.h, -DTCC_TARGET_PE -DTCC_TARGET_X86_64 -DLIBTCC_AS_DLL), but compiled by llvm-mingw's clang
# (github.com/mstorsjo/llvm-mingw, the one zxvideo.dll is built with) instead of TinyCC itself: the release's DLL has
# no unwind data (.pdata), and on a C error its longjmp (msvcrt's, which unwinds the stack on x64) crashed the launcher
# with an access violation and no message. Same compiler, so the same games (an exe built with each: byte for byte).
# TinyCC is LGPL 2.1: this is how to build the DLL again.
#   TCC_SRC=<tcc-0.9.27> LLVM_MINGW=<llvm-mingw> bash third_party/build_libtcc_win.sh   (Linux or WSL)
#   -> ~/libtcc-win/libtcc.dll, then copied over third_party/tcc/libtcc.dll
set -e
SRC=${TCC_SRC:-~/linuxport/tcc-0.9.27}
OUT=~/libtcc-win
export PATH="${LLVM_MINGW:-$HOME/zxvideo/llvm-mingw}/bin:$PATH"
rm -rf "$OUT" && mkdir -p "$OUT" && cp -r "$SRC"/. "$OUT/src"
cd "$OUT/src"
cat > config.h <<'EOF'
#define TCC_VERSION "0.9.27"
#ifdef TCC_TARGET_X86_64
#define TCC_LIBTCC1 "libtcc1-64.a"
#else
#define TCC_LIBTCC1 "libtcc1-32.a"
#endif
EOF
x86_64-w64-mingw32-clang -O2 -shared -o "$OUT/libtcc.dll" libtcc.c -DTCC_TARGET_PE -DTCC_TARGET_X86_64 -DLIBTCC_AS_DLL \
    -I. -static -Wl,--strip-all -w
ls -l "$OUT/libtcc.dll"
