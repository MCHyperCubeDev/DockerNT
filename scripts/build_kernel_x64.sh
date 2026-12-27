#!/usr/bin/env bash
# Full PocketNT-derived AMD64 kernel build; no phone, Android SDK or Prism.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $(uname -s) == Linux && $(uname -m) == x86_64 ]] || { echo 'requires x86-64 Linux' >&2; exit 1; }
make -f scripts/kernel-x64.mk -j "${JOBS:-4}" "$@"
