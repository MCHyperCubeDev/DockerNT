#!/usr/bin/env bash
# Builds dockerNT's own pages, web/ui, into web/desktop/ui. Needs Node.js 22 or later and npm. The pages use WinUIonWeb, whose
# license goes along.
set -euo pipefail
cd "$(dirname "$0")/../web/ui"
npm ci --ignore-scripts --no-audit --no-fund --silent
npx vite build --logLevel warn
lib=node_modules/winuionweb to=../desktop/ui
{
    echo "The files here are made of web/ui in https://github.com/MCHyperCubeDev/DockerNT and of these:"
    echo
    echo "WinUIonWeb $(node -p "require('./$lib/package.json').version"), https://github.com/Furry-Xiyi/WinUIonWeb"
    cat "$lib/LICENSE"
    echo
    cat "$lib/THIRD_PARTY_NOTICES.md" "$lib/src/assets/Fonts/FluentSystemIcons.LICENSE.txt" "$lib/docs/WinUI.LICENSE.txt"
    for p in vue mathlive rtf.js; do
        echo
        echo "$p $(node -p "require('./node_modules/$p/package.json').version")"
        cat node_modules/$p/LICENSE*
    done
} > "$to/LICENSES.txt"
echo "[pages] web/desktop/ui: $(du -sh "$to" | cut -f1)"
