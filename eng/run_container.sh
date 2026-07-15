#!/usr/bin/env bash
# Runs the same architecture-specific container build used by CI.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
platform="${1:?usage: run_container.sh PLATFORM [build|coverage]}"
command="${2:-build}"
tag="${platform#linux/}"
tag="${tag//\//-}"
image="isotpp-dev:${tag}"

docker buildx build \
    --platform "${platform}" \
    --load \
    --file "${root}/.devcontainer/dockerfile" \
    --tag "${image}" \
    "${root}"

if [[ "${command}" == "coverage" ]]; then
    script="eng/coverage.sh"
    build_dir="build/container-${tag}-coverage"
else
    script="eng/build_and_test.sh"
    build_dir="build/container-${tag}"
fi

docker run --rm \
    --platform "${platform}" \
    --user "$(id -u):$(id -g)" \
    --env HOME=/tmp \
    --volume "${root}:/workspace" \
    --workdir /workspace \
    "${image}" \
    bash "${script}" "${build_dir}"
