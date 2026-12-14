#!/usr/bin/env python3
"""Lists the instructions that draw on the screen and that write colours, to fill in
game.toml [clash] (colour clash fix).

    python -P clash_report.py <game> [--frames 1500] [--seed 1]

Runs build/<game>/<game>-trace.exe (.\\build.ps1 <game> -Trace) with verify.py's key script
and prints, per instruction, the pixels it turned on and the attributes it wrote, with the
routine it belongs to in the skool file. "after drawing" is the share of attribute writes
that land on a cell where pixels were drawn since its previous attribute write: near 100%
means "colours a sprite it has just drawn" (Jetpac's ColourizeSprite), a sprite_colour
candidate.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tomllib

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ROOT)   # verify.py next to this file (python -P leaves the script's folder out)
from verify import key_script  # noqa: E402

LINE = re.compile(r'^[a-z@ *]?\$?([0-9A-Fa-f]{4}) (.*)$')


def skool_index(path):
    """address -> (routine title, instruction text) from the skool file's 'c' blocks."""
    out, title, comment = {}, '', []
    with open(path, encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\n')
            if line.startswith(';'):
                comment.append(line[1:].strip())
                continue
            if line.startswith('@'):   # directives sit between a block's comment and its first line
                continue
            if not line.strip():
                comment = []
                continue
            if line[0] in 'bcgistuw':   # a block starts: its title is the first line of its comment
                title = comment[0] if comment else ''
            comment = []
            m = LINE.match(line)
            if m and line[0] in 'c *':
                ins, _, note = m.group(2).partition(';')
                out[int(m.group(1), 16)] = (title, ins.strip(), note.strip())
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('game')
    ap.add_argument('--frames', type=int, default=1500)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--keys', help='a test exe\'s --input file instead of the random keys (R-Type: rtype_keys.py)')
    ap.add_argument('--args', default='', help='more arguments for the exe ("--cheat 0 ...")')
    a = ap.parse_args()
    out = os.path.join(ROOT, 'build', a.game)
    with open(os.path.join(ROOT, 'games', a.game, 'game.toml'), 'rb') as f:
        cfg = tomllib.load(f)
    exe = os.path.join(out, f'{a.game}-trace.exe')
    if not os.path.exists(exe):
        sys.exit(f'build the trace version first: .\\build.ps1 {a.game} -Trace')
    v = cfg.get('verify', {})
    keyfile = os.path.abspath(a.keys) if a.keys else os.path.join(out, 'keys.bin')
    if not a.keys:
        with open(keyfile, 'wb') as f:
            f.write(b''.join(key_script(a.frames, a.seed, v.get('start', '5'), v.get('avoid', '').split())))
    res = subprocess.run([exe, '--test', str(a.frames), '--input', keyfile, '--report'] + a.args.split(),
                         capture_output=True, text=True)
    if res.returncode:
        sys.exit(f'{exe} failed: {res.stderr.strip()}')
    rows = [list(map(lambda s: int(s, 16) if len(s) == 4 else int(s), r.split()[1:]))
            for r in res.stdout.splitlines() if r.startswith('R ')]
    skool = (os.path.join(ROOT, 'games', a.game, cfg['skool']) if 'skool' in cfg   # our ctl: the build made it
             else os.path.join(out, os.path.splitext(cfg['ctl'])[0] + '.skool') if 'ctl' in cfg else None)
    index = skool_index(skool) if skool and os.path.exists(skool) else {}

    def where(addr):
        title, ins, note = index.get(addr, ('(ROM)' if addr < 0x4000 else '?', '', ''))
        return f'{ins:<16} {title[:60]}'

    print(f'{a.frames} frames, keys as verify.py (seed {a.seed})\n')
    print('Drawing (pixels turned on):')
    for addr, writes, pixels, _, _ in sorted((r for r in rows if r[2]), key=lambda r: -r[2]):
        print(f'  ${addr:04X} {pixels:9} px  {where(addr)}')
    print('\nColours (attribute writes):')
    for addr, _, _, aw, after in sorted((r for r in rows if r[3]), key=lambda r: -r[3]):
        print(f'  ${addr:04X} {aw:8} writes, {100 * after // aw:3}% after drawing  {where(addr)}')


if __name__ == '__main__':
    main()
