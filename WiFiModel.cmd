@echo off
cd /d "%~dp0"
powershell.exe -NoProfile -File ".\WiFiModel.ps1"
pause
