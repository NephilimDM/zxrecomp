#!/usr/bin/env python3
"""Our control file for a game without a published disassembly, so that every game's code
goes through a skool file.

    python -P make_skool.py <game> [--new]

The first time (or with --new, which starts it again) the code the translator finds in the
game, from the start address, the interrupt routine and game.toml's entry_points as recomp.py
does, becomes the control file games/<game>/<game>.ctl: a c block for each run of
instructions, b blocks in between, the screen left out. From then on that file is the place
for routine titles and comments; it holds addresses and words only, no bytes of the game.
Later runs keep it and add c blocks for code found since (entry_points that find_entries.ps1
added to game.toml, which can then go).

game.toml names the control file (ctl = "<game>.ctl"): recomp.py turns it into a skool file at
each build (build/<game>/<game>.skool, with SkoolKit's sna2skool and the game's memory at its
start), so the skool file always matches it. This script writes that skool file too, to check
it: entry points the skool cannot hold (in the ROM, or inside another instruction) are listed,
they stay in game.toml."""
import argparse
import os
import re
import sys
import tomllib

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ROOT)   # recomp.py next to this file (python -P leaves the script's folder out)
import recomp  # noqa: E402

BLOCK = re.compile(r'^([bcgistuw]) \$([0-9A-Fa-f]{4})')
LINE = re.compile(r'^([A-Za-z@]) \$([0-9A-Fa-f]{4})')


def code_map(cfg, mem, start, known, tape=None):
    """{address: size} of every instruction the translator reaches, as recomp.py finds them
    (known: the skool file's code so far, as seeds too; tape: for an overlay's levels, whose code calls ours)."""
    m = bytearray(mem)
    recomp.apply_copies(m, cfg)
    for addr, value in cfg.get('poke', {}).items():
        m[int(addr, 0)] = value
    smc = {int(k, 0): v for k, v in cfg.get('smc', {}).items()}
    seeds = set(known) | {recomp.ISR, start} | set(cfg.get('entry_points', []))
    seeds |= {cfg['virtual_tape']['exit']} if 'exit' in cfg.get('virtual_tape', {}) else set()   # the loader hook's
    recomp.CALL_DATA.clear()
    recomp.CALL_DATA.update({int(k, 0): v for k, v in cfg.get('call_data', {}).items()})
    recomp.REDIRECT.clear()
    recomp.REDIRECT.update({int(k, 0): v for k, v in cfg.get('redirect', {}).items()})
    recomp.VOLATILE.clear()
    recomp.VOLATILE.update(cfg.get('volatile', []))
    dead = [tuple(r) for r in cfg.get('dead_code', [])]   # never explored, as recomp.translate
    bank = set(cfg.get('bank', {}).get('entries', []))   # [bank]: the 128K's paged code, not this memory's

    def is_dead(a):
        return a in bank or any(lo <= a <= hi for lo, hi in dead)
    found = recomp.explore(m, seeds, smc, frozenset(), set(), stop=is_dead, stopped=set())
    vol = recomp.find_volatile(m, found, smc)
    if vol:
        found = recomp.explore(m, seeds, smc, vol, set(), stop=is_dead, stopped=set())
    if 'overlay' in cfg:   # the levels: not ours (each its own), but the common code only they reach is
        lo, hi = cfg['overlay']
        cfg['_vtape'] = recomp.virtual_tape(cfg, tape)
        back = set()
        for _, _, mk, s in recomp.overlay_mems(cfg, m):
            recomp.explore(mk, s, smc, vol, set(), stop=lambda a: not lo <= a <= hi, stopped=back)
        found = recomp.explore(m, seeds | back, smc, vol, set(), stop=lambda a: lo <= a <= hi or is_dead(a), stopped=set())
    return {a: max(ins.size for _, ins in v) for a, v in found.items()}   # a rewritten one: its longest form


def runs(addrs, sizes):
    """Runs of back-to-back instructions: [(start, end)]; instructions inside another are left out."""
    out = []
    for a in sorted(addrs):
        if out and a < out[-1][1]:
            continue
        if out and a == out[-1][1]:
            out[-1] = (out[-1][0], a + sizes[a])
        else:
            out.append((a, a + sizes[a]))
    return out


def write_ctl(path, title, sizes):
    """c blocks for runs of instructions, b blocks between them, the screen ignored."""
    lines = [f'; {title}: control file made by make_skool.py from the code the translator finds.',
             '; Titles and comments go here; each build turns it into the skool file (build/<game>/).',
             '@ $5B00 start', '@ $5B00 org', 'i $4000 Screen']
    pos = 0x5B00
    for a, end in runs([x for x in sizes if x >= 0x5B00], sizes):
        if a > pos:
            lines.append(f'b ${pos:04X}')
        lines.append(f'c ${a:04X}')
        pos = end
    if pos <= 0xFFFF:
        lines.append(f'b ${pos:04X}')
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines) + '\n')


def add_code(path, sizes, code):
    """c blocks in the control file for code the skool file does not have yet, the rest of
    the block they fall in left as it was. Returns the new blocks' addresses."""
    with open(path, encoding='utf-8') as f:
        lines = f.read().splitlines()
    starts = {int(m.group(2), 16): i for i, m in enumerate(map(BLOCK.match, lines)) if m}
    new = []
    inside = {(a + k) & 0xFFFF for a, size in sizes.items() for k in range(1, size)}   # overlapping starts: no block
    for a, end in runs([x for x in sizes if x >= 0x5B00 and x not in code and x not in inside], sizes):
        if a not in starts:
            lines.append(f'c ${a:04X}')
            new.append(a)
        elif lines[starts[a]][0] != 'c':   # a data block there until now: code from its start
            lines[starts[a]] = 'c' + lines[starts[a]][1:]
            new.append(a)
        if end not in starts and end not in code and end <= 0xFFFF:   # (code there: inside a block already)
            lines.append(f'b ${end:04X}')
    if new:
        head = [s for s in lines if not LINE.match(s) or s.startswith('@')]
        body = [s for s in lines if LINE.match(s) and not s.startswith('@')]
        order = {**{t: 0 for t in 'bcgistuw'}, 'D': 1, 'R': 2}   # a block, its description, registers; then the rest
        body.sort(key=lambda s: (int(s[3:7], 16), order.get(s[0], 3)))
        with open(path, 'w', encoding='utf-8') as f:
            f.write('\n'.join(head + body) + '\n')
    return new


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('game')
    ap.add_argument('--new', action='store_true', help='make the control file again from the code map')
    a = ap.parse_args()
    game_dir = os.path.join(ROOT, 'games', a.game)
    with open(os.path.join(game_dir, 'game.toml'), 'rb') as f:
        cfg = tomllib.load(f)
    out_dir = os.path.join(ROOT, 'build', a.game)
    os.makedirs(out_dir, exist_ok=True)
    mem, start = recomp.start_memory(cfg, game_dir, out_dir)
    ctl = os.path.join(game_dir, f'{a.game}.ctl')

    def skool_code():   # the code in the skool file the control file makes now
        if not os.path.exists(ctl):
            return set()
        return set(recomp.parse_skool(recomp.skool_from_ctl(ctl, mem, out_dir), bytearray(65536), 'none')[0])

    known = set() if a.new else skool_code()
    sizes = code_map(cfg, mem, start, known, os.path.join(game_dir, cfg['tape']) if 'tape' in cfg else None)
    if a.new or not os.path.exists(ctl):
        write_ctl(ctl, cfg.get('title', a.game), sizes)
        print(f'{ctl}: made from {sum(1 for x in sizes if x >= 0x5B00)} instructions')
    else:
        new = add_code(ctl, sizes, known)
        if new:
            print(f'{ctl}: code blocks added at ' + ' '.join(f'${x:04X}' for x in new))

    code = skool_code()
    missing = sorted(x for x in sizes if x >= 0x5B00 and x not in code)
    print(f'{os.path.join(out_dir, a.game + ".skool")}: {len(code)} instructions'
          + ('; not in it (inside other instructions): ' + ' '.join(f'${x:04X}' for x in missing) if missing else ''))
    keep = [e for e in cfg.get('entry_points', []) if e not in code]   # in the ROM, or inside another instruction
    print('entry_points still needed in game.toml: ' + (', '.join(f'0x{e:04X}' for e in keep) if keep else 'none'))


if __name__ == '__main__':
    main()
