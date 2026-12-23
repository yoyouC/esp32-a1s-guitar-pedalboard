#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
core="${PEDAL_CORE_DIR:-../pedalboard-dsp-core}"
out="build/mygo-test"
mkdir -p "$out"
"${PEDAL_HOST_PYTHON:-python3}" "$core/tools/generate_cabinet.py" \
    --assets "$core/dsp/assets/cabinet" --output "$out/cab" > "$out/cab.json"
defines=()
while read -r opt; do defines+=("-D$opt"); done < "$core/dsp/options.txt"
cc -std=c17 -g -O2 -fno-strict-aliasing -ffp-contract=off -fsanitize=address,undefined \
   -Wall -Wextra -Werror "${defines[@]}" -I"$core/asato" -I"$core/dsp/include" \
   -I"$core/dsp/src" -I"$core/specs/pbm/v1" -I"$out/cab" "$core"/dsp/src/*.c \
   "$core"/asato/*.c "$core"/asato/esr13/*.c "$core"/asato/mygo/*.c tests/mygo/startup.c -lpthread -lm -o "$out/startup"
"$out/startup"
