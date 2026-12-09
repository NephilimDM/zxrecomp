"""bundle_recipes.py: the release's recipes as a Python package, zxrecipes, so that they ride in the exe's Python
archive, which PyInstaller reads straight from the exe: unlike its other files, never unpacked to disk, not even to
its temporary folder (the user, 2026-12-06: "i file nella cartella delle ricette" in memory). make_release.ps1 and
make_release.sh run it on their recipes copy; launcher.py reads through zxrecipes when it is there.

    python -P bundle_recipes.py RECIPES OUT        -> OUT/zxrecipes/ (__init__.py, a module for each .zxbg)

zxrecipes.listdir('') the games, listdir(name) a game's files, read('<name>/<file>') its bytes. The small files are in
__init__.py; each .zxbg (a game's pictures, up to 4 MB) in a module of its own, read only when that game is built."""
import base64
import os
import sys

INIT = '''"""The release's recipes (bundle_recipes.py made this): inside the exe's Python archive, never on disk."""
import base64
import importlib

_FILES = {files}
_BIG = {big}


def listdir(name=''):
    return sorted({{k.split('/')[0] for k in _FILES}} if not name else
                  [k.split('/', 1)[1] for k in _FILES if k.split('/')[0] == name])


def read(rel):
    if rel not in _FILES:
        raise FileNotFoundError(rel)
    data = _FILES[rel] if rel not in _BIG else importlib.import_module('zxrecipes.' + _BIG[rel]).DATA
    return base64.b64decode(data)
'''


def main(src, out):
    pkg = os.path.join(out, 'zxrecipes')
    os.makedirs(pkg, exist_ok=True)
    files, big = {}, {}
    for name in sorted(os.listdir(src)):
        folder = os.path.join(src, name)
        for f in sorted(os.listdir(folder)) if os.path.isdir(folder) else []:
            with open(os.path.join(folder, f), 'rb') as fh:
                data = base64.b64encode(fh.read()).decode('ascii')
            rel = f'{name}/{f}'
            if f.endswith('.zxbg'):
                mod = f'bg{len(big)}'
                with open(os.path.join(pkg, mod + '.py'), 'w', encoding='ascii') as m:
                    m.write(f'DATA = {data!r}\n')
                big[rel] = mod
                files[rel] = ''
            else:
                files[rel] = data
    with open(os.path.join(pkg, '__init__.py'), 'w', encoding='ascii') as f:
        f.write(INIT.format(files=repr(files), big=repr(big)))
    # self-check: every file read back through the package as it was
    sys.path.insert(0, out)
    import zxrecipes
    for rel in files:
        with open(os.path.join(src, *rel.split('/')), 'rb') as fh:
            assert zxrecipes.read(rel) == fh.read(), rel
    assert zxrecipes.listdir() == sorted(d for d in os.listdir(src) if os.path.isdir(os.path.join(src, d)))
    print(f'bundle_recipes: {len(zxrecipes.listdir())} games, {len(files)} files ({len(big)} .zxbg modules), '
          f'read back the same')


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
