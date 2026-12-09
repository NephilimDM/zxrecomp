@echo off
rem ZX Recomp's launcher (launcher_qml\main.py), as launcher.bat, with its options (--window, --dry, --games DIR...).
rem The games it builds go to build\launcher\Games. PySide6, SkoolKit and Pillow come from third_party\python.
rem Full screen; F11 or Alt+Enter: a window. Add --window to start in a window.
cd /d "%~dp0"
set PY=%LOCALAPPDATA%\Programs\Python\Python312\python.exe
if not exist "%PY%" set PY=python
set PYTHONPATH=%~dp0third_party\python;%PYTHONPATH%
"%PY%" -s -P launcher_qml\main.py %*
if errorlevel 1 pause
