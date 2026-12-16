#!/usr/bin/env bash
# Builds and runs the AI tests + benchmark with a normal C++ compiler (no Geode SDK needed).
#   tests/run.sh            -> unit tests, then the benchmark
#   tests/run.sh test       -> unit tests only
#   tests/run.sh bench 50   -> benchmark with 50 levels
set -euo pipefail
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/pf_ai_build"
mkdir -p "$OUT"
export PF_TEST_SAVE_DIR="$OUT/save"
CXX="${CXX:-g++}"
FLAGS=(-std=c++20 -O2 -Wall -Wextra -I stubs -I ../src)

mode="${1:-all}"
if [[ "$mode" == "all" || "$mode" == "test" ]]; then
    "$CXX" "${FLAGS[@]}" ai_tests.cpp ../src/ai.cpp -o "$OUT/ai_tests"
    "$OUT/ai_tests"
fi
if [[ "$mode" == "all" || "$mode" == "bench" ]]; then
    "$CXX" "${FLAGS[@]}" benchmark.cpp ../src/ai.cpp -o "$OUT/benchmark"
    "$OUT/benchmark" "${2:-30}" "${3:-300}"
fi
