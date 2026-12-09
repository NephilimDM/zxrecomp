#!/usr/bin/env python3
"""Packs a game's background pictures into one file, the .zxbg its game.toml names.

    python -P pack_backgrounds.py <out.zxbg> <picture.bmp>...

The pictures (uncompressed 24- or 32-bit BMP, as the art scripts write them) in [backgrounds]
select's order: the first is 0. Each becomes a QOI image (lossless); the format is in spectrum.c (load_backgrounds) and recomp.py (pack_backgrounds)
(Backgrounds) and recomp.py's pack_backgrounds."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # recomp.py next to this file
from recomp import pack_backgrounds  # noqa: E402

if len(sys.argv) < 3:
    sys.exit(__doc__)
pack_backgrounds(sys.argv[2:], sys.argv[1])
print(f'{sys.argv[1]}: {len(sys.argv) - 2} pictures, {os.path.getsize(sys.argv[1])} bytes')
