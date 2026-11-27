"""A test .bmp_xbox (RndBitmap rev 1, little-endian header, DXT1, no mips, blocks in linear
order, 16-bit words byte-swapped) for the smoke test.
usage: make_portrait.py <out.bmp_xbox> <r,g,b | pattern> [width] [height]
pattern: four colour quadrants (red top left, green top right, blue bottom left,
white bottom right) with black lines every eighth, to show tiling and orientation."""
import struct
import sys

QUADS = [(220, 30, 30), (30, 200, 30), (30, 60, 230), (240, 240, 240)]

out = sys.argv[1]
w = int(sys.argv[3]) if len(sys.argv) > 3 else 128
h = int(sys.argv[4]) if len(sys.argv) > 4 else w


def c565(rgb):
    r, g, b = rgb
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def colour(bx, by):
    if sys.argv[2] != 'pattern':
        return tuple(int(c) for c in sys.argv[2].split(','))
    x, y = bx * 4, by * 4
    if x % (w // 8) < 4 or y % (h // 8) < 4:
        return (0, 0, 0)
    return QUADS[(y >= h // 2) * 2 + (x >= w // 2)]


blocks = bytearray()
for by in range(h // 4):
    for bx in range(w // 4):
        c = c565(colour(bx, by))
        blocks += struct.pack('>HHI', c, c, 0)  # big-endian words = the Xbox's swapped DXT1
header = struct.pack('<BBIBHHH', 1, 4, 8, 0, w, h, w * 4 // 8).ljust(32, b'\0')
open(out, 'wb').write(header + blocks)
print(out, w, h)
