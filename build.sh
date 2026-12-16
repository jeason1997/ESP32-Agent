set -eo pipefail
cd "$(dirname "$0")"
mkdir -p .build/tmp bin logs
export TMPDIR="$PWD/.build/tmp"
export PYTHONDONTWRITEBYTECODE=1
if [ -z "${IDF_PATH:-}" ]; then
    source "$HOME/esp/esp-idf/export.sh" >/dev/null
fi
export IDF_TARGET=esp32c3
idf.py -B .build/idf -D SDKCONFIG="$PWD/.build/sdkconfig" build
cp .build/idf/bootloader/bootloader.bin .build/idf/partition_table/partition-table.bin .build/idf/esp32_agent.bin bin/
