#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
# SPDX-License-Identifier: BSL-1.0
"""Pack blobs into the image written to the `assets` flash partition.

    pack_assets.py OUT PARTITION_SIZE NAME=SOURCE [NAME=SOURCE ...]

SOURCE is either a plain file or `file.c:array_name`, which pulls a
`const uint8_t array_name[N] = "..." "...";` string-literal array out of a C
source (how M5GFX ships its u8g2 fonts) and checks it decodes to exactly N
bytes.

Layout (little-endian), read by components/flash_assets:

    "SCA1"  u32 count
    count × { char name[32] (NUL-padded), u32 offset, u32 size, u32 crc32 }
    blobs, each 4-byte aligned; offsets are from the partition start
"""

import re
import struct
import sys
import zlib

MAGIC = b"SCA1"
NAME_LEN = 32
ENTRY = struct.Struct(f"<{NAME_LEN}sIII")

# C escapes the u8g2 converter emits. Octal is at most three digits; \x is
# not used by it, so reject it rather than guess at its greedy C semantics.
_ESCAPE = re.compile(rb'\\([0-7]{1,3}|["\\\'?abfnrtv]|.)')
_SIMPLE = {b'"': 34, b"\\": 92, b"'": 39, b"?": 63, b"a": 7, b"b": 8,
           b"f": 12, b"n": 10, b"r": 13, b"t": 9, b"v": 11}


def _unescape(literal: bytes) -> bytes:
    out = bytearray()
    pos = 0
    for m in _ESCAPE.finditer(literal):
        out += literal[pos:m.start()]
        esc = m.group(1)
        if esc[:1].isdigit():
            out.append(int(esc, 8))
        elif esc in _SIMPLE:
            out.append(_SIMPLE[esc])
        else:
            sys.exit(f"pack_assets: unsupported escape \\{esc.decode(errors='replace')}")
        pos = m.end()
    out += literal[pos:]
    return bytes(out)


def _c_array(path: str, name: str) -> bytes:
    src = open(path, "rb").read()
    decl = re.search(rb"\b" + re.escape(name.encode()) + rb"\s*\[\s*(\d+)\s*\]\s*=", src)
    if not decl:
        sys.exit(f"pack_assets: {name} not found in {path}")
    # Consume `"..."` literals and whitespace up to the `;` that ends the
    # initializer (`;` inside the string data doesn't count).
    token = re.compile(rb'\s*(?:"((?:[^"\\]|\\.)*)"|(;))', re.S)
    data, pos = bytearray(), decl.end()
    while True:
        m = token.match(src, pos)
        if not m:
            sys.exit(f"pack_assets: can't parse {name} initializer at byte {pos}")
        if m.group(2):
            break
        data += _unescape(m.group(1))
        pos = m.end()
    want = int(decl.group(1))
    if len(data) == want - 1:
        data.append(0)  # the literal's terminating NUL fills the last element
    if len(data) != want:
        sys.exit(f"pack_assets: {name} decoded to {len(data)} bytes, declared {want}")
    return data


def _load(source: str) -> bytes:
    if ":" in source:
        path, array = source.rsplit(":", 1)
        return _c_array(path, array)
    return open(source, "rb").read()


def main() -> None:
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    out_path, part_size = sys.argv[1], int(sys.argv[2], 0)
    items = []
    for arg in sys.argv[3:]:
        name, _, source = arg.partition("=")
        if not name or not source or len(name.encode()) >= NAME_LEN:
            sys.exit(f"pack_assets: bad entry {arg!r}")
        items.append((name, _load(source)))

    offset = 8 + ENTRY.size * len(items)
    table, blobs = bytearray(), bytearray()
    for name, data in items:
        offset = (offset + 3) & ~3
        pad = offset - (8 + ENTRY.size * len(items) + len(blobs))
        blobs += b"\0" * pad
        table += ENTRY.pack(name.encode(), offset, len(data), zlib.crc32(data))
        blobs += data
        offset += len(data)

    image = MAGIC + struct.pack("<I", len(items)) + table + blobs
    if len(image) > part_size:
        sys.exit(f"pack_assets: image is {len(image)} bytes, partition holds {part_size}")
    with open(out_path, "wb") as f:
        f.write(image)
    print(f"pack_assets: {len(items)} blobs, {len(image)} of {part_size} bytes")


if __name__ == "__main__":
    main()
