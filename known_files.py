"""The files known to be supported releases: recipes/<name>/known.txt, which the launcher's games
folder search reads (launcher.py candidates) to find them whatever the player named them.

    python -P known_files.py [--game <name>] [<folder>...]   (default: the TOSEC sets next to this project's folder)

Every file in the folders named like a supported game (launcher.py candidates: zips named so
included) is checked as the launcher checks a file (recognise: translated by the first edition of
the game that knows it), each content once, in parallel. Each one recognised is a line of the
game's known.txt: `<size> <sha1>`, no file names (they would tell which dumps). Run it again after a
recipe changes: the lists are written anew (with --game only that game's, the others left as they are).
"""
import concurrent.futures as cf
import contextlib
import glob
import hashlib
import os
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ROOT)
import launcher  # noqa: E402

DEFAULT = glob.glob(os.path.join(os.path.dirname(ROOT), 'Sinclair ZX Spectrum [[]TOSEC[]]*'))


def content(path, entry):
    if entry:
        with zipfile.ZipFile(path) as z:
            return z.read(entry)
    with open(path, 'rb') as f:
        return f.read()


def check(job):
    """(game name, sha1, recognised or not, the unexpected error's type or None) for one content, written to a file
    of the right name."""
    name, sha, fname, data, tmp = job
    work = os.path.join(tmp, f'w{os.getpid()}')
    tape = os.path.join(work, 'in', sha[:12] + os.path.splitext(fname)[1].lower())
    os.makedirs(os.path.dirname(tape), exist_ok=True)
    with open(tape, 'wb') as f:
        f.write(data)
    try:
        with open(os.devnull, 'w') as null, contextlib.redirect_stdout(null), contextlib.redirect_stderr(null):
            launcher.recognise(name, tape, {})   # the translation in memory, as the launcher makes it
        return name, sha, True, None
    except RuntimeError:   # not a release the recipe knows
        return name, sha, False, None
    except BaseException as e:   # no tape at all, or one SkoolKit cannot play; counted, so that a broken check shows
        return name, sha, False, type(e).__name__
    finally:
        os.remove(tape)


def main():
    args = sys.argv[1:]
    only = args.pop(args.index('--game') + 1) if '--game' in args else None
    if only:
        args.remove('--game')
    folders = args or DEFAULT
    games = [g for g in launcher.recipes() if only is None or g['name'] == only]
    if not games:
        sys.exit(f'no recipe named {only}')
    jobs, files = {}, {}   # (game, sha1) -> (size, a file name); (game, sha1) -> every name seen
    for folder in folders:
        for name, found in launcher.candidates(folder, games).items():
            for path, entry in found:
                data = content(path, entry)
                sha = hashlib.sha1(data).hexdigest()
                fname = os.path.basename(entry or path)
                files.setdefault((name, sha), set()).add(fname)
                jobs.setdefault((name, sha), (len(data), fname, data))
    print(f'{len(jobs)} contents to check, from {sum(len(v) for v in files.values())} files')
    ok, errors = {}, {}
    with tempfile.TemporaryDirectory() as tmp, cf.ProcessPoolExecutor(max(1, (os.cpu_count() or 2) - 2)) as pool:
        work = [(n, s, fname, data, tmp) for (n, s), (_, fname, data) in jobs.items()]
        for i, (name, sha, good, err) in enumerate(pool.map(check, work, chunksize=4)):
            if good:
                ok.setdefault(name, []).append(sha)
            if err:
                errors[err] = errors.get(err, 0) + 1
            if i % 50 == 0:
                print(f'  {i}/{len(work)}', flush=True)
    if errors:
        print('not recognised through an error: ' + ', '.join(f'{n} {k}' for k, n in sorted(errors.items())))
    if not ok:   # (2026-12-10: a stale call made every check fail, and every list was written empty)
        sys.exit('no file recognised at all: the check is broken; the known.txt files are left as they were')
    for g in games:
        lines = sorted(f'{jobs[g["name"], s][0]} {s}' for s in ok.get(g['name'], []))
        with open(os.path.join(ROOT, 'recipes', g['name'], 'known.txt'), 'w', encoding='utf-8', newline='\n') as f:
            f.write(''.join(line + '\n' for line in lines))
        print(f'{g["name"]}: {len(lines)} known')


if __name__ == '__main__':
    main()
