@echo off
cd /d "%~dp0"
if exist "%USERPROFILE%\miniconda3\python.exe" set "PATH=%USERPROFILE%\miniconda3;%PATH%"
if exist ".venv\Scripts\python.exe" set "PATH=%CD%\.venv\Scripts;%PATH%"
python.exe -X utf8 access.py --open
pause
