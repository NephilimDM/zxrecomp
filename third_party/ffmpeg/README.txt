FFmpeg 7.1.1 (https://ffmpeg.org, sources: https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz), LGPL 2.1 or later
(COPYING.LGPLv2.1), in zxvideo.dll, the launcher's player for the gamelist's videos (their sound through SDL 3).

Only what an MP4 video needs is built in: the MP4 reader (mov demuxer), the H.264, AAC and MP3 decoders and parsers,
the file protocol, swscale and swresample (configure: --disable-everything, then those; no assembly, no
network, no external libraries). FFmpeg is linked statically into zxvideo.dll; zxvideo/zxvideo.c and
zxvideo/build.sh in the ZX Recomp sources are all it takes to build the DLL again with another FFmpeg (the
configure line is in build.sh). FFmpeg is a trademark of Fabrice Bellard, originator of the FFmpeg project.
