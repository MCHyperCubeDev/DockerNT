#!/usr/bin/env bash
# Gets web/desktop/regions: where an internet address is, for the list of logins (web/desktop/logins.py). From ip2region, which is under the
# Apache License 2.0 or the MIT License. Without it that list has the addresses alone.
set -euo pipefail
cd "$(dirname "$0")/.."
from=https://raw.githubusercontent.com/lionsoul2014/ip2region/v3.16.0
to=web/desktop/regions
mkdir -p "$to"
get() {  # FILE SHA256
    local name=$to/${1##*/}
    if [[ ! -f $name ]] || ! sha256sum --status -c <<< "$2  $name"; then
        curl -fsSL --retry 5 --retry-all-errors -o "$name.new" "$from/$1"
        sha256sum --quiet -c <<< "$2  $name.new"
        mv "$name.new" "$name"
    fi
}
get data/ip2region_v4.xdb 59d4ce4ffd9dfcab94ff08dd0fa842e3cc7f19684f16a12396e80a0226a5d3a7
get data/ip2region_v6.xdb 5859527ac7a44b9207d08e303b3d10634d01d0a5ced85dc3f17928c40829877c
get LICENSE.md 4416735adc725546aea1d352879eac20932e76bc3050a4c81ec9fa6a3a3a125c
echo "[regions] $to: $(du -sh "$to" | cut -f1)"
