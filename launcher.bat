@echo off
rem ZX Recomp's launcher from the source tree (launcher.py -> launcher_qml\main.py): today's recipes and runtime (the
rem release exe is the last zip's). The games it builds go to build\launcher\Games. PySide6, SkoolKit and Pillow come
rem from third_party\python (copies of the ones the release bundles), so nothing outside the project is needed but
rem Python 3.12 itself. Full screen; F11 or Alt+Enter: a window (launcher_qml.bat --window starts in one).
cd /d "%~dp0"
set PY=%LOCALAPPDATA%\Programs\Python\Python312\python.exe
if not exist "%PY%" set PY=python
set PYTHONPATH=%~dp0third_party\python;%PYTHONPATH%
"%PY%" -s -P launcher.py
if errorlevel 1 pause
