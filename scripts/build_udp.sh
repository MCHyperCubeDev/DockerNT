#!/usr/bin/env bash
# Builds build/linux-x64/pntudp, the desktop's way over UDP (web/udp), and next to it the licences of what is in it. Needs Go.
set -euo pipefail
cd "$(dirname "$0")/../web/udp"
out=../../build/linux-x64
mkdir -p "$out"
CGO_ENABLED=0 GOOS=linux GOARCH=amd64 go build -trimpath -ldflags '-s -w' -o "$out/pntudp" .
CGO_ENABLED=0 go build -trimpath -o "$out/relay" ./relay  # for tests/x64/desktop/udp.mjs
{
    printf 'Go\n\n'
    cat "$(go env GOROOT)/LICENSE"
    GOOS=linux GOARCH=amd64 go list -deps -f '{{with .Module}}{{if not .Main}}{{.Path}} {{.Version}} {{.Dir}}{{end}}{{end}}' . | sort -u | while read -r name version dir; do
        printf '\n\n%s %s\n\n' "$name" "$version"
        find "$dir" -maxdepth 2 \( -path "$dir/LICENSE*" -o -path "$dir/LICENSES/*" \) -type f -exec cat {} +
    done
} > "$out/LICENSES-pntudp.txt"
