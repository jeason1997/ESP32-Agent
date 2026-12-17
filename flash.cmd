@echo off
cd /d "%~dp0"
set "PORT=%~1"
if not defined PORT set "PORT=COM4"
set "IMG=bin"
if /i "%~2"=="--diagnostics" set "IMG=bin\diagnostics"
if not exist "%IMG%\esp32_agent.bin" exit /b 1
python -m esptool --chip esp32c3 -p "%PORT%" write-flash --flash-mode dio --flash-size 4MB --flash-freq 80m 0x0 %IMG%/bootloader.bin 0x8000 %IMG%/partition-table.bin 0x10000 %IMG%/esp32_agent.bin
if errorlevel 1 exit /b 1
timeout /t 5 /nobreak >nul
python -X utf8 access.py --port "%PORT%"
pause
