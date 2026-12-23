#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
src=firmware/main/mygo
out=build/mygo-test
mkdir -p "$out"
cc -std=c17 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I"$src" "$src"/{ui,draw,pitch,gesture,presets}.c tests/mygo/test.c -lm -o "$out/test"
bash tests/mygo/run_presets.sh
bash tests/mygo/startup.sh
cd "$out"
./test
