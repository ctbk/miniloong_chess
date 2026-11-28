"""Fast check: the desktop's shared rasterizer exactly matches Leaf's PNG."""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

root = Path(__file__).resolve().parents[1]
png = (root / "packaging/leaf/icon.png").read_bytes()
assert png[:8] == b"\x89PNG\r\n\x1a\n"
assert struct.unpack_from(">IIBBBBB", png, 16) == (256, 256, 8, 6, 0, 0, 0)
position, compressed = 8, b""
while position < len(png):
    length = struct.unpack_from(">I", png, position)[0]
    name, data = png[position+4:position+8], png[position+8:position+8+length]
    assert zlib.crc32(name + data) == struct.unpack_from(">I", png, position+8+length)[0]
    if name == b"IDAT":
        compressed += data
    position += length + 12
scanlines = zlib.decompress(compressed)
assert len(scanlines) == 256 * 1025
assert all(scanlines[y * 1025] == 0 for y in range(256))
pixels = b"".join(scanlines[y * 1025+1:(y+1) * 1025] for y in range(256))
desktop = subprocess.check_output([sys.argv[1], str(root / "assets/staunty/wP.svg")])
assert desktop == pixels, "Desktop and Leaf icon pixels differ"
print("Desktop and Leaf icons match exactly (256x256 RGBA)")
