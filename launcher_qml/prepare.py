"""Recomp Launcher's setup step (recomplauncher.json, "prepare"): ZX Recomp.exe --prepare <folder>, with no window.

The folder becomes the games folder (settings.json), and the supported games not built yet are looked for in it and
built, as the window's search does (launcher.scan). Its progress is printed as Recomp Launcher reads it:
"progress <0-1> <text>" lines; "progress 1 Already built" when every game is built; "wrong-input game <reason>" and an
exit code other than 0 when the folder is not there or has none of the games. ZXRECOMP_DATA (Recomp Launcher's {data})
holds the settings and the games, for this step and for the window it starts afterwards (launcher.HOME)."""
import contextlib
import os
import sys


def output():
    """stdout, also in the release exe, which has no console (sys.stdout None): the handle Recomp Launcher passes it,
    else nowhere."""
    if sys.stdout is not None:
        return sys.stdout
    try:
        import ctypes
        import msvcrt
        handle = ctypes.windll.kernel32.GetStdHandle(-11)   # STD_OUTPUT_HANDLE
        if handle and handle != ctypes.c_void_p(-1).value:
            return open(msvcrt.open_osfhandle(handle, os.O_WRONLY), 'w', encoding='utf-8', buffering=1)
    except (OSError, ValueError, ImportError, AttributeError):   # (Linux: no msvcrt, no windll)
        pass
    return open(os.devnull, 'w', encoding='utf-8')


def run(folder):
    out = output()

    def progress(fraction, text):
        print(f'progress {max(0.0, min(1.0, fraction)):.3f} {text}', file=out, flush=True)

    def wrong(reason):   # Recomp Launcher opens the folder's row again with the reason
        print(f'wrong-input game {reason}', file=out, flush=True)
        return 2

    import launcher as core
    from engine import Engine
    progress(0, 'Looking at the games already built')
    e = Engine()
    folder = os.path.normpath(folder)
    if not os.path.isdir(folder):
        return wrong('That folder is not there (an unplugged drive?).')
    e.settings['folder'] = folder   # the window searches it again at each start (files added since)
    e.save_settings()
    todo = [g for g in e.games if not e.ready(g)]
    before = len(e.games) - len(todo)
    if not todo:
        progress(1, 'Already built')
        return 0
    titles = {g['name']: g['title'] for g in e.games}
    total, checked = len(todo), [0]

    def say(kind, name, text):   # launcher.scan's messages, as the window's search takes them (backend.take_messages)
        if kind == 'check':
            progress(checked[0] / total, f'{titles[name]}: trying {text}')
        elif kind == 'found':
            e.gs(name)['file'], e.gs(name)['source'] = map(os.path.normpath, text)
            e.gs(name).pop('error', None)
            e.save_settings()
            progress(checked[0] / total, f'{titles[name]}: built')
        elif kind == 'error':   # a build that failed for another reason: shown with the game in the window
            e.gs(name)['error'] = text
            e.save_settings()
            print(f'{titles[name]}: {text.splitlines()[0] if text else "not built"}', file=out, flush=True)
        elif kind == 'checked':
            checked[0] += 1
            progress(checked[0] / total, f'{checked[0]} of {total} games looked for')
    rejects = e.settings.setdefault('rejects', {})
    unpack = os.path.join(os.path.dirname(e.settings_file), 'From zip files')
    quiet = core.LogWriter(lambda s: None)   # tap2sna's own progress: not Recomp Launcher's lines
    try:
        with contextlib.redirect_stdout(quiet), contextlib.redirect_stderr(quiet):
            n = core.scan(folder, todo, e.out_root, unpack, rejects, say)
    except OSError as err:   # the folder could not be read
        return wrong(f'That folder could not be read: {err}')
    e.save_settings()
    if not n and not before:
        return wrong("None of the supported games is in that folder (a copy of your own is found by the game's name "
                     "in its file name).")
    progress(1, (f'Built {n} game{"s" * (n != 1)}' if n else 'No new game') + (f', {before} built before' if before else ''))
    return 0
