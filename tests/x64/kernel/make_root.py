#!/usr/bin/env python3
"""The files the kernel reads before a program starts, empty: an API set schema and code page tables."""
import pathlib
import struct
import sys

to = pathlib.Path(sys.argv[1])
schema = struct.pack("<7I", 6, 28, 0, 0, 28, 28, 31)
pe = bytearray(0x200)
pe[:2] = b"MZ"
struct.pack_into("<I", pe, 0x3C, 0x40)
struct.pack_into("<4sHHIIIHH", pe, 0x40, b"PE\0\0", 0x8664, 1, 0, 0, 0, 0xF0, 0x2022)
struct.pack_into("<H", pe, 0x58, 0x20B)
struct.pack_into("<Q", pe, 0x58 + 0x18, 0x180000000)
struct.pack_into("<IIHHHHHHIII", pe, 0x58 + 0x20, 0x1000, 0x200, 10, 0, 10, 0, 10, 0, 0, 0x2000, 0x200)
struct.pack_into("<I", pe, 0x58 + 0x6C, 16)
struct.pack_into("<8sIIII12xI", pe, 0x148, b".apiset", len(schema), 0x1000, 0x200, 0x200, 0x40000040)
(to / "apisetschema.dll").write_bytes(bytes(pe) + schema.ljust(0x200, b"\0"))
for name in ("C_1252.NLS", "C_437.NLS", "C_936.NLS", "l_intl.nls", "locale.nls"):
    (to / name).write_bytes(bytes(0x1000))
