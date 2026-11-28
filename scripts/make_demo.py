#!/usr/bin/env python3
"""demo/Maze demo.prg: the well-known one line maze as a tokenised C64 BASIC program.

    10 PRINT CHR$(205.5+RND(1));:GOTO 10
"""
import struct
from pathlib import Path

PRINT, CHRS, PLUS, RND, GOTO = 0x99, 0xC7, 0xAA, 0xBB, 0x89     # BASIC V2 tokens
START = 0x0801

body = bytes([PRINT, 32, CHRS]) + b"(205.5" + bytes([PLUS, RND]) + b"(1));:" + bytes([GOTO, 32]) + b"10"
line = struct.pack("<H", 10) + body + b"\0"                      # line number, text, end of line
following = START + 2 + len(line)                                # where the next line would start
out = Path(__file__).resolve().parent.parent / "demo" / "Maze demo.prg"
out.parent.mkdir(exist_ok=True)
out.write_bytes(struct.pack("<HH", START, following) + line + b"\0\0")
print(out, out.stat().st_size, "bytes")
