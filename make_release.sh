#!/bin/bash
# Builds the Linux launcher release, in WSL (Ubuntu 22.04: its glibc 2.35 is the oldest the release runs on):
#   bash make_release.sh [version]      -> release/ZXRecomp-<version>-linux.tar.gz (the folder "ZX Recomp" in it)
# make_release.ps1's for Linux (read it first): ZX Recomp (the Qt Quick launcher, PyInstaller, one file, everything inside
# it, with Linux's files: third_party/tcc-linux, libSDL3.so.0, librashader.so, libzxvideo.so), README.txt (the Windows
# readme with Linux's names), LICENSE.txt and the licences. Laid out on Linux's own disk, ~/linuxport/release (the
# files' modes, which /mnt/f does not keep). Python: ~/linuxport/py (private/scripts/linux_deps.sh py) with PyInstaller.
# The recipes as they are: make_release.ps1 makes them again from their game.toml first.
set -e
V=${1:-v0.3.0}
ROOT=$(cd "$(dirname "$0")" && pwd)
PY=~/linuxport/py/bin/python
OUT=~/linuxport/release
REL="$OUT/ZX Recomp"
B="$OUT/bundle"
rm -rf "$OUT" && mkdir -p "$REL/licences" "$B/recipes" "$B/runtime/third_party/librashader" "$B/runtime/third_party/SDL3"

# what the launcher needs, laid out as in its folder, goes inside the executable (launcher.py find: DATA); the recipes'
# own files only (make_release.ps1)
(cd "$ROOT/recipes" && find . -type f \( -name 'recipe*.toml' -o -name 'code*.txt' -o -name known.txt -o -name '*.zxbg' \) \
    -exec cp --parents {} "$B/recipes/" \;)
# the recipes as a Python package (zxrecipes): in the executable's Python archive, never unpacked to disk
"$PY" -P "$ROOT/bundle_recipes.py" "$B/recipes" "$B/py"
recipe_mods=()
for m in "$B"/py/zxrecipes/bg*.py; do recipe_mods+=(--hidden-import "zxrecipes.$(basename "$m" .py)"); done
cp "$ROOT"/{spectrum.c,video.c,video.h,z80.h,plat.h,gl11.h,sdlx.h} "$B/runtime/"
cp "$ROOT/third_party/librashader/librashader.h" "$B/runtime/third_party/librashader/"
cp -r "$ROOT/third_party/SDL3/include" "$B/runtime/third_party/SDL3/"   # its headers: the games' build
cp -r "$ROOT/third_party/tcc-linux" "$B/tcc"
cp -r "$ROOT/shaders" "$B/shaders"
cp "$ROOT/third_party/librashader/librashader.so" "$ROOT/third_party/SDL3/libSDL3.so.0" "$B/"

# the spec from these options, then slim_release.py takes out of it the build PC's system libraries (its LINUX_SYSTEM:
# the PC's own are used, as the graphics driver needs) and what the launcher never uses (Qt's styles, other QML
# modules, plugins, translations: as on Windows), and PyInstaller builds from it
hidden=() excluded=()
for m in recomp launcher zxvideo backend engine draw pad jobs walker prepare; do hidden+=(--hidden-import "$m"); done
for m in PIL._avif PIL._webp PIL._imagingft PIL._imagingcms numpy; do excluded+=(--exclude-module "$m"); done   # (ps1)
"$PY" -m PyInstaller.utils.cliutils.makespec --onefile --windowed --name "ZX Recomp" --specpath "$OUT/work" \
    --paths "$ROOT" --paths "$ROOT/launcher_qml" --paths "$B/py" "${hidden[@]}" --hidden-import zxrecipes \
    "${recipe_mods[@]}" --collect-all skoolkit "${excluded[@]}" \
    --add-data "$B/runtime:runtime" --add-data "$B/tcc:tcc" \
    --add-data "$B/shaders:shaders" --add-data "$B/librashader.so:." --add-data "$B/libSDL3.so.0:." \
    --add-binary "$ROOT/libzxvideo.so:." --add-data "$ROOT/launcher_qml/Main.qml:." \
    --add-data "$ROOT/launcher_qml/music.m4a:." \
    --splash "$ROOT/launcher_qml/splash.png" --add-data "$ROOT/launcher.ico:." \
    "$ROOT/launcher_qml/main.py" > "$OUT/log.txt" 2>&1 || { tail -20 "$OUT/log.txt"; exit 1; }
"$PY" -P "$ROOT/slim_release.py" "$OUT/work/ZX Recomp.spec"
"$PY" -m PyInstaller --noconfirm --clean --distpath "$OUT/dist" --workpath "$OUT/work" "$OUT/work/ZX Recomp.spec" \
    >> "$OUT/log.txt" 2>&1 || { tail -20 "$OUT/log.txt"; exit 1; }
grep "slim_release:" "$OUT/log.txt"
cp "$OUT/dist/ZX Recomp" "$REL/"

L=$REL/licences
SP=$("$PY" -c "import sysconfig; print(sysconfig.get_path('purelib'))")
cp "$SP"/skoolkit-*.dist-info/licenses/COPYING "$L/SkoolKit-GPL-3.0.txt"
cp "$("$PY" -c "import sysconfig, os; print(os.path.join(sysconfig.get_path('stdlib'), 'LICENSE.txt'))")" "$L/Python-PSF.txt"
cp "$SP"/pillow-*.dist-info/licenses/LICENSE "$L/Pillow-MIT-CMU.txt"   # with the licences of the libraries in it
T=$ROOT/third_party
cp "$T/librashader/README.txt" "$L/librashader.txt"
cp "$T/librashader/LICENSE-MPL-2.0.txt" "$L/librashader-MPL-2.0.txt"
cp "$T/tcc-linux/COPYING" "$L/TinyCC-LGPL-2.1.txt"
cp "$T/tcc-linux/README.txt" "$L/TinyCC.txt"
cp "$T/tcc-linux/glibc-copyright.txt" "$L/glibc-copyright.txt"
cp "$T/tcc-linux/linux-headers-copyright.txt" "$L/linux-headers-copyright.txt"
cp "$T/tcc-linux/linux-headers-GPL-2.0.txt" "$L/linux-headers-GPL-2.0.txt"
cp "$T/SDL3/README.txt" "$L/SDL3.txt"
cp "$T/SDL3/LICENSE.txt" "$L/SDL3-zlib.txt"
cp "$T/ffmpeg/COPYING.LGPLv2.1" "$L/FFmpeg-LGPL-2.1.txt"
cp "$T/ffmpeg/README.txt" "$L/FFmpeg.txt"
cp "$T/qt/README.txt" "$L/Qt-PySide6.txt"
cp "$T/qt/LGPL-3.0.txt" "$L/Qt-PySide6-LGPL-3.0.txt"
cp "$ROOT/LICENSE" "$REL/LICENSE.txt"
cp "$ROOT/recomplauncher.json" "$REL/"   # Recomp Launcher on Linux too: its start and prepare name "ZX Recomp" after the .exe

# the readme: Windows' with Linux's names (each change must still find its text: a readme changed since fails here)
"$PY" - "$ROOT/release-readme.txt" "$REL/README.txt" <<'EOF'
import re
import sys
s = open(sys.argv[1], encoding='utf-8').read()
def sub(old, new, count=1, regex=False):
    global s
    n = len(re.findall(old, s)) if regex else s.count(old)
    if n != count:
        sys.exit(f'release-readme.txt: {old!r} found {n} times, not {count}')
    s = re.sub(old, new, s) if regex else s.replace(old, new)
sub('a native Windows game', 'a native Linux game')
sub('1. Run "ZX Recomp.exe". ', '1. Run "ZX Recomp" (a double click, or ./"ZX Recomp" in a terminal).\n   ')
sub('ZX Recomp.exe, tells it what to ask for (the folder with your games), how to build them (ZX Recomp.exe --prepare',
    'ZX Recomp, tells it what to ask for (the folder with your games), how to build them (ZX Recomp --prepare')
sub('Requirements: Windows 10 or 11, 64-bit. ', 'Requirements: 64-bit Linux with a desktop (X11 or Wayland) and the GNU C\n'
    'Library 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36 or later).\n')
sub('tcc-0.9.27.tar.bz2\n', 'tcc-0.9.27.tar.bz2\n'
    '- The GNU C Library 2.35 (LGPL-2.1-or-later) and the Linux kernel\'s headers (GPL-2.0 with the\n'
    '  Linux syscall note), inside ZX Recomp, unmodified: the headers and start files the games are\n'
    '  built with (from Ubuntu 22.04\'s libc6-dev and linux-libc-dev). Licences: licences/TinyCC-LGPL-2.1.txt,\n'
    '  licences/glibc-copyright.txt, licences/linux-headers-*.txt, details in licences/TinyCC.txt -\n'
    '  source: https://launchpad.net/ubuntu/+source/glibc and https://launchpad.net/ubuntu/+source/linux\n')
sub('Games\\<Title>.exe', 'Games/<Title>')
sub('the games it now supports.\n', 'the games it now supports.\n'
    '   The launcher also puts itself among your applications, with its icon (~/.local/share/\n'
    '   applications/zxrecomp.desktop, its picture in ~/.local/share/icons), written again if you\n'
    '   move it.\n')
for old, new in (('zxvideo.dll', 'libzxvideo.so'), ('SDL3.dll', 'libSDL3.so.0'), ('librashader.dll', 'librashader.so'),
                 ('ZX Recomp.exe', 'ZX Recomp'), ('licences\\', 'licences/')):
    sub(old, new, s.count(old) or 1)
open(sys.argv[2], 'w', encoding='utf-8').write(s)
EOF

find "$REL" -type f -exec chmod 644 {} + && chmod 755 "$REL/ZX Recomp"
tar czf "$ROOT/release/ZXRecomp-$V-linux.tar.gz" -C "$OUT" "ZX Recomp"
rm -rf "$B" "$OUT/work" "$OUT/dist"
echo "Release: $REL"
echo "Archive: $ROOT/release/ZXRecomp-$V-linux.tar.gz ($(du -m "$ROOT/release/ZXRecomp-$V-linux.tar.gz" | cut -f1) MB)"
