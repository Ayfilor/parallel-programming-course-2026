#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

CXX=${CXX:-g++}
FLAGS=(-O2 -std=c++20 -pthread -Wall -Wextra -Wno-unused-parameter)
srcs=(src/stage1.cpp src/stage1_index.cpp src/schedule.cpp)
incs=()
libs=()

for a in "$@"; do
  case "$a" in
    -I*) incs+=("$a") ;;
    -L*|-l*) libs+=("$a") ;;
    *) srcs+=("$a") ;;
  esac
done

for s in "${srcs[@]}"; do
  [ -f "$s" ] || { echo "no such file: $s" >&2; exit 1; }
done

mkdir -p out
cmd=("$CXX" "${FLAGS[@]}" -Isrc)
if [ ${#incs[@]} -gt 0 ]; then cmd+=("${incs[@]}"); fi
cmd+=("${srcs[@]}" -o out/stage1)
if [ ${#libs[@]} -gt 0 ]; then cmd+=("${libs[@]}"); fi
"${cmd[@]}"
echo "built $(pwd)/out/stage1"
