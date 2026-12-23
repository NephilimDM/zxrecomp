#!/usr/bin/env python3
"""ZX Recomp launcher: turns a player's own tape of a supported game into a Windows exe (on Linux: an executable).

    python -P launcher.py                          the launcher's window (launcher_qml/main.py)
    python -P launcher.py <recipe> <tape> [<out>]  command line (e.g. jetpac Jetpac.tzx)
    python -P launcher.py --scan <folder> [<out>]  finds the supported games in a folder and
                                                   builds each from the best file (with <out>),
                                                   or lists what it would try (without)

For each game in recipes/ it loads the tape as a Spectrum would, translates the code to C
(recomp.py), compiles it with the bundled TinyCC into one exe, gives the exe the game's icon
and copies the shaders next to it: <out>/<Title>/<Title>.exe (default out: Games/ next to
the release exe, build/launcher/Games in the source tree). No byte of any game ships with
the launcher: everything comes from the tape or snapshot.

Works from the release folder (make_release.ps1) and from the source tree.
"""
import ctypes
import filecmp
import functools
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import tomllib
import xml.etree.ElementTree as ET
import zipfile

FROZEN = getattr(sys, 'frozen', False)
BASE = os.path.dirname(os.path.abspath(sys.executable if FROZEN else __file__))
DATA = getattr(sys, '_MEIPASS', BASE)   # the release exe's own files (recipes, runtime, TinyCC...)
sys.path.insert(0, BASE)   # recomp.py in the source tree (frozen: bundled)
import recomp  # noqa: E402

try:
    import zxrecipes   # the release's recipes (bundle_recipes.py): in its exe's Python archive, never unpacked to disk
except ImportError:   # the source tree's: recipes/
    zxrecipes = None
RECIPES = os.path.join(DATA, 'recipes')   # the release's only in name: zxrecipes holds their files (the user, 2026-12-06)


def recipe_read(path):
    """A file under RECIPES (in the release: zxrecipes', from memory), any other from the disk. recomp reads its recipe,
    code.txt and .zxbg through this too."""
    try:
        rel = os.path.relpath(path, RECIPES).replace('\\', '/')
    except ValueError:   # another drive
        rel = '..'
    if zxrecipes and not rel.startswith('..'):
        return zxrecipes.read(rel)
    with open(path, 'rb') as f:
        return f.read()


recomp.read_file = recipe_read


def recipe_files(name=''):
    """The games' folders under RECIPES (name ''), or the files of one."""
    if zxrecipes:
        return zxrecipes.listdir(name)
    path = os.path.join(RECIPES, name)
    return os.listdir(path) if os.path.isdir(path) else []


def find(*candidates):
    """First existing path among the files inside the release exe and the source tree's."""
    for c in candidates:
        for base in (DATA, BASE):
            p = os.path.join(base, c)
            if os.path.exists(p):
                return p
    raise FileNotFoundError(f'{candidates[0]} is missing from the launcher')


VERSION = '0.7.0'
WINDOWS = os.name == 'nt'
# a built game's file name ends in EXE; SDL 3 and librashader, one copy for all the games in the games folder (Linux:
# the games' executables and the launcher's own copies look for these names)
EXE = '.exe' if WINDOWS else ''
SDL_LIB = 'SDL3.dll' if WINDOWS else 'libSDL3.so.0'
RASHADER_LIB = 'librashader.dll' if WINDOWS else 'librashader.so'
TAPES = ('.tzx', '.tap') + recomp.SNAPSHOTS
# where built games and settings.json go: next to the release exe; in the source tree under
# build\launcher (a Games folder there would be games\ itself: Windows ignores the case); started by Recomp Launcher
# (recomplauncher.json): ZXRECOMP_DATA, its {data} folder
HOME = os.environ.get('ZXRECOMP_DATA') or (BASE if FROZEN else os.path.join(BASE, 'build', 'launcher'))
GAMES = os.path.join(HOME, 'Games')


def editions(name):
    """recipes/<name>: recipe.toml, then recipe-<edition>.toml for other releases of the game."""
    folder = os.path.join(RECIPES, name)
    extra = sorted(f for f in recipe_files(name) if f.startswith('recipe-') and f.endswith('.toml'))
    return [os.path.join(folder, f) for f in ['recipe.toml'] + extra]


def edition_name(cfg_file):
    return tomllib.loads(recipe_read(cfg_file).decode('utf-8')).get('edition', os.path.basename(cfg_file))


def recipes():
    """[{name, title, about, editions}] of the supported games, by title."""
    out = []
    for name in recipe_files():
        if 'recipe.toml' in recipe_files(name):
            cfg = tomllib.loads(recipe_read(os.path.join(RECIPES, name, 'recipe.toml')).decode('utf-8'))
            out.append({'name': name, 'title': cfg.get('title', name), 'about': cfg.get('about', {}),
                        'editions': [edition_name(e) for e in editions(name)],
                        'clash': 'clash' in cfg, 'audio': recomp.has_music(cfg.get('audio', {})),
                        'ay': 'bank' in cfg,   # the Music option's AY: the 128K's music ([bank], the Dizzy games)
                        'backgrounds': 'backgrounds' in cfg,
                        'lt': isinstance(cfg.get('pad', {}).get('lt'), dict),   # the controller's left trigger gives more commands
                        'stereo': recomp.stereo_of(cfg.get('audio', {})),
                        'cheats': [c['name'] for c in cfg.get('cheat', [])], 'walk': cfg.get('walk')})
    return sorted(out, key=lambda r: r['title'].lower())


def game_name(title):   # the title as a file name
    return ''.join(c for c in title if c not in '<>:"/\\|?*')


def game_exe(out_root, title):
    """<out_root>/<Title>.exe (Linux: <Title>): every game in the one games folder, with SDL 3, librashader and
    shaders, its own files next to it named after it (.zxbg, .ini, .hiscore; the user, 2026-12-04). An older launcher's
    <out_root>/<Title>/<Title>.exe until the game is built again (build moves its settings and record out of it)."""
    name = game_name(title)
    exe, old = os.path.join(out_root, name + EXE), os.path.join(out_root, name, name + EXE)
    return old if not os.path.exists(exe) and os.path.exists(old) else exe


def exe_stem(exe):   # the exe's path without .exe (Linux: itself; a title may hold a dot)
    return exe[:-len(EXE)] if EXE and exe.lower().endswith(EXE) else exe


def beside(exe, ext, old):
    """A file of the game's next to its exe, named after it (ext: '.ini'), or by its old name (old) when the exe is
    in an older launcher's folder of its own (<Title>/<Title>.exe)."""
    stem = exe_stem(exe)
    folder, name = os.path.split(stem)
    return os.path.join(folder, old) if os.path.basename(folder) == name else stem + ext


def move_old(out_root, name, stem):
    """An older launcher's <out_root>/<Title>/ once the game is built again in the games folder: its settings and
    record moved next to the new exe (stem + .ini, .hiscore), the rest a launcher put there removed, and the folder
    if nothing else is left in it (a file of the player's stays). A file a running game holds stays until next time."""
    old = os.path.join(out_root, name)
    if not os.path.isdir(old):
        return
    for file, ext in (('zxrecomp.ini', '.ini'), ('hiscore.bin', '.hiscore')):
        if os.path.exists(os.path.join(old, file)) and not os.path.exists(stem + ext):
            try:
                os.replace(os.path.join(old, file), stem + ext)
            except OSError:
                pass
    for file in (name + '.exe', 'backgrounds.zxbg', 'zxrecomp.ini', 'hiscore.bin', 'hiscore.tmp', 'walk.png',
                 'props.png', 'cheats.txt', 'SDL3.dll', 'librashader.dll'):
        try:
            os.remove(os.path.join(old, file))
        except OSError:
            pass
    shutil.rmtree(os.path.join(old, 'shaders'), ignore_errors=True)
    try:
        os.rmdir(old)
    except OSError:
        pass


RES_MAGIC = b'ZXRECOMP-RES1'   # Linux: the end of an executable that carries resources (set_icon)


def set_icon(exe, data, extra=None):
    """Writes an .ico (its bytes) into the exe as icon group 1 (the runtime's LoadIcon(1)), and extra {name: bytes}
    as RT_RCDATA (what the launcher reads of the game: its character, props and cheats, hidden in the exe). Linux has
    no resources: extra goes after the executable's end (the system loads only what its headers point at), then a
    JSON index of names and sizes, its size and RES_MAGIC; no icon (a Linux executable shows none: the game gives its
    window the sprite from game.c, game_icon)."""
    if not WINDOWS:
        names = list(extra or {})
        index = json.dumps([[n, len(extra[n])] for n in names]).encode('utf-8')
        with open(exe, 'ab') as f:
            f.write(b''.join(extra[n] for n in names) + index + struct.pack('<I', len(index)) + RES_MAGIC)
        return
    _, _, count = struct.unpack_from('<HHH', data) if data else (0, 0, 0)
    k32 = ctypes.WinDLL('kernel32', use_last_error=True)
    k32.BeginUpdateResourceW.restype = ctypes.c_void_p
    k32.BeginUpdateResourceW.argtypes = [ctypes.c_wchar_p, ctypes.c_int]
    k32.UpdateResourceW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ushort,
                                    ctypes.c_char_p, ctypes.c_uint]
    k32.EndUpdateResourceW.argtypes = [ctypes.c_void_p, ctypes.c_int]
    h = k32.BeginUpdateResourceW(exe, False)
    if not h:
        raise OSError(f'cannot open {exe} for resources ({ctypes.get_last_error()})')
    group = struct.pack('<HHH', 0, 1, count)
    for i in range(count):
        w, ht, colours, _, planes, bits, size, offset = struct.unpack_from('<BBBBHHII', data, 6 + 16 * i)
        k32.UpdateResourceW(h, 3, i + 1, 0, data[offset:offset + size], size)   # RT_ICON
        group += struct.pack('<BBBBHHIH', w, ht, colours, 0, planes, bits, size, i + 1)
    if count:
        k32.UpdateResourceW(h, 14, 1, 0, group, len(group))                      # RT_GROUP_ICON
    for name, blob in (extra or {}).items():                                    # RT_RCDATA, by name
        k32.UpdateResourceW(h, 10, ctypes.cast(ctypes.c_wchar_p(name), ctypes.c_void_p), 0, blob, len(blob))
    if not k32.EndUpdateResourceW(h, False):
        raise OSError(f'cannot write the icon into {exe} ({ctypes.get_last_error()})')


def read_resource(exe, name):
    """An RT_RCDATA resource of a game's exe (set_icon's extra), its bytes; None when the exe has none (an exe of an
    older launcher, or no exe)."""
    if not WINDOWS:   # set_icon's index at the end of the file
        try:
            with open(exe, 'rb') as f:
                f.seek(0, os.SEEK_END)
                end = f.tell()
                f.seek(max(0, end - len(RES_MAGIC) - 4))
                tail = f.read()
                if not tail.endswith(RES_MAGIC):
                    return None
                n = struct.unpack('<I', tail[:4])[0]
                f.seek(end - len(RES_MAGIC) - 4 - n)
                index = json.loads(f.read(n))
                at = end - len(RES_MAGIC) - 4 - n - sum(size for _, size in index)
                for res, size in index:
                    if res == name:
                        f.seek(at)
                        return f.read(size)
                    at += size
        except (OSError, ValueError, struct.error):
            pass
        return None
    k32 = ctypes.WinDLL('kernel32', use_last_error=True)
    k32.LoadLibraryExW.restype = k32.FindResourceW.restype = k32.LoadResource.restype = ctypes.c_void_p
    k32.LoadLibraryExW.argtypes = [ctypes.c_wchar_p, ctypes.c_void_p, ctypes.c_uint]
    k32.FindResourceW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_void_p]
    k32.SizeofResource.argtypes = k32.LoadResource.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    k32.LockResource.restype, k32.LockResource.argtypes = ctypes.c_void_p, [ctypes.c_void_p]
    k32.FreeLibrary.argtypes = [ctypes.c_void_p]
    h = k32.LoadLibraryExW(exe, None, 0x22) if os.path.exists(exe) else None   # as a data file and an image resource:
    if not h:                                                                   # no code run (a running game is fine)
        return None
    try:
        r = k32.FindResourceW(h, name, ctypes.c_void_p(10))
        return ctypes.string_at(k32.LockResource(k32.LoadResource(h, r)), k32.SizeofResource(h, r)) if r else None
    finally:
        k32.FreeLibrary(h)


NOT_SUPPORTED = 'is not a supported version of this game'   # recognise's error, told from the others by it


def recognise(name, tape, files):
    """Translates the tape into files (a dict: game.c and the rest, in memory) with the first edition of the game
    (recipe.toml, recipe-*.toml) that knows it, and returns that recipe; RuntimeError when none does."""
    failed = []
    for cfg_file in editions(name):
        files.clear()
        try:
            return recomp.translate(cfg_file, files, tape)
        except (SystemExit, RuntimeError) as e:   # recomp stops with sys.exit(message), the decoder raises
            # on bytes that are no code: either way this file is not the release the recipe knows
            failed.append(f'{edition_name(cfg_file)}: {e.code if isinstance(e, SystemExit) else e}')
    raise RuntimeError(f'{os.path.basename(tape)} {NOT_SUPPORTED}.\n\n'
                       'Supported releases, and why this file is not one of them:\n' + '\n'.join(failed))


def _code_digest(code, h):   # a function's code, deterministic (marshal's bytes are not: they depend on refcounts)
    h.update(code.co_code + repr(code.co_names).encode())
    for c in code.co_consts:
        if hasattr(c, 'co_code'):
            _code_digest(c, h)
        else:   # a frozenset's order changes from run to run (string hashes): sorted
            h.update(repr(sorted(c, key=repr) if isinstance(c, frozenset) else c).encode())


@functools.lru_cache(maxsize=1)
def _shared_stamp():
    """The runtime's sources (what TinyCC compiles with each game) and the translator's code (recomp.py), as a hash."""
    h = hashlib.sha1()
    rt = os.path.dirname(find('runtime/spectrum.c', 'spectrum.c'))
    for f in sorted(os.listdir(rt)):
        if f.endswith(('.c', '.h')):
            with open(os.path.join(rt, f), 'rb') as fh:
                h.update(f.encode() + fh.read())
    try:
        _code_digest(recomp.__spec__.loader.get_code('recomp'), h)
    except Exception:   # noqa: BLE001 (a loader without its code: each new version builds every game again)
        h.update(VERSION.encode())
    return h.hexdigest()


def build_stamp(name):
    """What a game's exe is made from, as a hash: its recipe (not its pictures: shortcut, a .zxbg changed alone is
    not seen; reading 150 MB of them at each start would be slow), the runtime's sources and the translator's code.
    The launcher keeps it with each game it builds; at its start a built game whose stamp differs (an update changed
    one of them; a game built before stamps: none) is built again from its file (the user, 2026-12-10)."""
    h = hashlib.sha1(_shared_stamp().encode())
    for f in sorted(recipe_files(name)):
        if f.endswith(('.toml', '.txt')) and f != 'known.txt':   # known.txt: which files are recognised, not the exe
            h.update(f.encode() + recipe_read(os.path.join(RECIPES, name, f)))
    return h.hexdigest()


def build(name, tape, out_root, log=print):
    """recipes/<name> + the player's tape -> <out_root>/<Title>.exe (Linux: <Title>; and <Title>.zxbg). Returns the exe. All in memory: the
    translation (game.c), the game's memory and the tape's snapshot are never written, only the exe and its files
    (the user, 2026-12-03: no game.c to be picked up, not even while it builds)."""
    files = {}
    log(f'Loading {os.path.basename(tape)} and translating the code...')
    cfg = recognise(name, tape, files)
    log(f'Recognised: {cfg.get("edition", "the release in recipe.toml")}')

    title = game_name(cfg.get('title', name))
    os.makedirs(out_root, exist_ok=True)
    exe = os.path.join(out_root, title + EXE)
    stem = exe_stem(exe)
    runtime = find('runtime/spectrum.c', 'spectrum.c')
    log('Compiling with TinyCC...')
    compile_exe(files['game.c'], [runtime, os.path.join(os.path.dirname(runtime), 'video.c')], exe)
    # inside the exe (the user: not as files next to it): the icon; what the launcher reads of the game: its character
    # and props in Big Picture, this release's cheats in --cheat N's order (an edition may have fewer)
    extra = {n: files[f] for n, f in (('WALK', 'walk.png'), ('PROPS', 'props.png')) if f in files}
    extra['CHEATS'] = ''.join(c['name'] + '\n' for c in cfg.get('cheat', [])).encode('utf-8')
    set_icon(exe, files.get('game.ico'), extra)
    if 'backgrounds.zxbg' in files:   # its pictures (QOI), next to the exe named after it: the game reads them
        with open(stem + '.zxbg', 'wb') as out:
            out.write(files['backgrounds.zxbg'])
    elif os.path.exists(stem + '.zxbg'):   # an earlier build's, this release has none
        os.remove(stem + '.zxbg')
    log('Copying SDL3 and the shaders...')
    # one copy for all the games, next to them in the games folder (the user: not 30 of them)
    for src, file in ((find(SDL_LIB, 'third_party/SDL3/' + SDL_LIB), SDL_LIB), (find('shaders'), 'shaders'),
                      (find(RASHADER_LIB, 'third_party/librashader/' + RASHADER_LIB), RASHADER_LIB)):
        share(src, os.path.join(out_root, file))
    move_old(out_root, title, stem)
    log(f'Done: {exe}')
    return exe


def share(src, dst):
    """src (a file or a folder of the launcher's) as dst in the games folder, for all the games: only what differs is
    written, and what the release has not is removed. A DLL a running game holds stays as it is until the next build
    (the same, unless the launcher was updated meanwhile)."""
    if os.path.isdir(src):
        os.makedirs(dst, exist_ok=True)
        names = set(os.listdir(src))
        for n in set(os.listdir(dst)) - names:   # an older release's
            old = os.path.join(dst, n)
            shutil.rmtree(old, ignore_errors=True) if os.path.isdir(old) else os.remove(old)
        for n in names:
            share(os.path.join(src, n), os.path.join(dst, n))
    elif not (os.path.isfile(dst) and filecmp.cmp(src, dst, shallow=False)):
        try:
            shutil.copy2(src, dst)
        except PermissionError:
            pass


def clean_work(out_root):
    """The .work folder older launchers left in the games folder (their game.c, the game's memory, tape snapshots)."""
    shutil.rmtree(os.path.join(out_root, '.work'), ignore_errors=True)


TCC_LOCK = threading.Lock()   # libtcc keeps state of its own: one compilation at a time


def compile_exe(source, sources, exe):
    """game.c from memory plus the runtime's files -> exe, with TinyCC as a library (libtcc.dll, libtcc.so: tcc would
    need game.c as a file). Windows: its import libraries for this PC's system DLLs, made once in the temporary folder
    (they hold nothing of a game)."""
    rt_dir = os.path.dirname(sources[0])
    if WINDOWS:
        tcc = find('tcc/tcc.exe', 'third_party/tcc/tcc.exe')
        tcc_dir = os.path.dirname(tcc)
        lib = os.path.join(tempfile.gettempdir(), 'zxrecomp-tcc-lib')
        os.makedirs(lib, exist_ok=True)
        flags = subprocess.CREATE_NO_WINDOW if FROZEN else 0
        for dll in ('opengl32', 'user32'):   # (SDL3.dll: the game loads it itself)
            if not os.path.exists(os.path.join(lib, dll + '.def')):
                run([tcc, '-impdef', os.path.join(os.environ['SystemRoot'], 'System32', dll + '.dll'),
                     '-o', os.path.join(lib, dll + '.def')], flags)
        # libtcc takes the ANSI code page's paths
        libtcc, libs, code_page = 'libtcc.dll', (b'opengl32', b'user32', b'gdi32'), 'mbcs'
    else:   # Linux: TinyCC's files with the C library's headers and start files (third_party/tcc-linux/README.txt),
        # linked to the system's own libc.so.6 and libGL.so.1: no -dev package needed
        tcc_dir, lib =os.path.dirname(find('tcc/libtcc.so', 'third_party/tcc-linux/libtcc.so')), None
        libtcc, libs, code_page = 'libtcc.so', (b'GL', b'dl', b'm'), 'utf-8'
    c = ctypes.c_char_p
    enc = lambda s: s.encode(code_page)   # noqa: E731
    with TCC_LOCK:
        t = ctypes.CDLL(os.path.join(tcc_dir, libtcc))
        t.tcc_new.restype = ctypes.c_void_p
        state = ctypes.c_void_p(t.tcc_new())
        errors = []
        on_error = ctypes.CFUNCTYPE(None, ctypes.c_void_p, c)(
            lambda _, msg: errors.append(msg.decode(code_page, 'replace')))
        try:
            t.tcc_set_error_func(state, None, on_error)
            t.tcc_set_lib_path(state, c(enc(tcc_dir)))
            if lib:
                t.tcc_add_library_path(state, c(enc(lib)))   # before TinyCC's own (set with the output type): this
            t.tcc_set_output_type(state, 2)   # PC's user32 (TinyCC's lacks SetProcessDPIAware); EXE, before compiling
            if WINDOWS:
                t.tcc_set_options(state, c(b'-Wl,-subsystem=windows'))
            t.tcc_add_include_path(state, c(enc(rt_dir)))
            t.tcc_add_include_path(state, c(enc(os.path.join(rt_dir, 'third_party', 'SDL3', 'include'))))
            ok = t.tcc_compile_string(state, c(source.encode('utf-8'))) == 0
            ok = ok and all(t.tcc_add_file(state, c(enc(f))) == 0 for f in sources)
            t.tcc_set_options(state, c(b'-xn'))   # tcc_add_file left the type at C: libtcc1.a would be read as C
            ok = ok and all(t.tcc_add_library(state, c(n)) == 0 for n in libs)
            ok = ok and t.tcc_output_file(state, c(enc(exe))) == 0
        finally:
            t.tcc_delete(state)
    if not ok:
        raise RuntimeError('TinyCC failed:\n' + '\n'.join(errors))


# a QOI file's pixels, from RGBA (n of them), as Pillow writes them; the length. Nothing of the C library in it
QOI_C = b"""
int qoi(const unsigned char *p, int n, unsigned char *out) {
    unsigned char seen[256], r = 0, g = 0, b = 0, a = 255, *o = out, *s;
    int i, run = 0;
    for (i = 0; i < 256; i++) seen[i] = 0;
    for (i = 0; i < n; i++, p += 4) {
        if (p[0] == r && p[1] == g && p[2] == b && p[3] == a) {
            if (++run == 62) { *o++ = 0xC0 | 61; run = 0; }
            continue;
        }
        if (run) { *o++ = 0xC0 | (run - 1); run = 0; }
        s = seen + 4 * ((p[0] * 3 + p[1] * 5 + p[2] * 7 + p[3] * 11) & 63);
        if (s[0] == p[0] && s[1] == p[1] && s[2] == p[2] && s[3] == p[3]) *o++ = (s - seen) / 4;
        else {
            s[0] = p[0]; s[1] = p[1]; s[2] = p[2]; s[3] = p[3];
            if (p[3] != a) { *o++ = 0xFF; *o++ = p[0]; *o++ = p[1]; *o++ = p[2]; *o++ = p[3]; }
            else {
                signed char x = p[0] - r, y = p[1] - g, z = p[2] - b, u = x - y, v = z - y;
                if (x > -3 && x < 2 && y > -3 && y < 2 && z > -3 && z < 2) *o++ = 0x40 | (x + 2) << 4 | (y + 2) << 2 | (z + 2);
                else if (u > -9 && u < 8 && y > -33 && y < 32 && v > -9 && v < 8) { *o++ = 0x80 | (y + 32); *o++ = (u + 8) << 4 | (v + 8); }
                else { *o++ = 0xFE; *o++ = p[0]; *o++ = p[1]; *o++ = p[2]; }
            }
        }
        r = p[0]; g = p[1]; b = p[2]; a = p[3];
    }
    if (run) *o++ = 0xC0 | (run - 1);
    return o - out;
}
"""
_qoi = []   # its function once compiled, with what must stay in memory (None: it could not be)


def compile_qoi():
    """QOI_C compiled into this process's memory by libtcc: its function, libtcc's state and the memory."""
    t = ctypes.CDLL(find('tcc/libtcc.dll', 'third_party/tcc/libtcc.dll') if WINDOWS else
                    find('tcc/libtcc.so', 'third_party/tcc-linux/libtcc.so'))
    t.tcc_new.restype = t.tcc_get_symbol.restype = ctypes.c_void_p
    state, mem = ctypes.c_void_p(t.tcc_new()), None
    t.tcc_set_options(state, b'-nostdlib')
    t.tcc_set_output_type(state, 1)   # memory
    if t.tcc_compile_string(state, QOI_C):
        raise RuntimeError('TinyCC failed')
    at = ctypes.c_void_p(1)   # TCC_RELOCATE_AUTO
    if not WINDOWS:   # libtcc's own would be the heap made executable, which SELinux (Fedora) forbids, and libtcc then exits
        import mmap
        mem = mmap.mmap(-1, t.tcc_relocate(state, None), mmap.MAP_PRIVATE | mmap.MAP_ANONYMOUS,
                        mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        at = ctypes.c_void_p(ctypes.addressof(ctypes.c_char.from_buffer(mem)))
    if t.tcc_relocate(state, at) < 0:
        raise RuntimeError('TinyCC failed')
    call = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_void_p)
    return call(t.tcc_get_symbol(state, b'qoi')), state, mem


def qoi_image(im, slow=recomp.qoi_image):
    """recomp.qoi_image in C, thirty times faster (494 pictures in the 45 games): the same file, byte for byte."""
    with TCC_LOCK:
        if not _qoi:
            try:
                _qoi.append(compile_qoi())
            except Exception:   # no libtcc, no executable memory: Pillow's, slow but the same
                _qoi.append(None)
    if not _qoi[0]:
        return slow(im)
    n = im.width * im.height
    out = ctypes.create_string_buffer(5 * n)
    size = _qoi[0][0](im.convert('RGBA').tobytes(), n, out)
    head = struct.pack('>4sIIBB', b'qoif', im.width, im.height, len(im.getbands()), 1)
    return head + ctypes.string_at(out, size) + b'\0' * 7 + b'\1'


recomp.qoi_image = qoi_image


def run(cmd, flags):
    res = subprocess.run(cmd, capture_output=True, text=True, creationflags=flags)
    if res.returncode:
        raise RuntimeError(f'{os.path.basename(cmd[0])} failed:\n{res.stdout}{res.stderr}')


# ---- the player's games folder: files picked by their content or names, each checked by building from it ----
EXT_ORDER = ('.tzx', '.tap', '.z80', '.szx', '.sna')   # the original tape first


def norm(s):
    return ''.join(c for c in s.lower().replace('&', 'and') if c.isalnum())


def base_title(fname):
    """The title in a file name: what comes before its first ( or [ (TOSEC's 'Title (year)(publisher)')."""
    return re.split(r'[([]', os.path.splitext(os.path.basename(fname))[0])[0]


def titles(game):
    """The names a file of the game may start with: its title and its releases' (with their [aka ...]: Batocera's
    'International Karate+ (Europe).tzx' is IK+), also as 'Trap Door, The' for 'The Trap Door' (as TOSEC names them)."""
    out = set()
    akas = [a for e in game['editions'] for a in re.findall(r'\[aka ([^]]+)\]', e)]
    for t in [game['title']] + [base_title(e) for e in game['editions']] + akas:
        t = t.strip()
        out.add(norm(t))
        if t.lower().startswith('the '):
            out.add(norm(t[4:] + 'the'))
    return out


def rank(game, fname):
    """How well a file name fits the game, lower is better; None when it does not."""
    name = os.path.basename(fname)
    names = titles(game)
    if name.lower() in (e.lower() for e in game['editions']):
        r = 0
    elif norm(base_title(name)) in names:
        r = 2 if re.search(r'\[(?!aka |re-release)[^]]*\]', name) else 1   # [a], [h ...], [t ...]: altered dumps after
    elif any(norm(a) in names for a in re.findall(r'\[aka ([^]]+)\]', name)):
        r = 3
    elif any(len(n) > 3 and n in norm(os.path.splitext(name)[0]) for n in names):   # 'my copy of Jetpac.tap' (not
        r = 4                                                                        # IK+'s 'ik' in 'Majik')
    else:
        return None
    return r + (10 if re.search(r'\[b\d*\]', name) else 0)   # a bad dump last


def known_files():
    """{size: {sha1: {game names}}}: the files known to be a supported release (recipes/<name>/known.txt,
    made by known_files.py: `<size> <sha1>` a line), found whatever their names. One file may hold two games
    (Daley Thompson's Decathlon: both days on one tape)."""
    out = {}
    for name in recipe_files():
        if 'known.txt' in recipe_files(name):
            for line in recipe_read(os.path.join(RECIPES, name, 'known.txt')).decode('utf-8').splitlines():
                if line.strip():
                    size, sha = line.split()[:2]
                    out.setdefault(int(size), {}).setdefault(sha, set()).add(name)
    return out


def files_in(folder):
    """(path, name, size) of every file in folder and its subfolders."""
    try:
        entries = list(os.scandir(folder))
    except OSError:
        return
    for e in entries:
        if e.is_dir(follow_symlinks=False):
            yield from files_in(e.path)
        elif e.is_file():
            yield e.path, e.name, e.stat().st_size   # on Windows the size comes with the listing: no file is opened


def candidates(folder, games):
    """{game name: [(path, entry in a zip or None), ...]} best first, from the files in folder and
    its subfolders: those known by their content (a size in known.txt, then the SHA-1), then those
    named like a supported game (a zip by its own name or its files')."""
    known = known_files()
    best = {}   # (game name, path, entry) -> its sort key, the best way it was found

    def add(path, entry, name, size, read):
        ext = EXT_ORDER.index(os.path.splitext(name)[1].lower())
        by_content = known[size].get(hashlib.sha1(read()).hexdigest(), ()) if size in known else ()
        for g in games:
            r = -1 if g['name'] in by_content else rank(g, name)
            if r is not None:
                k = (g['name'], path, entry)
                best[k] = min(best.get(k, (99,)), (r, ext, len(name)))

    def read_file(path):
        with open(path, 'rb') as f:
            return f.read()

    for path, f, size in files_in(folder):
        ext = os.path.splitext(f)[1].lower()
        if ext in EXT_ORDER:
            add(path, None, f, size, lambda: read_file(path))
        elif ext == '.zip' and any(rank(g, f) is not None for g in games):   # only zips named like a game are opened
            try:
                with zipfile.ZipFile(path) as z:
                    for info in z.infolist():
                        e = info.filename
                        if os.path.splitext(e)[1].lower() in EXT_ORDER:
                            add(path, e, os.path.basename(e) if any(rank(g, e) is not None for g in games)
                                else f[:-4] + os.path.splitext(e)[1], info.file_size, lambda: z.read(info))
            except (OSError, zipfile.BadZipFile):
                pass
    found = {g['name']: [] for g in games}
    for (name, path, entry), key in sorted(best.items(), key=lambda kv: kv[1]):
        found[name].append((path, entry))
    return found


def file_label(path, entry):
    return f'{os.path.basename(path)} > {os.path.basename(entry)}' if entry else os.path.basename(path)


def scan(folder, games, out_root, unpack, rejects, say, skip=lambda name: False):
    """Builds each of games (recipes() entries) from the best file of it in folder. A file in a
    zip is first unpacked into unpack. rejects {game name: {file: stamp}}: files already known
    not to be a release of that game, skipped while unchanged (read and updated). say(kind, name,
    text): 'check' (a file is tried), 'log' (build progress), 'found' (the file built and the one
    it came from, the zip for a file in one: (path, path)),
    'error' (a build that failed for another reason: the game is left), 'checked' (the game is
    done with, found or not). skip(name): the game has been built meanwhile (the window's own
    Choose...). Returns how many were built."""
    built = 0
    files = candidates(folder, games)
    for g in games:
        name, known = g['name'], rejects.setdefault(g['name'], {})
        for path, entry in files[name] if not skip(name) else ():
            key = path + ('|' + entry if entry else '')
            try:
                st = os.stat(path)
            except OSError:
                continue
            stamp = f'{st.st_size}:{int(st.st_mtime)}:' + '|'.join(g['editions'])   # a new launcher may know more releases
            if known.get(key) == stamp:
                continue
            say('check', name, file_label(path, entry))
            tape = path
            if entry:
                tape = os.path.join(unpack, os.path.splitext(os.path.basename(path))[0], os.path.basename(entry))
                os.makedirs(os.path.dirname(tape), exist_ok=True)
                with zipfile.ZipFile(path) as z, open(tape, 'wb') as f:
                    f.write(z.read(entry))
            try:
                build(name, tape, out_root, lambda s: say('log', name, s))
            except Exception as e:
                if entry:
                    os.remove(tape)
                if NOT_SUPPORTED not in str(e):
                    say('error', name, str(e))
                    break
                known[key] = stamp
                continue
            say('found', name, (tape, path))
            built += 1
            break
        say('checked', name, None)
    return built


# ---- a gamelist.xml (EmulationStation's, as Batocera and RetroBat keep beside the games): pictures, video, facts ----
# in the places of the recipes' screens: the game being played, then its title (a loading screen) or box
GAMELIST_PICTURES = (('image',), ('titleshot', 'thumbnail', 'boxart'))


@functools.lru_cache(maxsize=8)
def read_gamelist(xml, mtime):
    """{normcase(absolute path of a game's file): its <game> entry as {tag: text}} of one gamelist.xml,
    the pictures and video as absolute paths (theirs and the games' are relative to the xml's folder).
    mtime: read again when the file changes."""
    base = os.path.dirname(xml)

    def resolve(p):
        return os.path.normpath(os.path.join(base, os.path.expanduser(p)))

    out = {}
    try:
        root = ET.parse(xml).getroot()
    except (OSError, ET.ParseError):   # damaged or being written: as if there were none
        return out
    for game in root.iter('game'):
        info = {e.tag: e.text.strip() for e in game if e.text and e.text.strip()}
        if 'path' in info:
            for k in sum(GAMELIST_PICTURES, ('video', 'fanart')):
                if k in info:
                    info[k] = resolve(info[k])
            out[os.path.normcase(resolve(info['path']))] = info
    return out


def gamelist(path):
    """The entry of the game's file (a tape, or the zip it came from) in the first gamelist.xml in its
    folder or one above that lists it, {} when none does. Its 'pictures': [a screen of the game,
    its title or box], each the first there in PNG, GIF or JPEG, or None; its 'video' and 'fanart' (the QML
    launcher's backdrop) only when they are there."""
    folder = os.path.dirname(os.path.abspath(path))
    target = os.path.normcase(os.path.abspath(path))
    while True:
        xml = os.path.join(folder, 'gamelist.xml')
        info = read_gamelist(xml, os.path.getmtime(xml)).get(target) if os.path.isfile(xml) else None
        if info:
            break
        if os.path.dirname(folder) == folder:
            return {}
        folder = os.path.dirname(folder)
    info = dict(info)
    info['pictures'] = [next((info[k] for k in keys if k in info and info[k].lower().endswith(('.png', '.gif', '.jpg', '.jpeg'))
                              and os.path.isfile(info[k])), None) for keys in GAMELIST_PICTURES]
    if 'video' in info and not os.path.isfile(info['video']):
        del info['video']
    if 'fanart' in info and not (info['fanart'].lower().endswith(('.png', '.gif', '.jpg', '.jpeg'))
                                 and os.path.isfile(info['fanart'])):
        del info['fanart']
    return info


def gamelist_by_name(folder, game):
    """The game's entry in the gamelist.xml at the top of the games folder, picked by file name as the folder's
    search picks files (rank, then the shortest name): its pictures and video for a game built from a file kept
    elsewhere (a TOSEC tape). {} when there is none."""
    xml = os.path.join(folder, 'gamelist.xml')
    if not os.path.isfile(xml):
        return {}
    fits = [(r, len(os.path.basename(p)), p) for p in read_gamelist(xml, os.path.getmtime(xml))
            if (r := rank(game, os.path.basename(p))) is not None]
    return gamelist(min(fits)[2]) if fits else {}


class LogWriter:
    """stdout/stderr replacement: recomp and tap2sna print their progress."""
    def __init__(self, put):
        self.put = put

    def write(self, s):
        s = re.sub(r'[\x00-\x09\x0b-\x1f\x7f]', '', s)   # control characters (the progress' backspaces) out
        if s.strip():
            self.put(s.rstrip())

    def flush(self):
        pass


def window():
    """The launcher's window: the Qt Quick one (launcher_qml/main.py; the Tk launcher is gone, the user 2026-12-04)."""
    sys.path.insert(0, os.path.join(BASE, 'launcher_qml'))
    import main as qml   # PySide6: only for the window, not the command line
    qml.main()


def main():
    if sys.stdout is None:   # the release exe has no console: tap2sna still writes progress
        sys.stdout = sys.stderr = open(os.devnull, 'w')
    if len(sys.argv) == 1:
        window()
    elif len(sys.argv) == 3 and sys.argv[1] == '--scan':   # what a games folder holds, best file first
        for name, files in candidates(sys.argv[2], recipes()).items():
            print(f'{name}: {len(files)} files' + ''.join(f'\n    {file_label(p, e)}' for p, e in files[:4]))
    elif len(sys.argv) == 4 and sys.argv[1] == '--scan':
        def say(kind, name, text):
            if kind not in ('log', 'checked'):
                print(f'{name}: {kind} {text[0] if kind == "found" else text}')
        print(scan(sys.argv[2], recipes(), sys.argv[3], os.path.join(sys.argv[3], 'From zips'), {}, say), 'built')
    elif len(sys.argv) in (3, 4):
        build(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) == 4 else GAMES)
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
