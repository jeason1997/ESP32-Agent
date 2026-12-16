@echo off
cd /d "%~dp0"
if exist "%USERPROFILE%\miniconda3\pythonw.exe" set "PATH=%USERPROFILE%\miniconda3;%PATH%"
if exist ".venv\Scripts\pythonw.exe" set "PATH=%CD%\.venv\Scripts;%PATH%"
start "" pythonw.exe -X utf8 simulator.py
