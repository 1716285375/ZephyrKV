#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
BUILD_DIR="${2:-${ROOT_DIR}/build_memcheck}"

VALGRIND_BIN="${VALGRIND:-$(command -v valgrind)}"
if [[ -z "${VALGRIND_BIN}" ]]; then
    echo "valgrind not found in PATH" >&2
    exit 1
fi

GTEST_SOURCE_DIR=""
for candidate in \
    "${ROOT_DIR}/build/_deps/googletest-src" \
    "${ROOT_DIR}/build_release/_deps/googletest-src"; do
    if [[ -d "${candidate}" ]]; then
        GTEST_SOURCE_DIR="${candidate}"
        break
    fi
done

cmake_args=(
    -S "${ROOT_DIR}"
    -B "${BUILD_DIR}"
    -DCMAKE_BUILD_TYPE=Debug
    -DZEPHYRKV_ENABLE_ASAN=OFF
    -DFETCHCONTENT_UPDATES_DISCONNECTED=ON
)
if [[ -n "${GTEST_SOURCE_DIR}" ]]; then
    cmake_args+=("-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=${GTEST_SOURCE_DIR}")
fi

cmake "${cmake_args[@]}"

cmake --build "${BUILD_DIR}" -j

ctest --test-dir "${BUILD_DIR}" \
    --output-on-failure \
    --overwrite MemoryCheckCommand="${VALGRIND_BIN}" \
    --overwrite MemoryCheckType=Valgrind \
    --overwrite MemoryCheckCommandOptions="--leak-check=full --show-leak-kinds=all --errors-for-leak-kinds=all --track-origins=yes --error-exitcode=1" \
    -T memcheck
