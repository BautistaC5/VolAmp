"""Genera app.ico (ecualizador pixelado). Solo hace falta para cambiar el icono."""
import struct, os
def pixel(x, y):
    if x in (0, 15) or y in (0, 15): return (0x9A, 0x9A, 0xBC) if x == 0 or y == 0 else (0x30, 0x30, 0x48)
    if x in (1, 14) or y in (1, 14): return (0x36, 0x36, 0x4E)
    bar = {3: 6, 4: 6, 6: 10, 7: 10, 9: 8, 10: 8, 12: 4}.get(x)
    if bar and 13 - y < bar and y <= 12:
        k = 13 - y
        return (0xF0, 0x40, 0x20) if k >= 9 else (0xE8, 0xD8, 0x20) if k >= 6 else (0x00, 0xE8, 0x20)
    return (8, 12, 8)
images = []
for size in (16, 24, 32, 48, 256):
    data = b"".join(bytes(pixel(x*16//size, y*16//size)[::-1]) + b"\xff" for y in reversed(range(size)) for x in range(size))
    mask = b"\0" * (((size + 31)//32*4) * size)
    images.append((size, struct.pack("<IiiHHIIiiII", 40, size, size*2, 1, 32, 0, len(data)+len(mask), 0, 0, 0, 0) + data + mask))
out, off = struct.pack("<HHH", 0, 1, len(images)), 6 + 16*len(images)
for s, d in images:
    out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(d), off); off += len(d)
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "app.ico"), "wb").write(out + b"".join(d for _, d in images))
