#!/usr/bin/env python3
"""Convert a binary PPM (P6) to PNG without extra libraries. Usage: ppm2png.py in.ppm out.png"""
import struct
import sys
import zlib


def main():
    data = open(sys.argv[1], "rb").read()
    parts = data.split(None, 4)
    if parts[0] != b"P6":
        sys.exit("not a P6 file")
    w, h, maxv = int(parts[1]), int(parts[2]), int(parts[3])
    pix = parts[4]
    rows = b"".join(b"\0" + pix[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(rows, 9))
    png += chunk(b"IEND", b"")
    open(sys.argv[2], "wb").write(png)
    print(f"{sys.argv[2]}: {w}x{h}")


if __name__ == "__main__":
    main()
