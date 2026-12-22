#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: AGPL-3.0-only
#
# Builds tools/host/jl_host: Julius with the badge's patches, for the PC.
#   tools/host/build.sh [output folder]     (default: build/host)
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:-$root/build/host}
src=$root/components/julius/julius/src
mkdir -p "$out"
python3 "$root/components/julius/patch_engine.py" "$src" "$out/generated" > "$out/patched.txt"
files=()
while IFS= read -r f; do
    rel=${f#"$src"/}
    case $rel in
        platform/*|graphics/screenshot.c|core/backtrace.c) continue ;;
    esac
    if grep -qx "$rel" "$out/patched.txt"; then
        continue
    fi
    files+=("$f")
done < <(find "$src" -mindepth 2 -name '*.c' | sort)
flags=(-O1 -g -w -std=gnu99 -fsanitize=address,undefined -fno-sanitize=alignment,shift -I "$src" -I "$root/components/julius/port")
objs=()
for rel in $(cat "$out/patched.txt"); do
    o=$out/$(echo "$rel" | tr / _).o
    gcc "${flags[@]}" -iquote "$src/$(dirname "$rel")" -include "$root/components/julius/port/jl_pixel.h" -c "$out/generated/$rel" -o "$o"
    objs+=("$o")
done
gcc "${flags[@]}" -Wl,--wrap=malloc,--wrap=free,--wrap=calloc,--wrap=realloc \
    "${files[@]}" "${objs[@]}" "$root/tools/host/host.c" -lm -o "$out/jl_host"
echo "$out/jl_host"
