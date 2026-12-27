#!/usr/bin/env bash
# Native Linux AMD64 milestone. No Windows installation or emulator is needed.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $(uname -m) == x86_64 ]] || { echo 'requires x86-64 Linux' >&2; exit 1; }
mkdir -p build/x64
as --64 tests/x64/guest.S -o build/x64/guest.o
ld -mi386pep --no-insert-timestamp --subsystem console --entry entry --export-all-symbols \
    -o build/x64/guest.exe build/x64/guest.o
"${CXX:-g++}" -std=c++20 -O2 -Wall -Wextra -Werror tests/x64/native_probe.cpp \
    kernel/src/arch/x64/enter.S -o build/x64/native_probe
build/x64/native_probe --inspect build/x64/guest.exe
build/x64/native_probe --run-fixture build/x64/guest.exe
# Reject malformed and wrong-architecture media before entering guest code.
python3 - <<'PY'
from pathlib import Path
import struct, subprocess
p=Path('build/x64/guest.exe'); data=p.read_bytes(); pe=struct.unpack_from('<I',data,0x3c)[0]
wrong=bytearray(data); struct.pack_into('<H',wrong,pe+4,0xaa64)
for name,content in {'wrong-arm64.exe':wrong,'truncated.exe':data[:64],'bad-header.exe':b'not a PE file'}.items():
    path=p.with_name(name); path.write_bytes(content)
    r=subprocess.run(['build/x64/native_probe','--inspect',str(path)],capture_output=True,text=True)
    assert r.returncode==1 and r.stderr.startswith('FAIL:'), (name,r.returncode,r.stderr)
print('PASS: rejected ARM64, truncated and malformed PE files')
PY
python3 -m unittest discover -s tests/x64 -p 'test_*.py'
# Real relocation test on our own AMD64 DLL; no Microsoft files required.
as --64 tests/x64/reloc_guest.S -o build/x64/reloc_guest.o
ld -mi386pep --dll --no-insert-timestamp --enable-reloc-section --entry fixture_entry --export-all-symbols \
    -o build/x64/reloc_guest.dll build/x64/reloc_guest.o
"${CXX:-g++}" -std=c++20 -O2 -Wall -Wextra -Werror tests/x64/reloc_probe.cpp kernel/src/arch/x64/enter.S -o build/x64/reloc_probe
build/x64/reloc_probe build/x64/reloc_guest.dll
"${CXX:-g++}" -std=c++20 -O2 -Wall -Wextra -Werror tests/x64/real_ntdll.cpp kernel/src/arch/x64/enter.S -o build/x64/real_ntdll
