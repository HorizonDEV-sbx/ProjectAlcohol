#!/usr/bin/env python3
"""app.ico from the pictures host/build_app.sh makes for the Mac icon: icon.py ICONSET OUT.ico"""
import struct, sys
from pathlib import Path
d, sizes = Path(sys.argv[1]), [("16x16", 16), ("32x32", 32), ("32x32@2x", 64), ("128x128", 128), ("256x256", 256)]
p = [(n, (d / f"icon_{s}.png").read_bytes()) for s, n in sizes]
at, head = 6 + 16 * len(p), struct.pack("<3H", 0, 1, len(p))
for n, b in p:
    head += struct.pack("<4B2H2I", n % 256, n % 256, 0, 0, 1, 32, len(b), at); at += len(b)
Path(sys.argv[2]).write_bytes(head + b"".join(b for _, b in p))
