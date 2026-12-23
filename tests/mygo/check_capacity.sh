#!/bin/bash
# Offline only. This synthetic image is not a replacement for the board's NVS.
set -eu
cd "$(dirname "$0")/../../build/mygo-test"
test -f largest.bin
# Include the largest pending relocation from P32 to P11.
{ printf '\012\037'; cat largest.bin; } > move.bin
{
    echo key,type,encoding,value
    echo mygo_open_v1,namespace,,
    for i in {1..31}; do echo "p$i,file,binary,largest.bin"; done
    echo move_v1,file,binary,move.bin
} > capacity.csv
python "$IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py" generate capacity.csv capacity.bin 0x6000
test "$(wc -c <capacity.bin)" -eq 24576
