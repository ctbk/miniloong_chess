#!/usr/bin/env python3
"""Wrap Chessground's unchanged mate path for our NanoSVG badge renderer (offline)."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def badge_svg():
    source = (ROOT / "assets/ui/chessground-glyph.ts").read_text()
    match = re.search(r"mate: composeGlyph\(\s*'([^']+)',\s*'([^']+)'", source)
    if not match:
        raise ValueError("Missing upstream mate glyph")
    color, path = match.groups()
    # NanoSVG does not implement feDropShadow. Use the same layered shadow,
    # inset circle and top-right placement as the existing success badge.
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="128" height="128" viewBox="0 0 128 128">
  <!-- Chessground mate glyph, GPL-3.0-or-later; see THIRD_PARTY.md. -->
  <circle cx="64" cy="68" r="50" fill="#000" opacity=".06"/>
  <circle cx="64" cy="67" r="48" fill="#000" opacity=".08"/>
  <circle cx="64" cy="66" r="46" fill="#000" opacity=".12"/>
  <g transform="translate(18 16) scale(.92)">
    <circle cx="50" cy="50" r="50" fill="{color}"/>
    {path}
  </g>
</svg>
'''


if __name__ == "__main__":
    (ROOT / "assets/ui/mate.svg").write_text(badge_svg())
