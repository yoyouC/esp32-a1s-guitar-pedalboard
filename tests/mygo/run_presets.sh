#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
src=firmware/main/mygo
out=build/mygo-test
core="${PEDAL_CORE_DIR:-../pedalboard-dsp-core}"
json="${PEDAL_IDF_PATH:-$HOME/esp/esp-idf-v5.5.6}/components/json/cJSON"
mkdir -p "$out"
link=-Wl,--gc-sections
if [[ $(uname) == Darwin ]]; then link=-Wl,-dead_strip; fi
cc -std=c17 -g -fsanitize=address,undefined -Wno-deprecated-declarations -c "$json/cJSON.c" -o "$out/cjson.o"
cc -std=c17 -Wall -Wextra -Werror -g -fsanitize=address,undefined -ffunction-sections "$link" \
    -I"$src" -Itests/mygo/mock -I"$json" -I"$core/common" -I"$core/dsp/include" \
    "$src"/{ui,bank,presets,preset_rpc}.c "$out/cjson.o" "$core/common/control_protocol.c" \
    "$core/dsp/src"/{pedal,eq}.c tests/mygo/preset_host.c -lm -lz -o "$out/preset_host"
"${PEDAL_HOST_PYTHON:-.venv-host/bin/python}" tests/mygo/test_presets.py "$out/preset_host"
