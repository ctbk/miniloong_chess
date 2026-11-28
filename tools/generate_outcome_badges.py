#!/usr/bin/env python3
"""Extract Chessground's puzzle feedback badges from the pinned local source."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def badge_svg(solved):
    source = (ROOT / "assets/ui/chessground-glyph.ts").read_text()
    glyph = "✓" if solved else "✗"
    match = re.search(r"'" + glyph + r"': composeGlyph\(\s*'([^']+)',\s*'([^']+)'", source)
    if not match:
        raise ValueError(f"Missing upstream puzzle glyph: {glyph}")
    color, path = match.groups()
    # Keep the upstream circle and white glyph unchanged. The list/detail badge
    # uses the whole view box; omit the board-specific placement and SVG shadow.
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="128" height="128" viewBox="0 0 100 100">
  <!-- Chessground puzzle feedback glyph, GPL-3.0-or-later; see THIRD_PARTY.md. -->
  <circle cx="50" cy="50" r="50" fill="{color}"/>
  {path}
</svg>
'''


if __name__ == "__main__":
    for solved, name in ((True, "puzzle-success"), (False, "puzzle-failure")):
        (ROOT / f"assets/ui/{name}.svg").write_text(badge_svg(solved))
