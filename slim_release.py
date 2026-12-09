"""slim_release.py: what the release exe leaves out (make_release.ps1, make_release.sh). The launcher's window uses only
Qt Quick (QtQuick, QtQuick.Window, QtQuick.Effects); PyInstaller's hooks for PySide6 take all of Qt's QML modules,
styles, plugins and translations along. Every file the exe carries is unpacked at each start, so less is a quicker
start (the user, 2026-12-04: "snellisci l'exe"; it was 194 MB unpacked, about 5 s). Linux's names are compared as
Windows' (PySide6/Qt/qml/... as PySide6/qml/..., libQt6Quick.so.6 as qt6quick.dll, libqxcb.so as qxcb.dll), so
the lists below serve both (the user, 2026-12-05: "sfoltire il pacchetto linux").

    python -P slim_release.py SPEC        -> the spec made by PyInstaller's makespec, with keep() applied to it

keep(toc) is called from the spec on the Analysis' binaries and datas. A DLL (or Qt .so) left out that a kept file
still names is put back (with a note), so Qt never misses one: a missing one only shows on the player's PC."""
import os
import re
import sys

# names as PyInstaller lays them out in the exe, '/' separated, compared in lower case
DROP_PATHS = (
    'pyside6/translations/',                       # Qt's own texts in other languages: the launcher's are English
    'pyside6/plugins/qmltooling/',                 # QML debugging and profiling
    'pyside6/plugins/tls/',                        # Qt's network TLS: the launcher downloads through Python's
    'pyside6/plugins/generic/', 'pyside6/plugins/networkinformation/', 'pyside6/plugins/platforminputcontexts/',
    'pyside6/qml/qt/labs/', 'pyside6/qml/qttest/', 'pyside6/qml/qtnetwork/', 'pyside6/qml/qtcore/',
    'pyside6/qml/qtqml/statemachine/', 'pyside6/qml/qtqml/xmllistmodel/', 'pyside6/qml/qtqml/designsupport/',
) + tuple(f'pyside6/qml/qtquick/{m}/' for m in (
    'controls', 'virtualkeyboard', 'dialogs', 'templates', 'pdf', 'nativestyle', 'particles', 'shapes', 'tooling',
    'vectorimage', 'timeline', 'layouts', 'scene2d', 'scene3d', 'localstorage'))
DROP_FILES = re.compile(r'''^(
    opengl32sw\.dll                                # Qt's software OpenGL: Qt Quick draws with Direct3D 11
  | d3dcompiler_47\.dll                            # in Windows 10 and 11 already; Qt Quick's shaders come compiled
  | libcrypto-3-x64\.dll | libssl-3-x64\.dll      # Qt's OpenSSL (its TLS plugin, left out); Python's are kept
  | qt6quickcontrols2.*\.dll | qt6quicktemplates2.*\.dll | qt6quickdialogs2.*\.dll | qt6quicknativestyle.*\.dll
  | qt6labs.*\.dll | qt6virtualkeyboard.*\.dll | qt6pdf.*\.dll | qt6quicklayouts.*\.dll | qt6quickparticles.*\.dll
  | qt6quickshapes.*\.dll | qt6quicktimeline.*\.dll | qt6quickvectorimage.*\.dll | qt6qmlxmllistmodel.*\.dll
  | qt6statemachine.*\.dll | qt6qmllocalstorage.*\.dll | qt6sql.*\.dll | qt6test.*\.dll | qt6quicktest.*\.dll
  | qt6widgets\.dll | qt6svg.*\.dll
)$''', re.X)
KEEP_PLUGINS = {'pyside6/plugins/platforms/': ('qwindows.dll', 'qoffscreen.dll',    # the window (offscreen: tests)
                                               'qxcb.dll', 'qwayland.dll'),          # Linux's: X11, Wayland
                'pyside6/plugins/imageformats/': ('qico.dll',)}                     # the window's icon (.ico)
# Linux (make_release.sh): the PC's own libraries, never the build PC's (Ubuntu 22.04) from the exe: the graphics
# driver (Mesa) loads into the launcher and needs the PC's newer copies of what it shares with them (an older libstdc++
# first: no OpenGL), and the PC's glib, fonts and X11 go with its own settings and modules; every desktop has them.
# Kept: Qt's xcb helpers (libxcb-cursor and the like, not on every desktop), Pillow's own (renamed), Tcl/Tk (splash).
LINUX_SYSTEM = re.compile(r'''^(
    libstdc\+\+ | libgcc_s | libgbm | libdrm.* | libexpat | libz | libzstd | libbsd | libmd
  | libx11 | libx11-xcb | libx[a-z]+ | libxcb | libxcb-(glx|shm|render|shape|sync|xfixes|randr|xkb|present|dri[23])
  | libdbus-1 | libsystemd | libgcrypt | libgpg-error | liblz4 | liblzma | libcap | libselinux | libpcre(2-8)? | libmount
  | libblkid | libuuid | libffi | libg(lib|object|io|module|thread)-2\.0 | libfontconfig | libfreetype | libpng16
  | libharfbuzz | libgraphite2 | libbrotli(common|dec)
  | libgtk-3 | libgdk-3 | libgdk_pixbuf-2\.0 | libatk-1\.0 | libatk-bridge-2\.0 | libatspi | libcairo | libcairo-gobject
  | libpango-1\.0 | libpangocairo-1\.0 | libpangoft2-1\.0 | libfribidi | libthai | libdatrie | libepoxy | libpixman-1
)\.so(\.[0-9]+)*$''', re.X)
# Linux's Qt only (named as Windows', see dropped()): the eglfs and other screens without a desktop, the Wayland
# compositor's side (the launcher is a client: its shell, decoration and buffer plugins stay), printing, Designer
LINUX_DROP_PATHS = tuple(f'pyside6/plugins/{p}/' for p in (
    'platformthemes',                              # GTK's look for Qt's dialogs: the launcher has none
    'egldeviceintegrations', 'wayland-graphics-integration-server', 'printsupport', 'designer', 'iconengines',
    'vectorimageformats', 'sqldrivers')) + ('pyside6/qml/qtwayland/',)
LINUX_DROP_FILES = re.compile(r'''^(
    qt6designer.*\.dll | qt6help\.dll | qt6uitools\.dll | qt6printsupport\.dll | qt6waylandcompositor.*\.dll
  | qt6lottie.*\.dll | qt6eglfs.*\.dll | qt6quickwidgets\.dll | qt6openglwidgets\.dll
)$''', re.X)
SO = re.compile(r'\.so(\.[0-9]+)*$')


def dropped(name):
    n = name.replace('\\', '/').lower()
    base = os.path.basename(n)
    linux = n.startswith('pyside6/qt/') or bool(SO.search(n))   # Windows' names: .dll, .pyd, no Qt folder
    if linux:
        if LINUX_SYSTEM.match(base):
            return True
        n = n.replace('pyside6/qt/', 'pyside6/', 1)        # as Windows' layout
        base = re.sub(r'^lib(.+?)\.so(\.[0-9]+)*$', r'\1.dll', base)   # libQt6Quick.so.6 -> qt6quick.dll
        if n.startswith(LINUX_DROP_PATHS) or LINUX_DROP_FILES.match(base):
            return True
    if any(n.startswith(p) for p in DROP_PATHS):
        return True
    for folder, kept in KEEP_PLUGINS.items():
        if n.startswith(folder):
            return base not in kept
    return bool(DROP_FILES.match(base))


def keep(toc):
    """toc minus what the launcher never uses; a dropped DLL (Qt .so) still named by a kept binary goes back in. The
    PC's own libraries (LINUX_SYSTEM) stay out though named: the PC's are meant (see LINUX_SYSTEM)."""
    out, gone = [], []
    for entry in toc:
        (gone if dropped(entry[0]) else out).append(entry)
    system = [e for e in gone if LINUX_SYSTEM.match(os.path.basename(e[0]).lower())]
    while True:   # put back what a kept binary links to (its import table names it) or imports: a PySide6 binding
        names = {}  # names the others it needs ("PySide6.QtOpenGL" in QtQuick.pyd: left out, the window never opened)
        for e in gone:
            base = os.path.basename(e[0]).lower()
            if e in system:
                continue
            if base.endswith('.abi3.so') and e[0].replace('\\', '/').lower().startswith('pyside6/'):
                names['pyside6.' + base[:-8]] = e   # Linux's binding: QtOpenGL.abi3.so
            elif base.endswith('.dll') or SO.search(base):
                names[base] = e
            elif base.endswith('.pyd') and e[0].replace('\\', '/').lower().startswith('pyside6/'):
                names['pyside6.' + base[:-4]] = e
        back = set()
        for e in out:
            if (e[0].lower().endswith(('.dll', '.pyd')) or SO.search(e[0].lower())) and os.path.isfile(e[1]):
                data = open(e[1], 'rb').read().lower()
                back |= {n for n in names if n.encode() in data and n != os.path.basename(e[0]).lower()}
        if not back:
            break
        for n in back:
            print(f'slim_release: {n} kept, a kept file links to it')
            out.append(names[n])
            gone.remove(names[n])
    print(f'slim_release: {len(gone)} files left out ({len(system)} the PC\'s own), {len(out)} kept')
    return out


def patch_spec(spec):
    s = open(spec, encoding='utf-8').read()
    if 'slim_release' in s:
        return
    at = s.index('pyz = PYZ(')
    here = os.path.dirname(os.path.abspath(__file__))
    s = (s[:at] + f'# made by slim_release.py: what the launcher never uses, out of the exe (a quicker start)\n'
         f'import sys\nsys.path.insert(0, {here!r})\nimport slim_release\n'
         'a.binaries = slim_release.keep(a.binaries)\na.datas = slim_release.keep(a.datas)\n\n' + s[at:])
    open(spec, 'w', encoding='utf-8').write(s)


if __name__ == '__main__':
    patch_spec(sys.argv[1])
