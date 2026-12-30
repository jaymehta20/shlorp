"""Turns the pixel SVGs into small PNGs for the apps: one pixel for every square, or n.

Run: python3 png.py in.svg out.png [n]
"""

import re
import struct
import sys
import zlib

NUMBER = r'(-?\d+)'
RECT = re.compile(
    rf'<rect x="{NUMBER}" y="{NUMBER}" width="{NUMBER}" height="{NUMBER}" fill="(#\w{{6}})"'
)
PATH = re.compile(r'<path fill="(#\w{6})" d="([^"]+)"')
SQUARE = re.compile(rf'M{NUMBER} {NUMBER}h{NUMBER}v{NUMBER}h-\d+z')


def boxes(svg):
    """Every (x, y, width, height, colour) in the drawing, in the order they are drawn."""
    found = [(m.start(), [(*map(int, m.groups()[:4]), m[5])]) for m in RECT.finditer(svg)]
    for m in PATH.finditer(svg):
        squares = SQUARE.findall(m[2])
        assert len(squares) == m[2].count('M'), 'a path with something else than squares in it'
        found.append((m.start(), [(*map(int, square), m[1]) for square in squares]))
    return [box for _, group in sorted(found) for box in group]


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


def png(svg, scale=1):
    left, top, width, height = map(int, re.search(r'viewBox="([^"]+)"', svg)[1].split())
    pixels = [[bytes(4)] * width for _ in range(height)]
    for x, y, w, h, colour in boxes(svg):
        for row in range(y - top, y - top + h):
            for column in range(x - left, x - left + w):
                pixels[row][column] = bytes.fromhex(colour[1:]) + b'\xff'
    no_filter = b'\0'
    rows = (no_filter + b''.join(pixel * scale for pixel in row) for row in pixels)
    header = struct.pack('>IIBBBBB', width * scale, height * scale, 8, 6, 0, 0, 0)
    return (
        b'\x89PNG\r\n\x1a\n'
        + chunk(b'IHDR', header)
        + chunk(b'IDAT', zlib.compress(b''.join(row * scale for row in rows), 9))
        + chunk(b'IEND', b'')
    )


if __name__ == '__main__':
    source, target = sys.argv[1:3]
    scale = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    with open(source) as svg, open(target, 'wb') as out:
        out.write(png(svg.read(), scale))
