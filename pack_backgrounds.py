#!/usr/bin/env python3
"""Packs a game's background pictures into one file, the .zxbg its game.toml names.

    python -P pack_backgrounds.py <out.zxbg> <picture.bmp>...

The pictures (uncompressed 24- or 32-bit BMP, as the art scripts write them) in [backgrounds]
select's order: the first is 0. Each becomes a QOI image (lossless); the format is in spectrum.c (load_backgrounds) and
recomp.py (pack_backgrounds). With a game.toml next to the .zxbg, pictures larger than 4 times its [backgrounds]' size in
Spectrum pixels are made that size (recomp.py bg_cap)."""
import os
import sys
import tomllib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # recomp.py next to this file
from recomp import bg_picture_size, pack_backgrounds  # noqa: E402

if len(sys.argv) < 3:
    sys.exit(__doc__)
toml = os.path.join(os.path.dirname(os.path.abspath(sys.argv[1])), 'game.toml')
size = bg_picture_size(tomllib.load(open(toml, 'rb')).get('backgrounds', {})) if os.path.exists(toml) else None
pack_backgrounds(sys.argv[2:], sys.argv[1], size)
print(f'{sys.argv[1]}: {len(sys.argv) - 2} pictures, {os.path.getsize(sys.argv[1])} bytes')
