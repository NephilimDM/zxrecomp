#!/usr/bin/env python3
"""Code the translator missed, found by replaying whole games: RZX input recordings (RZX Archive,
www.rzxarchive.co.uk), most of them played to the end, named in game.toml:

    [verify]
    rzx = ["<folder>/mikie.rzx"]
    rzx_ignore = [[0xC000, 0xC4D2]]   # [first, last]: run there by the recording, never by our build

    python -P rzx_check.py [<game>...] [--who <addr>]

Each recording is replayed with SkoolKit's rzxplay (third_party/python, no screen, full speed:
seconds for a long game), which logs every address it executes. Those our build has no translated
code for (build/<game>/game.c's dispatch; game.toml's redirect sources left out) are listed: each
is a "No translated code" waiting at that point of the game. Only addresses where the recording's
memory has our bytes count: another release, a 128K's own code or the disassembly's bug fixes
(fix = "bfix") differ there, and are only counted. A recording whose RZX names an external
snapshot gets the .z80 next to it. --who <addr>: the first frame that runs addr (by halving) and
the instructions that lead there (minutes on a long recording).

`rzx_other = [...]`: recordings of another release, its code moved (Bruce Lee's, Pyjamarama's).
Each address they run is carried over to ours: the offset of the nearest 12 bytes both have,
kept if the instruction is the same there (a 16-bit operand may differ: it moves with the code);
else the same 4 instructions (operands masked) once within 1K, else 6 once anywhere. What is
carried and not translated is listed; the rest (code the releases do differently) only counted.
A single instruction can be carried into data by chance: check each one found (Pyjamarama v2's
music player is another, its LD BC,nn matched data)."""
import contextlib
import glob
import io
import os
import re
import sys
import tempfile
import tomllib

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(ROOT, 'third_party', 'python'))
from skoolkit import rzxinfo, rzxplay  # noqa: E402
from skoolkit.snapshot import Snapshot  # noqa: E402


def quiet(f, args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        try:
            f(args)
        except SystemExit:
            pass
        except Exception as e:   # noqa: BLE001 (SkoolKit's errors: a bad file, an unsupported block)
            out.write(f'ERROR {e}')
    return out.getvalue()


def options(rzx):
    info = quiet(rzxinfo.main, [rzx])
    ext = glob.glob(os.path.join(os.path.dirname(rzx), '*.z80')) if 'External snapshot' in info else []
    return info, ['--no-screen', '--quiet', '--fps', '0', '--force'] + (['--snapshot', ext[0]] if ext else [])


def carry(ran, theirs, ours, have):
    """{their address: ours} for the addresses another release's recording ran (see the top)."""
    import bisect
    from skoolkit.disassembler import Disassembler
    from skoolkit.snaskool import DisassemblerConfig, Instruction
    cfg = DisassemblerConfig(True, False, 8, 65, 1, 0, Instruction, '', 0)
    d_theirs, d_ours = Disassembler(list(theirs), cfg), Disassembler(list(ours), cfg)
    anchors, off = {}, 0
    for a in range(0x4000, 0x10000 - 12):
        blk = theirs[a:a + 12]
        if len(set(blk)) < 4:
            continue
        for r in range(2048):
            hit = [d for d in ((off + r, off - r) if r else (off,)) if 0x4000 <= a + d <= 0x10000 - 12 and ours[a + d:a + d + 12] == blk]
            if hit:
                anchors[a] = off = hit[0]
                break
    keys = sorted(anchors)

    def near(a):
        i = bisect.bisect_right(keys, a)
        return [anchors[k] for k in sorted(keys[max(0, i - 1):i + 1], key=lambda k: abs(k - a))]

    def ins(d, a):
        return d.disassemble(a, a + 1, 'h')[0]

    def shape(d, a, n):   # n instructions, their 16-bit operands masked
        out = []
        for _ in range(n):
            i = ins(d, a)
            out.append(re.sub(r'\$[0-9A-F]{4}', 'nn', i.operation))
            a += len(i.bytes)
        return out

    carried = {}
    for a in ran:
        if a >= 0xFFF0 or not keys:
            continue
        for d in near(a):
            b = a + d
            if 0x4000 <= b < 0xFFF0:
                i1, i2 = ins(d_theirs, a), ins(d_ours, b)
                if i1.bytes == i2.bytes or (len(i1.bytes) == len(i2.bytes) >= 3 and i1.bytes[:-2] == i2.bytes[:-2]
                                            and shape(d_theirs, a, 1) == shape(d_ours, b, 1)):
                    carried[a] = b
                    break
        else:
            s, d0 = shape(d_theirs, a, 4), near(a)[0]
            hits = [a + d for d in range(d0 - 1024, d0 + 1024)
                    if 0x4000 <= a + d < 0xFFF0 and ours[a + d] == theirs[a] and shape(d_ours, a + d, 4) == s]
            if len(hits) != 1:
                s = shape(d_theirs, a, 6)
                hits = [b for b in range(0x4000, 0xFFF0) if ours[b] == theirs[a] and shape(d_ours, b, 6) == s]
            if len(hits) == 1 or (hits and all(h in have for h in hits)):   # several: the same code, all translated
                carried[a] = hits[0]
    return carried


def check(game, tmp):
    cfg = tomllib.load(open(os.path.join(ROOT, 'games', game, 'game.toml'), 'rb'))
    have = {int(x, 16) for x in re.findall(r'case 0x([0-9a-f]+):', open(os.path.join(ROOT, 'build', game, 'game.c')).read())}
    for k, r in cfg.get('redirect', {}).items():   # a copy run from its translated source
        have |= set(range(int(k, 0), int(k, 0) + r.get('size', 1)))
    for lo, hi in cfg.get('verify', {}).get('rzx_ignore', []):   # code our build never runs there (see game.toml)
        have |= set(range(lo, hi + 1))
    mem = open(os.path.join(ROOT, 'build', game, 'memory.bin'), 'rb').read()
    other = cfg.get('verify', {}).get('rzx_other', [])
    for rzx in cfg.get('verify', {}).get('rzx', []) + other:
        info, opts = options(rzx)
        mp, start = os.path.join(tmp, 'run.map'), os.path.join(tmp, 'start.z80')
        for f in (mp, start):
            if os.path.exists(f):
                os.remove(f)
        err = quiet(rzxplay.main, opts + ['--stop', '1', rzx, start]) + quiet(rzxplay.main, opts + ['--map', mp, rzx])
        name = f'{game}: {os.path.basename(rzx)}'
        if 'ERROR' in err or not os.path.exists(mp):
            print(f'{name}: {err.strip()[-200:]}')
            continue
        theirs = bytes(0x4000) + bytes(Snapshot.get(start).ram())   # $4000-$FFFF as the CPU sees it
        ran = sorted(a for a in {int(x[1:], 16) for x in open(mp).read().split()} if a >= 0x4000)
        if rzx in other:
            carried = carry(ran, theirs, mem, have)
            same = [a for a in ran if a in carried]
            miss = sorted({carried[a] for a in same} - have)
        else:
            same = [a for a in ran if theirs[a] == mem[a]]
            miss = [a for a in same if a not in have]
        runs = []
        for a in miss:
            if runs and a - runs[-1][1] <= 4:
                runs[-1][1] = a
            else:
                runs.append([a, a])
        machine = re.search(r'Machine: (.*)', info)
        frames = re.search(r'Number of frames: (\d+)', info)
        print(f'{name}: {machine.group(1) if machine else "?"}, {frames.group(1) if frames else "?"} frames, '
              f'{len(ran)} addresses run ({len(ran) - len(same)} '
              + ('not carried over to ours' if rzx in other else 'with other bytes than ours') + '): '
              + (f'{len(miss)} not translated' if miss else 'all translated'))
        if miss:
            print('   ' + ' '.join(f'${s:04X}' + (f'-${e:04X}' if e != s else '') for s, e in runs))


def who(game, target, tmp):
    cfg = tomllib.load(open(os.path.join(ROOT, 'games', game, 'game.toml'), 'rb'))
    for rzx in cfg.get('verify', {}).get('rzx', []):
        opts = options(rzx)[1]
        mp = os.path.join(tmp, 'who.map')

        def runs(frames):
            if os.path.exists(mp):
                os.remove(mp)   # rzxplay adds to a map file that exists
            quiet(rzxplay.main, opts + ['--stop', str(frames), '--map', mp, rzx])
            return os.path.exists(mp) and f'${target:04X}' in open(mp).read().split()

        lo, hi = 0, 1
        while not runs(hi):
            if hi > 1 << 20:
                break
            lo, hi = hi, hi * 2
        else:
            while hi - lo > 1:
                mid = (lo + hi) // 2
                lo, hi = (lo, mid) if runs(mid) else (mid, hi)
            print(f'{os.path.basename(rzx)}: ${target:04X} first runs in frame {hi}')
            cut, trace = os.path.join(tmp, 'cut.rzx'), os.path.join(tmp, 'trace.txt')
            if hi > 1:
                quiet(rzxplay.main, opts + ['--stop', str(hi - 1), rzx, cut])
            quiet(rzxplay.main, ['--no-screen', '--quiet', '--fps', '0', '--force', '--stop', '1', '--trace', trace,
                                 cut if hi > 1 else rzx])
            lines = open(trace).read().splitlines()
            i = next(i for i, line in enumerate(lines) if f' ${target:04X} ' in line)
            print('\n'.join(lines[max(0, i - 15):i + 2]))
            return
        print(f'{os.path.basename(rzx)}: ${target:04X} never runs')


if __name__ == '__main__':
    args = sys.argv[1:]
    target = None
    if '--who' in args:
        i = args.index('--who')
        target = int(args[i + 1].lstrip('$'), 16)
        del args[i:i + 2]
    games = args or sorted(g for g in os.listdir(os.path.join(ROOT, 'games'))
                           if os.path.isfile(os.path.join(ROOT, 'games', g, 'game.toml'))
                           and {'rzx', 'rzx_other'} & set(tomllib.load(open(os.path.join(ROOT, 'games', g, 'game.toml'), 'rb')).get('verify', {})))
    with tempfile.TemporaryDirectory() as tmp:
        for g in games:
            if target is None:
                check(g, tmp)
            else:
                who(g, target, tmp)
