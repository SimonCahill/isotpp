#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${1:-${root}/build/coverage}"
report_dir="${build_dir}/coverage"

cmake -E remove_directory "${build_dir}"
cmake -S "${root}" -B "${build_dir}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug \
    -Disotpp_BUILD_STATIC=ON \
    -Disotpp_BUILD_TEST=ON \
    -Disotpp_ENABLE_COVERAGE=ON
cmake --build "${build_dir}" --parallel
ctest --test-dir "${build_dir}" --output-on-failure
cmake -E make_directory "${report_dir}"

gcovr --root "${root}" \
    --filter "${root}/src/" \
    --filter "${root}/include/isotpp/" \
    --exclude "${root}/tests/" \
    --exclude-unreachable-branches \
    --exclude-throw-branches \
    --print-summary \
    --fail-under-line 100 \
    --fail-under-branch 100 \
    --fail-under-function 100 \
    --txt "${report_dir}/coverage.txt" \
    --xml "${report_dir}/coverage.xml" \
    --xml-pretty \
    --html-details "${report_dir}/index.html" \
    "${build_dir}"
