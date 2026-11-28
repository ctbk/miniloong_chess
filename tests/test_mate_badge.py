import hashlib
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from generate_mate_badge import badge_svg
from generate_outcome_badges import badge_svg as outcome_badge_svg


class MateBadgeTests(unittest.TestCase):
    def test_offline_regeneration_and_provenance(self):
        self.assertEqual((ROOT / "assets/ui/mate.svg").read_text(), badge_svg())
        lock = json.loads((ROOT / "sources.lock.json").read_text())
        for name in ("assets/ui/chessground-glyph.ts", "assets/ui/chessground.LICENSE"):
            self.assertEqual(hashlib.sha256((ROOT / name).read_bytes()).hexdigest(), lock[name]["sha256"])
        self.assertIn('stroke-width="8"', badge_svg())
        self.assertIn('fill="#df5353"', badge_svg())

    def test_outcome_badges_use_pinned_lichess_glyphs(self):
        for solved, name, color in ((True, "puzzle-success", "#22ac38"),
                                    (False, "puzzle-failure", "#df5353")):
            svg = outcome_badge_svg(solved)
            self.assertEqual((ROOT / f"assets/ui/{name}.svg").read_text(), svg)
            self.assertIn(f'fill="{color}"', svg)
            self.assertIn('<path fill="#fff"', svg)
            self.assertIn("GPL-3.0-or-later", svg)
