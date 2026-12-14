#!/usr/bin/env python3
"""Checks a translated game against SkoolKit's Z80 simulator.

    python -P verify.py <game> [--frames 300] [--seed 1] [--no-contention]

Runs build/<game>/<game>-test.exe and the simulator (CMIOSimulator: the ULA's memory and I/O contention, as the game;
with --no-contention the plain Simulator and the game's --no-contention) from the same memory image with
the same scripted key presses, and compares RAM (CRC) and registers at the end of
every frame. On a mismatch it traces both through the first bad frame and prints the
first instruction where they differ (needs: .\\build.ps1 <game> -Trace).
"""
import argparse
import json
import os
import random
import subprocess
import sys
import tomllib
import zlib

from skoolkit.simulator import Simulator
from skoolkit.cmiosimulator import CMIOSimulator
from skoolkit.simtables import BIT
from skoolkit.simutils import A, F, B, C, D, E, H, L, IXh, IXl, IYh, IYl, SP, PC, T, IFF, R

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ROOT)   # recomp.py next to this file (python -P leaves the script's folder out)
from recomp import KEY_ROWS, bank_block, virtual_tape  # noqa: E402

FRAME_T, INT_LEN = 69888, 32


class Ports:
    """Keyboard on even ports, idle Kempston on $1F, 0xFF elsewhere: as io_in() in spectrum.c."""

    def __init__(self, kempston):
        self.rows = [0x1F] * 8
        self.kempston = kempston

    def read_port(self, registers, port):
        if (port & 0xFF) == 0x1F and self.kempston:
            return 0
        if port & 1:
            return 0xFF
        v = 0x1F
        for r in range(8):
            if not port & (0x100 << r):
                v &= self.rows[r]
        return v | 0xE0

    bank = None   # [bank] with --music ay: (its page, the 16K not paged in, the memory, [paged in])

    def write_port(self, registers, port, value, *args):
        if self.bank and not port & 0x8002:   # OUT $7FFD: the bank in or out at $C000, as spectrum.c bank_page
            page, other, m, state = self.bank
            want = (value & 7) == page
            if want != state[0]:
                t = bytes(m[0xC000:0x10000])
                m[0xC000:0x10000] = other
                other[:] = t
                state[0] = want


def key_code(name):
    """'5' -> (half-row, bit), from recomp.py's keyboard table."""
    return next((r, row.split().index(name)) for r, row in enumerate(KEY_ROWS) if name in row.split())


def key_script(frames, seed, start='5', avoid=()):
    """Nothing for 50 frames, the start key for 10, then random keys held 2-25 frames
    (never the `avoid` keys). game.toml [verify] sets start and avoid; start may be several
    keys, each held 10 frames, 10 apart ("1 0": the keyboard, then start, on a menu that
    begins on Kempston, which the random keys cannot play)."""
    rng = random.Random(seed)
    starts = [key_code(k) for k in start.split()]
    end = 40 + 20 * len(starts)   # one key: 60, as before
    banned = {key_code(k) for k in avoid}
    keys = [(r, b) for r in range(8) for b in range(5) if (r, b) not in banned]
    out, rows, hold = [], [0x1F] * 8, 0
    for f in range(frames):
        if 50 <= f < end:
            rows = [0x1F] * 8
            i, k = divmod(f - 50, 20)
            if k < 10:
                sr, sb = starts[i]
                rows[sr] &= ~(1 << sb) & 0x1F
        elif f >= end and hold == 0:
            rows = [0x1F] * 8
            for _ in range(rng.randint(0, 3)):
                r, b = rng.choice(keys)
                rows[r] &= ~(1 << b) & 0x1F
            hold = rng.randint(2, 25)
        if f >= end:
            hold -= 1
        out.append(bytes(rows))
    return out


def regs_line(r):
    return (f'{r[A] * 256 + r[F]:04x} {r[B] * 256 + r[C]:04x} {r[D] * 256 + r[E]:04x} '
            f'{r[H] * 256 + r[L]:04x} {r[IXh] * 256 + r[IXl]:04x} {r[IYh] * 256 + r[IYl]:04x} {r[SP]:04x}')


def plain_bit_hl(sim):
    """CMIOSimulator takes bits 3 and 5 of F after BIT n,(HL) from MEMPTR, which z80.h does not keep (as the plain
    Simulator): those two bits as the plain Simulator gives them, its waits CMIOSimulator's (Back to Skool's ROM
    keyboard scan pushes them, 2026-12-13)."""
    r, m = sim.registers, sim.memory
    for b in range(8):
        def func(f0=sim.after_CB[0x46 + 8 * b], b=b):
            c, v = r[F] % 2, m[r[L] + 256 * r[H]]
            f0()
            r[F] = BIT[c][b][v]
        sim.after_CB[0x46 + 8 * b] = func


def vtape_loader(cfg, tape):
    """[virtual_tape] (R-Type's levels): the game's loader as spectrum.c vtape_load does it, at once: the next block of
    the length DE with the game's flag goes to IX (the tape rewound once past the last), carry set, then on at exit.
    Returns (the loader's address, the hook), (None, None) without one."""
    vt = cfg.get('virtual_tape')
    if not vt:
        return None, None
    data, blocks, p = virtual_tape(cfg, tape), [], 0
    while p < len(data):
        n = int.from_bytes(data[p:p + 2], 'little')
        blocks.append(data[p + 2:p + 2 + n])
        p += 2 + n
    pos = [0]

    def load(r, m):
        de, ix = r[D] << 8 | r[E], r[IXh] << 8 | r[IXl]
        r[F] &= 0xFE
        for i in list(range(pos[0], len(blocks))) + list(range(len(blocks))):
            b = blocks[i]
            if len(b) == de + 2 and b[0] == vt['flag']:
                for j in range(de):
                    if (ix + j) & 0xFFFF >= 0x4000:
                        m[(ix + j) & 0xFFFF] = b[1 + j]
                ix = (ix + de) & 0xFFFF
                r[IXh], r[IXl], r[D], r[E] = ix >> 8, ix & 0xFF, 0, 0
                r[F] |= 1
                pos[0] = i + 1
                break
        if 'exit' in vt:
            r[PC] = vt['exit']
        else:
            r[PC] = m[r[SP]] | m[(r[SP] + 1) & 0xFFFF] << 8
            r[SP] = (r[SP] + 2) & 0xFFFF
    return vt['loader'], load


def skip_hooks(cfg, ports):
    """[skip]: instruction -> (one of its keys held, go on at `to`), as recomp.py's hook."""
    out = {}
    for k, v in cfg.get('skip', {}).items():
        codes = [key_code(n.upper()) for n in v['keys'].split()]
        out[int(k, 0)] = (lambda codes=codes: any(not ports.rows[r] >> b & 1 for r, b in codes),
                          lambda r, m, to=v['to']: r.__setitem__(PC, to))
    return out


def reference(mem, cfg, start, frames, keys, trace=None, sim_cls=CMIOSimulator, tape=None, ay=False):
    """Simulator.run(interrupts=True), unrolled so we can stop at every frame."""
    regs = dict(start['registers'])
    regs['PC'] = start['start']
    st = start['state']
    sim = sim_cls(mem, regs, {'im': st.get('im', 1), 'iff': st.get('iff', 0), 'tstates': st.get('tstates', 0)})
    if sim_cls is CMIOSimulator:
        plain_bit_hl(sim)
    ports = Ports(cfg.get('pad', {}).get('joystick', 'kempston') == 'kempston')
    if ay and cfg.get('bank'):   # the Music option on AY: the game's 128K flag on, its bank paged by OUT $7FFD
        sim.memory[cfg['bank']['flag']] = 1
        other = bytearray(0x4000)
        b = bank_block(cfg, tape)
        other[:len(b)] = b
        ports.bank = (cfg['bank']['page'], other, sim.memory, [False])
    sim.set_tracer(ports)
    r, m, ops = sim.registers, sim.memory, sim.opcodes
    hooks = skip_hooks(cfg, ports)
    loader, vtape_load = vtape_loader(cfg, tape)
    if loader is not None:
        hooks[loader] = (lambda: True, vtape_load)
    next_int = r[T] // FRAME_T * FRAME_T
    if r[T] >= next_int + INT_LEN:
        next_int += FRAME_T
    frame, lines, tr = 0, [], []
    while frame < frames:
        pc = r[PC]
        if trace and trace[0] <= frame < trace[1]:
            tr.append(f'{pc:04x} {regs_line(r)} {r[T]}')
        if pc in hooks and hooks[pc][0]():   # as the exe's hooks: the instruction's T-states and R counted, not its body
            saved = list(r)
            ops[m[pc]]()
            t, rr = r[T], r[R]
            r[:] = saved
            r[T], r[R] = t, rr
            hooks[pc][1](r, m)
        else:
            ops[m[pc]]()
        if r[T] >= next_int:
            if r[T] < next_int + INT_LEN:
                if r[IFF]:
                    sim.accept_interrupt(r, m, pc)
            else:
                next_int += FRAME_T
                frame += 1
                lines.append(f'{frame} {zlib.crc32(m[0x4000:0x10000]):08x} {regs_line(r)} {r[T]}')
                ports.rows = list(keys[frame - 1]) if frame <= len(keys) else [0x1F] * 8
    return lines, tr


def run_exe(exe, frames, keyfile, trace=None, extra=()):
    args = [exe, '--test', str(frames), '--input', keyfile, *extra]
    if trace:
        args += ['--trace', str(trace[0]), str(trace[1])]
    res = subprocess.run(args, capture_output=True, text=True)
    if res.returncode:
        sys.exit(f'{exe} failed: {res.stderr.strip()}')
    out = res.stdout.splitlines()
    return [s for s in out if len(s.split()) == 10], [s for s in out if len(s.split()) == 9]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('game')
    ap.add_argument('--frames', type=int, default=300)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--no-contention', action='store_true', help='both without the ULA\'s contention')
    ap.add_argument('--music', help='ay: the Music option on AY (the [bank] games: their 128K branches and bank)')
    ap.add_argument('--keys', help='a test exe\'s --input file instead of the random keys (R-Type: rtype_keys.py)')
    a = ap.parse_args()
    sim_cls, extra = (Simulator, ('--no-contention',)) if a.no_contention else (CMIOSimulator, ())
    if a.music:
        extra += ('--music', a.music)
    out = os.path.join(ROOT, 'build', a.game)
    with open(os.path.join(ROOT, 'games', a.game, 'game.toml'), 'rb') as f:
        cfg = tomllib.load(f)
    with open(os.path.join(out, 'memory.bin'), 'rb') as f:
        image = f.read()
    with open(os.path.join(out, 'start.json')) as f:   # registers and state, as recomp.py resolved them
        start = json.load(f)
    v = cfg.get('verify', {})
    if a.keys:
        with open(a.keys, 'rb') as f:
            raw = f.read()
        keys = [raw[i:i + 8] for i in range(0, min(len(raw), 8 * a.frames), 8)]
    else:
        keys = key_script(a.frames, a.seed, v.get('start', '5'), v.get('avoid', '').split())
    keyfile = os.path.join(out, 'keys.bin')
    with open(keyfile, 'wb') as f:
        f.write(b''.join(keys))

    got, _ = run_exe(os.path.join(out, f'{a.game}-test.exe'), a.frames, keyfile, extra=extra)
    tape = os.path.join(ROOT, 'games', a.game, cfg['tape']) if 'tape' in cfg else None
    want, _ = reference(bytearray(image), cfg, start, a.frames, keys, sim_cls=sim_cls, tape=tape, ay=a.music == 'ay')
    bad = next((i for i, (g, w) in enumerate(zip(got, want)) if g != w), None)
    if bad is None and len(got) == len(want):
        print(f'OK: {len(want)} frames identical (RAM CRC, registers, T-states)')
        return
    if bad is None:
        sys.exit(f'exe stopped after {len(got)} frames, reference ran {len(want)}')
    print(f'first different frame: {bad + 1}\n  exe: {got[bad]}\n  ref: {want[bad]}')
    exe = os.path.join(out, f'{a.game}-trace.exe')
    if not os.path.exists(exe):
        sys.exit(f'for the instruction trace build with: .\\build.ps1 {a.game} -Trace')
    span = (bad, bad + 1)
    _, tg = run_exe(exe, bad + 1, keyfile, span, extra)
    _, tw = reference(bytearray(image), cfg, start, bad + 1, keys, span, sim_cls, tape, a.music == 'ay')
    for i, (g, w) in enumerate(zip(tg, tw)):
        if g != w:
            print('     pc   af   bc   de   hl   ix   iy   sp  T')
            for s in tw[max(0, i - 4):i]:
                print('  ok ' + s)
            print(f'  exe {g}\n  ref {w}')
            sys.exit(1)
    sys.exit(f'traces agree for {min(len(tg), len(tw))} instructions ({len(tg)} vs {len(tw)})')


if __name__ == '__main__':
    main()
