#!/bin/sh
# libzxvideo.so, the launcher's video player on Linux (zxvideo.c, as zxvideo.dll on Windows: build.sh), with FFmpeg's
# own sources built small and static:
#   ~/linuxport/ffmpeg-7.1.1  ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz, configured and installed into ~/linuxport/ff with
#   build.sh's configure line for Linux: no --target-os/--arch/--enable-cross-compile/--cross-prefix/--cc/--cxx,
#   --enable-pthreads in place of --enable-w32threads, and --enable-pic (linked into a shared library)
# FFmpeg is LGPL 2.1: this file and zxvideo.c are how to build the library again with another FFmpeg.
#   sh build_linux.sh   (from this folder, on Linux): ../libzxvideo.so
set -e
FF="$HOME/linuxport/ff"
# SDL 3's headers: the runtime's (its library is loaded at run time, the launcher's: nothing of it linked); FFmpeg's
# symbols kept inside (--exclude-libs), only zxv_* exported
gcc -O2 -shared -fPIC -fvisibility=hidden -o ../libzxvideo.so zxvideo.c -I"$FF/include" -I../third_party/SDL3/include \
    -L"$FF/lib" -lavformat -lavcodec -lswscale -lswresample -lavutil -lm -lpthread -ldl \
    -Wl,--exclude-libs,ALL -Wl,-z,defs -s
ls -l ../libzxvideo.so
