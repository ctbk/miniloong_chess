#!/usr/bin/env python3
"""Encode the host rasterizer's RGBA output as a transparent 256px Leaf PNG."""
import argparse
from pathlib import Path
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[1]


def generate(rasterizer, output):
    pixels = subprocess.check_output([str(rasterizer.resolve()), str(ROOT / "assets/staunty/wP.svg")])
    size = 256
    if len(pixels) != size * size * 4:
        raise ValueError("Expected 256x256 RGBA raster")

    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    scanlines = b"".join(b"\0" + pixels[y * size * 4:(y + 1) * size * 4] for y in range(size))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(scanlines, 9)) + chunk(b"IEND", b"")
    output.write_bytes(png)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rasterizer", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    generate(args.rasterizer, args.output)
