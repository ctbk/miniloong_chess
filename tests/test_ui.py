"""Headless integration tests against the actual executable and SDL event loop."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import sqlite3
from datetime import date
from contextlib import closing
from tools.puzzle_db import tsv_rows, write_database

ROOT = Path(__file__).resolve().parents[1]
BINARY = os.environ.get("POCKET_CHESS_BINARY")


class Script:
    def __init__(self, white=True, controller=True):
        self.lines = []
        self.white = white
        self.x, self.y = (4, 4) if white else (3, 3)
        self.visible = False
        self.controller = controller

    def action(self, action, confirm_skip=False):
        buttons = {"up": "dpup", "down": "dpdown", "left": "dpleft", "right": "dpright",
                   "confirm": "a", "cancel": "b", "next": "rightshoulder", "retry": "leftshoulder"}
        keys = {"up": "Up", "down": "Down", "left": "Left", "right": "Right",
                "confirm": "Return", "cancel": "Backspace", "next": "n", "retry": "r"}
        self.lines.append(("button " + buttons[action]) if self.controller else ("key " + keys[action]))
        if action == "next" and confirm_skip:
            self.lines.append(("button " + buttons[action]) if self.controller else ("key " + keys[action]))
        if action in ("next", "retry"):
            self.visible = False

    def expect(self, name, value):
        self.lines.append(f"expect {name} {value}")

    def go(self, square):
        if not self.visible:
            # First direction activates the fixed e4 cursor; it does not move.
            self.action("left")
            self.visible = True
            self.x, self.y = (4, 4) if self.white else (3, 3)
        file, rank = ord(square[0]) - ord('a'), int(square[1]) - 1
        x, y = (file, 7 - rank) if self.white else (7 - file, rank)
        for _ in range(abs(x - self.x)):
            self.action("right" if x > self.x else "left")
        for _ in range(abs(y - self.y)):
            self.action("down" if y > self.y else "up")
        self.x, self.y = x, y
        self.expect("cursor", square)

    def move(self, uci):
        self.go(uci[:2])
        self.action("confirm")
        self.expect("selected", uci[:2])
        self.go(uci[2:4])
        self.action("confirm")
        if len(uci) == 5:
            for _ in range("qrbn".index(uci[4])):
                self.action("right")
            self.action("confirm")


@unittest.skipUnless(BINARY and os.environ.get("POCKET_CHESS_FULL_TESTS") == "1",
                     "Full UI tests are opt-in: run make check-full")
class UIAppTestCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.binary = str((ROOT / BINARY).resolve())
        cls.artifacts = (ROOT / os.environ.get("POCKET_CHESS_ARTIFACTS", "build/test-artifacts")
                         / cls.__name__)
        cls.artifacts.mkdir(parents=True, exist_ok=True)
        cls.catalog = cls.artifacts / "sample.sqlite3"
        write_database(tsv_rows(ROOT / "data/sample.tsv"), cls.catalog)

    def run_app(self, arguments, success=True, environment=None, production_defaults=False):
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        if environment:
            env.update(environment)
        # Driver/backend is explicit; no display, audio, controller, or device needed.
        # Older presentation scripts intentionally use catalog traversal. New
        # default-selection tests below exercise normal ID/unattempted browsing.
        selection = [] if production_defaults else ["--all-puzzles", "--order", "catalog"]
        result = subprocess.run([self.binary, "--software", "--pack", str(self.catalog), *selection, *arguments], cwd=ROOT, env=env,
                                capture_output=True, text=True, timeout=30)
        if success:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def replay(self, script, pack=None, success=True, screenshot=None, arguments=None, production_defaults=False):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            folder = Path(folder)
            replay = folder / "input.replay"
            replay.write_text("\n".join(script.lines) + "\n")
            arguments = [*(arguments or []), "--replay", str(replay)]
            if pack:
                path = folder / "puzzles.sqlite3"
                write_database((line.split("\t") for line in pack.splitlines() if line), path)
                arguments += ["--pack", str(path)]
            if screenshot:
                arguments += ["--screenshot", str(self.artifacts / screenshot)]
            return self.run_app(arguments, success, production_defaults=production_defaults)


class UIMenusTests(UIAppTestCase):
    def test_rating_trend_toggle_navigation_and_gradient(self):
        import math
        from datetime import timedelta
        today = date.today()
        for controller in (False, True):
            for shape in ("empty", "single", "flat", "curve", "gap"):
                with self.subTest(controller=controller, shape=shape), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                    history = Path(folder) / "history.sqlite3"
                    initialize = Script()
                    initialize.expect("screen", "puzzle")
                    self.replay(initialize, arguments=["--progress", str(history)])
                    count = {"empty": 0, "single": 1, "flat": 12, "curve": 60, "gap": 3}[shape]
                    with closing(sqlite3.connect(history)) as db:
                        for i in range(count):
                            day = today - timedelta(days=[21, 7, 0][i] if shape == "gap" else (count-1-i)*3)
                            rating = 1500 if shape != "curve" else 1300+i*4+70*math.sin(i/5)
                            for offset in (-10, 10):
                                db.execute("INSERT INTO activity(puzzle_id,attempted_at,local_day,solved,player_rating,first_attempt) VALUES(?,0,?,1,?,0)",
                                           (f"trend-{i}-{offset}", day.toordinal(), rating+offset))
                        db.commit()
                    script = Script(controller=controller)
                    next_tab = "button rightshoulder" if controller else "key PageDown"
                    previous_tab = "button leftshoulder" if controller else "key PageUp"
                    script.lines = ["button back" if controller else "key Tab",
                                    "button dpup" if controller else "key Up",
                                    "button dpup" if controller else "key Up",
                                    "button a" if controller else "key Return",
                                    "expect screen calendar", "expect rating-trend false", next_tab,
                                    "expect rating-trend true", "expect screen rating",
                                    f"expect trend-day {today.isoformat() if count else 'none'}"]
                    path = self.artifacts / f"rating-trend-{shape}-{controller}.bmp"
                    script.lines.append(f"snapshot {path}")
                    script.action("left")
                    expected = (today-timedelta(days=3)).isoformat() if count > 1 else today.isoformat() if count else "none"
                    if shape == "gap":
                        expected = (today-timedelta(days=7)).isoformat()
                    script.expect("trend-day", expected)
                    if shape == "flat":
                        # The last inserted snapshot is 1510, not the old 1500 average.
                        script.expect("trend-rating", "1510")
                    script.lines += [previous_tab, "expect rating-trend false", "expect screen calendar",
                                     next_tab, "expect rating-trend true"]
                    script.action("cancel")
                    script.expect("screen", "more")
                    self.replay(script, arguments=["--progress", str(history), *(["--handheld"] if controller else [])])
                    if count > 1:
                        data = path.read_bytes()
                        start = struct.unpack_from("<I", data, 10)[0]
                        colors = {data[start+((719-y)*960+x)*4:start+((719-y)*960+x)*4+3]
                                  for y in range(220, 510) for x in range(130, 895)}
                        self.assertGreater(len(colors), 40, "Gradient has many distinct shades, not a solid fill")
                        if shape == "gap":
                            def column_colors(x):
                                return {data[start+((719-y)*960+x)*4:start+((719-y)*960+x)*4+3]
                                        for y in range(220, 510)}
                            self.assertEqual(len(column_colors(380)), 2,
                                             "Fourteen-day gap has only panel and grid, no curve or fill")
                            self.assertGreater(len(column_colors(770)), 40,
                                               "Exactly seven-day gap retains curve and gradient")

    def test_options_tagline_removed(self):
        script = Script()
        script.lines = ["key Tab", "expect screen more", "expect options-puzzles Puzzles: All themes, All ratings"]
        self.replay(script, arguments=["--progress", ":memory:"], screenshot="options-order.bmp")
        data = (self.artifacts / "options-order.bmp").read_bytes()
        offset = struct.unpack_from("<I", data, 10)[0]
        colors = {data[offset + ((719-y)*960+x)*4:offset + ((719-y)*960+x)*4+3]
                  for y in range(90, 124) for x in range(48, 700)}
        self.assertEqual(len(colors), 1, "The old Options tagline area is empty")

    def test_sounds_screen_has_no_helper_or_direction_text(self):
        for controller in (False, True):
            script = Script(controller=controller)
            script.lines.append("button back" if controller else "key Tab")
            for _ in range(4):
                script.action("down")
            script.action("confirm")
            script.expect("screen", "sounds")
            script.action("down")
            screenshot = f"sounds-minimal-{controller}.bmp"
            self.replay(script, arguments=["--handheld" if controller else "--desktop"], screenshot=screenshot)
            data = (self.artifacts / screenshot).read_bytes()
            offset = struct.unpack_from("<I", data, 10)[0]
            colors = {data[offset + ((719-y)*960+x)*4:offset + ((719-y)*960+x)*4+3]
                      for y in range(400, 660) for x in range(48, 912)}
            self.assertEqual(len(colors), 1, "Sounds has no helper text or direction instructions below its settings")

    def test_puzzle_database_theme_selection(self):
        for controller in (False, True):
            script = Script(controller=controller)
            script.expect("puzzle", "00sHx")
            script.lines.append("button back" if controller else "key Tab")
            script.action("down")
            script.action("confirm")
            script.expect("screen", "database")
            script.expect("database-counts", "10 0 2")
            script.expect("database-selection-count", "10 10 10")
            script.expect("database-themes", "all")
            script.lines.append(f"snapshot {self.artifacts / f'puzzle-database-{controller}.bmp'}")
            script.action("confirm")
            script.expect("screen", "themes")
            script.expect("theme-columns", "3")
            script.action("down")  # advancedPawn, first token in catalog order.
            script.action("confirm")
            script.expect("database-themes", "advancedPawn")
            script.expect("database-selection-count", "1 1 1")
            script.action("right")
            script.action("confirm")
            script.expect("database-themes", "advancedPawn advantage")
            script.action("right")
            script.action("confirm")
            script.expect("database-themes", "advancedPawn advantage attraction")
            script.action("confirm")
            script.action("left")
            script.action("confirm")
            script.action("left")
            script.expect("database-themes", "advancedPawn")
            script.lines.append(f"snapshot {self.artifacts / f'puzzle-themes-{controller}.bmp'}")
            script.action("cancel")
            script.expect("screen", "database")
            script.expect("database-counts", "1 0 0")
            script.action("cancel")
            script.expect("screen", "more")
            script.expect("options-puzzles", "Puzzles: 1 theme, All ratings")
            script.lines.append("button back" if controller else "key Tab")
            script.expect("puzzle", "00sHx")
            script.expect("solved", "false")
            script.expect("attempted", "false")
            script.action("next", confirm_skip=True)
            script.expect("puzzle", "001w5")
            self.replay(script, arguments=["--progress", ":memory:", "--handheld" if controller else "--desktop"],
                        screenshot=f"puzzle-database-filter-{controller}.bmp")

    def test_persistent_theme_filters_do_not_rate_first_attempts(self):
        for solved in (False, True):
            with self.subTest(solved=solved), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                progress = Path(folder) / "history.sqlite3"
                arguments = ["--progress", str(progress)]
                script = Script()
                script.lines = ["key Tab", "key Down", "key Return", "key Return",
                                "key Down", "key Return", "expect database-themes advancedPawn", "key Tab"]
                script.action("next", confirm_skip=True)
                script.expect("puzzle", "001w5")
                self.replay(script, arguments=arguments)
                with closing(sqlite3.connect(progress)) as db:
                    rating = db.execute("SELECT rating,rd,volatility,calibrating FROM player_state").fetchone()
                resumed = Script()
                resumed.expect("puzzle", "001w5")
                resumed.lines.extend(["key Tab", "key Down", "key Return", "expect screen database", "expect database-themes advancedPawn", "key Tab"])
                if solved:
                    resumed.move("c2h7")
                    resumed.move("g7g8q")
                    resumed.expect("solved", "true")
                else:
                    resumed.action("next", confirm_skip=True)
                self.replay(resumed, arguments=arguments)
                with closing(sqlite3.connect(progress)) as db:
                    self.assertEqual(db.execute("SELECT rating,rd,volatility,calibrating FROM player_state").fetchone(), rating)
                    self.assertEqual(db.execute("SELECT attempts,successes FROM progress WHERE puzzle_id='001w5'").fetchone(), (1, int(solved)))

    def test_rating_filter_persists_and_can_be_cleared(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "history.sqlite3"
            flags = ["--progress", str(progress)]
            script = Script()
            script.expect("puzzle", "00sHx")
            script.action("next", confirm_skip=True)
            script.expect("puzzle", "00sHx")
            self.replay(script, arguments=[*flags, "--min-rating", "1700", "--max-rating", "1800"])
            with closing(sqlite3.connect(progress)) as db:
                rating = db.execute("SELECT rating,rd,volatility,calibrating FROM player_state").fetchone()
                # Rating-range limits do not exempt a first-attempt failure.
                self.assertLess(rating[0], 1500)
                self.assertLess(rating[1], 350)
            self.replay(script, arguments=flags)
            with closing(sqlite3.connect(progress)) as db:
                # The persisted range still applies, but a retry is unrated.
                self.assertEqual(db.execute("SELECT rating,rd,volatility,calibrating FROM player_state").fetchone(), rating)
                self.assertEqual(db.execute("SELECT minimum_rating,maximum_rating FROM preferences").fetchone(), (1700,1800))
                self.assertEqual(db.execute("SELECT attempts FROM progress WHERE puzzle_id='00sHx'").fetchone(), (2,))
            cleared = Script()
            # The rated failure shifts the adaptive target; clearing the range
            # presents a different unseen puzzle rather than the old nearest draw.
            cleared.lines = ["key Tab", "key Down", "key Return", "expect database-counts 10 1 1"]
            self.replay(cleared, arguments=[*flags, "--theme", "", "--min-rating", "0", "--max-rating", "4000"])
            with closing(sqlite3.connect(progress)) as db:
                self.assertEqual(db.execute("SELECT minimum_rating,maximum_rating,puzzle_themes FROM preferences").fetchone(), (0,4000,""))

    def test_rating_picker_filters_persists_and_resets(self):
        for controller in (False, True):
            with self.subTest(controller=controller), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                progress = Path(folder) / "history.sqlite3"
                flags = ["--progress", str(progress), "--handheld" if controller else "--desktop"]
                script = Script(controller=controller)
                script.lines.append("button back" if controller else "key Tab")
                script.action("down")
                script.action("confirm")
                script.action("down")
                script.action("confirm")
                script.expect("screen", "ratings")
                script.action("down")
                for _ in range(21):
                    script.action("right")
                script.action("down")
                for _ in range(25):
                    script.action("left")
                script.expect("database-ratings", "1500 1550")
                script.expect("rating-selection-count", "2 2 2")
                script.lines.append(f"snapshot {self.artifacts / f'puzzle-ratings-{controller}.bmp'}")
                script.action("cancel")
                script.expect("screen", "database")
                script.expect("database-counts", "2 0 2")
                script.expect("database-selection-count", "10 2 2")
                script.action("up")
                script.action("confirm")
                script.expect("screen", "themes")
                script.expect("database-selection-count", "10 2 2")
                script.action("down")
                script.action("confirm")
                script.expect("database-selection-count", "1 0 0")  # Advanced pawn does not intersect 1500-1550.
                script.action("cancel")
                script.action("down")
                script.action("confirm")
                script.expect("screen", "ratings")
                script.expect("rating-selection-count", "2 0 0")
                script.action("cancel")
                script.action("up")
                script.action("confirm")
                script.action("up")
                script.action("confirm")  # Restore All themes without clearing the rating range.
                script.expect("database-selection-count", "10 2 2")
                script.lines.append("button back" if controller else "key Tab")
                script.expect("puzzle", "00sHx")
                script.expect("attempted", "false")
                script.action("next", confirm_skip=True)
                script.expect("puzzle", "0000D")
                self.replay(script, arguments=flags)
                with closing(sqlite3.connect(progress)) as db:
                    rating = db.execute("SELECT rating,rd,volatility,calibrating FROM player_state").fetchone()
                    self.assertEqual(db.execute("SELECT minimum_rating,maximum_rating FROM preferences").fetchone(), (1500,1550))
                resumed = Script(white=False, controller=controller)
                resumed.expect("puzzle", "0000D")
                resumed.move("f8d8")
                resumed.move("f6d8")
                resumed.expect("solved", "true")
                self.replay(resumed, arguments=flags)
                with closing(sqlite3.connect(progress)) as db:
                    updated = db.execute("SELECT rating,rd,volatility,calibrating FROM player_state").fetchone()
                    # A first-attempt solve remains rated with only rating limits.
                    self.assertGreater(updated[0], rating[0])
                    self.assertLess(updated[1], rating[1])
                    self.assertEqual(db.execute("SELECT attempts,successes FROM progress WHERE puzzle_id='0000D'").fetchone(), (1,1))
                reset = Script(controller=controller)
                reset.lines.append("button back" if controller else "key Tab")
                reset.expect("options-puzzles", "Puzzles: All themes, 1500-1550")
                reset.action("down")
                reset.action("confirm")
                reset.expect("database-selection-count", "10 2 1")
                reset.action("down")
                reset.action("confirm")
                reset.expect("rating-selection-count", "2 2 1")
                reset.action("confirm")
                reset.expect("database-ratings", "0 4000")
                reset.expect("rating-selection-count", "10 10 8")
                reset.action("cancel")
                reset.expect("screen", "database")
                reset.action("cancel")
                reset.expect("options-puzzles", "Puzzles: All themes, All ratings")
                self.replay(reset, arguments=flags)
                with closing(sqlite3.connect(progress)) as db:
                    self.assertEqual(db.execute("SELECT minimum_rating,maximum_rating FROM preferences").fetchone(), (0,4000))

    def test_theme_columns_wrap_long_labels(self):
        rows = list(tsv_rows(ROOT / "data/sample.tsv"))
        rows[0][-1] += " capturingDefender exceptionallyLongCatalogThemeName"
        script = Script()
        script.lines = ["key Tab", "key Down", "key Return", "key Return", "expect theme-columns 3"]
        self.replay(script, pack="\n".join("\t".join(row) for row in rows), arguments=["--progress", ":memory:"],
                    screenshot="puzzle-themes-long-labels.bmp")
        themes = sorted(set(" ".join(row[-1] for row in rows).split()))
        index = themes.index("exceptionallyLongCatalogThemeName")
        x, y = 48 + (index % 3)*292, 200 + (index // 3)*44
        data = (self.artifacts / "puzzle-themes-long-labels.bmp").read_bytes()
        offset = struct.unpack_from("<I", data, 10)[0]
        def ink(left, top, right, bottom):
            return any(data[offset + ((719-py)*960+px)*4:offset + ((719-py)*960+px)*4+3] == bytes((173,162,140))
                       for py in range(top, bottom) for px in range(left, right))
        self.assertTrue(ink(x+20, y+2, x+268, y+20), "First line of long label is visible")
        self.assertTrue(ink(x+20, y+28, x+268, y+40), "Long label wraps to a second line inside its column")

    def test_calendar_weekday_labels_are_readable(self):
        for handheld in (False, True):
            with self.subTest(handheld=handheld):
                script = Script()
                script.lines = ["key h", "key Right", "key Right", "key Return", "key Tab", "key Up", "key Up", "key Return", "expect screen calendar"]
                path = self.artifacts / f"calendar-weekday-labels-{handheld}.bmp"
                self.replay(script, arguments=["--handheld" if handheld else "--desktop"], screenshot=path)
                data = path.read_bytes()
                offset = struct.unpack_from("<I", data, 10)[0]
                panel_top, weekday_label_inset, day_spacing = 156, 24, 27
                monday_top = panel_top + weekday_label_inset
                sunday_top = monday_top + 6 * day_spacing
                for top in (monday_top, sunday_top):
                    ink = []
                    for y in range(top, top + 20):
                        for x in range(70, 96):
                            position = offset + ((719-y)*960+x)*4
                            if data[position:position+3] == bytes((173, 162, 140)):
                                ink.append((x, y))
                    self.assertTrue(ink)
                    self.assertGreaterEqual(max(y for _, y in ink) - min(y for _, y in ink) + 1, 10)
                    # Condensed weekday glyphs retain at least six solid-ink columns.
                    self.assertGreaterEqual(max(x for x, _ in ink) - min(x for x, _ in ink) + 1, 6)


class UIPresentationTests(UIAppTestCase):
    def test_player_rating_and_adaptive_start(self):
        script = Script(white=False)
        script.expect("player-rating", "calibrating")
        path = self.artifacts / "player-rating.bmp"
        self.replay(script, arguments=["--progress", ":memory:"], screenshot=path, production_defaults=True)
        data = path.read_bytes()
        offset = struct.unpack_from("<I", data, 10)[0]
        # Streak and both ratings occupy separate rows above the turn prompt.
        for top in (24, 60, 84):
            region = [data[offset + ((719-y)*960+x)*4:offset + ((719-y)*960+x)*4+4]
                      for y in range(top, top + 14) for x in range(738, 938)]
            self.assertGreater(len(set(region)), 1)

    def test_adjust_puzzle_rating_always_visible(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        for handheld in (False, True):
            with self.subTest(handheld=handheld):
                paths = {name: self.artifacts / f"puzzle-rating-{handheld}-{name}.bmp"
                         for name in ("initial", "wrong", "solved", "retry", "demo")}
                script = Script()

                def snapshot(name):
                    script.lines += ["expect animation idle", f"snapshot {paths[name]}"]

                snapshot("initial")
                script.move("a2b3")
                snapshot("wrong")
                script.move("a2e6")
                script.move("f7f8")
                snapshot("solved")
                script.action("retry")
                snapshot("retry")
                script.lines += ["key y", "key Right", "key Right", "key Return", "key Return", "key Return"]
                snapshot("demo")
                self.replay(script, pack="\t".join(row),
                            arguments=["--progress", ":memory:", "--handheld" if handheld else "--desktop"])

                def rating_pixels(path):
                    data = path.read_bytes()
                    offset = struct.unpack_from("<I", data, 10)[0]
                    return b"".join(data[offset + ((719-y)*960+738)*4:
                                         offset + ((719-y)*960+960)*4] for y in range(84, 100))

                initial = rating_pixels(paths["initial"])
                for name in ("wrong", "retry", "demo", "solved"):
                    self.assertEqual(initial, rating_pixels(paths[name]), name)

    def test_themes_reveal_only_after_final_landing(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        row[0] = "themes-13-fixture"
        row[4] = ("advancedPawn attraction crushing deflection discoveredAttack discoveredCheck "
                  "exposedKing intermezzo kingsideAttack middlegame promotion sacrifice veryLong")
        displayed = []
        for handheld in (False, True):
            for demonstration in (False, True):
                with self.subTest(handheld=handheld, demonstration=demonstration):
                    paths = {name: self.artifacts / f"themes-{handheld}-{demonstration}-{name}.bmp"
                             for name in ("initial", "moving", "complete", "reset")}
                    script = Script(controller=handheld)
                    script.lines = ["expect animation idle", "expect headline White to move",
                                    "expect themes-visible false", f"snapshot {paths['initial']}"]
                    if demonstration:
                        script.lines += ["key h", "key Right", "key Right", "key Return", "key Return",
                                         "expect animation idle", "expect headline Solution shown", "expect themes-visible false"]
                    else:
                        script.move("a2e6")
                        script.lines += ["expect headline Correct, keep going"]
                        script.go("f7"); script.action("confirm"); script.go("f8")
                    script.lines += ["button-down a" if handheld else "key-down Return",
                                     "expect-now headline " + ("Solution shown" if demonstration else "Correct, keep going"),
                                     "expect-now themes-visible false", f"snapshot {paths['moving']}",
                                     "button-up a" if handheld else "key-up Return", "expect animation idle",
                                     "expect themes-visible true", "expect headline " + ("Completed" if demonstration else "Solved!"),
                                     f"snapshot {paths['complete']}"]
                    script.action("retry")
                    script.lines += ["expect themes-visible false", "expect headline White to move", f"snapshot {paths['reset']}"]
                    script.action("next", confirm_skip=True)
                    script.lines += ["expect themes-visible false"]
                    self.replay(script, pack="\t".join(row), arguments=["--handheld" if handheld else "--desktop"])

                    def region(path, top, height):
                        data = path.read_bytes()
                        offset = struct.unpack_from("<I", data, 10)[0]
                        return b"".join(data[offset+((719-y)*960+738)*4:offset+((719-y)*960+942)*4]
                                        for y in range(top, top+height))

                    hidden = region(paths["initial"], 156, 40)
                    self.assertEqual(hidden, region(paths["moving"], 156, 40))
                    self.assertEqual(hidden, region(paths["reset"], 156, 40))
                    self.assertNotEqual(hidden, region(paths["complete"], 156, 40))
                    for index in range(2):
                        pixels = region(paths["complete"], 156+index*26, 14)
                        self.assertGreater(len(set(pixels[i:i+4] for i in range(0,len(pixels),4))), 1,
                                           f"Wrapped paragraph line {index+1} must be rendered")
                    displayed.append(region(paths["complete"], 156, 40))
        self.assertTrue(all(image == displayed[0] for image in displayed), "Both profiles and play/demo show identical themes")

    def test_active_puzzle_survives_relaunch(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "progress.sqlite3"
            script = Script()
            script.lines = ["button rightshoulder", "button rightshoulder", "expect animation idle"]
            flags = ["--progress", str(progress)]
            self.replay(script, arguments=flags, production_defaults=True)
            with closing(sqlite3.connect(progress)) as db:
                active = db.execute("SELECT puzzle_id FROM player_state WHERE id=1").fetchone()[0]
                rating = db.execute("SELECT rating FROM player_state WHERE id=1").fetchone()[0]
                self.assertEqual(db.execute("SELECT attempts FROM progress WHERE puzzle_id=?", (active,)).fetchone(), (0,))
            script.lines = [f"expect puzzle {active}"]
            for _ in range(3):
                self.replay(script, arguments=flags, production_defaults=True)
            with closing(sqlite3.connect(progress)) as db:
                self.assertEqual(db.execute("SELECT rating FROM player_state WHERE id=1").fetchone()[0], rating)

    def test_calibration_hides_rating_and_delta(self):
        row = (ROOT / "data/sample.tsv").read_text().splitlines()[0].split("\t")
        row[3] = "1500"
        script = Script()
        script.expect("player-rating", "calibrating")
        script.move("a2e6")
        script.expect("streak", 0)
        script.move("f7f8")
        script.expect("streak", 1)
        script.expect("player-rating", "calibrating")
        script.action("retry")
        script.expect("player-rating", "calibrating")
        script.move("a2e6")
        script.move("f7f8")
        script.expect("player-rating", "calibrating")
        self.replay(script, pack="\t".join(row), arguments=["--progress", ":memory:"])

    def test_streak_fire_and_number_color(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        for handheld in (False, True):
            with self.subTest(handheld=handheld):
                before = self.artifacts / f"streak-zero-{handheld}.bmp"
                after = self.artifacts / f"streak-one-{handheld}.bmp"
                script = Script()
                script.lines = ["expect animation idle", "expect streak 0", f"snapshot {before}"]
                script.move("a2e6")
                script.move("f7f8")
                script.lines += ["expect streak 1", f"snapshot {after}"]
                self.replay(script, pack="\t".join(row),
                            arguments=["--progress", ":memory:", "--handheld" if handheld else "--desktop"])

                def pixels(path, left, right):
                    data = path.read_bytes()
                    offset = struct.unpack_from("<I", data, 10)[0]
                    return [tuple(data[offset + ((719-y)*960+x)*4:offset + ((719-y)*960+x)*4+3])
                            for y in range(18, 42) for x in range(left, right)]

                # BMP stores BGR. A one-day streak uses normal text, not red.
                red, white = (80, 83, 239), (242, 236, 230)
                self.assertNotIn(red, pixels(before, 738, 960))
                self.assertNotIn(red, pixels(after, 738, 960))
                self.assertIn(white, pixels(after, 738, 820), "Day streak label must retain normal text color")
                self.assertIn(white, pixels(after, 846, 859), "A one-day streak number must use normal text color")
                def flame_positions(path):
                    return [738 + index % 222 for index, (b, g, r) in enumerate(pixels(path, 738, 960))
                            if r > 180 and 90 < g < 230 and b < 100]
                self.assertFalse(flame_positions(before), "Zero streak must not show fire")
                flame = flame_positions(after)
                self.assertTrue(flame, "Positive streak must show fire")
                number = [738 + index % 222 for index, pixel in enumerate(pixels(after, 738, 960)) if pixel == white]
                self.assertGreater(min(flame), max(number), "Fire must appear to the right of the number")

    def test_streak_flame_day_states(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        today = date.today().toordinal()
        for handheld in (False, True):
            with self.subTest(handheld=handheld), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                progress = Path(folder) / "history.sqlite3"
                flags = ["--progress", str(progress), "--handheld" if handheld else "--desktop"]
                setup = Script()
                setup.expect("streak", 0)
                self.replay(setup, pack="\t".join(row), arguments=flags)
                paths = {}
                for state, day, length, expected in (("expired", today-2, 1, 0), ("future", today+1, 1, 0),
                                                     ("waiting", today-1, 1, 1)):
                    with closing(sqlite3.connect(progress)) as db, db:
                        db.execute("UPDATE player_state SET last_solved_day=?,length=? WHERE id=1", (day, length))
                    paths[state] = self.artifacts / f"streak-{state}-{handheld}.bmp"
                    script = Script()
                    script.expect("streak", expected)
                    self.replay(script, pack="\t".join(row), arguments=flags, screenshot=paths[state])
                script = Script()
                script.move("a2e6")
                script.move("f7f8")
                script.expect("streak", 2)
                paths["today"] = self.artifacts / f"streak-today-{handheld}.bmp"
                self.replay(script, pack="\t".join(row), arguments=flags, screenshot=paths["today"])

                def icon_pixels(path):
                    data = path.read_bytes()
                    offset = struct.unpack_from("<I", data, 10)[0]
                    return [tuple(data[offset + ((719-y)*960+x)*4:offset + ((719-y)*960+x)*4+3])
                            for y in range(18, 42) for x in range(880, 960)]

                for state, path in paths.items():
                    pixels = icon_pixels(path)
                    orange = sum(r > 180 and 90 < g < 230 and b < 100 for b, g, r in pixels)
                    gray = sum(b == g == r and r > 70 for b, g, r in pixels)
                    if state == "today":
                        self.assertGreater(orange, 10, "A clean solve today restores full-color fire")
                    elif state == "waiting":
                        self.assertEqual(orange, 0, "Yesterday's streak must not show colored fire")
                        self.assertGreater(gray, 10, "An unbroken streak awaiting today's solve shows grayscale fire")
                    else:
                        self.assertEqual(orange, 0, "Inactive streak must not show colored fire")
                        self.assertEqual(gray, 0, "Inactive streak must not show grayscale fire")

    def test_previously_failed_puzzle_does_not_extend_streak(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        for handheld in (False, True):
            with self.subTest(handheld=handheld), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                progress = Path(folder) / "history.sqlite3"
                flags = ["--progress", str(progress), "--handheld" if handheld else "--desktop"]
                failed = Script()
                failed.move("a2b3")
                self.replay(failed, pack="\t".join(row), arguments=flags)
                with closing(sqlite3.connect(progress)) as db, db:
                    db.execute("UPDATE player_state SET last_solved_day=?,length=2 WHERE id=1",
                               (date.today().toordinal()-1,))
                    rating = db.execute("SELECT rating,rd,volatility FROM player_state").fetchone()
                before = self.artifacts / f"streak-retry-before-{handheld}.bmp"
                after = self.artifacts / f"streak-retry-after-{handheld}.bmp"
                script = Script()
                script.lines = ["expect streak 2", f"snapshot {before}"]
                script.move("a2e6")
                script.move("f7f8")
                script.lines += ["expect streak 2", f"snapshot {after}"]
                self.replay(script, pack="\t".join(row), arguments=flags)

                def streak_pixels(path):
                    data = path.read_bytes()
                    offset = struct.unpack_from("<I", data, 10)[0]
                    return b"".join(data[offset + ((719-y)*960+738)*4:offset + ((719-y)*960+960)*4]
                                    for y in range(18, 42))

                self.assertEqual(streak_pixels(before), streak_pixels(after),
                                 "A clean retry must not extend the streak or turn its grayscale flame full color")
                with closing(sqlite3.connect(progress)) as db:
                    self.assertEqual(db.execute("SELECT rating,rd,volatility FROM player_state").fetchone(), rating)
                    self.assertEqual(db.execute("SELECT attempts,successes FROM progress WHERE puzzle_id=?", (row[0],)).fetchone(), (2, 1))
                    self.assertEqual(db.execute("SELECT last_solved_day,length FROM player_state").fetchone(),
                                     (date.today().toordinal()-1, 2))

    def test_streak_number_color_ranges(self):
        today = date.today().toordinal()
        white, yellow, orange, red = (242, 236, 230), (71, 224, 253), (60, 146, 251), (80, 83, 239)
        for handheld in (False, True):
            with self.subTest(handheld=handheld), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                progress = Path(folder) / "history.sqlite3"
                flags = ["--progress", str(progress), "--handheld" if handheld else "--desktop"]
                script = Script()
                script.expect("streak", 0)
                self.replay(script, arguments=flags)
                for length, color in ((0, white), (1, white), (2, white), (3, yellow), (6, yellow),
                                      (7, orange), (13, orange), (14, red), (100, red)):
                    with closing(sqlite3.connect(progress)) as db, db:
                        db.execute("UPDATE player_state SET last_solved_day=?,length=? WHERE id=1",
                                   (today if length else 0, length))
                    path = self.artifacts / f"streak-color-{length}-{handheld}.bmp"
                    script = Script()
                    script.expect("streak", length)
                    self.replay(script, arguments=flags, screenshot=path)
                    data = path.read_bytes()
                    offset = struct.unpack_from("<I", data, 10)[0]

                    def pixels(left, right):
                        return {tuple(data[offset + ((719-y)*960+x)*4:offset + ((719-y)*960+x)*4+3])
                                for y in range(24, 40) for x in range(left, right)}

                    # The condensed font places the first digit near x=847;
                    # keep this region clear of the label and adjacent flame.
                    number = pixels(846, 859)
                    self.assertIn(color, number, f"Streak {length} has the expected number color")
                    for other in {white, yellow, orange, red} - {color}:
                        self.assertNotIn(other, number)
                    self.assertIn(white, pixels(738, 840), "Day streak label must always keep normal text color")

    def test_player_rating_adjustment_colors(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        row[3] = "1500"
        for handheld in (False, True):
            for success in (False, True):
                with self.subTest(handheld=handheld, success=success), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                    path = self.artifacts / f"rating-color-{handheld}-{success}.bmp"
                    progress = Path(folder) / "progress.sqlite3"
                    setup = Script()
                    setup.expect("player-rating", "calibrating")
                    self.replay(setup, pack="\t".join(row), arguments=["--progress", str(progress)])
                    with closing(sqlite3.connect(progress)) as db, db:
                        db.execute("UPDATE player_state SET rd=100,calibrating=0")
                    script = Script()
                    if success:
                        script.move("a2e6")
                        script.move("f7f8")
                    else:
                        script.move("a2b3")
                    self.replay(script, pack="\t".join(row), screenshot=path,
                                arguments=["--progress", str(progress), "--handheld" if handheld else "--desktop"])
                    data = path.read_bytes()
                    offset = struct.unpack_from("<I", data, 10)[0]
                    colors = [tuple(data[offset + ((719-y)*960+x)*4:offset + ((719-y)*960+x)*4+3])
                              for y in range(60, 80) for x in range(738, 960)]
                    white, red, green = (242, 236, 230), (80, 83, 239), (128, 222, 74)
                    self.assertIn(white, colors, "Base player rating must retain normal text color")
                    self.assertIn(green if success else red, colors)
                    self.assertNotIn(red if success else green, colors)

    def test_puzzle_id_is_not_displayed(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        images = []
        for puzzle_id in (row[0], "hidden-puzzle-id"):
            row[0] = puzzle_id
            path = self.artifacts / f"id-{puzzle_id}.bmp"
            script = Script()
            script.lines = ["expect animation idle"]
            self.replay(script, pack="\t".join(row), screenshot=path, arguments=["--progress", ":memory:"])
            images.append(path.read_bytes())
        self.assertEqual(images[0], images[1], "Changing only puzzle ID must not affect displayed content")

    def test_explicit_id_selection_excludes_persisted_attempts(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "progress.sqlite3"
            script = Script()
            script.lines = ["expect puzzle 00008", "button rightshoulder", "button rightshoulder", "expect puzzle 0000D",
                            "expect animation idle", "button y", "button dpright", "button dpright", "button a", "expect assisted true",
                            "button rightshoulder", "expect puzzle 0000H"]
            self.replay(script, arguments=["--progress", str(progress), "--order", "id"], production_defaults=True)
            script.lines = ["expect puzzle 0000H", "button rightshoulder", "button rightshoulder", "expect puzzle 0008Q"]
            self.replay(script, arguments=["--progress", str(progress), "--order", "id"], production_defaults=True)
            with closing(sqlite3.connect(progress)) as db, db:
                self.assertEqual(db.execute("SELECT attempts,successes FROM progress WHERE puzzle_id='00008'").fetchone(), (1, 0))
                self.assertEqual(db.execute("SELECT attempts,successes FROM progress WHERE puzzle_id='0000D'").fetchone(), (1, 0))


class UIInputTests(UIAppTestCase):
    def test_solve_white_with_keyboard_and_controller(self):
        for controller in (False, True):
            with self.subTest(controller=controller):
                script = Script(controller=controller)
                script.expect("puzzle", "00sHx")
                script.expect("lastmove", "e8d7")
                script.expect("ply", 1)
                script.expect("checkmark", "none")
                script.expect("cursor", "e4")
                script.expect("cursor-visible", "false")
                script.go("a2")
                script.expect("cursor-visible", "true")
                script.action("confirm")
                script.action("cancel")
                script.expect("selected", "none")
                script.move("a2b3")  # legal but incorrect; must not advance
                script.expect("ply", 1)
                script.expect("solved", "false")
                script.expect("status", "Try another move")
                script.expect("fen", "q5nr/1ppknQpp/3p4/1P2p3/4P3/B1PP1b2/B5PP/5K2 w - - 1 18")
                script.move("a2e6")
                script.expect("ply", 3)  # opponent reply is automatic
                script.expect("lastmove", "d7d8")
                script.expect("animation", "idle")
                script.expect("checkmark", "none")
                script.move("f7f8")
                script.expect("solved", "true")
                script.expect("lastmove", "f7f8")
                script.expect("checkmark", "none")
                script.expect("successful", "false")
                script.action("retry")
                script.expect("solved", "false")
                script.expect("ply", 1)
                script.expect("cursor", "e4")
                script.expect("lastmove", "e8d7")
                script.expect("cursor-visible", "false")
                script.expect("checkmark", "none")
                self.replay(script)

    def test_black_orientation_and_next(self):
        script = Script(white=False)
        script.action("next", confirm_skip=True)
        script.expect("puzzle", "00sJ9")
        script.expect("cursor", "e4")
        for move in ("e8e1", "e1c1", "f4h6", "h6c1"):
            script.move(move)
        script.expect("solved", "true")
        script.expect("checkmark", "c1")
        script.action("next")
        script.expect("puzzle", "00sO1")
        for _ in range(8):
            script.action("next", confirm_skip=True)
        script.expect("puzzle", "00sHx")
        self.replay(script)

    def test_confirm_after_completion_goes_to_next(self):
        for controller in (False, True):
            with self.subTest(controller=controller):
                script = Script(controller=controller)
                script.move("a2e6")
                script.move("f7f8")
                script.expect("solved", "true")
                script.action("confirm")
                script.expect("puzzle", "00sJ9")
                script.expect("ply", 1)
                script.expect("cursor-visible", "false")
                self.replay(script)

    def test_direction_hold_repeat_and_release(self):
        for kind, right in (("button", "dpright"), ("key", "Right")):
            with self.subTest(kind=kind):
                script = Script()
                script.lines = ["expect animation idle", f"{kind}-down {right}", "expect cursor-visible true",
                                "expect cursor e4", "wait 10", "expect cursor e4",
                                "wait 10", "expect cursor f4", f"{kind}-up {right}",
                                "wait 40", "expect cursor f4"]
                self.replay(script)

    def test_diagonal_taps_and_held_repeat(self):
        for kind, chord in (("button", "dpup+dpright"), ("key", "Up+Right")):
            with self.subTest(kind=kind):
                script = Script()
                script.lines = [f"{kind} {chord}", "expect cursor e4",
                                f"{kind} {chord}", "expect cursor f5",
                                f"{kind}-down {chord}", "expect cursor g6",
                                "wait 25", "expect cursor h7", "wait 4",
                                "expect cursor a8", f"{kind}-up {chord}",
                                "wait 10", "expect cursor a8",
                                "button rightshoulder", "button rightshoulder", "expect cursor-visible false",
                                f"{kind} {chord}", "expect cursor e4",
                                f"{kind} {chord}", "expect cursor d3"]
                self.replay(script)

    def test_restart_and_opening_discard_held_directions(self):
        script = Script()
        script.lines = ["expect-now opening true", "button-down dpright", "wait 40",
                        "expect cursor-visible false", "button-up dpright",
                        "button-down dpright", "expect cursor e4", "button leftshoulder",
                        "expect cursor-visible false", "wait 40", "expect cursor-visible false",
                        "button-up dpright", "button dpup", "expect cursor e4"]
        self.replay(script)

    def test_all_diagonals_and_opposite_directions(self):
        for chord, square in (("dpup+dpright", "f5"), ("dpup+dpleft", "d5"),
                              ("dpdown+dpright", "f3"), ("dpdown+dpleft", "d3")):
            with self.subTest(chord=chord):
                script = Script()
                script.lines = [f"button {chord}", "expect cursor e4",
                                "button dpup+dpdown", "expect cursor e4",
                                f"button {chord}", f"expect cursor {square}"]
                self.replay(script)

    def test_leaf_swapped_ab(self):
        script = Script()
        script.go("a2")
        script.lines += ["button a", "expect-now opening true", "expect selected none"]
        script.visible = False
        script.go("a2")
        script.lines += ["button b",
                         "expect selected a2", "button a", "expect selected none"]
        move_start = len(script.lines)
        script.move("a2e6")
        script.move("f7f8")
        # Script.move uses logical A; the Miniloong's printed A reports logical B.
        script.lines[move_start:] = ["button b" if line == "button a" else line
                                     for line in script.lines[move_start:]]
        script.expect("solved", "true")
        self.replay(script, arguments=["--swap-ab"])
        script = Script()
        script.go("a2")
        script.action("confirm")
        script.expect("selected", "a2")
        self.replay(script, arguments=["--swap-ab", "--standard-ab"])

    def test_illegal_destination_keeps_selection_without_animation(self):
        fen = "q5nr/1ppknQpp/3p4/1P2p3/4P3/B1PP1b2/B5PP/5K2 w - - 1 18"
        for controller in (True, False):
            with self.subTest(controller=controller):
                script = Script(controller=controller)
                script.go("a2")
                script.action("confirm")
                script.go("a4")  # A bishop cannot move straight up.
                script.action("confirm")
                script.expect("selected", "a2")
                script.expect("status", "Illegal move")
                script.expect("rejected", "none")
                script.expect("animation", "idle")
                script.expect("lastmove", "e8d7")
                script.expect("ply", 1)
                script.expect("fen", fen)
                # Pick another destination directly, without reselecting the bishop.
                script.go("e6")
                script.action("confirm")
                script.expect("ply", 3)
                script.expect("selected", "none")
                self.replay(script)

    def test_pinned_piece_destination_is_not_accepted(self):
        pack = "pinned\t4r2k/8/8/8/8/8/4R3/4K3 b - - 0 1\th8h7 e2e8\t0\tfixture\n"
        script = Script()
        script.go("e2")
        script.action("confirm")
        script.go("f2")  # Geometrically valid rook move, but it exposes the king.
        script.action("confirm")
        script.expect("selected", "e2")
        script.expect("status", "Illegal move")
        script.expect("rejected", "none")
        script.expect("ply", 1)
        script.go("e8")
        script.action("confirm")
        script.expect("solved", "true")
        self.replay(script, pack)

    def test_solve_all_ten_bundled_puzzles(self):
        rows = [line.split("\t") for line in (ROOT / "data/sample.tsv").read_text().splitlines()]
        self.assertEqual(len(rows), 10)
        self.assertEqual(len({row[0] for row in rows}), 10)
        for controller in (False, True):
            with self.subTest(controller=controller):
                script = Script(controller=controller)
                for index, (puzzle_id, fen, moves, rating, themes) in enumerate(rows):
                    if index:
                        script.action("next")
                    script.white = fen.split()[1] == "b"  # solver after setup move
                    script.expect("puzzle", puzzle_id)
                    script.expect("cursor", "e4")
                    script.expect("cursor-visible", "false")
                    for move in moves.split()[1::2]:
                        script.move(move)
                    script.expect("solved", "true")
                    script.expect("checkmark", moves.split()[-1][2:4])
                script.action("next")
                script.expect("puzzle", rows[0][0])
                self.replay(script)

    def test_opening_move_animates_on_start_next_and_restart(self):
        script = Script()
        before = self.artifacts / "opening-before.bmp"
        during = self.artifacts / "opening-during.bmp"
        settled = self.artifacts / "opening-settled.bmp"
        original = (ROOT / "data/sample.tsv").read_text().splitlines()[0].split("\t")[1]
        script.lines = ["expect-now opening true", "expect-now animation active",
                        f"expect-now display-fen {original}", f"snapshot {before}",
                        "wait 21", "expect-now animation active", f"snapshot {during}",
                        "expect animation idle", "expect opening false", "expect ply 1",
                        "expect lastmove e8d7", "expect cursor-visible false", f"snapshot {settled}"]
        script.action("retry")
        script.lines += ["expect-now opening true", "expect-now animation active",
                         "expect animation idle", "expect opening false", "expect ply 1"]
        script.action("next", confirm_skip=True)
        script.lines += ["expect-now opening true", "expect-now animation active",
                         "expect animation idle", "expect opening false", "expect puzzle 00sJ9",
                         "expect lastmove e3g3", "expect ply 1", "expect cursor-visible false"]
        self.replay(script)
        # Inspect only the board: opponent moves physically, not just its label.
        def board(path):
            data = path.read_bytes()
            offset = struct.unpack_from("<I", data, 10)[0]
            return b"".join(data[offset+y*960*4:offset+(y*960+720)*4] for y in range(720))
        self.assertNotEqual(board(before), board(during))
        self.assertNotEqual(board(during), board(settled))

    def test_promotion_cancel_and_underpromotion(self):
        # Synthetic legal position, not a Lichess puzzle: exercise the UI chooser.
        pack = "promotion\t7k/P7/8/8/8/8/8/K7 b - - 0 1\th8g8 a7a8n\t0\tfixture\n"
        script = Script()
        script.go("a7")
        script.action("confirm")
        script.go("b8")  # No capture: this promotion destination is illegal.
        script.action("confirm")
        script.expect("promotion", "none")
        script.expect("selected", "a7")
        script.expect("status", "Illegal move")
        script.expect("rejected", "none")
        script.go("a8")
        script.action("confirm")
        script.expect("promotion", "q")
        script.action("cancel")
        script.move("a7a8")
        script.expect("promotion", "q")
        script.lines += ["button dpright+dpdown", "expect promotion q",
                         "button dpup+dpleft", "expect promotion q",
                         "button-down dpleft", "expect promotion n",
                         "wait 23", "expect promotion b", "button-up dpleft"]
        script.action("cancel")
        script.expect("promotion", "none")
        script.move("a7a8")
        script.action("left")  # queen -> knight, wraparound
        script.expect("promotion", "n")
        script.action("confirm")
        script.expect("solved", "true")
        script.expect("checkmark", "a8")
        self.replay(script, pack)

    def test_cursor_wraps_at_edges(self):
        for white in (True, False):
            for controller in (True, False):
                with self.subTest(white=white, controller=controller):
                    script = Script(white=white, controller=controller)
                    if not white:
                        script.action("next", confirm_skip=True)
                    script.go("a4")
                    script.action("left" if white else "right")
                    script.expect("cursor", "h4")
                    script.action("right" if white else "left")
                    script.expect("cursor", "a4")
                    script.go("a8")
                    script.action("up" if white else "down")
                    script.expect("cursor", "a1")
                    script.action("down" if white else "up")
                    script.expect("cursor", "a8")
                    for _ in range(8):
                        script.action("right")
                    script.expect("cursor", "a8")
                    self.replay(script)

    def test_diagonal_cursor_wraps_at_corners(self):
        for white in (True, False):
            for controller in (True, False):
                with self.subTest(white=white, controller=controller):
                    script = Script(white=white, controller=controller)
                    if not white:
                        script.action("next", confirm_skip=True)
                    for origin, destination in (("a8", "h1"), ("h8", "a1"),
                                                ("a1", "h8"), ("h1", "a8")):
                        script.go(origin)
                        left = (origin[0] == "a") == white
                        up = (origin[1] == "8") == white
                        if controller:
                            kind = "button"
                            chord = ("dpleft" if left else "dpright") + "+" + ("dpup" if up else "dpdown")
                            reverse = ("dpright" if left else "dpleft") + "+" + ("dpdown" if up else "dpup")
                        else:
                            kind = "key"
                            chord = ("Left" if left else "Right") + "+" + ("Up" if up else "Down")
                            reverse = ("Right" if left else "Left") + "+" + ("Down" if up else "Up")
                        script.lines += [f"{kind} {chord}", f"expect cursor {destination}",
                                         f"{kind} {reverse}", f"expect cursor {origin}"]
                    self.replay(script)

    def test_cursor_wrap_preserves_piece_selection(self):
        script = Script()
        script.go("a2")
        script.action("confirm")
        script.action("left")
        script.expect("cursor", "h2")
        script.expect("selected", "a2")
        script.expect("ply", 1)
        self.replay(script)

    def test_replay_failure_is_nonzero(self):
        script = Script()
        script.expect("solved", "true")
        result = self.replay(script, success=False)
        self.assertIn("Replay line 1", result.stderr)

    def test_render_resolutions(self):
        for width, height in ((960, 720), (640, 480), (1280, 720)):
            with self.subTest(size=(width, height)):
                path = self.artifacts / f"board-{width}x{height}.bmp"
                # Handheld preview allows arbitrary physical display aspects;
                # the desktop window itself is constrained to 4:3.
                self.run_app(["--handheld", "--window-size", f"{width}x{height}", "--smoke-test", "--screenshot", str(path)])
                data = path.read_bytes()
                self.assertEqual(data[:2], b"BM")
                self.assertEqual(struct.unpack_from("<ii", data, 18), (width, height))
                offset = struct.unpack_from("<I", data, 10)[0]
                self.assertEqual(struct.unpack_from("<H", data, 28)[0], 32)
                # Assert both exact board colors survived rendering. This is not
                # a font/GPU-sensitive whole-screen golden-image comparison.
                pixels = data[offset:]
                self.assertIn(bytes.fromhex("e6e3de"), pixels)
                self.assertIn(bytes.fromhex("ada28c"), pixels)
                # Artwork must actually render, not just colored board squares.
                colors = {pixels[i:i+4] for i in range(0, len(pixels), 4)}
                self.assertGreater(len(colors), 100)
                # Verify scaled board placement, including horizontal letterboxing.
                scale = min(width / 960, height / 720)
                margin_x, margin_y = (width - 960 * scale) / 2, (height - 720 * scale) / 2
                def pixel(logical_x, logical_y):
                    x, y = int(margin_x + logical_x * scale), int(margin_y + logical_y * scale)
                    start = offset + ((height - 1 - y) * width + x) * 4
                    return data[start:start+3]
                self.assertEqual(pixel(6, 6), bytes.fromhex("e6e3de"))
                self.assertEqual(pixel(6, 96), bytes.fromhex("ada28c"))
                # Board reaches both screen edges, not a padded content box.
                self.assertEqual(pixel(6, 719), bytes.fromhex("ada28c"))
                # Initial e8 -> d7 setup move is highlighted on BOTH squares.
                # e8 and d7 are light squares; alpha blending can round by 1.
                expected = tuple(round(base * (1 - 105 / 255) + overlay * 105 / 255)
                                 for base, overlay in zip((230, 227, 222), (0, 199, 155)))
                for point in ((366, 6), (276, 96)):
                    self.assertTrue(all(abs(a - b) <= 1 for a, b in zip(pixel(*point), expected)))

    def test_wrong_move_red_flash(self):
        script = Script()
        script.move("a2b3")
        script.expect("rejected", "a2b3")
        script.expect("rejected-phase", "outbound")
        flash = self.artifacts / "wrong-move-flash.bmp"
        returning = self.artifacts / "wrong-move-returning.bmp"
        settled = self.artifacts / "wrong-move-expired.bmp"
        script.lines.append(f"snapshot {flash}")
        script.lines.append("wait 11")
        script.expect("rejected-phase", "returning")
        script.lines.append(f"snapshot {returning}")
        script.lines.append("wait 30")  # exceeds the complete 440ms out-and-back
        script.expect("rejected", "none")
        script.expect("ply", 1)
        script.expect("lastmove", "e8d7")
        script.expect("fen", "q5nr/1ppknQpp/3p4/1P2p3/4P3/B1PP1b2/B5PP/5K2 w - - 1 18")
        script.lines.append(f"snapshot {settled}")
        self.replay(script)
        expected = tuple(round(base * (1 - 150 / 255) + overlay * 150 / 255)
                         for base, overlay in zip((230, 227, 222), (47, 50, 220)))
        for path, red in ((flash, True), (returning, True), (settled, False)):
            data = path.read_bytes()
            offset = struct.unpack_from("<I", data, 10)[0]
            for x, y in ((6, 546), (96, 456)):  # a2, b3 away from pieces/cursor edges
                start = offset + ((719-y)*960+x)*4
                actual = data[start:start+3]
                if red:
                    self.assertTrue(all(abs(a-b) <= 1 for a, b in zip(actual, expected)), actual)
                else:
                    self.assertEqual(actual, bytes.fromhex("e6e3de"))
        # The board region changes between outbound and returning frames, not
        # merely the status text or a static red overlay.
        def attempted_region(path):
            data = path.read_bytes()
            offset = struct.unpack_from("<I", data, 10)[0]
            return b"".join(data[offset + ((719-y)*960)*4:offset + ((719-y)*960+180)*4]
                            for y in range(450, 630))
        self.assertNotEqual(attempted_region(flash), attempted_region(returning))

    def test_cursor_starts_hidden_and_resets_per_puzzle(self):
        for controller in (False, True):
            with self.subTest(controller=controller):
                script = Script(controller=controller)
                script.expect("cursor-visible", "false")
                script.action("confirm")
                script.expect("cursor-visible", "false")
                script.expect("selected", "none")
                script.action("left")
                script.expect("cursor-visible", "true")
                script.action("retry")
                script.expect("cursor-visible", "false")
                script.action("right")
                script.expect("cursor-visible", "true")
                script.action("next", confirm_skip=True)
                script.expect("cursor-visible", "false")
                self.replay(script)
        initial = self.artifacts / "cursor-initial.bmp"
        moved = self.artifacts / "cursor-moved.bmp"
        script = Script()
        script.lines.append(f"snapshot {initial}")
        script.action("left")
        script.lines.append(f"snapshot {moved}")
        self.replay(script)
        def yellow_pixels(path):
            data = path.read_bytes()
            offset = struct.unpack_from("<I", data, 10)[0]
            return sum(data[i:i+3] == bytes((60, 204, 255)) for i in range(offset, len(data), 4))
        self.assertEqual(yellow_pixels(initial), 0)
        self.assertGreater(yellow_pixels(moved), 0)

    def test_first_direction_always_reveals_e4_for_both_orientations(self):
        for controller in (False, True):
            for direction in ("up", "down", "left", "right"):
                with self.subTest(controller=controller, direction=direction):
                    script = Script(controller=controller)
                    for _ in range(2):  # first white puzzle, then black puzzle
                        script.expect("cursor-visible", "false")
                        script.action(direction)
                        script.expect("cursor", "e4")
                        script.expect("cursor-visible", "true")
                        script.action("next", confirm_skip=True)
                    self.replay(script)

    def test_desktop_resize_keeps_four_three(self):
        script = Script()
        script.lines = ["expect window 960x720", "resize 640 720", "expect window 640x480",
                        "resize 640 600", "expect window 800x600", "resize 1000 600",
                        "expect window 1000x750", "key Tab", "expect screen more",
                        "resize 640 750", "expect window 640x480", "key Tab",
                        "expect screen puzzle", "resize 1000 480", "expect window 1000x750"]
        self.replay(script, arguments=["--desktop"])
        path = self.artifacts / "desktop-proportional.bmp"
        self.run_app(["--desktop", "--window-size", "1280x720", "--smoke-test", "--screenshot", str(path)])
        self.assertEqual(struct.unpack_from("<ii", path.read_bytes(), 18), (1280, 960))

    def test_default_desktop_drawable_is_native_resolution(self):
        path = self.artifacts / "desktop-native-resolution.bmp"
        self.run_app(["--desktop", "--smoke-test", "--screenshot", str(path)])
        self.assertEqual(struct.unpack_from("<ii", path.read_bytes(), 18), (960, 720))

    def test_final_move_checkmark(self):
        script = Script()
        script.expect("checkmark", "none")
        script.move("a2e6")
        script.expect("checkmark", "none")
        script.move("f7f8")
        script.expect("checkmark", "f8")
        path = self.artifacts / "solved-checkmark.bmp"
        script.lines.append(f"snapshot {path}")
        script.action("retry")
        script.expect("checkmark", "none")
        self.replay(script)
        data = path.read_bytes()
        offset = struct.unpack_from("<I", data, 10)[0]
        # f8 is row 0, column 5. The tick is in that square's top-right corner.
        white = green = 0
        for y in range(4, 30):
            for x in range(450 + 57, 450 + 86):
                start = offset + ((719-y)*960+x)*4
                white += data[start:start+3] == b"\xff\xff\xff"
                green += data[start:start+3] == bytes((56, 172, 34))
        self.assertGreater(white, 40)
        self.assertGreater(green, 100)

    def test_profiles_show_only_their_own_hints(self):
        profiles = [("desktop", ["--desktop"], {}), ("handheld", ["--handheld"], {}),
                    ("leaf-env", [], {"PLATFORM": "mlp1"})]
        images = {}
        for name, arguments, environment in profiles:
            path = self.artifacts / f"profile-{name}.bmp"
            self.run_app([*arguments, "--smoke-test", "--screenshot", str(path)], environment=environment)
            data = path.read_bytes()
            offset = struct.unpack_from("<I", data, 10)[0]
            # Both profiles have their own controls in the same sidebar region.
            rows = [data[offset + ((719-y)*960+738)*4:offset + ((719-y)*960+960)*4]
                    for y in range(498, 656)]
            images[name] = b"".join(rows)
        self.assertEqual(images["handheld"], images["leaf-env"])
        self.assertNotEqual(images["desktop"], images["handheld"])
        for name in images:
            self.assertGreater(len(set(images[name][i:i+4] for i in range(0, len(images[name]), 4))), 1)


class UIHistoryTests(UIAppTestCase):
    def test_random_selection_wraps_in_production_loop(self):
        rows = list(tsv_rows(ROOT / "data/sample.tsv"))
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            catalog = Path(folder) / "shuffle.sqlite3"
            progress = Path(folder) / "history.sqlite3"
            write_database(rows, catalog)
            flags = ["--pack", str(catalog), "--progress", str(progress)]
            setup = Script()
            setup.expect("puzzle", rows[0][0])
            self.replay(setup, arguments=flags)
            with closing(sqlite3.connect(progress)) as db, db:
                db.execute("UPDATE preferences SET selection_mode=1 WHERE id=1")
            with closing(sqlite3.connect(catalog)) as db, db:
                # Every nonnegative pivot must wrap; ties use puzzle_key.
                db.execute("UPDATE puzzles SET random_order=0")
            script = Script()
            script.expect("selection-mode", "Random")
            script.expect("query-sort", "false")
            script.expect("puzzle", rows[0][0])
            script.action("next", confirm_skip=True)
            script.expect("puzzle", rows[1][0])
            self.replay(script, arguments=flags, production_defaults=True)
            restored = Script()
            restored.expect("puzzle", rows[1][0])
            restored.expect("selection-mode", "Random")
            self.replay(restored, arguments=flags, production_defaults=True)

    def test_next_puzzle_selection_options(self):
        for controller in (False, True):
            script = Script(controller=controller)
            script.expect("selection-mode", "Auto Adjust")
            script.lines.append("button back" if controller else "key Tab")
            script.action("down")
            script.action("down")
            for difficulty in ("hard", "harder", "easy", "easier"):
                script.action("confirm")
                script.expect("difficulty", difficulty)
                script.expect("selection-mode", "Auto Adjust")
            script.action("confirm")
            script.expect("selection-mode", "Random")
            script.lines.append(f"snapshot {self.artifacts / f'options-random-{controller}.bmp'}")
            script.lines.extend(["key d", "button x", "axis lefttrigger 32767", "axis lefttrigger 0"])
            script.expect("difficulty", "easier")
            script.action("down")
            script.action("down")  # Pass the wrong-move setting, Sounds and Activity Calendar.
            script.action("down")
            script.action("down")
            script.action("confirm")
            script.expect("screen", "credits")
            script.action("cancel")
            script.action("up")
            script.action("up")
            script.action("up")
            script.action("up")
            script.action("confirm")
            script.expect("selection-mode", "Auto Adjust")
            script.expect("difficulty", "normal")
            script.lines.append(f"snapshot {self.artifacts / f'options-auto-{controller}.bmp'}")
            script.action("confirm")
            script.expect("difficulty", "hard")
            script.lines.append(f"snapshot {self.artifacts / f'options-difficulty-{controller}.bmp'}")
            script.action("cancel")
            script.expect("screen", "puzzle")
            script.expect("assisted", "false")
            script.expect("cursor-visible", "false")
            self.replay(script, arguments=["--handheld" if controller else "--desktop"])

            def pixels(path, top, bottom):
                data = path.read_bytes()
                offset = struct.unpack_from("<I", data, 10)[0]
                return b"".join(data[offset + ((719-y)*960+48)*4:
                                    offset + ((719-y)*960+912)*4] for y in range(top, bottom))

            paths = [self.artifacts / f'options-{mode}-{controller}.bmp' for mode in ("random", "auto")]
            helps = []
            for path in paths:
                old_hint = pixels(path, 588, 612)
                self.assertEqual(len(set(old_hint[i:i+4] for i in range(0, len(old_hint), 4))), 1,
                                 "Generic choose/open instructions must be removed")
                help_pixels = pixels(path, 624, 670)
                self.assertGreater(len(set(help_pixels[i:i+4] for i in range(0, len(help_pixels), 4))), 1)
                helps.append(help_pixels)
                self.assertEqual(pixels(path, 678, 702), pixels(paths[0], 678, 702),
                                 "Contextual help must leave the navigation footer unchanged")
            self.assertEqual(len(set(helps)), 2, "Help updates for both selection modes")

    def test_difficulty_keyboard_and_x_button(self):
        script = Script()
        script.lines = ["expect-now difficulty normal", "axis lefttrigger 32767",
                          "expect-now difficulty normal", "axis lefttrigger 0",
                          "button-down x", "expect-now difficulty hard",
                          "button-up x", "button x", "expect-now difficulty harder",
                         "key d", "expect difficulty easier",
                         "key d", "expect difficulty easy", "key d",
                        "expect difficulty normal", "expect ply 1",
                         "expect cursor-visible false", "button rightshoulder", "button rightshoulder",
                        "expect difficulty normal", "key d", "button leftshoulder",
                         "expect difficulty hard", "button y", "button dpright", "button dpright", "button a", "key d",
                         "expect difficulty harder", "expect assisted true"]
        for profile in ("--desktop", "--handheld"):
            with self.subTest(profile=profile):
                self.replay(script, arguments=[profile, "--progress", ":memory:"])

    def test_difficulty_persists_across_relaunch(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "progress.sqlite3"
            script = Script()
            flags = ["--progress", str(progress)]
            script.lines = ["expect difficulty normal", "key d", "expect difficulty hard"]
            self.replay(script, arguments=flags, production_defaults=True)
            script.lines = ["expect difficulty hard", "button x",
                             "expect difficulty harder"]
            self.replay(script, arguments=flags, production_defaults=True)
            script.lines = ["expect difficulty harder"]
            self.replay(script, arguments=flags, production_defaults=True)

    def test_malformed_replays_fail(self):
        for line in ("button imaginary", "key imaginary", "expect unknown value", "unknown action",
                     "wait invalid", "wait 0", "resize nope 720", "resize 640 -2",
                      "key Up+", "button-down dpup++dpright", "key-up imaginary",
                      "axis imaginary 0", "axis lefttrigger invalid", "axis lefttrigger 32768",
                      "focus imaginary", "focus gained extra", "focus"):
            with self.subTest(line=line):
                script = Script()
                script.lines = [line]
                self.replay(script, success=False)

    def test_invalid_cli(self):
        for args in (["--window-size", "0x720"], ["--window-size", "960x720junk"],
                     ["--smoke-test", "--replay", "absent"], ["--pack", "absent"],
                     ["--smoke-test", "--assets", "absent"]):
            with self.subTest(args=args):
                self.run_app(args, success=False)

    def test_seen_and_attempted_are_distinct_and_persist(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "progress.sqlite3"
            script = Script()
            script.expect("puzzle", "00sHx")
            self.replay(script, arguments=["--progress", str(progress)])
            with closing(sqlite3.connect(progress)) as db, db:
                self.assertEqual(db.execute("SELECT puzzle_id,attempts,successes FROM progress").fetchall(),
                                 [("00sHx", 0, 0)])
            script.lines = ["expect puzzle 00sJ9"]
            self.replay(script, arguments=["--progress", str(progress), "--unseen"])
            script.lines = ["expect puzzle 00sHx"]
            self.replay(script, arguments=["--progress", str(progress), "--seen", "--unattempted"])
            self.assertFalse(Path(str(progress) + "-wal").exists())
            self.assertFalse(Path(str(progress) + "-shm").exists())
            self.assertLessEqual(Path(str(progress) + "-journal").stat().st_size, 65536)

    def test_progress_is_saved_once_per_attempt_and_survives_catalog_update(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "progress.sqlite3"
            script = Script()
            script.move("a2e6")
            script.move("f7f8")
            self.replay(script, arguments=["--progress", str(progress)])
            script = Script()
            script.move("a2b3")
            script.action("retry")
            script.move("a2b3")
            script.action("next")
            self.replay(script, arguments=["--progress", str(progress)])
            with closing(sqlite3.connect(progress)) as db, db:
                self.assertEqual(db.execute("SELECT attempts,successes FROM progress WHERE puzzle_id='00sHx'").fetchone(), (2, 1))
                self.assertEqual(db.execute("SELECT attempts FROM progress WHERE puzzle_id='00sJ9'").fetchone(), (0,))
                self.assertEqual(db.execute("PRAGMA page_size").fetchone()[0], 4096)
            # Stable Lichess IDs, not insertion keys, join history across catalog replacement.
            updated = Path(folder) / "updated.sqlite3"
            write_database(reversed(list(tsv_rows(ROOT / "data/sample.tsv"))), updated)
            script.lines = ["expect puzzle 00sHx"]
            self.replay(script, arguments=["--pack", str(updated), "--progress", str(progress), "--attempted"])

    def test_illegal_destination_is_seen_but_not_attempted(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "progress.sqlite3"
            script = Script()
            script.go("a2")
            script.action("confirm")
            script.go("a4")
            script.action("confirm")
            script.expect("status", "Illegal move")
            self.replay(script, arguments=["--progress", str(progress)])
            with closing(sqlite3.connect(progress)) as db, db:
                self.assertEqual(db.execute("SELECT attempts FROM progress").fetchall(), [(0,)])

    def test_filters_and_exhausted_unseen_catalog(self):
        script = Script()
        script.lines = ["expect puzzle 0000H"]
        self.replay(script, arguments=["--theme", "mateIn1", "--min-rating", "1500", "--max-rating", "1600"])
        result = self.run_app(["--theme", "mate' OR 1=1 --", "--smoke-test"], success=False)
        self.assertIn("No puzzles match", result.stderr)
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            catalog = Path(folder) / "one.sqlite3"
            write_database([next(tsv_rows(ROOT / "data/sample.tsv"))], catalog)
            script.lines = ["expect puzzle 00sHx", "button rightshoulder", "button rightshoulder",
                            "expect status No matching puzzles", "expect puzzle 00sHx"]
            self.replay(script, arguments=["--pack", str(catalog), "--unseen"])

    def test_solve_after_mistake_keeps_failed_attempt(self):
        for filter_flag in ("--unseen", "--unattempted"):
            with self.subTest(filter=filter_flag), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                catalog, progress = Path(folder) / "one.sqlite3", Path(folder) / "progress.sqlite3"
                write_database([next(tsv_rows(ROOT / "data/sample.tsv"))], catalog)
                script = Script()
                script.move("a2b3")
                # Failed Next does not reset the cursor, unlike Script.action('next').
                for _ in range(3):
                    script.lines += ["button rightshoulder", "expect status No matching puzzles"]
                script.move("a2e6")
                script.move("f7f8")
                script.expect("solved", "true")
                script.lines += ["button rightshoulder", "expect status No matching puzzles"]
                self.replay(script, arguments=["--pack", str(catalog), "--progress", str(progress), filter_flag])
                with closing(sqlite3.connect(progress)) as db, db:
                    self.assertEqual(db.execute("SELECT attempts,successes FROM progress").fetchall(), [(1, 0)])

    def test_restart_after_failed_next_keeps_the_failed_encounter(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            catalog, progress = Path(folder) / "one.sqlite3", Path(folder) / "progress.sqlite3"
            write_database([next(tsv_rows(ROOT / "data/sample.tsv"))], catalog)
            script = Script()
            script.move("a2b3")
            script.lines += ["button rightshoulder", "expect status No matching puzzles"]
            script.action("retry")
            script.move("a2e6")
            script.move("f7f8")
            script.expect("solved", "true")
            self.replay(script, arguments=["--pack", str(catalog), "--progress", str(progress), "--unseen"])
            with closing(sqlite3.connect(progress)) as db, db:
                self.assertEqual(db.execute("SELECT attempts,successes FROM progress").fetchall(), [(1, 0)])
                self.assertEqual(db.execute("SELECT solved FROM activity").fetchall(), [(0,)])

    def test_invalid_catalog_rows_are_skipped_with_warning(self):
        for filtered, kind in ((False, "fen"), (True, "fen"), (False, "moves"), (True, "moves")):
            with self.subTest(filtered=filtered, kind=kind), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                rows = list(tsv_rows(ROOT / "data/sample.tsv"))[:3]
                # Equal ratings exercise the secondary key in filtered traversal.
                for row in rows:
                    row[3] = "1200"
                    row[4] = "short"
                if kind == "fen":
                    rows[1][1] = "invalid FEN"
                else:
                    rows[1][2] = rows[1][2].split()[0] + " a1a1"
                catalog = Path(folder) / "bad-middle.sqlite3"
                write_database(rows, catalog)
                script = Script()
                script.lines = ["expect puzzle 00sHx", "button rightshoulder", "button rightshoulder", "expect puzzle 00sO1",
                                "expect catalog-warning Skipped bad puzzle", "button rightshoulder", "button rightshoulder",
                                "expect puzzle 00sHx", "expect catalog-warning none"]
                flags = ["--theme", "short", "--min-rating", "1000"] if filtered else []
                result = self.replay(script, arguments=["--pack", str(catalog), *flags])
                self.assertIn("Skipping invalid puzzle key=2", result.stderr)
                self.run_app(["--validate-db", str(catalog)], success=False)  # Offline validation stays strict.

    def test_invalid_catalog_rows_at_start_wrap_and_exhaustion(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            catalog = Path(folder) / "invalid.sqlite3"
            bad = list(row)
            bad[0] = "bad-first"
            bad[1] = "8/8/8/8/8/8/8/8 w - - 0 1"  # Missing kings must not reach library assertions.
            write_database([bad, row], catalog)
            script = Script()
            script.lines = ["expect puzzle 00sHx", "expect catalog-warning Skipped bad puzzle",
                            "button rightshoulder", "button rightshoulder", "expect puzzle 00sHx",
                            "expect catalog-warning Skipped bad puzzle"]
            self.replay(script, arguments=["--pack", str(catalog)])
            # Only an invalid row remains unseen: failed Next must terminate its
            # traversal and leave the good puzzle playable, but a mistake must
            # remain a failed attempt even after later completion.
            progress = Path(folder) / "progress.sqlite3"
            script = Script()
            script.move("a2b3")
            script.lines += ["button rightshoulder", "expect status No valid puzzles",
                             "expect catalog-warning Skipped bad puzzle"]
            script.move("a2e6")
            script.move("f7f8")
            script.expect("solved", "true")
            self.replay(script, arguments=["--pack", str(catalog), "--progress", str(progress), "--unseen"])
            with closing(sqlite3.connect(progress)) as db, db:
                self.assertEqual(db.execute("SELECT puzzle_id,attempts,successes FROM progress").fetchall(), [(row[0], 1, 0)])
            # Entirely invalid catalogs fail clearly, without infinite wraparound.
            write_database([bad], catalog)
            result = self.run_app(["--pack", str(catalog), "--smoke-test"], success=False)
            self.assertIn("No valid puzzles", result.stderr)

    def test_database_query_errors_are_not_skipped_as_invalid_content(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            catalog = Path(folder) / "missing-table.sqlite3"
            write_database(tsv_rows(ROOT / "data/sample.tsv"), catalog)
            with closing(sqlite3.connect(catalog)) as db, db:
                db.execute("DROP TABLE puzzle_themes")
            result = self.run_app(["--pack", str(catalog), "--theme", "short", "--smoke-test"], success=False)
            self.assertIn("SQLite:", result.stderr)
            self.assertNotIn("Skipping invalid puzzle", result.stderr)

    def test_all_invalid_catalog_logging_is_bounded(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            catalog = Path(folder) / "bad.sqlite3"
            rows = [[f"bad{i}", "invalid FEN", row[2], row[3], row[4]] for i in range(12)]
            write_database(rows, catalog)
            result = self.run_app(["--pack", str(catalog), "--smoke-test"], success=False)
            self.assertEqual(result.stderr.count("Skipping invalid puzzle key="), 5)
            self.assertIn("Skipped 12 invalid puzzles", result.stderr)
            self.assertIn("No valid puzzles", result.stderr)

    def test_inconsistent_theme_rating_does_not_loop_on_skipped_row(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            catalog = Path(folder) / "bad-theme.sqlite3"
            rows = list(tsv_rows(ROOT / "data/sample.tsv"))[:2]
            for row in rows:
                row[3], row[4] = "1200", "short"
            write_database(rows, catalog)
            with closing(sqlite3.connect(catalog)) as db, db:
                db.execute("UPDATE puzzle_themes SET rating=1300 WHERE puzzle_key=2")
            script = Script()
            script.lines = ["expect puzzle 00sHx", "button rightshoulder", "button rightshoulder", "expect puzzle 00sHx",
                            "expect status No valid puzzles", "expect catalog-warning Skipped bad puzzle"]
            self.replay(script, arguments=["--pack", str(catalog), "--theme", "short", "--unseen"])


class UIAssistanceTests(UIAppTestCase):
    def test_solution_confirmation_is_safe_and_modal(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        for controller, profile in ((False, "--desktop"), (True, "--handheld")):
            with self.subTest(profile=profile), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                progress = Path(folder) / "progress.sqlite3"
                images = {name: self.artifacts / f"solution-confirmation-{controller}-{name}.bmp"
                          for name in ("before", "cancel", "hint", "solution", "returned")}
                trigger = "button y" if controller else "key h"
                right = "button dpright" if controller else "key Right"
                confirm = "button a" if controller else "key Return"
                cancel = "button b" if controller else "key Backspace"
                script = Script(controller=controller)
                script.move("a2e6")
                script.lines += ["expect animation idle", "expect ply 3", f"snapshot {images['before']}",
                                 trigger, "expect solution-confirmation cancel", "expect attempted false",
                                 "expect assisted false", f"snapshot {images['cancel']}",
                                 confirm, "expect solution-confirmation none", "expect ply 3",
                                 trigger, right, "expect solution-confirmation hint", f"snapshot {images['hint']}",
                                 right, "expect solution-confirmation solution", f"snapshot {images['solution']}",
                                 trigger, "key Up", "key Down+Right", "key Tab", "key n", "key r", "key d",
                                 "expect screen puzzle", "expect ply 3", "expect difficulty normal",
                                 "expect solution-confirmation solution", "expect attempted false",
                                 "focus lost", "expect solution-confirmation none", "expect assisted false",
                                 "focus gained", trigger, right, cancel, "expect solution-confirmation none",
                                 "expect attempted false", "expect ply 3", f"snapshot {images['returned']}"]
                flags = [profile, "--progress", str(progress)]
                self.replay(script, pack="\t".join(row), arguments=flags)
                self.assertEqual(images["before"].read_bytes(), images["returned"].read_bytes(),
                                 "Cancel/focus loss must restore the exact partial-puzzle frame")

                def pixel(path, x, y):
                    data = path.read_bytes()
                    offset = struct.unpack_from("<I", data, 10)[0]
                    position = offset + ((719-y)*960+x)*4
                    return tuple(reversed(data[position:position+3]))

                self.assertEqual(pixel(images["cancel"], 96, 436), (222, 227, 230))
                self.assertEqual(pixel(images["hint"], 96, 436), (140, 162, 173))
                self.assertEqual(pixel(images["hint"], 280, 436), (222, 227, 230))
                self.assertEqual(pixel(images["solution"], 464, 436), (222, 227, 230))
                self.assertTrue(all(after < before for after, before in
                                    zip(pixel(images["cancel"], 5, 5), pixel(images["before"], 5, 5))),
                                "Only the board behind the dialog is dimmed")
                self.assertEqual(pixel(images["cancel"], 730, 5), pixel(images["before"], 730, 5))
                with closing(sqlite3.connect(progress)) as db, db:
                    self.assertEqual(db.execute("SELECT attempts,successes FROM progress").fetchall(), [(0, 0)])
                    self.assertEqual(db.execute("SELECT count(*) FROM activity").fetchone(), (0,))
                    self.assertEqual(db.execute("SELECT rating,rd FROM player_state").fetchone(), (1500, 350))

                script = Script(controller=controller)
                script.move("a2e6")
                script.lines += [trigger, right, right, "expect attempted false", confirm,
                                 "expect solution-confirmation none", "expect solution true", "expect assisted true",
                                 "expect lastmove f7f8", "expect solved true", "expect successful false"]
                self.replay(script, pack="\t".join(row), arguments=flags)
                with closing(sqlite3.connect(progress)) as db, db:
                    self.assertEqual(db.execute("SELECT attempts,successes FROM progress").fetchall(), [(1, 0)])
                    self.assertEqual(db.execute("SELECT first_attempt,solved FROM activity").fetchall(), [(1, 0)])

    def test_hint_only_marks_the_source_piece(self):
        for row in list(tsv_rows(ROOT / "data/sample.tsv"))[:2]:
            white = row[1].split()[1] == "b"  # Solver is opposite the setup side.
            source = row[2].split()[1][:2]
            for controller, profile in ((False, "--desktop"), (True, "--handheld")):
                with self.subTest(puzzle=row[0], profile=profile), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                    progress = Path(folder) / "progress.sqlite3"
                    before = self.artifacts / f"hint-{row[0]}-{controller}-before.bmp"
                    after = self.artifacts / f"hint-{row[0]}-{controller}-after.bmp"
                    selected = self.artifacts / f"hint-{row[0]}-{controller}-selected.bmp"
                    deselected = self.artifacts / f"hint-{row[0]}-{controller}-deselected.bmp"
                    trigger = "button y" if controller else "key h"
                    right = "button dpright" if controller else "key Right"
                    confirm = "button a" if controller else "key Return"
                    script = Script(white=white, controller=controller)
                    script.lines = ["expect animation idle", f"snapshot {before}", trigger,
                                    "expect solution-confirmation cancel", right, "expect solution-confirmation hint",
                                    "expect attempted false", confirm, f"expect hint {source}", "expect solution false",
                                    "expect attempted true", "expect assisted true", "expect ply 1",
                                    "expect cursor-visible false", f"snapshot {after}",
                                    trigger, right, confirm, "expect ply 1", f"expect hint {source}",
                                    right, "expect cursor e4", "expect ply 1"]
                    script.visible = True
                    script.x, script.y = (4, 4) if white else (3, 3)
                    script.go(source)
                    script.action("confirm")
                    script.lines += [f"expect selected {source}", f"expect hint {source}", f"snapshot {selected}"]
                    script.action("cancel")
                    script.lines += ["expect selected none", f"expect hint {source}", f"snapshot {deselected}",
                                     trigger, right, right, confirm, "expect hint none", "expect solution true", "expect ply 2"]
                    self.replay(script, pack="\t".join(row), arguments=[profile, "--progress", str(progress)])
                    file, rank = ord(source[0])-ord('a'), int(source[1])-1
                    left = (file if white else 7-file)*90
                    top = (7-rank if white else rank)*90

                    def pixels(path):
                        data = path.read_bytes()
                        offset = struct.unpack_from("<I", data, 10)[0]
                        return lambda x0, x1, y: data[offset+((719-y)*960+x0)*4:offset+((719-y)*960+x1)*4]

                    original, hinted = pixels(before), pixels(after)
                    selection, restored = pixels(selected), pixels(deselected)
                    # Sample inside the cursor border: selection replaces the
                    # yellow tint, and deselection restores it without stacking.
                    base_pixel = original(left+5, left+6, top+5)[:3]
                    for base, tint, actual in zip(base_pixel, (30,85,20), selection(left+5, left+6, top+5)[:3]):
                        self.assertAlmostEqual(actual, (base*127+tint*128)//255, delta=2)
                    self.assertEqual(restored(left+5, left+6, top+5), hinted(left+5, left+6, top+5))
                    for dx, dy in ((2,2), (87,2), (2,87), (87,87)):
                        before_pixel = original(left+dx, left+dx+1, top+dy)[:3]
                        after_pixel = hinted(left+dx, left+dx+1, top+dy)[:3]
                        self.assertNotEqual(before_pixel, after_pixel)
                        for base, tint, actual in zip(before_pixel, (60,204,255), after_pixel):
                            self.assertAlmostEqual(actual, (base*127+tint*128)//255, delta=2)
                    # The tint fills only the source square, behind the piece;
                    # other squares carry no destination clue or board change.
                    for y in range(720):
                        if not top <= y < top+90:
                            self.assertEqual(original(0,720,y), hinted(0,720,y))
                        else:
                            self.assertEqual(original(0,left,y), hinted(0,left,y))
                            self.assertEqual(original(left+90,720,y), hinted(left+90,720,y))
                    with closing(sqlite3.connect(progress)) as db, db:
                        self.assertEqual(db.execute("SELECT attempts,successes FROM progress").fetchall(), [(1, 0)])
                        self.assertEqual(db.execute("SELECT first_attempt,solved FROM activity").fetchall(), [(1, 0)])

    def test_show_solution_is_visible_and_saved_as_failed_even_after_solving(self):
        for trigger, profile in (("button y", "--handheld"), ("key h", "--desktop")):
            with self.subTest(trigger=trigger), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                catalog, progress = Path(folder) / "one.sqlite3", Path(folder) / "progress.sqlite3"
                write_database([next(tsv_rows(ROOT / "data/sample.tsv"))], catalog)
                before, after = self.artifacts / "before-solution.bmp", self.artifacts / "solution.bmp"
                script = Script()
                script.lines = ["expect animation idle", f"snapshot {before}", trigger,
                                "expect solution-confirmation cancel", "button dpright", "button dpright", "button a",
                                "expect solution true", "expect assisted true", "expect ply 2",
                                "expect lastmove a2e6", "expect solution-remaining d7d8 f7f8", f"snapshot {after}",
                                "wait 30", "expect ply 2", "button dpup", "expect ply 2",
                                "button dpdown", "expect ply 2", "button dpright", "expect ply 3",
                                "expect lastmove d7d8", "button a", "expect solved true",
                                "expect successful false", "expect checkmark none", "expect assisted true",
                                "button a", "expect status No matching puzzles"]
                self.replay(script, arguments=["--pack", str(catalog), "--progress", str(progress), "--unseen", profile])
                with closing(sqlite3.connect(progress)) as db, db:
                    self.assertEqual(db.execute("SELECT attempts,successes FROM progress").fetchall(), [(1, 0)])
                def region(path, start_x, width):
                    data = path.read_bytes()
                    offset = struct.unpack_from("<I", data, 10)[0]
                    return b"".join(data[offset+(y*960+start_x)*4:offset+(y*960+start_x+width)*4] for y in range(720))
                self.assertNotEqual(region(before, 0, 720), region(after, 0, 720), "Showing solution must move a piece on board")
                self.assertNotEqual(region(before, 720, 240), region(after, 720, 240), "Solution panel was not drawn")

    def test_solution_shows_remaining_moves_and_restart_clears_assistance(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "progress.sqlite3"
            script = Script()
            script.move("a2e6")
            script.lines += ["key h", "key Right", "key Right", "key Return", "expect solution true", "expect lastmove f7f8", "expect ply 4",
                             "expect solved true", "expect successful false"]
            script.action("retry")
            script.expect("assisted", "false")
            script.move("a2e6")
            script.move("f7f8")
            script.expect("solved", "true")
            self.replay(script, arguments=["--progress", str(progress)])
            with closing(sqlite3.connect(progress)) as db, db:
                self.assertEqual(db.execute("SELECT attempts,successes FROM progress").fetchall(), [(1, 0)])
                self.assertEqual(db.execute("SELECT solved FROM activity").fetchall(), [(0,)])

    def test_solution_left_replays_setup_and_preserves_failure(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        for controller in (False, True):
            with self.subTest(controller=controller), tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
                progress = Path(folder) / "progress.sqlite3"
                reveal = "button y" if controller else "key h"
                right = "button dpright" if controller else "key Right"
                left = "button dpleft" if controller else "key Left"
                up = "button dpup" if controller else "key Up"
                down = "button dpdown" if controller else "key Down"
                confirm = "button a" if controller else "key Return"
                script = Script(controller=controller)
                script.lines = [reveal, right, right, confirm, "expect ply 2", right, "expect ply 3", left,
                                "expect-now opening true", f"expect-now display-fen {row[1]}",
                                "expect ply 1", "expect lastmove e8d7", "expect solution true",
                                "expect assisted true", "wait 30", "expect ply 1",
                                up, "expect ply 1", down, "expect ply 1", right, "expect ply 2",
                                confirm, "expect ply 3", confirm, "expect solved true",
                                left, "expect ply 1", "expect lastmove e8d7", "expect assisted true",
                                confirm, "expect ply 2", "expect successful false"]
                self.replay(script, arguments=["--progress", str(progress)])
                with closing(sqlite3.connect(progress)) as db, db:
                    self.assertEqual(db.execute("SELECT attempts,successes FROM progress").fetchall(), [(1, 0)])

    def test_solution_steps_with_right_without_moving_cursor(self):
        moves = "h8g8 " + " ".join(["a1b1", "g8h8", "b1a1", "h8g8"] * 4 + ["a1b1"])
        pack = "scroll\t7k/8/8/8/8/8/8/K7 b - - 0 1\t" + moves + "\t0\tfixture\n"
        script = Script()
        script.lines = ["button y", "button dpright", "button dpright", "button a", "expect solution true", "expect ply 2", "expect cursor-visible false"]
        for ply in range(3, len(moves.split()) + 1):
            script.lines += ["button dpright", f"expect ply {ply}", "expect cursor-visible false"]
        script.lines += ["expect solved true", "expect successful false", "button dpup",
                         f"expect ply {len(moves.split())}", "button leftshoulder",
                         "expect solution false", "expect assisted false", "button dpup", "expect cursor e4"]
        self.replay(script, pack)

    def test_database_validation_and_unknown_progress_are_safe(self):
        result = self.run_app(["--validate-db", str(self.catalog)])
        self.assertIn("Validated 10 puzzles", result.stdout)
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            progress = Path(folder) / "foreign.sqlite3"
            with closing(sqlite3.connect(progress)) as db, db:
                db.execute("CREATE TABLE sqlitefoo(important TEXT)")
                db.execute("INSERT INTO sqlitefoo VALUES ('keep me')")
            before = progress.read_bytes()
            self.run_app(["--progress", str(progress), "--smoke-test"], success=False)
            self.assertEqual(progress.read_bytes(), before)
            bad = Path(folder) / "bad.sqlite3"
            rows = list(tsv_rows(ROOT / "data/sample.tsv"))
            rows[-1][1] = "invalid FEN"
            write_database(rows, bad)
            self.run_app(["--pack", str(bad), "--smoke-test"])  # Lazy: validates only the fetched puzzle.
            self.run_app(["--validate-db", str(bad)], success=False)
