#!/usr/bin/env python3
"""Builds shaders/ from libretro's slang-shaders: a few presets chosen for the ZX Spectrum,
under readable names, with only the files they use.

    python -P make_shaders.py <slang-shaders folder> [<more folders>...]

Each chosen preset is taken from the first folder that has it. shaders/<Name>.slangp is
that preset with its paths rewritten to shaders/slang/, which receives every file it uses
(passes, #include files, LUT textures) at the same relative path as in slang-shaders, licence
headers included. The games list the presets in shaders/ itself, by name without extension;
Pixel (sharp scaling) is built into the runtime and stays the default.
"""
import os
import re
import shutil
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(ROOT, 'shaders')
CHOSEN = [   # name shown in the games, preset in slang-shaders
    ('Scanlines', 'scanlines/ossc.slangp'),
    ('CRT Light (zfast)', 'crt/zfast-crt.slangp'),
    ('CRT TV (geom)', 'crt/crt-geom.slangp'),
    ('CRT Guest Advanced', 'crt/crt-guest-advanced-fast.slangp'),
    ('CRT Royale', 'crt/crt-royale.slangp'),
    ('Smooth (ScaleFX)', 'edge-smoothing/scalefx/scalefx.slangp'),
]
LINE = re.compile(r'^(\s*)([A-Za-z_][\w]*)(\s*=\s*)"?([^"\r\n]*)"?\s*$')
INCLUDE = re.compile(r'^\s*#include\s+"([^"]+)"', re.M)


def copy_with_includes(path, root, done):
    """Copies path (inside root) to shaders/slang/, then the files it #includes."""
    path = os.path.normpath(path)
    if path in done:
        return
    if not os.path.exists(path):
        sys.exit(f'missing {path}')
    done.add(path)
    dest = os.path.join(OUT, 'slang', os.path.relpath(path, root))
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    shutil.copy2(path, dest)
    if path.endswith(('.slang', '.h', '.inc')):
        with open(path, encoding='utf-8', errors='replace') as f:
            for inc in INCLUDE.findall(f.read()):
                copy_with_includes(os.path.join(os.path.dirname(path), inc), root, done)


def main():
    roots = [os.path.abspath(r) for r in sys.argv[1:]]
    if not roots:
        sys.exit(__doc__)
    for item in os.listdir(OUT) if os.path.isdir(OUT) else []:   # start from an empty folder
        p = os.path.join(OUT, item)
        shutil.rmtree(p) if os.path.isdir(p) else os.remove(p)
    os.makedirs(OUT, exist_ok=True)
    done = set()
    for name, rel in CHOSEN:
        root = next((r for r in roots if os.path.exists(os.path.join(r, rel))), None)
        if not root:
            sys.exit(f'{rel} is in none of {roots}')
        preset = os.path.join(root, rel)
        with open(preset, encoding='utf-8') as f:
            lines = f.read().splitlines()
        textures = set()
        for line in lines:
            m = LINE.match(line)
            if m and m.group(2) == 'textures':
                textures = {t.strip() for t in m.group(4).split(';') if t.strip()}
        out = [f'# {name}: {rel} from libretro/slang-shaders (licences in each file), paths moved to slang/']
        for line in lines:
            m = LINE.match(line)
            if m and (re.fullmatch(r'shader\d+', m.group(2)) or m.group(2) in textures):
                src = os.path.join(os.path.dirname(preset), m.group(4))
                copy_with_includes(src, root, done)
                new = os.path.relpath(os.path.join(OUT, 'slang', os.path.relpath(os.path.normpath(src), root)), OUT)
                line = f'{m.group(1)}{m.group(2)}{m.group(3)}"{new.replace(os.sep, "/")}"'
            out.append(line)
        with open(os.path.join(OUT, name + '.slangp'), 'w', encoding='utf-8') as f:
            f.write('\n'.join(out) + '\n')
        print(f'{name}.slangp  <-  {os.path.relpath(preset, os.path.dirname(root))}')
    size = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(OUT) for f in fs)
    print(f'{len(done)} files, {size // 1024} KB')


if __name__ == '__main__':
    main()
