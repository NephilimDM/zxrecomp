"""The launcher's long jobs in a process of their own: a game's build, the games folder's search, every game built
again (the Tk launcher's workers once, the same steps). In a thread they took Python's lock from the window for whole
stretches (frames of 60-260 ms while a game was built); here the window keeps its 60 frames a second. Their messages
go to the window through q (engine.Engine.msgs): (kind, game, data)."""
import contextlib
import os
import sys


def run(kind, args, q, root):
    sys.path[:0] = [os.path.join(root, 'third_party', 'python')] * (os.name == 'nt') + [root]   # (main.py's)
    import launcher as core
    {'build': build, 'scan': scan, 'rebuild': rebuild}[kind](core, q, *args)


def built(core, out_root, g):   # its exe is there (engine.Engine.exe's place)
    return os.path.exists(core.game_exe(out_root, g['title']))


def build(core, q, name, path, out_root):
    def log(s):
        q.put(('log', name, s))
    try:
        with contextlib.redirect_stdout(core.LogWriter(log)), contextlib.redirect_stderr(core.LogWriter(log)):
            core.build(name, path, out_root, log)
        q.put(('done', name, None))
    except Exception as e:   # shown as the game's state; the launcher stays usable
        q.put(('done', name, str(e)))


def scan(core, q, folder, todo, out_root, unpack, rejects):
    current = [None]   # the game being tried: tap2sna's progress lines go to it
    again = {g['name'] for g in todo if built(core, out_root, g)}   # built from a file no longer supported (Engine.refused)

    def say(kind, name, text):
        if kind == 'check':
            current[0] = name
        q.put((kind, name, text))
    writer = core.LogWriter(lambda s: current[0] and q.put(('log', current[0], s)))
    try:
        with contextlib.redirect_stdout(writer), contextlib.redirect_stderr(writer):
            n = core.scan(folder, todo, out_root, unpack, rejects, say,
                          lambda name: name not in again and built(core, out_root, next(g for g in todo if g['name'] == name)))
        note = (f'Found and built {n} game{"s" * (n != 1)}.' if n else
                "No new supported game in the folder (a copy of your own is found by the game's name in its file name).")
    except Exception as e:   # the folder could not be read
        note = f'The search stopped: {e}'
    q.put(('scan_end', None, (note, rejects)))


def rebuild(core, q, todo, titles, out_root):
    failed = []
    for name, path in todo:
        q.put(('rebuild_start', name, None))

        def log(s, name=name):
            q.put(('log', name, s))
        try:
            with contextlib.redirect_stdout(core.LogWriter(log)), contextlib.redirect_stderr(core.LogWriter(log)):
                core.build(name, path, out_root, log)
            q.put(('rebuilt', name, None))
        except Exception as e:
            failed.append(titles[name])
            q.put(('rebuilt', name, str(e)))
    n = len(todo) - len(failed)
    note = f'Built {n} game{"s" * (n != 1)} again.' + (f' Not built: {", ".join(failed)}.' if failed else '')
    q.put(('rebuild_end', None, note))
