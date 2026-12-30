#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 3 ]]; then
    echo "Usage: bash build-windows.sh OBS_SOURCE_ROOT OBS_WINDOWS_EXTRACTED_ROOT LLVM_MINGW_ROOT" >&2
    exit 2
fi
project="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
sdk="$1/libobs"
obs_dll="$2/bin/64bit/obs.dll"
toolchain="$3/bin"
output="$project/build"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$output"
test -f "$sdk/obs-module.h"
test -f "$obs_dll"

python3 - "$project/sounds/squeeze.wav" "$work/gel.h" <<'PYTHON'
import sys,pathlib
b=pathlib.Path(sys.argv[1]).read_bytes()
pathlib.Path(sys.argv[2]).write_text('static const unsigned char gel[] = {\n' + '\n'.join(','.join(map(str,b[i:i+32]))+',' for i in range(0,len(b),32))+'\n};\n')
PYTHON
cat > "$work/obsconfig.h" <<'CONFIG'
#pragma once
#define OBS_RELEASE_CANDIDATE 0
#define OBS_BETA 0
CONFIG
{
    printf 'LIBRARY obs.dll\nEXPORTS\n'
    "$toolchain/llvm-readobj" --coff-exports "$obs_dll" | awk '/^  Name: [^ ]/ {print "  " $2}'
} > "$work/obs.def"

"$toolchain/x86_64-w64-mingw32-dlltool" -d "$work/obs.def" -l "$work/libobs.dll.a"
cat > "$work/liquidmaster.def" <<'DEF'
EXPORTS
    obs_module_set_pointer
    obs_module_ver
    obs_module_load
    obs_module_name
    obs_module_description
DEF
"$toolchain/x86_64-w64-mingw32-clang" -std=c17 -O2 -Wall -Wextra -Werror \
    -I"$sdk" -I"$work" -shared -Wl,--exclude-all-symbols \
    "$project/src/plugin.c" "$project/src/sound.c" "$project/src/clipboard.c" -luser32 "$project/src/flow.c" "$project/src/film.c" "$work/liquidmaster.def" "$work/libobs.dll.a" \
    -o "$output/liquidmaster.dll"
