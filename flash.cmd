@echo off
cd /d "%~dp0"
set "PORT=%~1"
if not defined PORT set "PORT=COM4"
python -m esptool --chip esp32c3 -p "%PORT%" write-flash --flash-mode dio --flash-size 4MB --flash-freq 80m 0x0 bin/bootloader.bin 0x8000 bin/partition-table.bin 0x10000 bin/esp32_agent.bin
