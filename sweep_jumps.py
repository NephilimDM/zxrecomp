"""Computed jumps of a game and the tables behind them.

For each JP (HL)/(IX)/(IY) in the game's skool, the 30 instructions before it are searched for
the table's base (LD rr,nn; ADD A,lo / ADC A,hi; LD (nn),HL into a CALL/JP operand counts as a
rewritten jump). Each base's words are then read while they point into the game's code area,
and every word that is not the start of a translated instruction is listed.

    python -P sweep_jumps.py <game>   (after a build: build/<game>/<game>.skool and memory.bin)
Its list has false alarms (a constant loaded for something else, a table read past its end):
check each by hand; a real one goes to entry_points.
"""
import re
import sys

import os
G = sys.argv[1]
ROOT = os.path.dirname(os.path.abspath(__file__))
B = os.path.join(ROOT, 'build', G) + '/'
import glob
import tomllib
skools = glob.glob(B + G + '.skool') + glob.glob(B + '*.skool')   # or the ctl's name
if not skools:   # a published disassembly: game.toml's skool (Elite's disasm/src/elite.skool)
    cfg = tomllib.load(open(os.path.join(ROOT, 'games', G, 'game.toml'), 'rb'))
    skools = [os.path.join(ROOT, 'games', G, cfg['skool'])]
lines = open(skools[0], encoding='utf-8').read().splitlines()
mem = open(B + 'memory.bin', 'rb').read()
w = lambda a: mem[a] | mem[a + 1] << 8
ins, kind, cur = [], {}, None   # instructions in order: (addr, text)
for l in lines:
    m = re.match(r'^([cb* ])\$([0-9A-F]{4}) (.*?)\s*;', l) or re.match(r'^([cb* ])\$([0-9A-F]{4}) (.*)$', l)
    if not m:
        continue
    if m.group(1) in 'cb':
        cur = m.group(1)
    a = int(m.group(2), 16)
    if cur == 'c':
        ins.append((a, m.group(3).strip()))
code = {a for a, _ in ins}
import tomllib
cfg = tomllib.load(open(os.path.join(ROOT, 'games', G, 'game.toml'), 'rb'))
code |= set(cfg.get('entry_points', []))   # translated too (some inside other instructions)
lo, hi = min(code), max(code)
blocks = []   # (start, kind) for data/code blocks
for l in lines:
    m = re.match(r'^([cbwstu])\$([0-9A-F]{4}) ', l)
    if m:
        blocks.append((int(m.group(2), 16), m.group(1)))
blocks.sort()


def block_of(a):
    k = None
    for s, kd in blocks:
        if s > a:
            break
        k = kd
    return k


def table(base, n_max=256):
    words = []
    a = base
    while len(words) < n_max:
        v = w(a)
        if not (lo <= v <= hi + 0x40) or v == 0:
            break
        if v not in code and block_of(v) == 'c':   # inside a translated instruction: not a table word
            break
        words.append(v)
        a += 2
    return words


bases = {}
for i, (a, t) in enumerate(ins):
    jm = re.match(r'(JP|CALL) \$([0-9A-F]{4})$', t)   # a JP (HL) elsewhere
    if not (re.match(r'JP \((HL|IX|IY)\)', t) or (jm and mem[int(jm.group(2), 16)] == 0xE9)):
        continue
    cands = set()
    for j in range(max(0, i - 30), i):
        tt = ins[j][1]
        m = re.match(r'LD (HL|DE|BC|IX|IY),\$([0-9A-F]{4})$', tt)
        if m:
            cands.add(int(m.group(2), 16))
        m = re.match(r'ADD A,\$([0-9A-F]{2})$', tt)
        if m and j + 3 < i:
            for k in range(j + 1, min(j + 4, i)):
                m2 = re.match(r'ADC A,\$([0-9A-F]{2})$', ins[k][1])
                if m2:
                    cands.add(int(m.group(1), 16) | int(m2.group(1), 16) << 8)
    for c in cands:
        if lo - 0x2000 <= c <= 0xFFFF and block_of(c) in ('b', 'w', 't', 'u', 's', None):
            bases.setdefault(c, set()).add(a)
missing = set()
# rewritten CALL/JP operands: LD (nn),HL/DE where nn-1 is a CALL/JP opcode in code
for a, t in ins:
    m = re.match(r'LD \(\$([0-9A-F]{4})\),(HL|DE|BC)$', t)
    if m:
        n = int(m.group(1), 16)
        if n - 1 in code and mem[n - 1] in (0xCD, 0xC3, 0xC4, 0xCC, 0xD4, 0xDC, 0xE4, 0xEC, 0xF4, 0xFC,
                                              0xC2, 0xCA, 0xD2, 0xDA, 0xE2, 0xEA, 0xF2, 0xFA):
            idx = [k for k, (aa, _) in enumerate(ins) if aa == a][0]
            consts = []
            for k in range(max(0, idx - 12), idx):
                m3 = re.match(r'LD %s,\$([0-9A-F]{4})$' % m.group(2), ins[k][1])
                if m3: consts.append(int(m3.group(1), 16))
            bad = [c for c in consts if c not in code]
            print('rewritten jump at $%04X (stored at $%04X): %s%s' % (n - 1, a,
                  ('constants ' + ' '.join('$%04X' % c for c in consts)) if consts else 'value computed: check by hand',
                  ('; not translated ' + ' '.join('$%04X' % c for c in bad)) if bad else ''))
            missing.update(bad)
for base, sites in sorted(bases.items()):
    words = table(base)
    if len(words) < 2:
        continue
    bad = sorted({v for v in words if v not in code})
    print('table $%04X (%d words, for %s)%s' % (base, len(words), ' '.join('$%04X' % s for s in sorted(sites)),
          ': not translated ' + ' '.join('$%04X' % v for v in bad) if bad else ': all translated'))
    missing |= set(bad)
print('candidates:', ', '.join('0x%04X' % v for v in sorted(missing)) or 'none')
