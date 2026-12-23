#!/usr/bin/env python3
"""zxrecomp: static recompiler from a SkoolKit disassembly (.skool) to C.

    python -P recomp.py games/<name>/game.toml build/<name> [tape.tzx]
    python -P recomp.py recipes/<name>/recipe.toml out/<name> tape.tzx

Writes build/<name>/game.c (the translated program) and memory.bin (the initial
64K memory, used by verify.py). Code addresses come from the 'c' blocks of the
skool file, or from a recipe's code.txt (make_recipe.py) with every byte taken from
the player's tape; everything reachable from them, from the start address and from
the 48K ROM interrupt routine ($0038) is found by recursive descent.

Every instruction becomes a C label. Static jumps are gotos; RET, JP (HL) and
interrupts go through one switch on the program counter. Timing (T-states), the
R register and flags follow SkoolKit's simulator, which verify.py compares against.
"""
import contextlib
import io
import json
import os
import shutil
import struct
import sys
import tempfile
import threading
import tomllib
import zlib

import skoolkit
from skoolkit import skool2bin, sna2skool, tap2sna
from skoolkit import SkoolKitError
from skoolkit.snapshot import Z80, Snapshot

sys.path.insert(1, os.path.dirname(os.path.abspath(__file__)))   # run with -P: its own folder for contention_table
from contention_table import PATTERNS as CT_PATTERNS  # noqa: E402  (make_contention.py: each instruction's bus addresses)

ROM48 = os.path.join(os.path.dirname(skoolkit.__file__), 'resources', '48.rom')
ISR = 0x0038
# SkoolKit's simulator starts from these unless the game says otherwise (simutils.get_registers)
DEFAULT_REGS = {'IY': 0x5C3A, 'SP': 0x5C00, 'I': 0x3F}
C_REGS = {'A': 'rA', 'F': 'rF', 'B': 'rB', 'C': 'rC', 'D': 'rD', 'E': 'rE', 'H': 'rH', 'L': 'rL',
          'BC': 'rBC', 'DE': 'rDE', 'HL': 'rHL', 'IX': 'rIX', 'IY': 'rIY', 'SP': 'rSP', 'I': 'rI',
          '^AF': 'rAF2', '^BC': 'rBC2', '^DE': 'rDE2', '^HL': 'rHL2'}

# joystick types (index = game_joystick in spectrum.c), XInput buttons, keyboard half-rows
JOYSTICKS = ('kempston', 'sinclair1', 'sinclair2', 'cursor', 'keys')   # keys: [pad] left/right/up/down/fire
JOY_DIRS = ('left', 'right', 'down', 'up', 'fire')   # order of game_joy_key (spectrum.c J_ bits)
PAD_BUTTONS = ('a', 'b', 'x', 'y', 'lb', 'rb', 'start', 'lt', 'rs_up', 'rs_down')   # BACK: the keyboard on the screen, in every game
PAD_NAMES = {'rs_up': 'R stick up', 'rs_down': 'down'}
PAD_LT = PAD_BUTTONS[:7] + ('up', 'down', 'left', 'right', 'rt', 'l3', 'r3', 'rs_up', 'rs_down', 'rs_left', 'rs_right')   # [pad.lt]
PAD_LT_COLS, PAD_LT_ROWS = 35, 8   # its help on the screen: a row's letters with no border, half the rows above and half below
MAX_CHEAT = 16   # [[cheat]]s a game may have (spectrum.c's MAX_CHEAT)
KEY_ROWS = ('CAPS Z X C V', 'A S D F G', 'Q W E R T', '1 2 3 4 5',
            '0 9 8 7 6', 'P O I U Y', 'ENTER L K J H', 'SPACE SYM M N B')

R8 = ('rB', 'rC', 'rD', 'rE', 'rH', 'rL', None, 'rA')
CC = ('!(rF & 0x40)', 'rF & 0x40', '!(rF & 0x01)', 'rF & 0x01',
      '!(rF & 0x04)', 'rF & 0x04', '!(rF & 0x80)', 'rF & 0x80')
ALU = ('add_a', 'adc_a', 'sub_a', 'sbc_a', 'and_a', 'xor_a', 'or_a', 'cp_a')
ROT = ('rlc', 'rrc', 'rl', 'rr', 'sla', 'sra', 'sll', 'srl')
ACC = ('rlca();', 'rrca();', 'rla();', 'rra();', 'daa();', 'cpl();', 'scf();', 'ccf();')


class Unsupported(Exception):
    pass


def h4(n):
    return f'0x{n:04x}'


def cv(v, n=1):
    """C text for an operand: a constant, or the memory expression of a rewritable one."""
    if isinstance(v, str):
        return v
    return f'0x{v:02x}' if n == 1 else h4(v)


class Ctx:
    """The bytes of one instruction. Operand bytes in `vol` are read at run time."""

    def __init__(self, mem, addr, vol=frozenset(), opcode=None, opoff=0, opcode2=None):
        self.mem, self.a, self.vol, self.opcode, self.opoff, self.opcode2 = mem, addr, vol, opcode, opoff, opcode2
        self.ops = set()      # offsets of operand bytes
        self.writes = set()   # constant addresses written by this instruction

    def byte(self, off):
        if off == self.opoff and self.opcode is not None:
            return self.opcode
        if off == self.opoff + 1 and self.opcode2 is not None:   # a prefix's rewritten next byte (explore)
            return self.opcode2
        return self.mem[(self.a + off) & 0xFFFF]

    def imm(self, off, n=1):
        self.ops.update(range(off, off + n))
        at = [(self.a + off + i) & 0xFFFF for i in range(n)]
        if any(x in self.vol for x in at):
            return f'mem[{h4(at[0])}]' if n == 1 else f'rd16({h4(at[0])})'
        return self.mem[at[0]] | (self.mem[at[1]] << 8 if n == 2 else 0)

    def write(self, nn, n):
        if isinstance(nn, int):
            self.writes.update((nn + i) & 0xFFFF for i in range(n))


class Ins:
    """flow: ('seq',) ('ei',) ('halt',) ('jp', tgt) ('jpc', cond, extraT, tgt)
    ('call', cond|None, extraT, tgt) ('ret', cond|None, extraT) ('rep', cond, extraT)"""

    def __init__(self, size, body, t, rinc, flow=('seq',)):
        self.size, self.body, self.t, self.rinc, self.flow = size, body, t, rinc, flow
        self.ops, self.writes, self.ct = set(), set(), ''


def rel(nxt, d):
    if isinstance(d, int):
        return (nxt + (d - 256 if d > 127 else d)) & 0xFFFF
    return f'(uint16_t)({h4(nxt)} + (int8_t){d})'


def index_addr(cx, xy, off):
    d = cx.imm(off)
    if isinstance(d, str):
        return f'(uint16_t)({xy} + (int8_t){d})'
    d = d - 256 if d > 127 else d
    return f'(uint16_t)({xy} {"-" if d < 0 else "+"} {abs(d)})'


def decode(cx):
    op = cx.byte(0)
    key = (op, cx.byte(1)) if op in (0xCB, 0xED) else (op,)
    if op == 0xCB:
        ins = dec_cb(cx)
    elif op == 0xED:
        ins = dec_ed(cx)
    elif op in (0xDD, 0xFD):
        xy = 'rIX' if op == 0xDD else 'rIY'
        if cx.byte(1) in (0xDD, 0xED, 0xFD):
            raise Unsupported('chained prefixes')
        try:
            ins = dec_xycb(cx, xy) if cx.byte(1) == 0xCB else dec_main(cx, 1, xy)
            key = (op, 0xCB, cx.byte(3)) if cx.byte(1) == 0xCB else (op, cx.byte(1))
        except Unsupported as e:   # a prefix before an instruction it does not change: on its own, 4 T-states
            if str(e) != 'prefix without effect':   # doing nothing (cheats make them: Pssst's DD 00)
                raise
            ins = Ins(1, '', 4, 1)
    else:
        ins = dec_main(cx, 0, None)
    ins.ct = ct_code(cx, key, ins)
    ins.ops, ins.writes = cx.ops, cx.writes
    return ins


def ct_addr(cx, key, tok):
    """C text (or a constant) for one address of contention_table.py's patterns."""
    if tok.startswith('pc+'):
        return (cx.a + int(tok[3:])) & 0xFFFF
    if tok.startswith('nn+'):
        nn, k = cx.imm(1 if len(key) == 1 else 2, 2), int(tok[3:])
        return (nn + k) & 0xFFFF if isinstance(nn, int) else f'(uint16_t)({nn} + {k})'
    if tok in ('ix+d', 'iy+d'):
        return index_addr(cx, 'rIX' if tok == 'ix+d' else 'rIY', 2)
    if tok == 'ir':
        return '(uint16_t)(rI << 8 | R_VALUE)'
    reg, k = {'hl': 'rHL', 'de': 'rDE', 'bc': 'rBC', 'sp': 'sp'}[tok[:2]], int(tok[2:])
    return reg if k == 0 else f'(uint16_t)({reg} {"+" if k > 0 else "-"} {abs(k)})'


def ct_code(cx, key, ins):
    """The ULA's contention (z80.h CTB, the user 2026-12-13: timing as a real Spectrum's): C that adds up the waits of
    the instruction's bus cycles in d_ (its path not taken) and d2_ (the cycles its path taken adds), at its start, as
    SkoolKit's CMIOSimulator does. '' when none of its addresses or ports can wait."""
    base, taken = CT_PATTERNS[key]
    f = ins.flow
    extra = f[2] if f[0] in ('rep', 'jpc', 'call', 'ret') else 0
    if sum(n for _, n in base) != ins.t or sum(n for _, n in taken) != (extra if taken else 0):
        raise Unsupported(f'contention_table.py and the decoder disagree on the T-states of {bytes(key).hex()}')
    port = None
    if any(tok == 'io' for tok, _ in base):   # OUTI's port is B less one; IN A,(n)'s and OUT (n),A's A and n
        port = ('(uint16_t)(rBC - 256)' if key[0] == 0xED and key[1] in (0xA3, 0xAB, 0xB3, 0xBB) else 'rBC'
                if key[0] == 0xED else f'(uint16_t)(rA << 8 | {cv(cx.imm(1))})')
    can_wait = False

    def cycles(pat, d):
        nonlocal can_wait
        out = []
        for tok, n in pat:
            x = None if tok == 'io' else ct_addr(cx, key, tok)
            if x is None:
                out.append(f'CTIO({d}, {port})')
            elif isinstance(x, int):
                out.append(f'CTK({d}, {n})' if 0x4000 <= x < 0x8000 else f'CTN({n})')
            else:
                out.append(f'CTA({d}, {x}, {n})')
            can_wait = can_wait or not (isinstance(x, int) and not 0x4000 <= x < 0x8000)
        return out

    code = cycles(base, 'd_') + cycles(taken, 'd2_')
    if not can_wait:
        return ''
    return ('CTB2 ' if taken else 'CTB ') + ' '.join(code) + ' CTE'


def dec_main(cx, p, xy):
    op = cx.byte(p)
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    q, k = y & 1, y >> 1
    # (HL) operand; with a DD/FD prefix it becomes (IX+d), d right after the opcode
    mem_op = (x == 0 and z in (4, 5, 6) and y == 6) or (x == 1 and (y == 6) != (z == 6)) or (x == 2 and z == 6)
    o = p + 1 + (1 if xy and mem_op else 0)   # offset of the first immediate byte
    HL = xy or 'rHL'
    used = [not xy]                           # did the prefix change anything?

    def r(i):
        if xy and not mem_op and i in (4, 5):
            used[0] = True
            return xy + ('H' if i == 4 else 'L')
        return R8[i]

    def m():
        if not xy:
            return 'rHL'
        used[0] = True
        return index_addr(cx, xy, p + 1)

    def rp(i, af=False):
        if i == 2:
            used[0] = True
            return HL
        return ('rBC', 'rDE', None, 'rAF' if af else 'rSP')[i]

    def t(base, hl=0, ixd=0):
        if mem_op:
            return ixd if xy else hl
        return base + (4 if xy else 0)

    def done(size, body, tt, flow=('seq',)):
        if not used[0]:
            raise Unsupported('prefix without effect')
        return Ins(size, body, tt, 2 if xy else 1, flow)

    def nxt(size):
        return (cx.a + size) & 0xFFFF

    if x == 0:
        if z == 0:
            if y == 0:
                return done(p + 1, '', t(4))
            if y == 1:
                return done(p + 1, 'EX(rAF, rAF2);', t(4))
            tgt = rel(nxt(p + 2), cx.imm(p + 1))
            if y == 2:
                return done(p + 2, 'rB--;', t(8), ('jpc', 'rB', 5, tgt))
            if y == 3:
                return done(p + 2, '', t(12), ('jp', tgt))
            return done(p + 2, '', t(7), ('jpc', CC[y - 4], 5, tgt))
        if z == 1:
            if q == 0:
                return done(o + 2, f'{rp(k)} = {cv(cx.imm(o, 2), 2)};', t(10))
            used[0] = True
            return done(p + 1, f'{HL} = add16({HL}, {rp(k)});', t(11))
        if z == 2:
            if k < 2:
                rr = ('rBC', 'rDE')[k]
                return done(p + 1, f'wr({rr}, rA);' if q == 0 else f'rA = mem[{rr}];', t(7))
            nn = cx.imm(o, 2)
            if k == 2:
                used[0] = True
                if q == 0:
                    cx.write(nn, 2)
                    return done(o + 2, f'wr16({cv(nn, 2)}, {HL});', t(16))
                return done(o + 2, f'{HL} = rd16({cv(nn, 2)});', t(16))
            if q == 0:
                cx.write(nn, 1)
                return done(o + 2, f'wr({cv(nn, 2)}, rA);', t(13))
            return done(o + 2, f'rA = mem[{cv(nn, 2)}];', t(13))
        if z == 3:
            return done(p + 1, f'{rp(k)}{"++" if q == 0 else "--"};', t(6))
        if z in (4, 5):
            f = 'inc8' if z == 4 else 'dec8'
            if y == 6:
                return done(o, f'{{ uint16_t m_ = {m()}; wr(m_, {f}(mem[m_])); }}', t(0, 11, 23))
            return done(p + 1, f'{r(y)} = {f}({r(y)});', t(4))
        if z == 6:
            if y == 6:
                addr = m()
                return done(o + 1, f'wr({addr}, {cv(cx.imm(o))});', t(0, 10, 19))
            return done(o + 1, f'{r(y)} = {cv(cx.imm(o))};', t(7))
        return done(p + 1, ACC[y], t(4))

    if x == 1:
        if y == 6 and z == 6:
            return done(p + 1, '', t(4), ('halt',))
        if z == 6:
            return done(o, f'{r(y)} = mem[{m()}];', t(0, 7, 19))
        if y == 6:
            return done(o, f'wr({m()}, {r(z)});', t(0, 7, 19))
        return done(p + 1, f'{r(y)} = {r(z)};', t(4))

    if x == 2:
        v = f'mem[{m()}]' if z == 6 else r(z)
        return done(o if z == 6 else p + 1, f'{ALU[y]}({v});', t(4, 7, 19))

    # x == 3
    if z == 0:
        return done(p + 1, '', t(5), ('ret', CC[y], 6))
    if z == 1:
        if q == 0:
            return done(p + 1, f'{rp(k, True)} = pop();', t(10))
        if k == 0:
            return done(p + 1, '', t(10), ('ret', None, 0))
        if k == 1:
            return done(p + 1, 'EX(rBC, rBC2); EX(rDE, rDE2); EX(rHL, rHL2);', t(4))
        used[0] = True
        if k == 2:
            return done(p + 1, '', t(4), ('jp', HL))
        return done(p + 1, f'rSP = {HL};', t(6))
    if z == 2:
        return done(o + 2, '', t(10), ('jpc', CC[y], 0, cx.imm(o, 2)))
    if z == 3:
        if y == 0:
            return done(o + 2, '', t(10), ('jp', cx.imm(o, 2)))
        if y == 2:
            return done(o + 1, f'io_out((uint16_t)(rA << 8 | {cv(cx.imm(o))}), rA);', t(11))
        if y == 3:
            return done(o + 1, f'rA = io_in((uint16_t)(rA << 8 | {cv(cx.imm(o))}));', t(11))
        if y == 4:
            used[0] = True
            return done(p + 1, f'{{ uint16_t v_ = rd16(rSP); wr16(rSP, {HL}); {HL} = v_; }}', t(19))
        if y == 5:
            return done(p + 1, 'EX(rDE, rHL);', t(4))
        if y == 6:
            return done(p + 1, 'IFF = 0;', t(4))
        return done(p + 1, 'IFF = 1;', t(4), ('ei',))
    if z == 4:
        return done(o + 2, '', t(10), ('call', CC[y], 7, cx.imm(o, 2)))
    if z == 5:
        if q == 0:
            return done(p + 1, f'push({rp(k, True)});', t(11))
        return done(o + 2, '', t(17), ('call', None, 0, cx.imm(o, 2)))
    if z == 6:
        return done(o + 1, f'{ALU[y]}({cv(cx.imm(o))});', t(7))
    return done(p + 1, '', t(11), ('call', None, 0, y * 8))


def dec_cb(cx):
    op = cx.byte(1)
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    if x == 1:
        return Ins(2, f'bit({y}, {"mem[rHL]" if z == 6 else R8[z]});', 12 if z == 6 else 8, 2)
    if x == 0:
        val = f'{ROT[y]}({{}})'
    else:
        val = f'{{}} {"|" if x == 3 else "&"} 0x{(1 << y) if x == 3 else (~(1 << y) & 0xFF):02x}'
    if z == 6:
        return Ins(2, f'wr(rHL, {val.format("mem[rHL]")});', 15, 2)
    return Ins(2, f'{R8[z]} = {val.format(R8[z])};', 8, 2)


def dec_xycb(cx, xy):
    addr = index_addr(cx, xy, 2)
    op = cx.byte(3)
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    if x == 1:
        return Ins(4, f'{{ uint16_t m_ = {addr}; bit_xy({y}, mem[m_], m_); }}', 20, 2)
    if x == 0:
        val = f'{ROT[y]}(mem[m_])'
    else:
        val = f'mem[m_] {"|" if x == 3 else "&"} 0x{(1 << y) if x == 3 else (~(1 << y) & 0xFF):02x}'
    copy = f' {R8[z]} = v_;' if z != 6 else ''   # undocumented: result also lands in a register
    return Ins(4, f'{{ uint16_t m_ = {addr}; uint8_t v_ = {val}; wr(m_, v_);{copy} }}', 23, 2)


def dec_ed(cx):
    op = cx.byte(1)
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    q, k = y & 1, y >> 1
    rp = ('rBC', 'rDE', 'rHL', 'rSP')[k]
    if x == 1:
        if z == 0:
            st = '' if y == 6 else f' {R8[y]} = v_;'
            return Ins(2, f'{{ uint8_t v_ = io_in(rBC); rF = SZ53P(v_) | (rF & 1);{st} }}', 12, 2)
        if z == 1:
            return Ins(2, f'io_out(rBC, {"0" if y == 6 else R8[y]});', 12, 2)
        if z == 2:
            return Ins(2, f'rHL = {"sbc16" if q == 0 else "adc16"}(rHL, {rp});', 15, 2)
        if z == 3:
            nn = cx.imm(2, 2)
            if q == 0:
                cx.write(nn, 2)
                return Ins(4, f'wr16({cv(nn, 2)}, {rp});', 20, 2)
            return Ins(4, f'{rp} = rd16({cv(nn, 2)});', 20, 2)
        if z == 4:
            return Ins(2, 'neg();', 8, 2)
        if z == 5:
            return Ins(2, '', 14, 2, ('ret', None, 0))
        if z == 6:
            return Ins(2, f'IM = {(0, 0, 1, 2)[y & 3]};', 8, 2)
        body = ('rI = rA;', 'rzx_end += (uint32_t)rA - Rc; Rc = rA; R7 = rA & 0x80;', 'ld_a_ir(rI);', 'ld_a_ir(R_VALUE);',
                'rrd();', 'rld();', '', '')[y]
        return Ins(2, body, (9, 9, 9, 9, 18, 18, 8, 8)[y], 2)
    if x == 2 and z <= 1 and y >= 4:
        inc = 1 if y in (4, 6) else -1
        fn = ('ldx', 'cpx')[z]
        if y >= 6:
            return Ins(2, '', 16, 2, ('rep', f'{fn}({inc}, 1, {h4(cx.a)})', 5))
        return Ins(2, f'{fn}({inc}, 0, 0);', 16, 2)
    if x == 2 and z == 3 and y in (4, 5):   # OUTI, OUTD (IK+'s AY music: a register a step)
        return Ins(2, f'outx({1 if y == 4 else -1});', 16, 2)
    if x == 2 and z <= 3 and y >= 4:
        raise Unsupported('block I/O instruction')
    return Ins(2, '', 8, 2)   # unassigned ED opcode: NOP


def calc_returns(mem, p):
    """Where code goes on after the ROM calculator's bytecode at p (RST $28): after each end-calc
    ($38) reached, following its jumps (jump-true $00, jump $33, dec-jr-nz $35: an offset byte
    from that byte) and skipping stk-data's number ($34: 1-4 bytes, and one for an exponent of 0) and a series'
    constants ($86, $88, $8C: that many numbers of the same form; SIN's held a $38, and CIRCLE needs SIN)."""
    todo, seen, out = [p], set(), set()
    while todo:
        q = todo.pop()
        if q in seen or not p <= q < p + 256:   # a stream is a few dozen bytes: past that, not one
            continue
        seen.add(q)
        op = mem[q]
        if op == 0x38:
            out.add((q + 1) & 0xFFFF)
        elif op in (0x00, 0x33, 0x35):
            todo.append((q + 1 + (mem[(q + 1) & 0xFFFF] ^ 0x80) - 0x80) & 0xFFFF)
            if op != 0x33:
                todo.append((q + 2) & 0xFFFF)
        elif op == 0x34 or 0x80 <= op <= 0x9F:
            r = (q + 1) & 0xFFFF
            for _ in range(1 if op == 0x34 else op & 0x1F):
                b = mem[r]
                r = (r + 1 + (b >> 6) + 1 + (0 if b & 0x3F else 1)) & 0xFFFF
            todo.append(r)
        else:
            todo.append((q + 1) & 0xFFFF)
    return sorted(out)


CALL_DATA = {}   # game.toml call_data: routine -> bytes of data after each CALL to it (the routine skips them)
VOLATILE = set()   # [volatile]: operand bytes the program rewrites through a pointer (read at run time)
ONCE = set()       # run_once: bytes of code that runs once and then holds data, which the program may write
# [redirect]: an address the game copies code to at run time, one of several routines (an input routine):
# CALLs and JPs to it run the source instead, a C expression -> its address;
# 'sources' are all it can be, explored as code
REDIRECT = {}
# 'size' (the bytes copied): an interrupt inside a routine run from its source pushes its address in the copy,
# and code returning there (dispatch) goes on in the source of the routine the copy holds
ALIAS = {}   # instruction address in a source -> the same in the copy
# overlay: (first, last), where the code changes with the level loaded (R-Type's levels): each version is translated
# on its own, its labels O<n>_, and dispatch picks the one memory holds (spectrum.c ovl_pick)
ZONE = None
OVL = None   # the version c_source is writing, None: the common code
KNOWN = {}   # the instructions translated, per version (None: the common code): a jump elsewhere goes through dispatch
# [bank]: the 128K's bank of music paged in at $C000 (the Dizzy games' AY player): its code translated on its own (labels
# K_), the game's calls into it through dispatch, which picks it while it is paged in (spectrum.c bank_page)
BANK = None   # (its first address, the entries the game calls)


def call_data_end(mem, nxt, spec):
    """Where the code goes on after the data that follows a CALL: spec is a number of bytes, or
    {header, next, end} for text of any length: `header` bytes, then characters up to a `next` byte
    (another header follows) or the `end` byte, after which it returns; header and next may be left
    out (text up to an end byte), and `step` makes the items that many bytes, the end looked for in
    their first; `params` gives the bytes of arguments after each byte below len(params) (control
    codes with arguments, which may be the end byte); after `list_code`, whose last two arguments are
    a routine it calls, `lists` gives for a routine the items it reads next ([size, end])."""
    if isinstance(spec, int):
        return (nxt + spec) & 0xFFFF
    params = spec.get('params', [])
    lists = {int(k, 0): v for k, v in spec.get('lists', {}).items()}
    a = nxt + spec.get('header', 0)
    while (c := mem[a & 0xFFFF]) != spec['end']:
        a += (spec.get('step', 1) + (spec.get('header', 0) if c == spec.get('next', -1) else 0)
              + (params[c] if c < len(params) else 0))
        if c == spec.get('list_code', -1):
            size, end = lists.get(mem[(a - 2) & 0xFFFF] | mem[(a - 1) & 0xFFFF] << 8, (0, None))
            if size:
                while mem[a & 0xFFFF] != end:
                    a += size
                a += 1
    return (a + 1) & 0xFFFF


def successors(a, ins, mem):
    nxt = (a + ins.size) & 0xFFFF
    f = ins.flow
    kind = f[0]
    tgt = [f[-1]] if kind in ('jp', 'jpc', 'call') and isinstance(f[-1], int) else []
    if tgt and tgt[0] in REDIRECT:
        tgt = list(REDIRECT[tgt[0]]['sources'])
        return tgt if kind == 'jp' else tgt + [nxt]
    if kind == 'jp' or (kind == 'ret' and f[1] is None):
        return tgt
    if kind == 'call' and ins.size == 1 and tgt == [0x08]:
        return tgt   # RST 8 is followed by an error code and never returns
    if kind == 'call' and ((ins.size == 1 and tgt == [0x28]) or (tgt in ([0x335E], [0x3362]) and f[1] is None)):
        # RST $28, or CALL GEN-ENT-1 / GEN-ENT-2 (the series generator's, $344A, $345D): calculator bytecode, then code
        return tgt + calc_returns(mem, nxt)
    if kind == 'call' and tgt and tgt[0] in CALL_DATA:
        return tgt + [call_data_end(mem, nxt, CALL_DATA[tgt[0]])]   # inline data, then the code it returns to
    return tgt + [nxt]   # a CALL also returns to the next instruction


def label(t):
    """The C label of the instruction at t; None inside the overlay zone from the common code (dispatch picks) and
    where nothing is translated (dead_code: bad_pc says so if it ever runs)."""
    if BANK is not None:   # the bank's code: its own labels from $C000 up; the common code calls its entries by dispatch
        if OVL == 'K':
            if t >= BANK[0]:
                return f'K_{t:04x}' if t in KNOWN.get('K', ()) else None
            return f'L_{t:04x}' if t in KNOWN.get(None, ()) else None
        if t in BANK[1]:
            return None
    if ZONE and ZONE[0] <= t <= ZONE[1]:
        return f'O{OVL}_{t:04x}' if OVL is not None and t in KNOWN.get(OVL, ()) else None
    return f'L_{t:04x}' if t in KNOWN.get(None, ()) else None


def jump(t):
    lab = label(t)
    return f'goto {lab};' if lab else f'pc = {h4(t)}; goto dispatch;'


def go(tgt):
    """Interrupt check, then jump to a constant address or a computed one."""
    if isinstance(tgt, int) and tgt in REDIRECT:   # an interrupt here returns to the copy
        return f'pc = (uint16_t)({REDIRECT[tgt]["to"]}); CHK({h4(tgt)}); goto dispatch;'
    if isinstance(tgt, int):
        return f'CHK({h4(ALIAS.get(tgt, tgt))}); {jump(tgt)}'
    return f'pc = {tgt}; CHK(pc); goto dispatch;'


def c_code(a, ins):
    """C statements for one instruction; returns (code, falls_through)."""
    code, falls = c_code_t(a, ins)
    if ins.ct:   # the contention's waits (ct_code), in a block of their own: d_ and d2_
        code = '{ ' + code + ' }'
    return code, falls


def c_code_t(a, ins):
    nxt = (a + ins.size) & 0xFFFF
    s = f'Rc += {ins.rinc}; T += {ins.t};'
    if ins.ct:
        s = f'{ins.ct} T += d_; {s}'
    if ins.body:
        s += ' ' + ins.body
    f = ins.flow
    kind = f[0]
    if 'CTB2' in ins.ct:   # the path taken's waits
        f = f[:2] + (f'd2_ + {f[2]}',) + f[3:]
    chk_next = f' CHK({h4(ALIAS.get(nxt, nxt))});'
    if kind == 'seq':
        return s + chk_next, True
    if kind == 'ei':
        return s + f' EICHK(); RZXCHK({h4(ALIAS.get(nxt, nxt))});', True
    if kind == 'halt':
        loop = go(a) if a in REDIRECT else f'CHKH({h4(ALIAS.get(a, a))}); {jump(a)}'   # CHKH: a replay returns past it
        return s + f' if (IFF && T % FRAME_T < INT_LEN) {{ CHK({h4(nxt)}); {jump(nxt)} }} {loop}', False
    if kind == 'jp':
        return f'{s} {go(f[1])}', False
    if kind == 'rep':
        return f'{s} if ({f[1]}) {{ T += {f[2]}; {go(a)} }}' + chk_next, True
    if kind == 'jpc':
        extra = f'T += {f[2]}; ' if f[2] != 0 else ''
        return f'{s} if ({f[1]}) {{ {extra}{go(f[3])} }}' + chk_next, True
    if kind == 'call':
        inner = f'push({h4(nxt)}); {go(f[3])}'
        if f[1] is None:
            return f'{s} {inner}', False
        return f'{s} if ({f[1]}) {{ T += {f[2]}; {inner} }}' + chk_next, True
    # ret
    inner = 'pc = pop(); CHK(pc); goto dispatch;'
    if f[1] is None:
        return f'{s} {inner}', False
    return f'{s} if ({f[1]}) {{ T += {f[2]}; {inner} }}' + chk_next, True


SUB_MODES = {'none': 0, 'isub': 1, 'ssub': 2, 'rsub': 3}
FIX_MODES = {'none': 0, 'ofix': 1, 'bfix': 2, 'rfix': 3}   # game.toml fix: the disassembly's @*fix corrections


class InPlaceWriter(skool2bin.BinWriter):
    """skool2bin's parser (it applies @isub/@ssub/@rsub), but every instruction stays at
    its skool address: skool2bin packs code across 'i' blocks, moving what follows."""

    def _parse_instruction(self, address, line, removed):
        if skool2bin.parse_address(line[1:6]) is not None:
            address = None
        return super()._parse_instruction(address, line, removed)


def parse_skool(path, mem, subs, fix='none'):
    """Assembles the skool file into mem. Returns (code addresses, their text, every line's address)."""
    bw = InPlaceWriter(path, asm_mode=SUB_MODES[subs], fix_mode=FIX_MODES[fix])
    mem[bw.base_address:bw.end_address] = bytes(bw.snapshot[bw.base_address:bw.end_address])
    code, texts, lines = [], {}, []
    for entry in bw.entries:
        for i in entry.instructions:
            lines.append(i.real_address)
            if entry.ctl == 'c' and not i.operation.lower().startswith('def'):
                code.append(i.real_address)
                texts[i.real_address] = i.operation
    return code, texts, lines


def live_code(code, cfg):
    """The skool file's code without game.toml's dead_code: [first, last] ranges the disassembly
    documents as code that never runs and would lead the translator into data (Skool Daze's
    old save-to-tape routine)."""
    return [a for a in code if not any(lo <= a <= hi for lo, hi in cfg.get('dead_code', []))]   # (explore stops there too)


def fix_bytes(path, subs, fix):
    """{address: byte} the fix mode (@bfix...) changes: pokes for the tape, which has the bugs."""
    if fix == 'none':
        return {}
    a = InPlaceWriter(path, asm_mode=SUB_MODES[subs]).snapshot
    b = InPlaceWriter(path, asm_mode=SUB_MODES[subs], fix_mode=FIX_MODES[fix]).snapshot
    return {x: b[x] for x in range(65536) if a[x] != b[x]}


def smc_at(mem, a, smc):
    """The rewritten byte ([smc]) of the instruction at a: its opcode, or the one after a CB, ED, DD or FD prefix
    (cheats rewrite those: Mikie's DEC (IY+d) an OR (IY+d)), or the last of DD CB d op / FD CB d op (Dizzy's
    BIT b,(IX+0) and SET b,(IX+0), b the room's)."""
    if a in smc:
        return a
    b = (a + 1) & 0xFFFF
    if mem[a] in (0xCB, 0xED, 0xDD, 0xFD) and b in smc:
        return b
    d = (a + 3) & 0xFFFF
    return d if mem[a] in (0xDD, 0xFD) and mem[b] == 0xCB and d in smc else None


def explore(mem, seeds, smc, vol, skool_code, fixed=frozenset(), stop=None, stopped=None):
    """Decode everything reachable from seeds. Returns {addr: [(opcode variant|None, Ins)]}. fixed: opcodes only
    cheats rewrite, whose operands stay (unless a cheat pokes them too: in vol). stop(a): not explored, into stopped
    (the overlay zone's other side)."""
    found, todo, warn = {}, sorted(seeds), []
    while todo:
        a = todo.pop()
        if stop and stop(a):
            stopped.add(a)
            continue
        if a in found:
            continue
        s = smc_at(mem, a, smc)
        variants = [None] if s is None else smc[s]
        found[a] = []
        for v in variants:
            # a rewritten opcode comes with rewritten operands: read them at run time (but for a cheat's, the
            # program's own writes into its operands stay known)
            vv = vol if v is None or s in fixed else vol | {(a + i) & 0xFFFF for i in range(1, 4)}
            # a rewritten prefix whose next byte is rewritten too (Decathlon's CB 4F or NOP NOP, the bit a defined
            # key's): one variant per pair, (prefix, next byte)
            nexts = smc[(a + 1) & 0xFFFF] if s == a and v in (0xCB, 0xED, 0xDD, 0xFD) and (a + 1) & 0xFFFF in smc \
                else [None]
            for w in nexts:
                try:
                    ins = decode(Ctx(mem, a, vv, v, 0 if s is None else (s - a) & 0xFFFF, w))
                except Unsupported as e:
                    sys.exit(f'${a:04X}: {e} (bytes {mem[a:a + 4].hex()})')
                found[a].append((v if w is None else (v, w), ins))
                for n in successors(a, ins, mem):
                    if n not in found:
                        todo.append(n)
        if a >= 0x4000 and a not in skool_code:
            warn.append(a)
    if warn and skool_code:   # without a code list every address is "new"
        print(f'note: {len(warn)} code addresses not marked as code in the skool file: '
              + ' '.join(f'${a:04X}' for a in sorted(warn)[:20]))
    return found


def find_volatile(mem, found, smc):
    """Operand bytes that the program rewrites (LD (nn),r into its own code)."""
    owners = {}
    for a, variants in found.items():
        for _, ins in variants:
            for off in range(ins.size):
                owners.setdefault((a + off) & 0xFFFF, []).append((a, off, ins))
    writes = set()
    for a, variants in found.items():
        for _, ins in variants:   # run_once code: what it writes into itself while it runs counts, the data put there after does not
            writes |= ins.writes if a in ONCE else ins.writes - ONCE
    vol = set()
    for w in sorted(writes):
        if w < 0x4000:
            continue
        for a, off, ins in owners.get(w, []):
            if off in ins.ops:
                vol.add(w)
            elif w != smc_at(mem, a, smc) and w not in smc:   # listed: the start of another variant
                sys.exit(f'${w:04X} is written by the program and is an opcode byte of the instruction '
                         f'at ${a:04X}: list its variants under [smc] in game.toml')
    return frozenset(vol | VOLATILE)


def spectrum_key(name, where):
    """A Spectrum key's code, row * 8 + bit (spectrum.c keyrow), from its name."""
    for r, row in enumerate(KEY_ROWS):
        if str(name).upper() in row.split():
            return r * 8 + row.split().index(str(name).upper())
    sys.exit(f'{where}: unknown Spectrum key "{name}" (keys: {" ".join(KEY_ROWS)})')


def pad_config(pad):
    """[pad] in game.toml -> (joystick index, per-button code: -1 fire, -2 nothing, -3 - i the joystick direction
    JOY_DIRS[i] (left, right, down, up: Pentagram's X = "down", its jump), else row*8+bit,
    key per joystick direction for joystick = "keys": row*8+bit, -2 nothing)."""
    def key(name):
        return spectrum_key(name, '[pad]')

    if pad.get('joystick', 'kempston') not in JOYSTICKS:
        sys.exit(f'[pad] joystick must be one of {", ".join(JOYSTICKS)}')
    keys_joystick = pad.get('joystick') == 'keys'
    codes = [[-1, -2] for _ in range(6)] + [[-2, -2] for _ in PAD_BUTTONS[6:]]   # A B X Y LB RB fire; the others do nothing
    dirs = [-2] * 5
    for button, name in pad.items():
        if button in ('joystick', 'fourway', 'help', 'type', 'flag_at') or isinstance(name, dict):   # help: F1's extra lines (pad_help); [pad.lt], type: pad_more
            continue
        if keys_joystick and button in JOY_DIRS:
            dirs[JOY_DIRS.index(button)] = key(name)
            continue
        if button not in PAD_BUTTONS:
            sys.exit(f'[pad]: unknown button "{button}" (buttons: {" ".join(PAD_BUTTONS)}'
                     f'{"; with joystick = keys also " + " ".join(JOY_DIRS) if keys_joystick else ""})')
        codes[PAD_BUTTONS.index(button)] = ([-1, -2] if name == 'fire' else [-3 - JOY_DIRS.index(name), -2] if name in JOY_DIRS[:4]
                                            else [*map(key, name.split()), -2][:2])
    return JOYSTICKS.index(pad.get('joystick', 'kempston')), codes, dirs


def has_kempston(pad):   # port $1F is there: the pad is a Kempston, or can become one ([pad.now])
    return pad.get('joystick', 'kempston') == 'kempston' or bool(pad.get('now', {}).get('kempston'))


def pad_now(pad, dirs):
    """[pad.now]: the keys the game listens to now, for one whose keys the player can change (a C expression per direction and
    fire, usually pad_key(mask, row) on the bytes the game keeps them in; -2, or none given: [pad]'s own) -> the C lines of
    game_joy_key. kempston = true: the game can be put on a Kempston too, whose port is then there (row 0 in pad_key)."""
    now = {k: v for k, v in pad.get('now', {}).items() if k != 'kempston'}
    if now and pad.get('joystick') != 'keys' or not set(now) <= set(JOY_DIRS):
        sys.exit(f'[pad.now]: {" ".join(JOY_DIRS)}, with joystick = "keys"')
    keys = f'static const signed char k[5] = {{{", ".join(map(str, dirs))}}};'
    if not now:
        return [f'int game_joy_key(int i) {{ {keys} return k[i]; }}   /* joystick "keys": {" ".join(JOY_DIRS)} */']
    return ['static int pad_key(int mask, int row) {   /* a key as the game keeps it: its bit alone, or all the others, and its row\'s port */',
            '    int b = 0, r = 0;',
            '    mask &= 0x1F;',
            '    if (mask & (mask - 1)) mask ^= 0x1F;',
            '    if (!mask || mask & (mask - 1)) return -2;',
            '    while (!(mask >> b & 1)) b++;',
            '    if (!row) return 100 + b;   /* the Kempston\'s port */',
            '    while (r < 8 && row >> r & 1) r++;',
            '    return r < 8 ? r * 8 + b : -2;',
            '}',
            f'int game_joy_key(int i) {{   /* joystick "keys": {" ".join(JOY_DIRS)}, as the player chose them */',
            f'    {keys}',
            '    int c = -2;',
            '    switch (i) {',
            *[f'    case {JOY_DIRS.index(d)}: c = (int)({e}); break;' for d, e in now.items()],
            '    }',
            '    return c == -2 ? k[i] : c;',
            '}']


def pad_more(pad):
    """[pad.lt] (with the left trigger held, button = "key" or "key key", both at once; help: the lines shown while it
    is held) and [[pad.type]] (when: a C expression, true while the game waits for a key of a number or a name, or at: the
    instructions it goes round waiting for it, or both; keys: the
    ones to choose from, "*" the whole keyboard (top: above the picture when there is no border, for a game that writes at the bottom); leave: the key that gives up, if any; delete: false when the game
    has none, or { do = "C statements", goto = address } at the at instructions, for one that has none and gets it here; or stick: the three keys that the
    stick's left and right and A press then, as at "press any key") -> the C lines of spectrum.c's pad_lt and pad_type."""
    lt, codes = pad.get('lt', {}), [[-2, -2] for _ in PAD_LT]
    if isinstance(lt, str):   # an ordinary button
        lt = {}
    for button, names in lt.items():
        if button == 'help':
            continue
        if button not in PAD_LT or not 1 <= len(names.split()) <= 2:
            sys.exit(f'[pad.lt] {button} = "{names}": one or two keys for one of {" ".join(PAD_LT)}')
        for i, name in enumerate(names.split()):
            codes[PAD_LT.index(button)][i] = spectrum_key(name, '[pad.lt]')
    lines = lt.get('help', [])
    if bool(lt) != bool(lines) or len(lines) > PAD_LT_ROWS or any(len(s) > PAD_LT_COLS for s in lines):
        sys.exit(f'[pad.lt] help: 1 to {PAD_LT_ROWS} lines of at most {PAD_LT_COLS} letters')
    types = pad.get('type', [])
    for t in types:
        if 'stick' in t:
            if len(t['stick'].split()) != 3 or 'keys' in t:
                sys.exit('[[pad.type]] stick = "left right A": three keys, and no keys')
            continue
        if t['keys'] != '*' and not (t['keys'].isascii() and t['keys'].isalnum() and t['keys'] == t['keys'].upper() and len(t['keys']) <= 16):
            sys.exit(f'[[pad.type]] keys = "{t["keys"]}": at most 16 letters and digits, or "*" (the whole keyboard)')
    return [f'const signed char game_pad_lt[{len(PAD_LT)}][2] = {{{", ".join(f"{{{a}, {b}}}" for a, b in codes)}}};   /* {" ".join(PAD_LT)} */',
            f'const char *const game_pad_lt_help[] = {c_strings(lines)};',
            'const PadType game_pad_type[] = {' + ', '.join(
                [f'{{"{t.get("keys", "")}{"^" if t.get("top") else ""}{"~" if t.get("delete") is False else ""}", {spectrum_key(t["leave"], "[[pad.type]] leave") if "leave" in t else -2}, {{'
                 + ', '.join(str(spectrum_key(k, '[[pad.type]] stick')) for k in t.get('stick', 'ENTER ENTER ENTER').split()) + '}}' for t in types]
                + ['{NULL, -2, {0, 0, 0}}']) + '};',
            'int game_pad_typing(void) { return ' + ''.join(
                f'({" && ".join(([f"pad_asked == {i + 1}"] if "at" in t else []) + ([f"({t['when']})"] if "when" in t else []))}) ? {i + 1} : '
                for i, t in enumerate(types)) + '0; }']


def pad_help(cfg, joystick, codes, dirs):
    """Lines for the F1 help: what the controller does in this game."""
    if 'pad' not in cfg:
        return ['Not set up for this game: keyboard only']
    names = ('Kempston', 'Sinclair 1', 'Sinclair 2', 'Cursor')
    key = lambda c: KEY_ROWS[c >> 3].split()[c & 7]
    name = lambda i: PAD_NAMES.get(PAD_BUTTONS[i], PAD_BUTTONS[i].upper())
    fire = [name(i) for i, (c, _) in enumerate(codes) if c == -1] + ['RT']
    keys = [f'{name(i)}: {key(c) + (" + " + key(d) if d >= 0 else "") if c >= 0 else "stick " + JOY_DIRS[-3 - c]}'
            for i, (c, d) in enumerate(codes) if c >= 0 or c <= -3]
    if JOYSTICKS[joystick] == 'keys':   # the stick presses keys
        stick = ['Stick, D-pad: ' + '  '.join(f'{d} {key(c)}' for d, c in zip(JOY_DIRS[:4], dirs) if c >= 0)]
        fire_line = [f'{" ".join(fire)}: {key(dirs[4])}'] if dirs[4] >= 0 else []
        if 'now' in cfg['pad']:
            fire_line.append('Other keys chosen in the game: these follow them')
    else:
        stick, fire_line = [f'Stick, D-pad: {names[joystick]} joystick'], [f'{" ".join(fire)}: fire']
    extra = list(cfg['pad'].get('help', []))   # what else the game does with the controller (Jetpac: down hovers)
    if isinstance(cfg['pad'].get('lt'), dict):
        extra.append('LT held: more commands, listed on the screen')
    extra.append('BACK: the Spectrum\'s keyboard on the screen')
    return stick + fire_line + (['  '.join(keys)] if keys else []) + extra + ['On the PC: arrows + right Ctrl']


DRUMS = ('kick', 'snare', 'tom', 'hat', 'machine_kick', 'machine_snare')   # [audio] effects the Stereo option spreads


def stereo_pans(audio):
    """[audio] notes: each voice's place, -1 left to 1 right (spectrum.c scales it by STEREO_WIDTH), in voice order:
    the voices of one entry, played together, spread across; an entry of one voice in the middle (another tune, or
    notes taking turns: Jet Set Willy's theme)."""
    pans = []
    for a in sorted(audio.get('notes', {}), key=lambda k: int(k, 0)):
        n = len(audio['notes'][a])
        pans += [0.0] if n == 1 else [-1 + 2 * i / (n - 1) for i in range(n)]
    if 'voice_pan' in audio:   # given: one tune whose voices start at instructions of their own (the Dizzy games' player)
        if len(audio['voice_pan']) != len(pans):
            sys.exit(f'[audio] voice_pan: {len(audio["voice_pan"])} places for {len(pans)} voices')
        pans = [float(p) for p in audio['voice_pan']]
    return pans


def stereo_of(audio):   # the Stereo option does something (the game's menu and the launcher show it): voices or drums
    return (any(stereo_pans(audio)) or any(e[0] in DRUMS for e in audio.get('effects', {}).values())   # apart, or the
            or bool(audio.get('pan')) or bool(audio.get('ay')))                     # beeper placed, or the AY's ABC


def has_music(audio):   # the Music option does something: notes or effects to draw ([audio] pan alone: Stereo only)
    return bool(audio.get('notes') or audio.get('effects'))


def hiscore_bytes(cfg):
    """[hiscore] bytes = [[address, length], ...]: where the game keeps its record (spectrum.c: 256 bytes at most)."""
    ranges = [(int(a), int(n)) for a, n in cfg.get('hiscore', {}).get('bytes', [])]
    if any(n < 1 or a < 0x4000 or a + n > 0x10000 for a, n in ranges) or sum(n for _, n in ranges) > 256:
        sys.exit('[hiscore] bytes: [address, length] pairs in RAM, 256 bytes at most in all')
    if cfg.get('hiscore', {}).get('restore_at') and not ranges:
        sys.exit('[hiscore] restore_at needs bytes')
    return ranges


def c_strings(lines):
    """NULL-terminated C array initialiser (ASCII; other characters become '?')."""
    q = lambda s: '"' + s.encode('ascii', 'replace').decode().replace('\\', '\\\\').replace('"', '\\"') + '"'
    return '{' + ', '.join([q(s) for s in lines] + ['NULL']) + '}'


def c_array(data):
    rows = (','.join(str(b) for b in data[i:i + 32]) for i in range(0, len(data), 32))
    return '{\n' + ',\n'.join(rows) + '\n}'


def c_source(cfg, mem, found, vol, smc, texts, regs, state, init=None):   # game.c
    codemap = bytearray(65536)
    once = {b for first, last in cfg.get('run_once', []) for b in range(first, last + 1)}   # code that becomes data
    once |= {b for c in cfg.get('copy', []) if c.get('swap') for b in range(c['to'], c['to'] + copy_len(c))}   # swapped out: data

    def code_bytes(m, found):
        for a, variants in found.items():
            for v, ins in variants:
                for off in range(ins.size):
                    b = (a + off) & 0xFFFF
                    if b >= 0x4000 and b not in vol and b not in once and b != smc_at(m, a, smc) and b not in smc \
                            and not (isinstance(v, tuple) and off == 1):   # a rewritten prefix's rewritten next byte
                        yield b
    for b in code_bytes(mem, found):
        codemap[b] = 1
    ovls = cfg.get('_ovl', [])
    lo, hi = ZONE or (0, 0)
    stride = (hi - lo + 8) // 8
    ovl_map = bytearray(stride * len(ovls))   # each version's code bytes, a bit each
    for k, (m, f, _, _) in enumerate(ovls):
        for b in code_bytes(m, f):
            ovl_map[k * stride + (b - lo) // 8] |= 1 << ((b - lo) & 7)
    if ovls:
        codemap[lo:hi + 1] = b'\2' * (hi - lo + 1)   # 2: the version in memory says (spectrum.c ovl_code)
    bank = cfg.get('_bank', b'')
    bankfound = cfg.get('_bankfound', {}) if bank else {}
    mem_bank = bytearray(mem)
    mem_bank[0xC000:0xC000 + len(bank)] = bank
    bank_map = bytearray(0x4000 // 8)   # the bank's code bytes, a bit each: a write there while it is paged in is checked
    for b in code_bytes(mem_bank, bankfound):
        if b >= 0xC000:
            bank_map[(b - 0xC000) >> 3] |= 1 << (b & 7)

    joystick, pad_keys, joy_keys = pad_config(cfg.get('pad', {}))
    bg = cfg.get('backgrounds', {})
    # default: the whole frame with the widest border (48, Full); spectrum.c clips it to the frame
    area = bg.get('area', [-48, -48, 352, 288])
    scroll = bg.get('scroll', ['0', '0'])
    if not (-48 <= area[0] and -48 <= area[1] and area[0] + area[2] <= 304 and area[1] + area[3] <= 240):
        sys.exit('[backgrounds] area must lie within the widest frame: -48, -48 to 304, 240')
    paper = area   # where the screen's paper shows the picture; area becomes the picture's window
    if bg.get('border'):   # the picture goes on into the border: on each side the area reaches, or the sides listed
        x0, y0, x1, y1 = area[0], area[1], area[0] + area[2], area[1] + area[3]
        reached = zip(('left', 'top', 'right', 'bottom'), (x0 <= 0, y0 <= 0, x1 >= 256, y1 >= 192))
        sides = bg['border'] if isinstance(bg['border'], list) else [n for n, reach in reached if reach]
        if not set(sides) <= {'left', 'top', 'right', 'bottom'}:
            sys.exit('[backgrounds] border: true, or a list of sides: "left", "top", "right", "bottom"')
        x0, y0 = (-48 if 'left' in sides else x0), (-48 if 'top' in sides else y0)
        x1, y1 = (304 if 'right' in sides else x1), (240 if 'bottom' in sides else y1)
        area = [x0, y0, x1 - x0, y1 - y0]
    out = [f'/* Generated by zxrecomp/recomp.py from {cfg.get("skool") or cfg.get("code") or "the tape"} - do not edit. */',
           '#include "z80.h"',
           f'const char game_title[] = "{cfg.get("title", "ZX Spectrum game")}";',
           f'const int game_wait_key = {int(cfg.get("wait_key", False))};',
           f'const int game_joystick = {joystick};   /* {JOYSTICKS[joystick]} */',
           f'const signed char game_pad_keys[{len(PAD_BUTTONS)}][2] = {{{", ".join(f"{{{a}, {b}}}" for a, b in pad_keys)}}};   /* {" ".join(PAD_BUTTONS)} */',
           *pad_now(cfg.get('pad', {}), joy_keys),
           f'const int game_kempston = {int(has_kempston(cfg.get("pad", {})))};',
           *pad_more(cfg.get('pad', {})),
           f'const int game_pad_fourway = {int(cfg.get("pad", {}).get("fourway", False))};',
           f'const int game_clash = {int("clash" in cfg)};',
           f'const int game_clash_hide = {int(bool(cfg.get("clash", {}).get("hide")))};',
           f'const int game_clash_repaint = {int(bool(cfg.get("clash", {}).get("repaint")))};',
           f'const int game_clash_show = {int(bool(cfg.get("clash", {}).get("show")))};',
           f'const int game_clash_masked = {int("masked" in cfg.get("clash", {}))};',
           f'const int game_clash_solid = {int(bool(cfg.get("clash", {}).get("solid")))};',
           f'const int game_clash_whole = {int(cfg.get("clash", {}).get("whole", 0))};',
           # front: a sprite_xor id (a bit of its own) drawn whole and in front inside its [clash.sprite_cover]: there
           # only its pixels show, the rest is paper (the first Dizzy, drawn with XOR over the things he walks past)
           f'const int game_clash_front = {int(cfg.get("clash", {}).get("front", 0))};',
           # cover_skip = [x, y, w, h] (screen pixels): there a sprite's [clash.sprite_cover] hides no [backgrounds] picture
           # (Knight Lore's panel: the window's frame is a sprite, its mask a rectangle round the curved frame)
           f'const int game_clash_cover_skip[4] = {{{", ".join(map(str, cfg.get("clash", {}).get("cover_skip", [0, 0, 0, 0])))}}};',
           # keep_bg: lit pixels with no colour of their own take the ink the fix last saw their cell given, not the
           # screen's (Chuckie Egg: the ladders under Harry and the hens, whose cells the game turns yellow and cyan, writes
           # left out by ignore)
           f'const int game_clash_keep_bg = {int(bool(cfg.get("clash", {}).get("keep_bg")))};',
           f'const int game_audio = {int(has_music(cfg.get("audio", {})))};',
           f'const int game_stereo = {int(stereo_of(cfg.get("audio", {})))};',
           f'const int game_ay = {int(bool(cfg.get("audio", {}).get("ay")))};',
           f'const double game_ay_gain = {float(cfg.get("audio", {}).get("ay_gain", 1.0))};',   # the Dizzy games: full levels
           # [virtual_tape]: the tape's level blocks (virtual_tape) and the flag the game's loader looks for
           'const unsigned char game_vtape[] = {' + (','.join(map(str, cfg.get('_vtape', b''))) or '0') + '};',
           f'const unsigned game_vtape_len = {len(cfg.get("_vtape", b""))};',
           f'const int game_vtape_flag = {cfg.get("virtual_tape", {}).get("flag", 0xFF)};',
           'const float game_voice_pan[4] = {' + ', '.join(f'{p:.4f}f' for p in (stereo_pans(cfg.get('audio', {})) + [0] * 4)[:4]) + '};',
           f'const int game_icon_size = {cfg.get("window_icon", (0, b""))[0]};',
           'const unsigned char game_icon[] = {' + (','.join(map(str, cfg.get('window_icon', (0, b''))[1])) or '0') + '};',
           # [clash] buffer: pixels and attributes of the screen without sprites, character rows covered
           f'const uint16_t game_clash_buffer[4] = {{{", ".join(map(str, cfg.get("clash", {}).get("buffer", [0, 0, 0, 0])))}}};',
           f'int game_clash_buffer_when(void) {{ return {cfg.get("clash", {}).get("buffer_when", "1")}; }}',
           # [clash.cells]: a screen drawn from two maps of tiles (spectrum.c cells_write / cells_draw)
           'const uint16_t game_cells[2] = {' + ', '.join(str(a) for a in cfg.get('clash', {}).get('cells', {}).get('maps', [0, 0])) + '};',
           f'const uint16_t game_cells_sets = {cfg.get("clash", {}).get("cells", {}).get("sets", 0)};',
           f'int game_cells_current(void) {{ return {cfg.get("clash", {}).get("cells", {}).get("current", "0")}; }}',
           f'const int game_backgrounds = {bg.get("count", 0)};',
           # transparent: colours 0-7, or a C expression for the bitmask (it may change, per level...)
           'int game_bg_transparent(void) { return ' + (bg['transparent'] if isinstance(bg.get('transparent'), str)
               else str(sum(1 << (c & 7) for c in set(bg.get('transparent', [0]))))) + '; }',
           f'int game_background(void) {{ return {bg.get("select", "0") if bg else "-1"}; }}',
           # tint: a C expression, a Spectrum colour (0-7): the picture takes it, each pixel as much as its alpha lacks from 255
           # (0 and 7: none), so one picture serves rooms of every colour (Alien 8)
           f'int game_bg_tint(void) {{ return {bg.get("tint", "-1")}; }}',
           f'const int game_bg_area[4] = {{{", ".join(map(str, area))}}};',
           f'const int game_bg_paper[4] = {{{", ".join(map(str, paper))}}};',
           # panel = { y, transparent = [colours] }: from screen row y down these colours show it instead (Manic Miner's
           # score: its black under a cavern of another colour); picture: the number of the one that goes there under every
           # picture, so the file holds it once (Jet Set Willy's 57 rooms); select's own number for it: black above it
           f'const int game_bg_panel[3] = {{{bg.get("panel", {}).get("y", 1000)}, '
           f'{sum(1 << (c & 7) for c in set(bg.get("panel", {}).get("transparent", [0])))}, {bg.get("panel", {}).get("picture", -1)}}};',
           # layers = [[cut, sky, rows, r, g, b, moon, x, y], ...]: select's pictures made of the file's when wanted: one with holes
           # (its alpha) over a sky, so 8 levels by day, at dusk and by night are 12 pictures, not 24 (Chuckie Egg)
           f'const int game_bg_layers = {len(bg.get("layers", []))};',
           'const int game_bg_layer[][9] = {' + ', '.join('{' + ', '.join(map(str, l)) + '}' for l in bg.get('layers', [[0] * 9])) + '};',
           f'const int game_bg_border = {int(bool(bg.get("border")))};',
           # ink: true, or a C expression of the screen pixel x, y (Bruce Lee: the mountains' rows only)
           f'int game_bg_ink(int x, int y) {{ (void)x; (void)y; return {bg["ink"] if isinstance(bg.get("ink"), str) else int(bool(bg.get("ink")))}; }}',
           f'const int game_bg_fill = {int(bool(bg.get("fill")))};',
           # fill = n (a number, not true): openings of n pixels or less between the drawing's lines stop it too
           f'const int game_bg_fill_gap = {0 if isinstance(bg.get("fill"), bool) else int(bg.get("fill", 0))};',
           # fill_top = y: it starts from screen row y; the area above (Pyjamarama's status panel) shows the picture everywhere
           f'const int game_bg_fill_top = {bg.get("fill_top", -1000)};',
           # clear = r: the picture only where none of the drawing comes within r pixels, then grown back r (an opening): the
           # paper between a dithered face's dots keeps its colour (Ant Attack's walls), the open ground shows it up to them
           f'const int game_bg_clear = {int(bg.get("clear", 0))};',
           f'const int game_bg_clear_area[4] = {{{", ".join(map(str, bg.get("clear_area", [-32, -32, 320, 256])))}}};',
           # [[backgrounds.dither]]: rows = a dot pattern (ink 1) repeating in 4 x 4 (Ant Attack's walls: their three faces), from =
           # [dx, dy]: where those faces are, at any phase, show the picture's part that far away (a picture of each face's
           # look below the screen's); dither_area where, dither_grow how far their edges reach
           f'const int game_bg_dither_n = {len(bg.get("dither", []))};',
           'const unsigned short game_bg_dither_pat[] = {' + (', '.join(str(dither_bits(d['rows'])) for d in bg.get('dither', [])) or '0') + '};',
           # from: numbers, or C expressions (Ant Attack: the side faces swap their dots in two of the four views)
           'void game_bg_dither_from(int k, int *dx, int *dy) { (void)k; *dx = *dy = 0; switch (k) { ' + ' '.join(
               f'case {i}: *dx = (int)({d["from"][0]}); *dy = (int)({d["from"][1]}); break;' for i, d in enumerate(bg.get('dither', []))) + ' } }',
           f'const int game_bg_dither_area[4] = {{{", ".join(map(str, bg.get("dither_area", [0, 0, 256, 192])))}}};',
           f'const int game_bg_dither_grow = {int(bg.get("dither_grow", 2))};',
           f'const int game_bg_dither_ink = {int(bg.get("dither_ink", -1))};',
           # text = [x, y, w, h] (screen pixels, whole cells): there a cell holding a character of the game's font (CHARS + 256),
           # and the spaces between two on a row, keeps its paper: a message has its own ground (Ant Attack's, white)
           f'const int game_bg_text[4] = {{{", ".join(map(str, bg.get("text", [0, 0, 0, 0])))}}};',
           # edge = [x, y, w, h] (screen pixels): there paper touching ink (8 ways) keeps its colour, an outline round what
           # is drawn on a light picture (Atic Atac's scroll as parchment: its white and yellow stay readable)
           f'const int game_bg_edge[4] = {{{", ".join(map(str, bg.get("edge", [0, 0, 0, 0])))}}};',
           f'const int game_bg_lines = {int(bool(bg.get("lines")))}, game_bg_line_dim = {int(bg.get("lines", {}).get("dim", 55))};',
           # empty_cells: true, or a C expression: while it holds, only the screen's 8 x 8 cells of one transparent colour,
           # ink or paper (nothing drawn in them), show it (Saboteur II's tunnels: their rock is black ink on blue paper;
           # not the black between a wall's bricks nor a sprite on it)
           f'int game_bg_empty_cells(void) {{ return {bg["empty_cells"] if isinstance(bg.get("empty_cells"), str) else int(bool(bg.get("empty_cells")))}; }}',
           f'const int game_bg_size[2] = {{{", ".join(map(str, bg_picture_size(bg)))}}};',
           f'void game_bg_scroll(int *x, int *y) {{ *x = (int)({scroll[0]}); *y = (int)({scroll[1]}); }}',
           # glide = false: the picture placed at the scroll's corner at once, frame by frame (Cyclone's sea, in the
           # map's 8-pixel steps), not gliding there (parallax)
           f'const int game_bg_glide = {int(bg.get("glide", True))};',
           # move_at: instructions where the picture follows the game's own motion (Elite's starfield): turn (C
           # expression, radians) rotates it round the area's centre, move = [dx, dy] (Spectrum pixels) slides it on the
           # screen; with them the picture wraps both ways and scroll is not used. wrap_y: y wraps too (not with move_at)
           f'const int game_bg_moves = {int(bool(bg.get("move_at")))};',
           f'const int game_bg_wrap_y = {int(bool(bg.get("wrap_y") or bg.get("move_at")))};',
           # [backgrounds.sky]: twinkle = how many of the stars in the picture twinkle; shooting = [a, b]: a shooting star
           # every a to b seconds, where the picture's sky is dark (Jetpac)
           f'const int game_bg_sky[10] = {{{", ".join(map(str, sky_of(bg)))}}};',
           # [[backgrounds.lamp]], beam, traffic: lights of the scene in the picture (Saboteur's lighthouse)
           'const BgLife game_bg_life[] = {' + (', '.join(f'{{{k}, {t}, {{{", ".join(f"{float(x)}f" for x in v)}}}}}' for k, t, v in life_of(bg)) or '{0}') + '};',
           f'const int game_bg_life_n = {len(life_of(bg))};',
           # when = "C expression" on a light or an effect (a room number: mem[0x8420] == 33): it only runs then
           'int game_bg_life_when(int i) { switch (i) { ' + ' '.join(f'case {i}: return ({w});' for i, w in enumerate(life_whens(bg)) if w != '1') + ' } return 1; }',
           # traffic's behind: a C expression of pic, x, y (picture pixels) where it passes behind the picture's own things
           'int game_bg_traffic_behind(int n, int pic, float x, float y) { (void)pic; (void)x; (void)y; switch (n) { '
           + ' '.join(f'case {i}: return {d["behind"]};' for i, d in enumerate(bg.get('traffic', [])) if 'behind' in d) + ' } return 0; }',
           # [[backgrounds.glow]]: a halo behind each blob of pixels of one ink, of a size (Bruce Lee's lanterns)
           'const BgGlow game_bg_glow[] = {' + (', '.join(f'{{{g[0]}, {g[1]}, {", ".join(f"{float(x)}f" for x in g[2:])}}}' for g in glow_of(bg)) or '{0}') + '};',
           f'const int game_bg_glow_n = {len(glow_of(bg))};',
           # breath = { x, y, when (C expressions: a screen pixel, and whether), every }: bubbles rising from there (Scuba
           # Dive's diver)
           f'const float game_bg_breath_every = {float(bg.get("breath", {}).get("every", 0))}f;',
           'int game_bg_breath(int *x, int *y) { ' + ((lambda b: f'if (!({b.get("when", "1")})) return 0; *x = (int)({b["x"]}); *y = (int)({b["y"]}); return 1;')(bg['breath'])
                                                      if 'breath' in bg else '(void)x; (void)y; return 0;') + ' }',
           # [[backgrounds.hole]]: while when holds, the paper of these runs of pixels hides the picture
           # (1), or with from = [dx, dy] shows the picture's part that far away instead, also where fill does not
           # reach (2), or with show = true shows it even where fill does not reach (3), or with through = [inks]
           # lets fill pass the pixels of those inks there (4: *dx their mask); the first wins
           'int game_bg_hole(int x, int y, int *dx, int *dy) {',
           *[bg_hole_c(i, h) for i, h in enumerate(bg.get('hole', []))],
           '    return 0;\n}',
           # F1 help: [about] controls (the controller line is generated from [pad] instead)
           'const char *const game_help_keys[] = ' + c_strings(
               [s for s in cfg.get('about', {}).get('controls', []) if not s.lower().startswith('controller')]) + ';',
           'const char *const game_help_pad[] = ' + c_strings(pad_help(cfg, joystick, pad_keys, joy_keys)) + ';',
           # [[cheat]]: the menu's names (NULL-terminated) and each poke: cheat, address, value
           'const char *const game_cheats[] = ' + c_strings([c['name'] for c in cfg.get('cheat', [])]) + ';',
           'const unsigned short game_cheat_pokes[][3] = {' + ', '.join(
               [f'{{{i}, 0x{a:04X}, {v}}}' for i, c in enumerate(cfg.get('cheat', [])) for a, v in c['pokes']]
               + ['{0xFFFF, 0, 0}']) + '};',
           # [hiscore]: the record's bytes (spectrum.c keeps them in hiscore.bin); restore_at: hooks below
           'const unsigned short game_hiscore[][2] = {' + ', '.join(
               [f'{{0x{a:04X}, {n}}}' for a, n in hiscore_bytes(cfg)] + ['{0, 0}']) + '};',
           f'const int game_hiscore_hook = {int(bool(cfg.get("hiscore", {}).get("restore_at")))};',
           f'const int game_rumble = {int(bool(cfg.get("rumble")))};',
           f'const uint8_t mem_init[65536] = {c_array(mem if init is None else init)};',
           f'const uint8_t codemap[65536] = {c_array(codemap)};',
           f'const int game_ovl_count = {len(ovls)};',
           f'const uint16_t game_ovl_lo = {lo}, game_ovl_hi = {hi};',
           'const unsigned game_ovl_src[] = {' + (','.join(str(o[2]) for o in ovls) or '0') + '};',
           'const unsigned game_ovl_len[] = {' + (','.join(str(o[3]) for o in ovls) or '0') + '};',
           f'const uint8_t game_ovl_map[] = {c_array(ovl_map or bytes(1))};',
           f'const unsigned game_bank_len = {len(bank)};',
           f'const uint8_t game_bank_data[] = {c_array(bank or bytes(1))};',
           f'const int game_bank_page = {cfg.get("bank", {}).get("page", -1)};',
           f'const uint16_t game_bank_flag = {cfg.get("bank", {}).get("flag", 0)};',
           f'const uint8_t game_bank_map[2048] = {c_array(bank_map)};',
           'void game_init(void) {',
           '  memcpy(mem, mem_init, sizeof mem);',
           '  ovl_pick();']
    for name, value in regs.items():
        if name == 'R':
            out.append(f'  Rc = {value & 0x7F}; R7 = {value & 0x80};')
        else:
            out.append(f'  {C_REGS[name]} = {value};')
    out.append(f'  IM = {state.get("im", 1)}; IFF = {int(bool(state.get("iff", 0)))}; '
               f'T = {state.get("tstates", 0)}; pc = {h4(cfg.get("start_pc", cfg["start"]))};')
    out += ['}', '', 'void z80_run(void) {', '  goto dispatch;']

    global OVL

    def emit(mem, found):
        addrs = sorted(found)
        for i, a in enumerate(addrs):
            following = addrs[i + 1] if i + 1 < len(addrs) else None
            emit_one(mem, found, a, following)

    def emit_one(mem, found, a, following):
        variants = found[a]
        text = texts.get(a) or mem[a:a + variants[0][1].size].hex(' ')
        if variants[0][0] is None:
            ins = variants[0][1]
            code, falls = c_code(a, ins)
            nxt = (a + ins.size) & 0xFFFF
            if falls and following != nxt:
                code += ' ' + jump(nxt)
        else:
            cases, pairs = [], {}
            s = h4(smc_at(mem, a, smc))
            for v, ins in variants:
                code, falls = c_code(a, ins)
                if falls:
                    code += ' ' + jump((a + ins.size) & 0xFFFF)
                if isinstance(v, tuple):   # (prefix, next byte): a switch on the next byte inside the prefix's case
                    pairs.setdefault(v[0], []).append(f'case 0x{v[1]:02x}: {{ {code} }}')
                else:
                    cases.append(f'case 0x{v:02x}: {{ {code} }}')
            s2 = h4((a + 1) & 0xFFFF)
            cases += [f'case 0x{v:02x}: switch (mem[{s2}]) {{ {" ".join(c)} }} smc_hit({s2}, mem[{s2}]);'
                      for v, c in pairs.items()]
            code = f'switch (mem[{s}]) {{ {" ".join(cases)} }} smc_hit({s}, mem[{s}]);'
        out.append(f'{label(a)}: TR({h4(a)}); {code} /* {text.replace("*/", "* /")} */')

    KNOWN.clear()
    KNOWN[None] = set(found)
    KNOWN.update((k + 1, set(f)) for k, (_, f, _, _) in enumerate(ovls))
    KNOWN['K'] = set(bankfound)
    OVL = None
    emit(mem, found)
    for k, (m, f, _, _) in enumerate(ovls):
        OVL = k + 1
        emit(m, f)
    if bankfound:
        OVL = 'K'
        emit(mem_bank, bankfound)
    OVL = None
    out += ['dispatch:']
    if bankfound:   # the bank paged in: from $C000 up its code
        out += ['  if (bank_in && pc >= 0xc000) {', '    switch (pc) {']
        out += [f'    case {h4(a)}: goto K_{a:04x};' for a in sorted(bankfound)]
        out += ['    }', '    bad_pc(pc);', '  }']
    if ovls:   # inside the zone: the version in memory
        out += [f'  if ((uint16_t)(pc - {h4(lo)}) <= {hi - lo}) switch (ovl_cur) {{']
        for k, (_, f, _, _) in enumerate(ovls):
            out += [f'  case {k + 1}: switch (pc) {{'] + [f'    case {h4(a)}: goto O{k + 1}_{a:04x};' for a in sorted(f)] + ['    }', '    break;']
        out += ['  }']
    out += ['  switch (pc) {']
    out += [f'  case {h4(a)}: goto L_{a:04x};' for a in sorted(found)]
    out += ['  }']
    for t, r in sorted(REDIRECT.items()):   # back into a copy: the source of the routine it holds
        if 'size' in r:
            out.append(f'  if ((uint16_t)(pc - {h4(t)}) < {r["size"]}) {{ pc = (uint16_t)(({r["to"]}) + (pc - {h4(t)})); goto dispatch; }}')
    out += ['  bad_pc(pc);', '}', '']
    return '\n'.join(out)


PALETTE = ((0, 0, 0), (0, 0, 0xD7), (0xD7, 0, 0), (0xD7, 0, 0xD7), (0, 0xD7, 0), (0, 0xD7, 0xD7), (0xD7, 0xD7, 0),
           (0xD7, 0xD7, 0xD7), (0, 0, 0), (0, 0, 0xFF), (0xFF, 0, 0), (0xFF, 0, 0xFF), (0, 0xFF, 0), (0, 0xFF, 0xFF),
           (0xFF, 0xFF, 0), (0xFF, 0xFF, 0xFF))
ICON_SIZES = (16, 24, 32, 48, 64, 96, 128, 256)


def put(out, name, data):
    """A file of the translation: into the folder out, or into out when it is a dict (the launcher's builds keep
    game.c, the game's memory and the rest in memory: on disk only the exe they make)."""
    if isinstance(out, dict):
        out[name] = data
    else:
        with open(os.path.join(out, name), 'wb' if isinstance(data, (bytes, bytearray)) else 'w',
                  **({} if isinstance(data, (bytes, bytearray)) else {'encoding': 'utf-8'})) as f:
            f.write(data)


def unput(out, name):   # an earlier build's file of the translation away
    if isinstance(out, dict):
        out.pop(name, None)
    elif os.path.exists(os.path.join(out, name)):
        os.remove(os.path.join(out, name))


TAPE_LOCK = threading.Lock()   # tap2sna changes the working folder: one tape at a time (the launcher builds in threads)


def png(size, rgba, height=None):   # RGBA, size wide and high (or height high)
    height = height or size

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    rows = b''.join(b'\0' + rgba[y * size * 4:(y + 1) * size * 4] for y in range(height))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, height, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def sprite_on(mem, icon, addr):
    """The set pixels (x, y) of the 1-bit sprite at addr laid out as [icon] says (rows of `width` bytes...)."""
    w, h = icon['width'] * 8, icon['height']
    step = icon.get('step', 1)                      # from one byte of a row to the next (masks between)
    stride = icon.get('stride', icon['width'] * step)   # from one row to the next

    def at(x, y):   # cells: 8x8 characters of 8 bytes, left to right, then the next row of them
        if icon.get('screen'):   # the screen as it is at the start (a loading screen): addr = column, y = first row;
            yy = icon['y'] + y   # an address: a picture laid out as the screen there (R-Type's, copied to it later)
            base = 0x4000 if icon['screen'] is True else icon['screen']
            return base + ((yy & 0xC0) << 5 | (yy & 7) << 8 | (yy & 0x38) << 2 | (addr + x // 8))
        if icon.get('tiles'):   # 8x8 tiles anywhere (Back to Skool's sprite UDGs): each one's first byte, its rows stride apart; 0 blank
            t = icon['tiles'][y // 8][x // 8]
            return t + y % 8 * stride if t else None
        if icon.get('cells'):   # with bottom_up the rows of characters go bottom first (Horace Goes Skiing)
            cy = h // 8 - 1 - y // 8 if icon.get('bottom_up') else y // 8
            return addr + (cy * icon['width'] + x // 8) * 8 + y % 8
        return addr + y * stride + x // 8 * step
    flip = icon.get('bottom_up') and not icon.get('cells')
    inv = bool(icon.get('invert'))   # the paper is the picture (a face drawn as paper on ink)
    tab = icon.get('table')   # each byte through a table of the game's first (a fighter's colours)
    return {(x, h - 1 - y if flip else y) for y in range(h) for x in range(w)
            if at(x, y) is not None
            and bool((mem[tab + mem[at(x, y)]] if tab is not None else mem[at(x, y)]) & (0x80 >> x % 8)) != inv}


def wireframe_frames(mem, walk):
    """[walk] wireframe = blueprint address, or [table, n] (Elite's: vertex count at +3, edges +4, faces +5, offsets to them at +$0C/
    +$0E/+$10; a vertex x, y, z magnitudes then signs in bits 7-5 of its 4th byte, an edge its two vertices at +1/+2
    and its faces in the nybbles of +3, a face its normal as a vertex's): `frames` pictures of the ship turning round
    (yaw), tilted by `tilt` radians, the edges of the faces turned towards the viewer only, fitted to width x height."""
    import math
    word = lambda a: mem[a] | mem[a + 1] << 8
    b = walk['wireframe']   # [table, n]: the n-th of the game's blueprint table (4 bytes an entry: JP addr, ...)
    if isinstance(b, list):   # Elite's: its tapes put the blueprints at different addresses
        b = word(b[0] + 4 * b[1] + 1)
    def point(a):
        sg = mem[a + 3]
        return tuple(-mem[a + i] if sg & (0x80 >> i) else mem[a + i] for i in range(3))
    verts = [point(b + word(b + 0x0C) + 6 * i) for i in range(mem[b + 3])]
    edges = [(mem[e + 1], mem[e + 2], mem[e + 3] & 15, mem[e + 3] >> 4) for e in (b + word(b + 0x0E) + 4 * i for i in range(mem[b + 4]))]
    faces = [point(b + word(b + 0x10) + 4 * i) for i in range(mem[b + 5])]
    w, h, n, tilt = walk['width'] * 8, walk['height'], walk.get('frames', 8), walk.get('tilt', 0.35)
    def turn(p, yaw):
        x, y, z = p
        x, z = x * math.cos(yaw) + z * math.sin(yaw), -x * math.sin(yaw) + z * math.cos(yaw)
        y, z = y * math.cos(tilt) - z * math.sin(tilt), y * math.sin(tilt) + z * math.cos(tilt)
        return x, y, z
    size = max(max(abs(c) for c in v[:2] + (v[2],)) for v in verts) or 1
    scale = min(w, h * 2) / 2.2 / size   # the ship is wide: it fills the width
    ons = []
    for k in range(n):
        yaw = math.pi / 2 + 2 * math.pi * k / n   # side on first, nose right
        pv = [turn(v, yaw) for v in verts]
        seen = [turn(f, yaw)[2] < 0 for f in faces]   # its normal towards the viewer (looking along +z)
        on = set()
        for v1, v2, f1, f2 in edges:
            if not (f1 < len(seen) and seen[f1]) and not (f2 < len(seen) and seen[f2]):
                continue
            (x1, y1, _), (x2, y2, _) = pv[v1], pv[v2]
            steps = int(max(abs(x2 - x1), abs(y2 - y1)) * scale) + 1
            for t in range(steps + 1):
                x = round(w / 2 + (x1 + (x2 - x1) * t / steps) * scale)
                y = round(h / 2 - (y1 + (y2 - y1) * t / steps) * scale)
                if 0 <= x < w and 0 <= y < h:
                    on.add((x, y))
        ons.append(on)
    return ons


def drawing(on, w, h):
    """A picture drawn in lines (a loading screen's): its biggest drawing, every pixel joined to the next (the letters
    of a title near it are not its), and what it encloses, gaps of a pixel or two in its lines closed."""
    near = [(x, y) for x in (-1, 0, 1) for y in (-1, 0, 1)]
    grow = lambda s: {(x + dx, y + dy) for x, y in s for dx, dy in near}

    def reach(start, inside, steps):   # all that start touches, step by step, of what inside() accepts
        got, todo = {start}, [start]
        while todo:
            x, y = todo.pop()
            for dx, dy in steps:
                p = (x + dx, y + dy)
                if p not in got and inside(p):
                    got.add(p)
                    todo.append(p)
        return got
    left, body = set(on), set()
    while left:
        part = reach(next(iter(left)), left.__contains__, near)
        left -= part
        body = max(body, part, key=len)
    wall = grow(body)
    air = reach((-3, -3), lambda p: -3 <= p[0] < w + 3 and -3 <= p[1] < h + 3 and p not in wall,
                ((1, 0), (-1, 0), (0, 1), (0, -1)))
    air = grow(air) - body
    return body, {(x, y) for x in range(w) for y in range(h)} - air - body


def write_walk(out_dir, mem, cfg):
    """[walk] in game.toml: the game's character walking right, its frames in order (addresses; the sprite's other
    fields as [icon]'s unless given) -> walk.png, the frames side by side, for Big Picture (it mirrors them to walk
    left). Taken from the player's copy like the rest: the release holds no graphics of the game."""
    unput(out_dir, 'walk.png')   # an earlier build's
    if 'walk' not in cfg:
        return
    walk = {**cfg.get('icon', {}), **cfg['walk']}
    if 'wireframe' in walk:   # a ship of Elite's blueprints, turning: no sprite of its own (wireframe_frames)
        ons = wireframe_frames(mem, walk)
        frames = list(range(len(ons)))
        w, h = walk['width'] * 8, walk['height']
        ink = bytes(PALETTE[walk.get('ink', 15)]) + b'\xff'
        rgba = b''.join(ink if (x % w, y) in ons[x // w] else b'\0\0\0\0' for y in range(h) for x in range(w * len(frames)))
        put(out_dir, 'walk.png', png(w * len(frames), rgba, h))
        return
    if 'outline' in walk:   # [colour, its pixels]: one picture in lines (Travel with Trashman's flying lorry, on its loading
        # screen): filled with that colour, and an edge of it round its black; another picture there (a snapshot): none
        w, h = walk['width'] * 8, walk['height']
        on = sprite_on(mem, walk, walk['frames'][0])
        body, fill = drawing(on, w, h)
        if len(body) != walk['outline'][1]:
            print('note: [walk]: not the picture expected: no character for Big Picture')
            return
        ink, paper = (bytes(PALETTE[c]) + b'\xff' for c in (walk.get('ink', 0), walk['outline'][0]))
        shape = body | fill
        edge = {(x + dx, y + dy) for x, y in shape for dx in (-1, 0, 1) for dy in (-1, 0, 1)} | fill
        row = range(w - 1, -1, -1) if walk.get('mirror') else range(w)
        lines = on & shape   # also those inside that touch no other
        put(out_dir, 'walk.png', png(w, b''.join(ink if (x, y) in lines else paper if (x, y) in edge else b'\0\0\0\0'
                                                 for y in range(h) for x in row), h))
        return
    parts = walk.get('parts')   # frames of several sprites each (Knight Lore's Sabreman: legs, then body over them)
    frames = [fr[0][0] for fr in parts] if parts else walk['frames']
    widths = walk.get('widths', [walk['width']] * len(frames))   # bytes a row, frame by frame (Jetpac's 2 or 3)
    heights = walk.get('heights', [walk['height']] * len(frames))   # rows, frame by frame: each stands on the bottom
    w, h = max(widths) * 8, max(heights)
    ink = bytes(PALETTE[walk.get('ink', 15)]) + b'\xff'
    if parts:   # each part [addr, bytes a row, rows, x, y in the frame], drawn in order: a later one's mask (its
        ons = []   # bytes `mask` from the image's, a set bit solid: Knight Lore's) hides what is under it, as the game
        for fr in parts:   # (a 6th value: the part's own step, Decathlon's legs a column of 16 bytes among ones of 24)
            on = set()
            for a, wd, hp, dx, dy, *step in fr:
                sub = dict(walk, width=wd, height=hp, **({'step': step[0]} if step else {}))
                if 'mask' in walk:
                    on -= {(x + dx, y + dy) for x, y in sprite_on(mem, sub, a + walk['mask'])}
                on |= {(x + dx, y + dy) for x, y in sprite_on(mem, sub, a)}
            ons.append({(x, y) for x, y in on if 0 <= x < w and 0 <= y < h})
    else:
        # tiles: one grid a frame when each frame is its own 8x8 tiles (Skool Daze's Eric, Saboteur II's guard)
        grids = walk['tiles'] if walk.get('tiles') and isinstance(walk['tiles'][0][0], list) else None
        ons = [{(x, y + h - hf) for x, y in sprite_on(mem, dict(walk, width=wd, height=hf,
                                                                **({'tiles': grids[i]} if grids else {})), a)}
               for i, (a, wd, hf) in enumerate(zip(frames, widths, heights))]
    if walk.get('mirror'):   # stored facing left (Back to Skool's Eric): turned to face right
        ons = [{(w - 1 - x, y) for x, y in on} for on in ons]
    for a, on in zip(frames, ons):
        if not on:   # a decoration: the game builds without it
            print(f'note: [walk]: no pixels set at ${a:04X}: no character for Big Picture')
            return
    inks = [ink] * h   # each row's colour: colours = [[first row from the top, ink], ...] (Lunar Jetman's rover)
    for row, c in walk.get('colours', []):
        inks[row:] = [bytes(PALETTE[c]) + b'\xff'] * (h - row)
    rgba = b''.join(inks[y] if (x % w, y) in ons[x // w] else b'\0\0\0\0'
                    for y in range(h) for x in range(w * len(frames)))
    put(out_dir, 'walk.png', png(w * len(frames), rgba, h))


def write_props(out_dir, mem, cfg):
    """[walk] props: things of the game Big Picture's walker jumps (on the line: Willy over the plants) or goes round
    (in the corner: Horace's trees) -> props.png, side by side, each its own size, standing on the strip's bottom.
    Each one either a nasty tile's address (an attribute byte, then its 8 rows: drawn in its ink) or a sprite as
    [icon] says ({addr, width, height, ink, and bottom_up, step, stride, cells, invert as needed})."""
    unput(out_dir, 'props.png')
    props = cfg.get('walk', {}).get('props', [])
    if not props:
        return
    pics = []   # (width, height, its set pixels, its colour)
    for p in props:
        if isinstance(p, int):
            attr = mem[p]
            ink = (attr & 7) + (8 if attr & 64 else 0) if attr & 7 else 15   # black ink: white, to show
            pics.append((8, 8, {(x, y) for y in range(8) for x in range(8) if mem[p + 1 + y] & (0x80 >> x)}, ink))
        else:
            pics.append((p['width'] * 8, p['height'], sprite_on(mem, p, p['addr']), p.get('ink', 15)))
    if any(not on for _, _, on, _ in pics):
        print('note: [walk] props: one has no pixels set: no props for Big Picture')
        return
    width, height = sum(w for w, _, _, _ in pics), max(h for _, h, _, _ in pics)
    pixels = {}
    left = 0
    for w, h, on, ink in pics:
        for x, y in on:
            pixels[left + x, height - h + y] = bytes(PALETTE[ink]) + b'\xff'
        left += w
    put(out_dir, 'props.png', png(width, b''.join(pixels.get((x, y), b'\0\0\0\0')
                                                for y in range(height) for x in range(width)), height))


def write_icon(out_dir, mem, icon):
    """[icon] in game.toml: a 1-bit sprite (rows of `width` bytes) -> game.ico and game.rc; returns its 128-pixel image
    (size, RGBA) for game.c (Linux's window icon: an executable there holds none), (0, b'') without [icon]."""
    if not icon:
        unput(out_dir, 'game.rc')
        return 0, b''
    w, h, addr = icon['width'] * 8, icon['height'], icon['addr']
    ink = bytes(PALETTE[icon.get('ink', 15)]) + b'\xff'
    on = sprite_on(mem, icon, addr)
    if not on:
        sys.exit(f'[icon]: no pixels set at ${addr:04X}')
    x0, y0 = min(x for x, _ in on), min(y for _, y in on)
    bw, bh = max(x for x, _ in on) - x0 + 1, max(y for _, y in on) - y0 + 1
    # transparent, with a black outline so a light sprite still shows on a light title bar
    m = max(bw, bh)
    n = m + 2         # the m x m square plus the outline
    sprite = {(x + (n - bw) // 2 - x0, y + (n - bh) // 2 - y0) for x, y in on}
    outline = {(x + dx, y + dy) for x, y in sprite for dx in (-1, 0, 1) for dy in (-1, 0, 1)} - sprite
    images = []
    for size in ICON_SIZES:   # whole-pixel scaling of the sprite (outline may be clipped at the edge)
        k = size // m         # below the sprite's size: nearest pixel
        off = (size - k * m) // 2
        cells = (((x - off) // k + 1, (y - off) // k + 1) if k else (x * n // size, y * n // size)
                 for y in range(size) for x in range(size))
        rgba = b''.join(ink if c in sprite else b'\0\0\0\xff' if c in outline else b'\0\0\0\0' for c in cells)
        images.append(png(size, rgba))
        if size == 128:
            window_icon = size, rgba
    head = struct.pack('<HHH', 0, 1, len(images))
    pos = 6 + 16 * len(images)
    for size, data in zip(ICON_SIZES, images):
        head += struct.pack('<BBBBHHII', size % 256, size % 256, 0, 0, 1, 32, len(data), pos)
        pos += len(data)
    put(out_dir, 'game.ico', head + b''.join(images))
    put(out_dir, 'game.rc', '1 ICON "game.ico"\n')
    return window_icon


def load_tape(tape, start, out_dir, mem, code, copies=(), block=1, press=()):
    """Load a TZX/TAP as a Spectrum would (SkoolKit's tap2sna), stopping at the game's start
    address: memory and registers at that moment start the game. Returns (registers, state).
    copies ([[copy]]) only for the comparison with the skool file, which has them.
    block (game.toml tape_start): the tape's first block to play, for a game that is not the
    tape's first program (Daley Thompson's Decathlon: both days on one tape); a tape without
    that block holds the program alone, and plays from its start.
    press (game.toml tape_press): "N:KEYS", tap2sna's --press: the tape paused at block N and the keys pressed (T.L.L.'s
    BASIC waits for a key before its loader)."""
    with open(tape, 'rb') as f:   # cached per tape content, start address, first block and keys pressed
        tag = zlib.crc32(f.read() + start.to_bytes(2, 'little') + bytes([block - 1]) + ' '.join(press).encode())
    name = f'tape-{tag:08x}.z80'
    z80 = None if isinstance(out_dir, dict) else os.path.abspath(os.path.join(out_dir, name))
    if z80 is None or not os.path.exists(z80):
        kept = {}
        real = Z80.write   # in memory: the snapshot tap2sna makes is kept, not written (it opens in any emulator)

        def keep(self, fname):
            kept['data'] = self.data()
        with TAPE_LOCK:
            cwd = os.getcwd()
            os.chdir(os.path.dirname(os.path.abspath(tape)))   # tap2sna takes 'F:\...' for a URL
            if z80 is None:
                Z80.write = keep
            nowhere = os.path.join(tempfile.gettempdir(), name)   # named for tap2sna's message, never written
            try:
                try:
                    keys = [a for k in press for a in ('--press', k)]
                    tap2sna.main(['--start', str(start), '--tape-start', str(block)] + keys + [os.path.basename(tape), z80 or nowhere])
                except SkoolKitError:   # no such block: a tape of this program alone (Day 2 on a TZX of its own)
                    if block == 1:
                        raise
                    tap2sna.main(['--start', str(start), os.path.basename(tape), z80 or nowhere])
            finally:
                os.chdir(cwd)
                Z80.write = real
                if z80 is None and os.path.exists(nowhere):   # should SkoolKit write it some other way one day
                    os.remove(nowhere)
        if z80 is None and 'data' not in kept:
            sys.exit(f'{os.path.basename(tape)}: the tape did not load')
    s = Snapshot.get(kept['data'], 'z80') if z80 is None else Snapshot.get(z80)
    if s.pc != start:
        sys.exit(f'{tape}: loading stopped at ${s.pc:04X}, not at start ${start:04X}')
    ram = bytes(s.ram())
    seen = bytearray(65536)
    seen[0x4000:] = ram
    apply_copies(seen, {'copy': copies})
    diff = [a for a in sorted(code) if mem[a] != seen[a]]   # opcode bytes
    if diff:
        print(f'note: {len(diff)} instructions of the skool file differ from the tape (first at ${diff[0]:04X})')
    mem[0x4000:] = ram
    return snapshot_state(s)


SNAPSHOTS = ('.z80', '.sna', '.szx')


def load_snapshot(path, mem):
    """A snapshot of the game (.z80, .sna, .szx): the game goes on from where it was taken.
    Returns (registers, state, pc)."""
    try:
        s = Snapshot.get(path)
    except Exception as e:
        sys.exit(f'{os.path.basename(path)}: not a snapshot SkoolKit can read ({e})')
    mem[0x4000:] = bytes(s.ram())   # 48K view of a 128K snapshot; the code check catches the rest
    return snapshot_state(s) + (s.pc,)


def snapshot_state(s):
    return ({'A': s.a, 'F': s.f, 'BC': s.bc, 'DE': s.de, 'HL': s.hl, 'IX': s.ix, 'IY': s.iy, 'SP': s.sp,
             'I': s.i, 'R': s.r, '^AF': s.a2 * 256 + s.f2, '^BC': s.bc2, '^DE': s.de2, '^HL': s.hl2},
            {'im': s.im, 'iff': s.iff1, 'tstates': s.tstates})


def start_memory(cfg, cfg_dir, out_dir, tape=None):
    """The 64K at the game's start, from its tape or snapshot, with [copy] (as the translation
    sees it), before [poke]: (memory, start)."""
    mem = bytearray(65536)
    with open(ROM48, 'rb') as f:
        mem[:0x4000] = f.read()
    tape, start = tape or os.path.join(cfg_dir, cfg['tape']), cfg['start']
    if tape.lower().endswith(SNAPSHOTS):
        pc = load_snapshot(tape, mem)[-1]
        start = pc if pc >= 0x4000 else start
    else:
        load_tape(tape, start, out_dir, mem, [], block=cfg.get('tape_start', 1), press=cfg.get('tape_press', []))
    apply_copies(mem, cfg)
    return mem, start


def apply_copies(mem, cfg):
    """[[copy]]: memory the game copies itself before running it; with
    swap = true, code the game swaps in and out of a buffer that holds its data the rest of the time:
    decoded there, while the initial memory keeps the buffer's data (translate). `bytes`
    instead of from and len: an instruction the game writes itself, decoded from those bytes (Mikie's SRL A
    at $AB42, or two NOPs: the [smc] variants)."""
    for c in cfg.get('copy', []):
        mem[c['to']:c['to'] + copy_len(c)] = bytes(c['bytes']) if 'bytes' in c else mem[c['from']:c['from'] + c['len']]


def copy_len(c):
    return len(c['bytes']) if 'bytes' in c else c['len']


def skool_from_ctl(ctl, mem, out_dir):
    """Our control file (game.toml ctl, for a game without a published disassembly) and the
    game's memory -> out_dir/<name>.skool (SkoolKit's sna2skool, hexadecimal). Returns its path."""
    ram = os.path.join(out_dir, 'skool-ram.bin')   # 16384-65535: sna2skool loads it at 16384
    with open(ram, 'wb') as f:
        f.write(mem[0x4000:])
    skool = os.path.join(out_dir, os.path.splitext(os.path.basename(ctl))[0] + '.skool')
    # its "Using control file" note on stderr would stop build.ps1 (PowerShell takes it for an error)
    with open(skool, 'w', encoding='utf-8') as f, contextlib.redirect_stdout(f), contextlib.redirect_stderr(io.StringIO()):
        sna2skool.main(['-H', '-c', ctl, ram])
    return skool


def read_file(path):
    """A recipe's file (recipe.toml, code.txt, the .zxbg): from the disk here; launcher.py points this at its own reader,
    which gives the release's from memory (they are never unpacked to disk: the user, 2026-12-06)."""
    with open(path, 'rb') as f:
        return f.read()


def read_code(path):
    """code.txt of a recipe: the skool file's instruction addresses, hex, whitespace separated."""
    return [int(a, 16) for a in read_file(path).decode('ascii').split()]


def read_bmp(path):
    """An uncompressed 24- or 32-bit BMP -> (width, height, RGB bytes, top row first)."""
    with open(path, 'rb') as f:
        d = f.read()
    w, h = struct.unpack_from('<ii', d, 18)
    bpp, comp = struct.unpack_from('<HI', d, 28)
    if d[:2] != b'BM' or bpp not in (24, 32) or comp not in (0, 3):
        sys.exit(f'{path}: [backgrounds] takes uncompressed 24- or 32-bit BMP images')
    off, n, rows = struct.unpack_from('<I', d, 10)[0], bpp // 8, abs(h)
    stride = (w * n + 3) & ~3
    rgb = bytearray(w * rows * 3)
    for y in range(rows):   # bottom row first unless the height is negative
        s = off + (rows - 1 - y if h > 0 else y) * stride
        row = d[s:s + w * n]
        for c in range(3):   # BGR(A) to RGB
            rgb[y * w * 3 + c:(y + 1) * w * 3:3] = row[2 - c::n]
    return w, rows, bytes(rgb)


def qoi(w, h, rgb):
    """RGB bytes -> a QOI image (qoiformat.org): lossless, a few times smaller than a BMP, and a
    decoder of a few lines (spectrum.c)."""
    out = bytearray(b'qoif' + struct.pack('>IIBB', w, h, 3, 0))
    index = [None] * 64
    pr, pg, pb = 0, 0, 0
    run = 0
    for i in range(0, len(rgb), 3):
        r, g, b = rgb[i], rgb[i + 1], rgb[i + 2]
        if r == pr and g == pg and b == pb:
            run += 1
            if run == 62:
                out.append(0xC0 | 61)
                run = 0
            continue
        if run:
            out.append(0xC0 | (run - 1))
            run = 0
        px = r << 16 | g << 8 | b
        h6 = (r * 3 + g * 5 + b * 7 + 255 * 11) & 63
        if index[h6] == px:
            out.append(h6)
        else:
            index[h6] = px
            vr, vg, vb = (r - pr + 128 & 255) - 128, (g - pg + 128 & 255) - 128, (b - pb + 128 & 255) - 128
            if -2 <= vr <= 1 and -2 <= vg <= 1 and -2 <= vb <= 1:
                out.append(0x40 | (vr + 2) << 4 | (vg + 2) << 2 | (vb + 2))
            elif -32 <= vg <= 31 and -8 <= vr - vg <= 7 and -8 <= vb - vg <= 7:
                out += bytes((0x80 | (vg + 32), (vr - vg + 8) << 4 | (vb - vg + 8)))
            else:
                out += bytes((0xFE, r, g, b))
        pr, pg, pb = r, g, b
    if run:
        out.append(0xC0 | (run - 1))
    return bytes(out + bytes(7) + bytes((1,)))


def bg_hole_c(i, h):
    """A [[backgrounds.hole]]'s part of game_bg_hole: its runs sorted by row, with each row's first run (row index ry):
    called for every pixel of the area each frame, a row's runs are looked at, not all (TID's rock: ~200 runs a room)."""
    runs = sorted(h['runs'])
    y0, y1 = runs[0][0], runs[-1][0]
    first = [next((k for k, r in enumerate(runs) if r[0] >= y), len(runs)) for y in range(y0, y1 + 2)]
    found = (f'{{ *dx = {h["from"][0]}; *dy = {h["from"][1]}; return 2; }}' if 'from' in h
             else f'{{ *dx = {sum(1 << c for c in h["through"])}; return 4; }}' if 'through' in h
             else 'return 3;' if h.get('show') else 'return 1;')
    return (f'    static const short h{i}[][3] = {{{", ".join("{%d, %d, %d}" % tuple(r) for r in runs)}}};\n'
            f'    static const unsigned short r{i}[] = {{{", ".join(map(str, first))}}};\n'
            f'    if (y >= {y0} && y <= {y1} && ({h.get("when", "1")}))\n'
            f'        for (int i = r{i}[y - {y0}]; i < r{i}[y - {y0} + 1]; i++)\n'
            f'            if (x >= h{i}[i][1] && x < h{i}[i][2]) {found}')


def dither_bits(rows):
    """A dot pattern's rows ('1000', '0010') repeated to 4 x 4, a nibble a row, the top row first (spectrum.c's dither_lut)."""
    if not rows or 4 % len(rows) or any(4 % len(r) or set(r) - set('01') for r in rows):
        sys.exit(f'[[backgrounds.dither]] rows: {rows!r}: 1, 2 or 4 rows of 1, 2 or 4 bits (1 ink, 0 paper)')
    bits = 0
    for y in range(4):
        r = rows[y % len(rows)]
        bits = bits << 4 | int(''.join(r[x % len(r)] for x in range(4)), 2)
    return bits


def sky_of(bg):
    """[backgrounds.sky] as spectrum.c's game_bg_sky: stars that twinkle, seconds from and to between shooting stars, how
    light the sky may be, the pictures (bits) with all this, the rows a star falls to."""
    sky = bg.get('sky', {})
    first, last = sky.get('shooting', [0, 0])
    if not 0 <= first <= last or last and not first:
        sys.exit(f'[backgrounds.sky] shooting: {sky["shooting"]}: two numbers of seconds, the smaller first')
    return (int(sky.get('twinkle', 0)), int(first), int(last), int(sky.get('dark', 22)),
            sum(1 << p for p in sky['pictures']) if 'pictures' in sky else -1, *map(int, sky.get('impact', [0, 0])),
            sum(1 << p for p in sky['stars']) if 'stars' in sky else -1,   # stars: the pictures whose stars twinkle and fall
            int(sky.get('above', 0)), int(sky.get('behind', 0)))   # only above that row; behind what is darker than that (trees)


TINTS = ['white', 'yellow', 'red', 'green', 'dark']   # video.c's video_tint
TRAFFIC = ['helicopter', 'ship', 'satellite', 'birds']


def shines(bg):
    """[backgrounds] shine, one entry a light: with `points` ([x, y] each) they all beat together (Pentagram's runes)."""
    return [{**d, 'x': x, 'y': y} for d in bg.get('shine', []) for x, y in d.get('points') or [(d['x'], d['y'])]]


def life_whens(bg):
    """Each entry of life_of's `when` (a C expression, 1: always), in its order."""
    w = [str(d.get('when', '1')) for k in ('lamp', 'beam', 'traffic', 'ray', 'glints') for d in bg.get(k, [])]
    w += [str(bg.get('motes_when', '1'))] if 'motes' in bg else []
    return w + [str(d.get('when', '1')) for k in ('fireflies', 'shine', 'drip', 'flame', 'steam') for d in (shines(bg) if k == 'shine' else bg.get(k, []))]


def life_of(bg):
    """The lights of [backgrounds] as spectrum.c's BgLife: (kind, tint, six numbers, a lamp seven: its pictures) each."""
    def tint(d, usual):
        if d.get('colour', usual) not in TINTS:
            sys.exit(f'[[backgrounds.*]] colour: {d["colour"]!r}: one of {", ".join(TINTS)}')
        return TINTS.index(d.get('colour', usual))

    def pics(d, what):   # pictures: which, by select's number, all if left out; bits in a float, exact to 24
        if not all(0 <= p < 24 for p in d.get('pictures', [])):
            sys.exit(f'[[backgrounds.{what}]] pictures: {d["pictures"]}: picture numbers, 0-23')
        return sum(1 << p for p in set(d.get('pictures', [])))
    out = [(0, tint(d, 'red'), (d['x'], d['y'], d.get('radius', 1.6), d.get('every', 1.6), d.get('on', 0.4), d.get('after', 0), pics(d, 'lamp')))
           for d in bg.get('lamp', [])]
    for d in bg.get('beam', []):   # a lighthouse's turns all round, raised by tilt degrees; with from, to (degrees, 0 right, 90 up) it swings
        out.append((2 if 'from' in d else 1, tint(d, 'yellow'), (d['x'], d['y'], d['length'], d['every'], d.get('from', d.get('tilt', 0)), d.get('to', 0))))
    for d in bg.get('traffic', []):
        if d['kind'] not in TRAFFIC:
            sys.exit(f'[[backgrounds.traffic]] kind: {d["kind"]!r}: one of {", ".join(TRAFFIC)}')
        out.append((3 + TRAFFIC.index(d['kind']), tint(d, 'dark'), (*d['y'], *d['every'], d['speed'], d.get('count', 0), pics(d, 'traffic'))))
    # under water (Scuba Dive): sunbeams swaying from the surface, its glints, specks drifting in the window
    out += [(7, tint(d, 'white'), (d['x'], d['y'], d['length'], d['every'], d['from'], d['to'], pics(d, 'ray'))) for d in bg.get('ray', [])]
    out += [(8, tint(d, 'white'), (d['x'], d['y'], d['w'], d['h'], d['count'], 0, pics(d, 'glints'))) for d in bg.get('glints', [])]
    out += [(9, 0, (bg['motes'], bg.get('motes_light', 1), bg.get('motes_size', 1), 0, 0, 0, sum(1 << p for p in set(bg.get('motes_pictures', [])))))] if 'motes' in bg else []   # motes_pictures: which
    # in a cave (Manic Miner): fireflies wandering about, a flash now and then; a crystal's shine; drops of water
    out += [(10, tint(d, 'green'), (d['x'], d['y'], d['w'], d['h'], d['count'], pics(d, 'fireflies'))) for d in bg.get('fireflies', [])]
    out += [(11, tint(d, 'green'), (d['x'], d['y'], d.get('radius', 3), pics(d, 'shine'), d.get('every', 2.4), d.get('after', 0))) for d in shines(bg)]
    for d in bg.get('drip', []):   # drops of water from x, y down to to, one every so many seconds
        if not d['to'] > d['y']:
            sys.exit(f'[[backgrounds.drip]] to: {d["to"]}: below y, {d["y"]}')
        out.append((12, tint(d, 'white'), (d['x'], d['y'], d['to'], d.get('every', 3), pics(d, 'drip'), d.get('size', 1))))
    out += [(13, tint(d, 'yellow'), (d['x'], d['y'], d.get('size', 1), 0, 0, 0, pics(d, 'flame'))) for d in bg.get('flame', [])]   # a torch's, x, y its top
    out += [(14, tint(d, 'white'), (d['x'], d['y'], d.get('every', 8), d.get('after', 0), d.get('size', 1), d.get('lean', 0), pics(d, 'steam'))) for d in bg.get('steam', [])]
    return out


def glow_of(bg):
    """[[backgrounds.glow]] as spectrum.c's BgGlow: ink (0-7), tint, the blob's width and height ranges, where in it, radius."""
    out = []
    for d in bg.get('glow', []):
        if d.get('colour', 'yellow') not in TINTS:
            sys.exit(f'[[backgrounds.glow]] colour: {d["colour"]!r}: one of {", ".join(TINTS)}')
        if not 0 <= int(d['ink']) <= 7:
            sys.exit(f'[[backgrounds.glow]] ink: {d["ink"]}: a Spectrum colour, 0-7')
        w, h, at = d['w'], d['h'], d.get('at', [.5, .5])
        out.append((int(d['ink']), TINTS.index(d.get('colour', 'yellow')), w[0], w[1], h[0], h[1], at[0], at[1], d.get('radius', 6)))
    return out


def bg_picture_size(bg):
    """[backgrounds]: a picture's size in Spectrum pixels, as spectrum.c stretches it (size, else the area, grown into
    the border where border says; the area's default the whole frame with the widest border)."""
    if 'size' in bg:
        return tuple(bg['size'])
    x0, y0, w, h = bg.get('area', [-48, -48, 352, 288])
    x1, y1 = x0 + w, y0 + h
    if bg.get('border'):
        reached = zip(('left', 'top', 'right', 'bottom'), (x0 <= 0, y0 <= 0, x1 >= 256, y1 >= 192))
        sides = bg['border'] if isinstance(bg['border'], list) else [n for n, reach in reached if reach]
        x0, y0 = (-48 if 'left' in sides else x0), (-48 if 'top' in sides else y0)
        x1, y1 = (304 if 'right' in sides else x1), (240 if 'bottom' in sides else y1)
    return x1 - x0, y1 - y0


BG_SCALE = 4   # the pictures' pixels per Spectrum pixel at most (the user, 2026-12-14: "Porta tutti a 4x")


def bg_cap(w, h, rgb, size):
    """A picture larger than BG_SCALE times its Spectrum size, made that size (smaller ones as they are)."""
    if not size or w <= BG_SCALE * size[0]:
        return w, h, rgb
    from PIL import Image
    im = Image.frombytes('RGB', (w, h), rgb).resize((BG_SCALE * size[0], BG_SCALE * size[1]), Image.LANCZOS)
    return im.width, im.height, im.tobytes()


def pack_backgrounds(images, out, size=None):
    """A game's background pictures (BMP files) in one file, a .zxbg (pack_backgrounds.py; the
    game's [backgrounds] file, read by spectrum.c): "ZXBG", u16 version (1), u16 count, a u32
    offset from the file's start per picture, then the pictures as QOI images, in that order
    (select's numbers). size: the pictures' Spectrum size, for bg_cap."""
    with open(out, 'wb') as f:
        f.write(zxbg_join([qoi(*bg_cap(*read_bmp(p), size)) for p in images]))


def zxbg_split(pack):
    """A .zxbg's pictures, in order."""
    n = struct.unpack_from('<H', pack, 6)[0]
    offsets = list(struct.unpack_from(f'<{n}I', pack, 8)) + [len(pack)]
    return [pack[offsets[i]:offsets[i + 1]] for i in range(n)]


def zxbg_join(blobs):
    offsets, pos = [], 8 + 4 * len(blobs)
    for b in blobs:
        offsets.append(pos)
        pos += len(b)
    return b'ZXBG' + struct.pack(f'<HH{len(blobs)}I', 1, len(blobs), *offsets) + b''.join(blobs)


def jpeg_backgrounds(pack, quality=90):
    """A .zxbg with its pictures as JPEGs (make_recipe.py: a recipe's copy, a seventh of the QOIs);
    qoi_backgrounds turns them back when a game is built. One with holes ([backgrounds]
    layers): its alpha as a PNG after the JPEG (the launcher ships without WebP)."""
    from PIL import Image
    out = []
    for b in zxbg_split(pack):
        f = io.BytesIO()
        im = Image.open(io.BytesIO(b))
        im.convert('RGB').save(f, 'JPEG', quality=quality)
        if im.mode == 'RGBA':
            im.getchannel('A').save(f, 'PNG', optimize=True)
        out.append(f.getvalue())
    return zxbg_join(out)


def qoi_image(im):
    """A Pillow image (RGB or RGBA) as a QOI file. Pillow's encoder is Python, 0.3 s a picture: launcher.py puts one in C here."""
    f = io.BytesIO()
    im.save(f, 'QOI')
    return f.getvalue()


def qoi_backgrounds(pack):
    """A .zxbg's JPEG pictures (a recipe's) as QOI images, the only kind spectrum.c reads."""
    blobs = zxbg_split(pack)
    if all(b[:4] == b'qoif' for b in blobs):
        return pack
    from PIL import Image
    out = []
    for b in blobs:
        if b[:4] != b'qoif':
            im = Image.open(io.BytesIO(b)).convert('RGB')
            alpha = b.rfind(b'\x89PNG\r\n\x1a\n')
            if alpha > 0:
                im.putalpha(Image.open(io.BytesIO(b[alpha:])))
            b = qoi_image(im)
        out.append(b)
    return zxbg_join(out)


def code_crc(mem, code, skip=()):
    """Identifies a game version: CRC32 of the first byte of every instruction, except the
    rewritten opcodes in skip ([smc]: a snapshot may hold either variant)."""
    return zlib.crc32(bytes(mem[a] for a in sorted(code) if a not in skip))


def virtual_tape(cfg, tape):
    """[virtual_tape] (R-Type's levels): the tape's blocks with the game's own flag (the levels', not the main program's
    $00 / $FF), as a TAP file (length, then the block: flag, data, checksum), for the game's own loader at run time
    (spectrum.c vtape_load). From the player's tape at the build (a .tap or a .tzx alike), never in a recipe; a snapshot
    has none (the game then cannot load its levels)."""
    vt = cfg.get('virtual_tape')
    if not vt or not tape or tape.lower().endswith(SNAPSHOTS):
        return b''
    from skoolkit.tape import parse_tap, parse_tzx
    with open(tape, 'rb') as f:
        data = f.read()
    blocks = (parse_tzx(data) if tape.lower().endswith('.tzx') else parse_tap(data)).blocks
    return b''.join(len(b.data).to_bytes(2, 'little') + bytes(b.data) for b in blocks
                    if b.data and len(b.data) >= 2 and b.data[0] == vt['flag'])


def overlay_versions(cfg):
    """overlay: one version per long block of the virtual tape, loaded at the zone's start: (offset of its bytes in
    game_vtape, bytes)."""
    lo, hi = cfg['overlay']
    vt, p, out = cfg['_vtape'], 0, []
    while p < len(vt):
        n = int.from_bytes(vt[p:p + 2], 'little')   # the block: flag, bytes, checksum
        if 256 < n - 2 <= hi - lo + 1:   # shortcut: headers are short, levels long; a short overlay needs its own list
            out.append((p + 3, bytes(vt[p + 3:p + 1 + n])))
        p += 2 + n
    return out


def bank_block(cfg, tape):
    """[bank]: the bytes of the player's tape's data block of `block` bytes (the 128K's music, which a 128K loads into its
    bank), b'' without one (a snapshot: no AY music then)."""
    bk = cfg.get('bank')
    if not bk or not tape or tape.lower().endswith(SNAPSHOTS):
        return b''
    from skoolkit.tape import parse_tap, parse_tzx
    with open(tape, 'rb') as f:
        data = f.read()
    blocks = (parse_tzx(data) if tape.lower().endswith('.tzx') else parse_tap(data)).blocks
    return next((bytes(b.data[1:-1]) for b in blocks if b.data and len(b.data) == bk['block'] + 2), b'')


def overlay_mems(cfg, mem):
    """Each overlay version: (offset of its bytes in game_vtape, its length, memory with it loaded, its entry points
    from overlay_entries: version << 16 | address, the versions counted from 1, find_entries.ps1 adds them)."""
    lo = cfg['overlay'][0]
    out = []
    for k, (src, d) in enumerate(overlay_versions(cfg)):
        m = bytearray(mem)
        m[lo:lo + len(d)] = d
        out.append((src, len(d), m, {e & 0xFFFF for e in cfg.get('overlay_entries', []) if e >> 16 == k + 1}))
    return out


def translate(cfg_file, out_dir, tape=None):
    """game.toml (with a skool file) or recipe.toml (with code.txt) -> out_dir/game.c.
    tape: the player's tape (.tzx, .tap) or snapshot (.z80, .sna, .szx), instead of the
    tape named in the config. A snapshot starts the game where it was taken, or at start when taken in BASIC."""
    cfg = tomllib.loads(read_file(cfg_file).decode('utf-8'))
    if not isinstance(out_dir, dict):
        os.makedirs(out_dir, exist_ok=True)
    cfg_dir = os.path.dirname(os.path.abspath(cfg_file))
    if os.environ.get('ZXRECOMP_NOFIX'):   # build.ps1 -NoFix: without the disassembly's bug fixes, as the recordings played
        cfg['fix'] = 'none'
    tape = tape or (os.path.join(cfg_dir, cfg['tape']) if 'tape' in cfg else None)
    smc = {int(k, 0): v for k, v in cfg.get('smc', {}).items()}
    start = cfg['start']

    mem = bytearray(65536)
    with open(ROM48, 'rb') as f:
        mem[:0x4000] = f.read()
    fixes = {int(k, 0): v for k, v in cfg.get('poke_fix', {}).items()}   # recipes: the fixes written out
    if 'ctl' in cfg:   # our control file (no published disassembly): its skool file is made at each build
        cfg['skool'] = skool_from_ctl(os.path.join(cfg_dir, cfg['ctl']), start_memory(cfg, cfg_dir, out_dir, tape)[0], out_dir)
    if 'skool' in cfg:   # development: code addresses, bytes and comments from the disassembly
        skool = os.path.join(cfg_dir, cfg['skool'])
        code, texts, lines = parse_skool(skool, mem, cfg.get('subs', 'none'), cfg.get('fix', 'none'))
        code = live_code(code, cfg)
        fixes = fix_bytes(skool, cfg.get('subs', 'none'), cfg.get('fix', 'none'))
    else:   # recipe (code.txt: the instruction addresses) or no disassembly at all: bytes from the tape
        code, texts, lines = (read_code(os.path.join(cfg_dir, cfg['code'])) if 'code' in cfg else []), {}, None
        if not tape:
            sys.exit('without a skool file the game needs its tape')
    regs, state = dict(DEFAULT_REGS), {}
    if tape and tape.lower().endswith(SNAPSHOTS):   # memory and registers where the snapshot was taken
        regs, state, pc = load_snapshot(tape, mem)
        if pc < 0x4000:   # taken in BASIC once loaded (PAUSE 0 before the USR): the game starts at start, as USR does
            regs['BC'] = start
        elif pc != start:   # taken during the game: it goes on from there (at start: as the tape)
            start = pc
            cfg['wait_key'] = False
    elif tape:   # memory and registers from loading the tape
        regs, state = load_tape(tape, start, out_dir, mem, code if 'skool' in cfg else [], cfg.get('copy', []),
                                cfg.get('tape_start', 1), cfg.get('tape_press', []))
    cfg['_vtape'] = virtual_tape(cfg, tape)
    cfg['_bank'] = bank_block(cfg, tape)
    kept = [(c['to'], bytes(mem[c['to']:c['to'] + copy_len(c)])) for c in cfg.get('copy', []) if c.get('swap')]
    apply_copies(mem, cfg)   # before the version check: the copied code is code too
    if os.environ.get('ZXRECOMP_ROM'):   # build.ps1 -Rom128: a 128K-made recording's ROM, its 48 BASIC one (SkoolKit's)
        with open(os.path.join(os.path.dirname(ROM48), os.environ['ZXRECOMP_ROM']), 'rb') as f:
            mem[:0x4000] = f.read()   # all of it: Hungry Horace's BASIC runs its patches too (only the interrupt's: out of step sooner)
    if tape and code and 'code_crc' in cfg and code_crc(mem, code, smc) != cfg['code_crc']:
        sys.exit(f'{os.path.basename(tape)} is not the version of {cfg["title"]} this recipe was made for')
    if not tape or not tape.lower().endswith(SNAPSHOTS):
        regs.update(cfg.get('registers', {}))
        state.update(cfg.get('state', {}))
    cfg['start_pc'] = start
    put(out_dir, 'start.json', json.dumps({'start': start, 'registers': regs, 'state': state}, indent=1))   # verify.py
    for addr, value in fixes.items():   # bug fixes from the disassembly (fix = "bfix")
        mem[addr] = value
    for addr, value in cfg.get('poke', {}).items():
        mem[int(addr, 0)] = value
    # [[cheat]]: an emulator trainer's pokes (a .pok), checked on this release; the menu switches each on and off
    # (spectrum.c), so a poked byte may hold the game's value or the cheat's: both are code where it is code
    # ([smc] variants) and read at run time where it is an operand
    cheat_vol, own_smc = set(), set(smc)
    if len(cfg.get('cheat', [])) > MAX_CHEAT:
        sys.exit(f'{len(cfg["cheat"])} cheats: {MAX_CHEAT} at most (MAX_CHEAT here and in spectrum.c)')
    for cheat in cfg.get('cheat', []):
        for a, v in cheat['pokes']:
            smc[a] = sorted(set(smc.get(a, [])) | {mem[a], v})
            cheat_vol.add(a)
    cheat_fixed = frozenset(cheat_vol - own_smc)
    init = bytearray(mem)   # the game's memory at start: a swapped buffer holds its own bytes, not the code
    for to, b in kept:
        init[to:to + len(b)] = b
    put(out_dir, 'memory.bin', bytes(init))
    cfg['window_icon'] = write_icon(out_dir, init, cfg.get('icon'))   # (c_source)
    write_walk(out_dir, init, cfg)
    write_props(out_dir, init, cfg)
    # [backgrounds]: the game's pictures, one .zxbg file (pack_backgrounds.py), next to the exe
    if 'backgrounds' in cfg:
        pack = read_file(os.path.join(cfg_dir, cfg['backgrounds']['file']))
        if pack[:4] != b'ZXBG':
            sys.exit(f'[backgrounds] file {cfg["backgrounds"]["file"]}: not a .zxbg (pack_backgrounds.py makes one)')
        cfg['backgrounds']['count'] = struct.unpack_from('<H', pack, 6)[0]
        put(out_dir, 'backgrounds.zxbg', qoi_backgrounds(pack))   # a recipe's are JPEGs

    skool_code = set(code)
    global ZONE
    ZONE = tuple(cfg['overlay']) if 'overlay' in cfg else None
    versions = overlay_mems(cfg, mem) if ZONE else []
    if ZONE and not versions:
        sys.exit('overlay: no level blocks on the virtual tape (a tape, not a snapshot, and [virtual_tape])')
    ovl_mem, ovl_seeds = [v[2] for v in versions], [v[3] for v in versions]

    def inside(a):
        return ZONE[0] <= a <= ZONE[1]

    dead = [tuple(r) for r in cfg.get('dead_code', [])]
    global BANK
    BANK = (0xC000, frozenset(cfg['bank']['entries'])) if cfg.get('_bank') else None
    mem_bank = None
    if BANK:   # the bank paged in: its bytes from $C000
        mem_bank = bytearray(mem)
        mem_bank[0xC000:0xC000 + len(cfg['_bank'])] = cfg['_bank']

    bank_stop = frozenset(cfg.get('bank', {}).get('entries', ()))   # with its bytes or not (a snapshot has none: else
    # the 48K's memory from $C000 was explored as the bank, and a .z80 ran into the IM 2 table's $FD bytes)

    def stop(a):   # the overlay zone, dead_code (it would lead into data) and the bank's entries: never explored here
        return (ZONE is not None and inside(a)) or any(lo <= a <= hi for lo, hi in dead) or a in bank_stop

    def walk(seeds, vol):   # the common code, then each version's, until neither reaches more of the other
        while True:
            into, back = set(), set()
            found = explore(mem, seeds, smc, vol, skool_code, cheat_fixed, stop, into)
            into = {a for a in into if ZONE is not None and inside(a)}
            ovl = [explore(m, s | into, smc, vol, set(), cheat_fixed, lambda a: not inside(a), back)   # no skool for levels
                   for m, s in zip(ovl_mem, ovl_seeds)]
            if BANK:   # the bank's code, from its entries; what it calls below $C000 is the common code's
                cfg['_bankfound'] = explore(mem_bank, set(BANK[1]), smc, vol, set(), cheat_fixed, lambda a: a < BANK[0], back)
            if back <= set(found):
                return found, ovl
            seeds = set(seeds) | back

    def discover(seeds):
        found, ovl = walk(seeds, frozenset())
        vol = find_volatile(mem, found, smc) | cheat_vol
        for m, f in zip(ovl_mem, ovl):
            vol |= find_volatile(m, {**found, **f}, smc)
        if BANK:
            vol |= find_volatile(mem_bank, {**{a: v for a, v in found.items() if a < BANK[0]}, **cfg['_bankfound']}, smc)
        if vol:
            found, ovl = walk(seeds, vol)
        cfg['_ovl'] = [(m, f, src, n) for f, (src, n, m, _) in zip(ovl, versions)]
        return found, vol

    CALL_DATA.clear()   # call_data: CALLs followed by data their routine reads and skips
    CALL_DATA.update({int(k, 0): v for k, v in cfg.get('call_data', {}).items()})
    REDIRECT.clear()
    REDIRECT.update({int(k, 0): v for k, v in cfg.get('redirect', {}).items()})
    VOLATILE.clear()
    VOLATILE.update(cfg.get('volatile', []))
    ONCE.clear()
    ONCE.update(b for first, last in cfg.get('run_once', []) for b in range(first, last + 1))
    vt_exit = {cfg['virtual_tape']['exit']} if 'exit' in cfg.get('virtual_tape', {}) else set()   # reached by the hook
    found, vol = discover(skool_code | {ISR, cfg['start']} | set(cfg.get('entry_points', [])) | vt_exit)
    known_code = [a for a in found if a >= 0x4000]   # from the recipe's own seeds: the version check
    if start not in found:   # a snapshot taken somewhere else: its pc is one more seed
        found, vol = discover(set(found) | {start})
    ALIAS.clear()
    for t, r in REDIRECT.items():   # each instruction belongs to the nearest source at or before it
        for a in found:
            src = max((s for s in r['sources'] if s <= a), default=None)
            if 'size' in r and src is not None and a - src < r['size']:
                ALIAS[a] = t + a - src
    if lines:
        starts = set(lines)
        for a in code:   # the skool file and the decoder must agree on instruction lengths
            end = a + found[a][0][1].size
            if end not in starts and end <= max(starts):
                print(f'note: instruction at ${a:04X} ends at ${end:04X}, which starts no skool line')

    # [clash]: colour clash fix (spectrum.c): clash_mode while marked instructions run,
    # clash_ink = a C expression before [clash.ink] instructions run
    clash = cfg.get('clash', {})
    modes = {a: m for m, key in ((1, 'sprite_colour'), (2, 'sprite_draw'), (3, 'ignore'), (5, 'blit'), (6, 'erase'), (7, 'sprite_xor'), (8, 'scroll'),
                                                (10, 'tint'), (11, 'tint_copy'), (12, 'redraw'), (13, 'replace'))
             for a in clash.get(key, [])}
    # replace: [clash.sprite_bits] stores that draw the whole byte anew (a tile): the pixels they leave clear forget
    if any(m == 13 and a not in {int(x, 0) for k in clash.get('sprite_bits', {}) for x in k.split(',')} for a, m in modes.items()):
        sys.exit('[clash] replace: only for [clash.sprite_bits] instructions')
    inks = {int(a, 0): v for k, v in clash.get('ink', {}).items() for a in k.split(',')}   # "0x1,0x2" = several
    if 7 in modes.values() and 'sprite_id' not in clash:
        sys.exit('[clash] sprite_xor needs sprite_id')
    # buffer_on / buffer_off: the screen shows (or stops showing) the game's own copy of it
    # without sprites, [clash] buffer (spectrum.c uses that copy to tell sprites from background)
    hooks = {a: 'clash_buffer = 1; clash_buffer_shown();' for a in clash.get('buffer_on', [])}
    # [clash.keep]: a value kept before an instruction, clash_keep for a later expression (the byte a sprite's
    # OR (HL) merges with the background)
    hooks.update({int(a, 0): f'clash_keep = (uint8_t)({v});' for k, v in clash.get('keep', {}).items() for a in k.split(',')})
    # [clash.masked] at, addr, len: where a sprite_xor sprite in memory is about to be cut to what the scenery does not hide;
    # byte: the address of the byte each sprite_xor instruction draws (solid shows it whole); erase: those that take it away;
    # room: where a new room has been drawn (the sprites of the one before were wiped, not erased); thin: an AND (HL) with A that dissolves the sprite
    masked = clash.get('masked', {})
    if masked and not clash.get('solid'):
        sys.exit('[clash.masked] needs solid')
    hooks.update({a: 'clash_thin(rHL, rA);' for a in masked.get('thin', [])})
    hooks.update({a: 'clash_new_room();' for a in masked.get('room', [])})
    hooks.update({a: f'clash_unmasked({masked["addr"]}, {masked["len"]});' for a in masked.get('at', [])})
    hooks.update({a: 'clash_buffer = 0;' for a in clash.get('buffer_off', [])})
    hooks.update({a: 'clash_buffer_clear();' for a in clash.get('buffer_clear', [])})
    # [clash.cells] write: where a cell's tile set (A) is written into a map (DE); draw: where a
    # tile's byte (A) goes to the screen (DE), the cell's attribute address in IX
    cells = clash.get('cells', {})
    if cells:
        hooks[cells['write']] = 'cells_write(rDE, rA);'
        hooks.update({a: 'cells_draw(rDE, rIX, rA);' for a in cells['draw']})
    # [backgrounds] on / off: the game's phase for select (bg_phase), e.g. on the ski slope only;
    # phase: what it becomes at the on instructions (a C expression, 1 by default), e.g. the room
    # [backgrounds] move_at: the picture turns and slides with the game's own motion there (spectrum.c bg_move)
    bgm = cfg.get('backgrounds', {})
    for a in bgm.get('move_at', []):
        mv = bgm.get('move', ['0', '0'])
        code = f'bg_move((double)({bgm.get("turn", "0")}), (double)({mv[0]}), (double)({mv[1]}));'
        hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [[backgrounds.disc]]: at these instructions the game draws a circle that is a planet or a sun: x, y, r (screen
    # pixels, C expressions; r 0: none), kind (spectrum.c PLANETS, + 16 with cities; 32 a sun) and seed make its picture,
    # seen from [backgrounds] show_at on (the game's own picture copied to the screen); ready_at: its picture is
    # made ahead there; filled_at: the game has just
    # filled it in its picture at buffer (what it draws there later with XOR shows black on it)
    # [backgrounds.solid]: shapes of lines solid before them: what the game's picture holds at behind_at
    # goes behind them (not the letters it draws after); begin_at a shape begins (buffer: where the game draws its
    # picture, xored: its lines are XORed now), line_at draws one (line = [x0, y0, x1, y1]), row_at copies a row to the screen address row
    solid = bgm.get('solid', {})
    for at, code in [(d['at'], f'bg_disc({i}, (int)({d["x"]}), (int)({d["y"]}), (int)({d["r"]}), (int)({d["kind"]}), (uint32_t)({d["seed"]}));')
                     for i, d in enumerate(bgm.get('disc', []))] + [
                     (d['ready_at'], f'bg_disc({i}, 0, 0, 0, (int)({d["kind"]}), (uint32_t)({d["seed"]}));')
                     for i, d in enumerate(bgm.get('disc', [])) if 'ready_at' in d] + [
                     (d['filled_at'], f'bg_filled({d["buffer"]});') for d in bgm.get('disc', []) if 'filled_at' in d] + [(bgm.get('show_at', []), 'bg_shown();')] + ([
                     (solid['behind_at'], f'bg_behind({solid["buffer"]});'),
                     (solid['begin_at'], f'bg_solid_begin({solid["buffer"]}, (int)({solid.get("xored", 0)}));'), (solid['row_at'], f'bg_row_shown((int)({solid["row"]}));'),
                     (solid['line_at'], 'bg_solid_line(' + ', '.join(f'(int)({e})' for e in solid['line']) + ');')] if solid else []):
        for a in at:
            hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    for key, code in (('on', f'bg_phase = (int)({cfg.get("backgrounds", {}).get("phase", "1")});'), ('off', 'bg_phase = 0;')):
        for a in cfg.get('backgrounds', {}).get(key, []):
            hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [backgrounds.phase_at]: more on instructions, each with its own phase (Firelord: a house drawn, 2)
    for k, v in cfg.get('backgrounds', {}).get('phase_at', {}).items():
        a, code = int(k, 0), f'bg_phase = (int)({v});'
        hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [hiscore] restore_at: where the kept record goes back into memory, once (after the game's own clear)
    at = cfg.get('hiscore', {}).get('restore_at', [])
    for a in at if isinstance(at, list) else [at]:
        hooks[a] = f'{hooks[a]} hiscore_restore();' if a in hooks else 'hiscore_restore();'
    # [virtual_tape] loader: the game's own tape loader (IX start, DE length) takes the next block of the virtual tape
    # at once (spectrum.c vtape_load, carry set if loaded), then goes where its last RET would (exit), else returns
    vt = cfg.get('virtual_tape', {})
    if 'loader' in vt:
        a = vt['loader']
        back = f'pc = {vt["exit"]};' if 'exit' in vt else 'pc = pop();'
        code = f'vtape_load(); {back} CHK(pc); goto dispatch;'
        hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # tape_saves: the game saves and loads through the ROM's SA-BYTES / LD-BYTES (Elite's commander): spectrum.c
    # tape_save / tape_load do the block on "<game>.tap", past the PUSH of SA/LD-RET, then the ROM's return
    if cfg.get('tape_saves'):
        for a, fn in ((0x04C6, 'tape_save'), (0x0562, 'tape_load')):
            code = f'{fn}(); pc = pop(); CHK(pc); goto dispatch;'
            hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [skip]: instruction -> {keys, to}: while one of the keys is held there (the controller's buttons press keys too),
    # the game goes on at `to` instead (R-Type: fire skips the start-up's credits; verify.py's emulator does the same)
    for k, v in cfg.get('skip', {}).items():
        held = ' || '.join(f'key_down({spectrum_key(n, "[skip]")})' for n in v['keys'].split())
        a, code = int(k, 0), f'if ({held}) {{ pc = {v["to"]}; CHK(pc); goto dispatch; }}'
        hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [backgrounds.lines]: at, where the game plots its scenery's lines (Atic Atac's rooms: HL the screen byte, A it with
    # the pixel set, when a C expression tells them from other drawing); clear, where it clears the screen. With the
    # backgrounds on, those pixels are drawn at dim % of their colour (spectrum.c bg_line)
    bl = cfg.get('backgrounds', {}).get('lines', {})
    for a in bl.get('at', []):
        code = f'if ({bl.get("when", "1")}) bg_line_mark(rHL, rA);'
        hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    for a in bl.get('clear', []):
        hooks[a] = f'{hooks[a]} bg_line_clear();' if a in hooks else 'bg_line_clear();'
    # [pad] flag_at: the RES 5,(HL) right after the BIT 5,(HL) that asks the ROM's FLAGS for a new key: one the interrupt
    # puts there between the two is lost (one in seven in a tight loop, on the Spectrum too); not while the keyboard on the
    # screen is up
    for a in cfg.get('pad', {}).get('flag_at', []):
        code = 'if (kb_typing() && mem[0x5C3B] & 0x20) rF &= (uint8_t)~0x40;'
        hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [taps]: wait, where the game starts waiting some frames before its next look at the keys, and read, where it has
    # looked: a press in between counts however short (spectrum.c keep_taps); cut, the DJNZ that counts those frames: it
    # ends them (cut_hl: the same for a wait counted in HL); once: a key held does not repeat
    for part, code in (('wait', f'taps_wait({int(cfg.get("taps", {}).get("once", False))});'), ('read', 'taps_read();'),
                       ('cut', 'if (taps_now()) rB = 1;'), ('cut_hl', 'if (taps_now()) rHL = 0;')):
        for a in cfg.get('taps', {}).get(part, []):
            hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [[pad.type]] at: the game is waiting for a key (spectrum.c pad_type forgets it at each frame)
    for i, t in enumerate(cfg.get('pad', {}).get('type', [])):
        own = t.get('delete')
        code = f'pad_asked = {i + 1};' + (f' if (kb_delete()) {{ {own["do"]} pc = {own["goto"]}; CHK(pc); goto dispatch; }}' if isinstance(own, dict) else '')
        for a in t.get('at', []):
            hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [rumble]: instruction -> [kind, C condition]: the controller shakes there (spectrum.c rumble(), the menu's
    # Rumble); death: a life lost (strong, half a second), hit: a blow (short), blast: an explosion, a take-off
    kinds = {'death': 1, 'hit': 2, 'blast': 3}
    for k, (name, *rest) in cfg.get('rumble', {}).items():
        if name not in kinds:
            sys.exit(f'[rumble]: unknown kind "{name}" ({", ".join(kinds)})')
        a, code = int(k, 0), f'if ({rest[0]}) rumble({kinds[name]});' if rest else f'rumble({kinds[name]});'
        hooks[a] = f'{hooks[a]} {code}' if a in hooks else code
    # [clash.sprite_bits]: instructions that write a sprite into the frame buffer, with a C
    # expression for the sprite's own bits in the byte written (mode 4, spectrum.c marks them);
    # their colour is [clash.ink] at the same address, else the cell's (0xFF). On sprite_draw
    # instructions (mode 9): the sprite drawn in front, inside its cover (Mikie)
    bits = {int(a, 0): v for k, v in clash.get('sprite_bits', {}).items() for a in k.split(',')}
    # [clash.sprite_cover]: all the pixels the sprite covers in that byte (its mask), set or not:
    # its clear ones then hide the [backgrounds] picture too (default: just its own bits)
    cover = {int(a, 0): v for k, v in clash.get('sprite_cover', {}).items() for a in k.split(',')}
    srcs = {int(a, 0): v for k, v in clash.get('src', {}).items() for a in k.split(',')}
    # [clash.when]: instruction -> a C expression, its mode only while true, else as unlisted (Dizzy draws the room's
    # scenery and colours it with the same instructions as the things that move, the XOR into the cells made a NOP)
    whens = {int(a, 0): v for k, v in clash.get('when', {}).items() for a in k.split(',')}
    for a in set(modes) | set(inks) | set(hooks) | set(bits) | set(cover):
        if a not in found:
            sys.exit(f'[clash], [backgrounds], [hiscore], [pad.type] or [rumble]: no translated instruction at ${a:04X}')
        for _, ins in found[a]:
            # blit, scroll: where the byte comes from ([clash.src], else HL as LDIR's), each step
            src = f'clash_src = (uint16_t)({srcs.get(a, "rHL")}), ' if modes.get(a) in (5, 8, 11) else ''
            # tint_when: a C expression, false where the same stores colour something else (Zombie Zombie's blocks)
            mode = f'(({clash["tint_when"]}) ? 10 : 0)' if modes.get(a) == 10 and 'tint_when' in clash else modes.get(a)
            if a in whens:
                mode = f'(({whens[a]}) ? {mode} : 0)'
            if a in modes and ins.flow[0] == 'rep':   # LDIR...: the mode around each step
                ins.flow = ('rep', f'({src}clash_mode = {mode}, clash_rep({ins.flow[1]}))', ins.flow[2])
            elif a in modes and a not in bits:
                ins.body = f'{src.replace(", ", "; ")}clash_mode = {mode}; {ins.body} clash_mode = 0;'
            if a in bits:
                cov = f'clash_cover = (uint8_t)({cover.get(a, "clash_bits")}); '
                m = 9 if modes.get(a) == 2 else 13 if modes.get(a) == 13 else 4
                ins.body = (f'clash_bits = (uint8_t)({bits[a]}); {cov}clash_mode = {m}; {ins.body} clash_mode = 0;'
                            if a in inks else f'clash_ink = 0xFF; clash_bits = (uint8_t)({bits[a]}); {cov}clash_mode = {m}; '
                                              f'{ins.body} clash_mode = 0;')
            if a in inks:
                ins.body = f'clash_ink = (uint8_t)({inks[a]}); {ins.body}'
            if modes.get(a) == 7 and a in cover:   # sprite_xor with solid: the pixels its silhouette covers
                ins.body = f'clash_cover = (uint8_t)({cover[a]}); {ins.body}'
            if modes.get(a) == 7 and masked:
                ins.body = f'clash_bits = clash_byte({masked["byte"]}); clash_erase = {int(a in masked.get("erase", []))}; {ins.body}'
            if modes.get(a) == 7:   # sprite_xor: which sprite (a C expression)
                ins.body = f'clash_id = (uint8_t)({clash["sprite_id"]}); {ins.body}'
            if a in hooks:
                ins.body = f'{hooks[a]} {ins.body}'

    # [audio]: the music on an instrument (spectrum.c, F7). notes: instruction -> one
    # [pitch Hz, length T-states, (legato)] of C expressions per voice; mute: the music's OUTs
    audio = cfg.get('audio', {})
    note_at = {int(k, 0): v for k, v in audio.get('notes', {}).items()}
    voice, calls = 0, {}
    for a in sorted(note_at):
        calls[a] = ''
        for n in note_at[a]:
            calls[a] += f'audio_note({voice}, (double)({n[0]}), (double)({n[1]}), {int(len(n) > 2 and bool(n[2]))}); '
            voice += 1
    if voice > 4:
        sys.exit('[audio] notes: at most 4 voices in all')
    # effects: instruction -> [effect, C condition, C parameter] drawn instead of the beeper's
    kinds = {'laser': 1, 'explosion': 2, 'big_explosion': 3, 'rumble': 4, 'kick': 5, 'snare': 6, 'tom': 7, 'hat': 8,
             'machine_kick': 9, 'machine_snare': 10}
    for k, (name, *rest) in audio.get('effects', {}).items():
        if name not in kinds:
            sys.exit(f'[audio] effects: unknown effect "{name}" ({", ".join(kinds)})')
        cond, param = (rest + ['1', '0'][len(rest):])[:2]
        calls[int(k, 0)] = calls.get(int(k, 0), '') + f'if ({cond}) audio_sfx({kinds[name]}, (double)({param})); '
    # pan: instruction -> C expression, -1 left .. 1 right: where the sounds started from there come from (the Stereo
    # option, spectrum.c audio_pan: the beeper's, and an effect drawn at the same place), before the effects there
    for k, expr in audio.get('pan', {}).items():
        calls[int(k, 0)] = f'audio_pan((double)({expr})); ' + calls.get(int(k, 0), '')
    # place: instruction -> [slot, C expression]: keeps a place in audio_place[slot] (0-7) for a pan later, for sounds
    # asked for now and played later (R-Type's: a request picks one of three channels, which the interrupt plays),
    # before the pans at the same place
    for k, (slot, expr) in audio.get('place', {}).items():
        calls[int(k, 0)] = f'audio_place[({slot}) & 7] = (double)({expr}); ' + calls.get(int(k, 0), '')
    # mute: those OUTs; mute_on / mute_off: every OUT in between (a routine other sounds share)
    region = {a: 'audio_muting = 1; ' for a in audio.get('mute_on', [])}
    region.update({a: 'audio_muting = 0; ' for a in audio.get('mute_off', [])})
    for a in set(audio.get('mute', [])) | set(calls) | set(region):
        if a not in found:
            sys.exit(f'[audio]: no translated instruction at ${a:04X}')
        for _, ins in found[a]:
            if a in audio.get('mute', []):
                ins.body = f'audio_mute = 1; {ins.body} audio_mute = 0;'
            if a in calls:
                ins.body = calls[a] + ins.body
            if a in region:
                ins.body = region[a] + ins.body

    if not code:   # no instruction list: the code found identifies the version
        cfg['found_crc'] = code_crc(mem, known_code, smc)
        if 'code_crc' in cfg and cfg['found_crc'] != cfg['code_crc']:
            sys.exit(f'{os.path.basename(tape)} is not the version of {cfg["title"]} this recipe was made for')

    put(out_dir, 'game.c', c_source(cfg, mem, found, vol, smc, texts, regs, state, init))
    rom = sum(1 for a in found if a < 0x4000)
    print(f'{len(found)} instructions translated ({len(found) - rom} game, {rom} ROM), '
          f'{len(vol)} self-modified operand bytes, {len(smc)} self-modified opcodes')
    return cfg


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    translate(*sys.argv[1:])


if __name__ == '__main__':
    main()
