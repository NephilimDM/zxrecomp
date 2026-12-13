"""Writes contention_table.py: for every Z80 instruction, the order in which it puts addresses on the bus, as SkoolKit's
CMIOSimulator models the 48K's memory and I/O contention (the user, 2026-12-13: timing as a real Spectrum's).

Each instruction is run once per variant (flags clear and set; B and BC 1 or not, for DJNZ and the block instructions)
with its contention recorded instead of applied, and every address it gives is matched to what it comes from: pc+k,
hl/de/bc/sp+k, ix/iy+d, ir (I and R), nn+k (the operand), io (a port; recomp.py knows which). The shorter of an
instruction's two patterns is its path not taken, the longer the one taken (a jump, a call, a return, a repeat).
    python -P make_contention.py"""
import os
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [ROOT, os.path.join(ROOT, 'third_party', 'python')]
from skoolkit.cmiosimulator import CMIOSimulator  # noqa: E402
from skoolkit import simutils as su  # noqa: E402

X1, X2, X3 = 0xC3, 0xC4, 0xC5   # the operand bytes: n or d = $C3 (-61), nn = $C4C3


class Recorder(CMIOSimulator):
    def contend_48k(self, t, timings):
        self.seen.extend(timings)
        return 0

    def io_contention_48k(self, port):
        return (('io', port),)


def run(code, pc, regs, f, mem_hl=0):
    mem = bytearray(65536)
    for i, b in enumerate(code):
        mem[(pc + i) & 0xFFFF] = b
    mem[regs['HL']] = mem_hl
    sim = Recorder(mem, {'PC': pc}, {'tstates': 20000, 'iff': 0, 'im': 1})
    r = sim.registers
    r[su.A], r[su.F] = 0x55, f
    for name, (hi, lo) in (('BC', (su.B, su.C)), ('DE', (su.D, su.E)), ('HL', (su.H, su.L)), ('IX', (su.IXh, su.IXl)),
                           ('IY', (su.IYh, su.IYl))):
        r[hi], r[lo] = regs[name] >> 8, regs[name] & 0xFF
    r[su.SP], r[su.I], r[su.R] = regs['SP'], regs['I'], regs['R']
    sim.seen = []
    t0 = r[su.T]
    sim.opcodes[mem[pc]]()
    return sim.seen, r[su.T] - t0


def token(addr, pc, regs, idx_d):
    if isinstance(addr, str):
        return addr
    cands = []
    for k in range(4):
        cands.append((f'pc+{k}', (pc + k) & 0xFFFF))
    for k in range(2):
        cands.append((f'nn+{k}', (X1 | X2 << 8) + k))
    for name in ('HL', 'DE', 'BC', 'SP'):
        for k in range(-2, 3):
            cands.append((f'{name.lower()}{k:+d}', (regs[name] + k) & 0xFFFF))
    cands.append(('bc-256', (regs['BC'] - 256) & 0xFFFF))
    for name in ('IX', 'IY'):
        cands.append((f'{name.lower()}+d', (regs[name] + idx_d) & 0xFFFF))
    cands.append(('ir', regs['I'] << 8 | regs['R']))
    hits = [n for n, v in cands if v == addr]
    if len(hits) != 1:
        raise SystemExit(f'address {addr:04X} at pc {pc:04X}: {hits or "no match"}')
    return hits[0]


def pattern(code, variant):
    """Two runs with every base moved: the tokens must agree."""
    pats = []
    for pc, regs in ((0x8000, dict(HL=0x1100, DE=0x2200, BC=0x3300, SP=0x5500, IX=0x6600, IY=0x7700, I=0x9A, R=0x40)),
                     (0xA000, dict(HL=0x1180, DE=0x2280, BC=0x3380, SP=0x5580, IX=0x6680, IY=0x7780, I=0x9B, R=0x50))):
        f, bc = variant
        if bc is not None:
            regs['BC'] = bc(regs['BC'])
        seen, t = run(code, pc, regs, f)
        pat = []
        for a, ts in seen:
            pat.append(('io', 4) if a == 'io' else (token(a, pc, regs, X1 - 256), ts))   # a port: 4 T-states in all
        pats.append((tuple(pat), t))
    if pats[0] != pats[1]:
        raise SystemExit(f'{bytes(code).hex()}: the two runs differ: {pats}')
    return pats[0]


VARIANTS = [(0x00, None), (0xFF, None), (0x00, lambda bc: 0x0100 | (bc & 0xFF)), (0x00, lambda bc: 0x0001)]


def table():
    keys = [(op,) for op in range(256) if op not in (0xCB, 0xED, 0xDD, 0xFD)]
    keys += [(0xCB, op) for op in range(256)] + [(0xED, op) for op in range(256)]
    for p in (0xDD, 0xFD):
        keys += [(p, op) for op in range(256) if op not in (0xCB, 0xED, 0xDD, 0xFD)]
        keys += [(p, 0xCB, op) for op in range(256)]
    out = {}
    for key in keys:
        if len(key) == 3:   # DDCB d op
            code = [key[0], 0xCB, X1, key[2]]
        else:
            code = list(key) + [X1, X2, X3]
        found = {}
        for v in VARIANTS:
            pat, t = pattern(code, v)
            if sum(ts for _, ts in pat) != t:
                raise SystemExit(f'{bytes(code).hex()}: the pattern adds up to {sum(ts for _, ts in pat)}, not {t}')
            found[pat] = t
        pats = sorted(found, key=len)
        if len(pats) > 2:
            raise SystemExit(f'{bytes(code).hex()}: {len(pats)} patterns: {pats}')
        base = pats[0]
        taken = pats[1][len(base):] if len(pats) == 2 else ()
        if len(pats) == 2 and pats[1][:len(base)] != base:
            raise SystemExit(f'{bytes(code).hex()}: the longer pattern does not start with the shorter: {pats}')
        out[key] = (base, taken)
    for p in (0xDD, 0xFD):   # a prefix before an instruction it does not change: on its own (recomp.py's decode)
        assert out[(p, 0x00)] == ((('pc+0', 4),), ()), out[(p, 0x00)]   # SkoolKit: the prefix alone, 4 T-states
        out[(p,)] = ((('pc+0', 4),), ())
    return out


def main():
    t = table()
    lines = ['"""Made by make_contention.py from SkoolKit\'s CMIOSimulator (GPL-3, Richard Dymond): for each Z80 instruction',
             '(its bytes: opcode, CB/ED/DD/FD and opcode, DD/FD CB and opcode) the addresses it puts on the bus in order,',
             'with the T-states after each, on its path not taken and the cycles added on the path taken. Do not edit."""',
             'PATTERNS = {']
    for key, (base, taken) in t.items():
        lines.append(f'    {key!r}: ({base!r}, {taken!r}),')
    lines.append('}')
    with open(os.path.join(ROOT, 'contention_table.py'), 'w', encoding='utf-8', newline='\r\n') as f:
        f.write('\n'.join(lines) + '\n')
    print(f'contention_table.py: {len(t)} instructions, {sum(1 for b, k in t.values() if k)} with a path taken')


if __name__ == '__main__':
    main()
