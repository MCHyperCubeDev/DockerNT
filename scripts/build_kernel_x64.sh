#!/usr/bin/env bash
# Builds the kernel for x86-64 Linux, and pntsetup: build/linux-x64/pocketnt and pntsetup.
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S kernel -B build/linux-x64 -G Ninja -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}" >/dev/null
cmake --build build/linux-x64
echo "[kernel] build/linux-x64/pocketnt, build/linux-x64/pntsetup"
