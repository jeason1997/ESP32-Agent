#!/usr/bin/env bash
set -eo pipefail
# 诊断固件单独输出，避免常规烧录误选测试版本。
case "$*" in
    "") diag=OFF; out=bin ;;
    --diagnostics) diag=ON; out=bin/diagnostics ;;
    *) echo "用法: bash build.sh [--diagnostics]" >&2; exit 2 ;;
esac
cd "$(dirname "$0")"
mkdir -p .build/tmp "$out" logs
export TMPDIR="$PWD/.build/tmp"
export PYTHONDONTWRITEBYTECODE=1
if [ -z "${IDF_PATH:-}" ]; then
    source "$HOME/esp/esp-idf/export.sh" >/dev/null
fi
python -c "import gzip,pathlib; pathlib.Path('.build/index.html.gz').write_bytes(gzip.compress(pathlib.Path('web/index.html').read_bytes(),mtime=0))"
export IDF_TARGET=esp32c3
idf.py -B .build/idf -D AGENT_DIAGNOSTICS="$diag" -D SDKCONFIG="$PWD/.build/sdkconfig" build
cp .build/idf/bootloader/bootloader.bin .build/idf/partition_table/partition-table.bin .build/idf/esp32_agent.bin "$out/"
