#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
printf '#define OBS_RELEASE_CANDIDATE 0\n#define OBS_BETA 0\n' > "$work/obsconfig.h"
python3 - "$work/gel.h" <<'PY'
import sys,pathlib
b=pathlib.Path('sounds/squeeze.wav').read_bytes()
pathlib.Path(sys.argv[1]).write_text('static const unsigned char gel[] = {'+','.join(map(str,b))+'};')
PY
mkdir -p "$work/simde/x86"
printf "#include <emmintrin.h>\n" > "$work/simde/x86/sse2.h"
gcc -std=gnu17 -O1 -fsanitize=undefined -ffunction-sections -fdata-sections -Wl,--gc-sections -I"$work" -I"$1/libobs" tests/sound_test.c -lm -o "$work/check"
"$work/check"
