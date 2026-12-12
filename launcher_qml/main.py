"""ZX Recomp's launcher in Qt Quick, the release's (make_release.ps1: one exe, everything inside it): a full-screen
window drawn on the graphics card (QML, Main.qml) for a controller, the keyboard or the mouse, the launcher's logic
behind it (backend.py, engine.py, launcher.py). The Tk launcher it replaced is gone (the user, 2026-12-04).

    python -s -P launcher_qml/main.py [--window] [--dry] [--shot FILE] [--moves KEYS]
    python -s -P launcher_qml/main.py --prepare FOLDER

--prepare FOLDER: Recomp Launcher's setup step (recomplauncher.json, prepare.py), no window: the games in FOLDER built;
--shot FILE: after the moves (or a second), the window's own picture saved to FILE, then out (checks of the layout);
--dry: the settings changed but never saved (tests); --games DIR: the built games' folder (tests);
--moves KEYS: presses made by themselves, one every 0.3 s (e.g. "right,right,rb,left"; "wait": none), the time between the frames
drawn meanwhile printed (smoothness: 16.7 ms at 60 Hz).
The project's folder and third_party/python (PySide6, Pillow, SkoolKit) come first on the path, as launcher.bat does
(Windows: those are Windows builds; Linux takes its Python's own, private/scripts/linux_deps.sh py)."""
import multiprocessing
import os
import sys
import time

if __name__ == '__main__':
    multiprocessing.freeze_support()   # the release exe: a long job's process (jobs.py) starts as this exe again

os.environ.setdefault('QT_FORCE_STDERR_LOGGING', '1')   # QML's errors on the console, not lost
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path[:0] = [os.path.join(ROOT, 'third_party', 'python')] * (os.name == 'nt') + [ROOT, HERE]

if __name__ == '__main__' and len(sys.argv) == 3 and sys.argv[1] == '--prepare':   # Recomp Launcher's setup: no Qt
    try:
        import pyi_splash   # the release exe's splash: no window comes to close it
        pyi_splash.close()
    except ImportError:
        pass
    import prepare
    sys.exit(prepare.run(sys.argv[2]))

from PySide6.QtCore import QTimer, QUrl  # noqa: E402
from PySide6.QtGui import QGuiApplication, QIcon  # noqa: E402
from PySide6.QtQml import QQmlApplicationEngine  # noqa: E402

import backend  # noqa: E402


def arg(name):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv[:-1] else None


def check(win, b, moves, shot):
    """--moves / --shot: the presses, the frames' times meanwhile, the picture at the end."""
    frames, pressed = [], []
    win.frameSwapped.connect(lambda: frames.append(time.perf_counter()))
    keys = [k for k in (moves or '').split(',') if k]

    def step(i):
        if i < len(keys):
            pressed.append((time.perf_counter(), keys[i]))
            b.pressed.emit(keys[i])
            QTimer.singleShot(300, lambda: step(i + 1))
            return
        gaps = sorted((t1 - t0) * 1000 for t0, t1 in zip(frames, frames[1:]))
        if gaps:
            print(f'{len(gaps)} frames: median {gaps[len(gaps) // 2]:.1f} ms, 95% under {gaps[int(len(gaps) * .95)]:.1f} ms, '
                  f'longest {gaps[-1]:.1f} ms', flush=True)
        for t0, t1 in zip(frames, frames[1:]):   # the long frames, after which press
            if t1 - t0 > 0.025:
                before = [k for t, k in pressed if t <= t1]
                print(f'  {(t1 - t0) * 1000:.0f} ms, {(t1 - max(t for t, _ in pressed if t <= t1)) * 1000:.0f} ms after '
                      f'"{before[-1] if before else "-"}"' if before else f'  {(t1 - t0) * 1000:.0f} ms before any press')
        if shot:
            win.grabWindow().save(shot)
        QGuiApplication.quit()
    QTimer.singleShot(1500, lambda: (frames.clear(), step(0)))


def close_splash():
    """The release exe's splash (PyInstaller --splash, splash.png: shown while the exe unpacks itself): gone once the
    window has drawn itself. Running from the source: none."""
    try:
        import pyi_splash
    except ImportError:
        return
    pyi_splash.close()


def desktop_entry(launcher):
    """Linux, the release: the launcher among the desktop's applications, with its icon (a Linux executable holds none:
    the dock and the applications take it from a .desktop file, matched by the desktopFileName main() gives Qt). Written
    again when the release's folder has moved; TryExec hides it once that folder is gone."""
    from PIL import Image
    share = os.environ.get('XDG_DATA_HOME') or os.path.expanduser('~/.local/share')
    icon = os.path.join(share, 'icons', 'hicolor', '256x256', 'apps', 'zxrecomp.png')
    exe = sys.executable
    quoted = exe.replace('\\', '\\\\').replace('"', '\\"').replace('`', '\\`').replace('$', '\\$').replace('%', '%%')
    entry = ('[Desktop Entry]\nType=Application\nName=ZX Recomp\nComment=Your ZX Spectrum games, recompiled\n'
             f'Exec="{quoted.replace(chr(92), chr(92) * 2)}"\nTryExec={exe}\nPath={os.path.dirname(exe)}\n'
             f'Icon={icon}\nTerminal=false\nCategories=Game;\n')   # (Exec: quoted, then escaped as any value)
    path = os.path.join(share, 'applications', 'zxrecomp.desktop')
    try:
        if not os.path.exists(icon):
            os.makedirs(os.path.dirname(icon), exist_ok=True)
            Image.open(os.path.join(launcher.DATA, 'launcher.ico')).save(icon)   # its largest image
        if not os.path.exists(path) or open(path, encoding='utf-8').read() != entry:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'w', encoding='utf-8') as f:
                f.write(entry)
    except OSError:   # a home it cannot write in: the launcher runs all the same, without it
        pass


def main():
    os.environ['PYINSTALLER_SUPPRESS_SPLASH_SCREEN'] = '1'   # the long jobs' processes (this exe again): no splash
    app = QGuiApplication(sys.argv)
    app.setApplicationName('ZX Recomp')
    app.setDesktopFileName('zxrecomp')   # Linux: Wayland's app id, zxrecomp.desktop's (desktop_entry): the dock's icon
    import launcher
    if launcher.FROZEN and not launcher.WINDOWS:
        desktop_entry(launcher)
    app.setWindowIcon(QIcon(os.path.join(launcher.DATA, 'launcher.ico')))   # the release exe's own (inside it)
    if arg('--games'):   # tests: another games folder (an empty one: every game not built)
        launcher.GAMES = arg('--games')
    if '--dry' in sys.argv:   # tests: settings changed in memory only, never written
        backend.Engine.save_settings = lambda self: None
    b = backend.Backend()
    engine = QQmlApplicationEngine()
    pictures = backend.Pictures(b)
    b.pictures = pictures
    engine.addImageProvider('zx', pictures)
    b.app.fetch_screens()   # the screens not on this PC yet, in the background (as the launcher does)
    b.app.fetch_bezels()    # the bezels of the games with Bezel on, not here yet: the same
    pictures.prepare([g['name'] for g in b.app.games if b.app.ready(g)])
    engine.rootContext().setContextProperty('backend', b)
    engine.rootContext().setContextProperty('startWindowed', '--window' in sys.argv)
    engine.load(QUrl.fromLocalFile(os.path.join(HERE, 'Main.qml')))
    if not engine.rootObjects():
        close_splash()
        sys.exit(1)
    win = engine.rootObjects()[0]
    first = []   # the splash closed at the window's first frame, once
    win.frameSwapped.connect(lambda: first or (first.append(1), close_splash()))
    app.aboutToQuit.connect(b.videoStop)   # its thread stopped before Python goes
    app.aboutToQuit.connect(b.musicStop)   # the menu's music: the same
    if arg('--shot') or arg('--moves'):   # tests run by themselves: silent
        b.music_ok = False
    if '--dry' not in sys.argv:   # the games an update changed built again, then the files added since the last time
        QTimer.singleShot(1000, b.start_update)   # (as the Tk launcher did) looked for (tests: never); the update
                                                  # under the waiting panel, the search after it on the bottom line
    if arg('--shot') or arg('--moves'):
        check(engine.rootObjects()[0], b, arg('--moves'), arg('--shot'))
    sys.exit(app.exec())


if __name__ == '__main__':
    main()
