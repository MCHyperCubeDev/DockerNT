#!/usr/bin/env bash
# Create a repeatable, original PE-to-browser graphics test. Requires GNU
# binutils, g++, Python 3, Node.js and wat2wasm (wabt).
set -euo pipefail
cd "$(dirname "$0")/.."
scripts/test_x64.sh
as --64 tests/x64/graphics_guest.S -o build/x64/graphics_guest.o
ld -mi386pep --no-insert-timestamp --subsystem console --entry entry --export-all-symbols \
    -o build/x64/graphics_guest.exe build/x64/graphics_guest.o
mkdir -p build/web-prototype
build/x64/native_probe --render-fixture build/x64/graphics_guest.exe > build/web-prototype/frame.bin
: "${WAT2WASM:=wat2wasm}"
"$WAT2WASM" web/prototype/bridge.wat -o build/web-prototype/bridge.wasm
cp web/prototype/index.html web/prototype/render.js build/web-prototype/
node tests/x64/web_protocol.mjs
# A self-contained browser replay, including the exact PE-generated packet and compiled WASM.
python3 - <<'PY'
from pathlib import Path
import base64,json
root=Path('build/web-prototype'); p=root/'index.html'; script=(root/'render.js').read_text();
b={k:base64.b64encode((root/n).read_bytes()).decode() for k,n in [('frame','frame.bin'),('wasm','bridge.wasm')]}
html=p.read_text().replace('<script type="module" src="./render.js"></script>',f'<script>window.WEBNT_CAPTURE={json.dumps(b)}</script><script type="module">{script}</script>')
(root/'WebNT-graphics-demo.html').write_text(html,encoding='utf-8')
PY
