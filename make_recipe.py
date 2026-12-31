#!/usr/bin/env python3
"""Turns a game of games/ into a launcher recipe.

    python -P make_recipe.py <game> [<recipe name> [<edition>]]
    python -P make_recipe.py --all        every recipe of recipes/ again, eight games at a time (make_release.ps1)

Writes recipes/<name>/recipe.toml (games/<game>/game.toml's values without the skool file and
the tape, and without its comments, which describe the original game's code) and, for games
with a skool file, recipes/<name>/code.txt (its instruction addresses), and for games with
[backgrounds], recipes/<name>/<game>.zxbg (the pictures as JPEGs).
With <edition> (e.g. a2), another release of the same game: recipe-<edition>.toml and
code-<edition>.txt next to them; the launcher tries recipe.toml first, then each edition.
A recipe holds no byte of the game and no text of the disassembly: the launcher takes every
byte from the player's own tape. code_crc in recipe.toml tells a tape of the same version
from others (CRC of the opcodes at the code.txt addresses, or of all the code found when
there is no code.txt).
"""
import json
import os
import re
import subprocess
import sys
import tomllib
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ROOT)   # recomp.py next to this file (python -P leaves the script's folder out)
from recomp import (ROM48, SNAPSHOTS, apply_copies, code_crc, fix_bytes, jpeg_backgrounds, live_code,  # noqa: E402
                    load_snapshot, load_tape, parse_skool, skool_from_ctl, start_memory, translate)


def remake(name):
    """A folder of recipes/ made again, its editions in turn (they write the same pictures): what was said, 0 if all went well."""
    said, wrong = '', 0
    for f in sorted(os.listdir(os.path.join(ROOT, 'recipes', name))):
        if m := re.fullmatch(r'recipe(?:-(.+))?\.toml', f):   # its key game names its games/<game>
            with open(os.path.join(ROOT, 'recipes', name, f), 'rb') as r:
                game = tomllib.load(r)['game']
            p = subprocess.run([sys.executable, '-P', os.path.abspath(__file__), game, name, *filter(None, m.groups())],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            said, wrong = said + p.stdout + (f'recipe for {game} failed\n' if p.returncode else ''), wrong or p.returncode
    return said, wrong


def main():
    if sys.argv[1:] == ['--all']:
        with ThreadPoolExecutor(8) as pool:
            done = list(pool.map(remake, sorted(os.listdir(os.path.join(ROOT, 'recipes')))))
        print(''.join(said for said, _ in done), end='')
        sys.exit(any(wrong for _, wrong in done))
    if len(sys.argv) not in (2, 3, 4):
        sys.exit(__doc__)
    game = sys.argv[1]
    name = sys.argv[2] if len(sys.argv) > 2 else game
    suffix = f'-{sys.argv[3]}' if len(sys.argv) > 3 else ''
    src = os.path.join(ROOT, 'games', game)
    build = os.path.join(ROOT, 'build', game)
    with open(os.path.join(src, 'game.toml'), 'rb') as f:
        cfg = tomllib.load(f)
    if 'tape' not in cfg:
        sys.exit(f'games/{game}/game.toml needs tape = "...": recipes are built from the player\'s tape')
    if cfg.get('subs', 'none') != 'none':
        sys.exit(f'subs = "{cfg["subs"]}" changes bytes the tape will not have: turn the changes into [poke] entries')

    out = os.path.join(ROOT, 'recipes', name)
    os.makedirs(out, exist_ok=True)
    recipe = {'game': game}   # make_release.ps1 makes it again from games/<game>/game.toml
    if 'ctl' in cfg:   # our control file: its skool file, as recomp.py makes it at each build
        os.makedirs(build, exist_ok=True)
        cfg['skool'] = skool_from_ctl(os.path.join(src, cfg['ctl']), start_memory(cfg, src, build)[0], build)
    if 'skool' in cfg:
        mem = bytearray(65536)
        with open(ROM48, 'rb') as f:
            mem[:0x4000] = f.read()
        code, _, _ = parse_skool(os.path.join(src, cfg['skool']), mem, 'none', cfg.get('fix', 'none'))
        code = live_code(code, cfg)
        fixes = fix_bytes(os.path.join(src, cfg['skool']), 'none', cfg.get('fix', 'none'))
        tape = os.path.join(src, cfg['tape'])
        if tape.lower().endswith(SNAPSHOTS):
            load_snapshot(tape, mem)
        else:
            load_tape(tape, cfg['start'], build, mem, code, cfg.get('copy', []), cfg.get('tape_start', 1),
                      cfg.get('tape_press', []))
        apply_copies(mem, cfg)   # as recomp.translate checks the player's tape
        crc = code_crc(mem, code, {int(k, 0) for k in cfg.get('smc', {})})
        addrs = [f'{a:04X}' for a in sorted(code)]
        with open(os.path.join(out, f'code{suffix}.txt'), 'w') as f:
            f.write('\n'.join(' '.join(addrs[i:i + 16]) for i in range(0, len(addrs), 16)) + '\n')
        recipe['code'] = f'code{suffix}.txt'
        what = f'{len(code)} instruction addresses'
    else:
        crc = translate(os.path.join(src, 'game.toml'), build)['found_crc']
        what = 'no code list (code found from the entry points)'
    recipe['code_crc'] = crc
    # the values only, no comments (they describe the original game's code)
    with open(os.path.join(src, 'game.toml'), 'rb') as f:
        recipe.update((k, v) for k, v in tomllib.load(f).items()
                      if k not in ('skool', 'ctl', 'tape', 'subs', 'fix'))
    if 'music' in recipe:   # the player's 128K tape, found by [music] known (launcher.music_tape)
        recipe['music'] = {k: v for k, v in recipe['music'].items() if k != 'tape'}
    if 'verify' in recipe:   # our recordings (rzx_check.py): not the player's
        recipe['verify'] = {k: v for k, v in recipe['verify'].items() if not k.startswith('rzx')}
    if 'backgrounds' in recipe:   # the pictures as JPEGs, named after the game folder that has them:
        pics = os.path.abspath(os.path.join(src, recipe['backgrounds']['file']))   # editions share them
        bg_file = os.path.basename(os.path.dirname(pics)) + '.zxbg'
        with open(pics, 'rb') as f, open(os.path.join(out, bg_file), 'wb') as g:
            g.write(jpeg_backgrounds(f.read()))
        recipe['backgrounds'] = dict(recipe['backgrounds'], file=bg_file)
    if 'skool' in cfg and fixes:   # the disassembly's bug fixes (fix = "bfix"), as bytes for the player's tape
        recipe['poke_fix'] = {f'0x{a:04X}': v for a, v in sorted(fixes.items())}
    text = '\n'.join(toml_lines(recipe)) + '\n'
    assert tomllib.loads(text) == recipe   # toml_lines covers what game.toml files hold
    with open(os.path.join(out, f'recipe{suffix}.toml'), 'w', encoding='utf-8') as f:
        f.write(text)
    print(f'recipes/{name}/recipe{suffix}.toml: {what}, code CRC {crc:08X}')


def toml_lines(d, name=''):
    """A dict of TOML values (as tomllib reads them) back as TOML lines, without any comment."""
    def key(k):
        return k if re.fullmatch(r'[A-Za-z0-9_-]+', k) else json.dumps(k)

    def value(v):
        if isinstance(v, bool):
            return 'true' if v else 'false'
        if isinstance(v, (int, float)):
            return repr(v)
        if isinstance(v, str):
            return json.dumps(v)   # JSON's escapes are TOML's too
        if isinstance(v, list):
            return '[' + ', '.join(value(x) for x in v) + ']'
        raise TypeError(f'{type(v).__name__} in a recipe')

    def tables(v):   # an array of tables ([[copy]])
        return isinstance(v, list) and v and all(isinstance(x, dict) for x in v)

    lines = [f'{key(k)} = {value(v)}' for k, v in d.items() if not isinstance(v, dict) and not tables(v)]
    for k, v in d.items():
        sub = f'{name}.{key(k)}' if name else key(k)
        if isinstance(v, dict):
            lines += ['', f'[{sub}]'] + toml_lines(v, sub)
        elif tables(v):
            for x in v:
                lines += ['', f'[[{sub}]]'] + toml_lines(x, sub)
    return lines


if __name__ == '__main__':
    main()
