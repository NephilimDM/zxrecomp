Qt 6 and Qt for Python (PySide6), x86_64 Windows
Source and releases: https://download.qt.io/official_releases/QtForPython/pyside6/ (PySide6 6.12.1)
                     https://download.qt.io/official_releases/qt/6.12/6.12.1/ (Qt 6.12.1)
Version:  PySide6-Essentials 6.12.1 and shiboken6 6.12.1 from PyPI, with Qt 6.12.1, unmodified
          (in third_party\python of the source tree)
Licence:  LGPL-3.0-only (LGPL-3.0.txt; it adds to the GPL-3.0, whose text is LICENSE.txt), by
          The Qt Company Ltd and other contributors

Used by the launcher's window (launcher_qml: Qt Quick, QML) and packed inside ZX Recomp.exe by
PyInstaller. To use another build of these libraries, run the launcher from its source
(launcher_qml\main.py) with your own PySide6.
