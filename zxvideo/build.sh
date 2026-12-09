#!/bin/sh
# zxvideo.dll, the launcher's video player, built in WSL (Ubuntu) with llvm-mingw and FFmpeg's own sources:
#   ~/zxvideo/llvm-mingw   llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64 (github.com/mstorsjo/llvm-mingw)
#   ~/zxvideo/ffmpeg-7.1.1 ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz, configured and installed into ~/zxvideo/ff with:
#     ./configure --prefix=$HOME/zxvideo/ff --target-os=mingw32 --arch=x86_64 --enable-cross-compile
#       --cross-prefix=x86_64-w64-mingw32- --cc=x86_64-w64-mingw32-clang --cxx=x86_64-w64-mingw32-clang++
#       --disable-asm --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect
#       --disable-avdevice --disable-avfilter --enable-w32threads --enable-demuxer=mov --enable-decoder=h264
#       --enable-decoder=aac --enable-decoder=mp3 --enable-decoder=mp3float --enable-parser=h264 --enable-parser=aac
#       --enable-parser=mpegaudio --enable-protocol=file --enable-swscale
#       --enable-swresample --enable-small --enable-static --disable-shared --disable-debug
#     make && make install
# FFmpeg is LGPL 2.1: this file and zxvideo.c are how to build the DLL again with another FFmpeg.
#   sh build.sh   (from this folder, in WSL): ../zxvideo.dll
set -e
export PATH="$HOME/zxvideo/llvm-mingw/bin:$PATH"
FF="$HOME/zxvideo/ff"
# SDL 3's headers: the runtime's (its DLL is loaded at run time, the launcher's: nothing of it linked)
x86_64-w64-mingw32-clang -O2 -shared -o ../zxvideo.dll zxvideo.c -I"$FF/include" -I../third_party/SDL3/include \
    -L"$FF/lib" -lavformat -lavcodec -lswscale -lswresample -lavutil -lbcrypt \
    -static -Wl,--strip-all
ls -l ../zxvideo.dll
