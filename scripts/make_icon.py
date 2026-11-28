#!/usr/bin/env python3
"""The icon, "CP64" in two blues: launcher/cp64.png (100x100) and assets/store-icon.png (300x300).
Standard library only."""
import os
import struct
import zlib

FONT = {'C': ('.###.', '#...#', '#....', '#....', '#....', '#...#', '.###.'),
        'P': ('####.', '#...#', '#...#', '####.', '#....', '#....', '#....'),
        '6': ('.###.', '#....', '#....', '####.', '#...#', '#...#', '.###.'),
        '4': ('...#.', '..##.', '.#.#.', '#..#.', '#####', '...#.', '...#.')}
BORDER, SCREEN, TEXT = (112, 108, 235), (64, 50, 180), (255, 255, 255)
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def draw():
    px = [[SCREEN if 8 <= x < 92 and 8 <= y < 92 else BORDER for x in range(100)] for y in range(100)]
    for row, word in enumerate(('CP', '64')):
        for i, ch in enumerate(word):
            for y, line in enumerate(FONT[ch]):
                for x, c in enumerate(line):
                    if c == '#':
                        for dy in range(5):
                            for dx in range(5):
                                px[14 + row * 38 + y * 5 + dy][21 + i * 32 + x * 5 + dx] = TEXT
    return px


def chunk(t, d):
    return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))


def write(path, px, scale):
    size = len(px) * scale
    raw = b''.join((b'\0' + bytes(v for p in row for _ in range(scale) for v in p)) * scale for row in px)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 2, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


write(os.path.join(ROOT, 'launcher', 'cp64.png'), draw(), 1)
write(os.path.join(ROOT, 'assets', 'store-icon.png'), draw(), 3)
