#!/usr/bin/env bash
# Builds the library and runs the complete test suite.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${1:-${root}/build/local}"

cmake -S "${root}" -B "${build_dir}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -Disotpp_BUILD_TEST=ON
cmake --build "${build_dir}" --parallel
ctest --test-dir "${build_dir}" --build-config Release --output-on-failure
