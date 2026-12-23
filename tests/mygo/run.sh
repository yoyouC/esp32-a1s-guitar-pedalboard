#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
src=firmware/main/mygo
out=build/mygo-test
mkdir -p "$out"
cc -std=c17 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I"$src" "$src"/{ui,draw,pitch,gesture,presets}.c tests/mygo/test.c -lm -o "$out/test"
"${PEDAL_HOST_PYTHON:-.venv-host/bin/python}" tools/check_preset.py presets/*.json presets/mygo/*.json
"${PEDAL_HOST_PYTHON:-.venv-host/bin/python}" tests/mygo/test_tones.py
bash tests/mygo/run_presets.sh
bash tests/mygo/startup.sh
cd "$out"
./test
