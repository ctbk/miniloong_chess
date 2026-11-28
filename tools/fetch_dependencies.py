#!/usr/bin/env python3
"""Fetch pinned upstream sources and artwork; no package installs required."""
from pathlib import Path
from urllib.request import urlopen
import hashlib
import json

ROOT = Path(__file__).resolve().parents[1]
LILA = "7a2ebe7c363eedf1b2b46d2ab4573dc5e9cae463"
CHESS = "53e6a841dcda7059a2af363d85f785ef1817304a"
NANOSVG = "239e102ec2c691f2902e20ace2ed36ee4a35cfe6"
STB = "a7d4c2175630e1ea5b6f8dd00ab96fed0b97b96d"
NOTO = "ffebf8c1ee449e544955a7e813c54f9b73848eac"


def main():
    files = {
        "vendor/chess.hpp": ("Disservin/chess-library", CHESS, "include/chess.hpp"),
        "vendor/chess.LICENSE": ("Disservin/chess-library", CHESS, "LICENSE"),
        "vendor/nanosvg.h": ("memononen/nanosvg", NANOSVG, "src/nanosvg.h"),
        "vendor/nanosvgrast.h": ("memononen/nanosvg", NANOSVG, "src/nanosvgrast.h"),
        "vendor/nanosvg.LICENSE": ("memononen/nanosvg", NANOSVG, "LICENSE.txt"),
        "vendor/stb_easy_font.h": ("nothings/stb", STB, "stb_easy_font.h"),
        "vendor/stb_truetype.h": ("nothings/stb", STB, "stb_truetype.h"),
        "vendor/stb.LICENSE": ("nothings/stb", STB, "LICENSE"),
        "assets/fonts/NotoSans-Condensed.ttf": ("notofonts/noto-fonts", NOTO, "hinted/ttf/NotoSans/NotoSans-Condensed.ttf"),
        "assets/fonts/OFL.txt": ("notofonts/noto-fonts", NOTO, "LICENSE"),
        "assets/lichess-COPYING.md": ("lichess-org/lila", LILA, "COPYING.md"),
        "assets/lichess-LICENSE": ("lichess-org/lila", LILA, "LICENSE"),
    }
    for color in "wb":
        for piece in "PNBRQK":
            path = f"public/piece/staunty/{color}{piece}.svg"
            files[f"assets/staunty/{color}{piece}.svg"] = ("lichess-org/lila", LILA, path)
    manifest = {}
    for target, (repo, revision, source) in files.items():
        url = f"https://raw.githubusercontent.com/{repo}/{revision}/{source}"
        dest = ROOT / target
        dest.parent.mkdir(parents=True, exist_ok=True)
        if not dest.exists():
            dest.write_bytes(urlopen(url, timeout=60).read())
        manifest[target] = {"url": url, "sha256": hashlib.sha256(dest.read_bytes()).hexdigest()}
        print(target)
    (ROOT / "sources.lock.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    main()
