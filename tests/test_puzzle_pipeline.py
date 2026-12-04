from contextlib import closing, redirect_stderr, redirect_stdout
import csv
import io
import json
from collections import Counter
from pathlib import Path
import random
import sqlite3
import tempfile
import unittest
from unittest.mock import Mock, patch
from urllib.error import HTTPError, URLError

from tools import puzzle_pipeline as pipeline
from tools.puzzle_db import APPLICATION_ID, SCHEMA_VERSION, random_order


class PipelineTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.source = Path(self.folder.name) / "puzzles.csv"
        self.output = Path(self.folder.name) / "puzzles.sqlite3"
        self.rows = [
            ["00001", "fen", "e2e4 e7e5", 900, "fork short short", -100, 78],
            ["AbC02", "fen", "e2e4 e7e5", 1500, "mate short", 80, 78],
            ["third", "fen", "e2e4 e7e5", 4000, "mate", 100, 78],
        ]
        self.write_source()

    def write_source(self):
        with self.source.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(["PuzzleId", "FEN", "Moves", "Rating", "Themes", "Popularity", "RatingDeviation"])
            writer.writerows(self.rows)

    def test_unfiltered_statistics_and_histogram_boundaries(self):
        report = pipeline.process(self.source, stats=True)
        self.assertEqual(report["puzzles"], 3)
        self.assertIsNone(report["min_popularity"])
        self.assertEqual(report["tags"], {"fork": 1, "short": 2, "mate": 2})
        for key, values in (("popularity", [-100, 80, 100]), ("difficulty", [900, 1500, 4000])):
            distribution = report[key]
            self.assertEqual(distribution["min"], min(values))
            self.assertEqual(distribution["max"], max(values))
            self.assertAlmostEqual(distribution["mean"], sum(values) / 3)
            self.assertEqual(sum(bucket["count"] for bucket in distribution["histogram"]), 3)
            for value in values:
                matching = [bucket for bucket in distribution["histogram"]
                            if bucket["min"] <= value <= bucket["max"]]
                self.assertEqual(len(matching), 1)
                self.assertEqual(matching[0]["count"], 1)

    def test_filtered_export_preserves_app_schema_ids_ratings_and_tags(self):
        report = pipeline.process(self.source, 80, self.output, stats=True)
        self.assertEqual(report["puzzles"], 2)
        self.assertEqual(report["tags"], {"mate": 2, "short": 1})
        with closing(sqlite3.connect(self.output)) as db:
            self.assertEqual(db.execute("PRAGMA application_id").fetchone()[0], APPLICATION_ID)
            self.assertEqual(db.execute("PRAGMA user_version").fetchone()[0], SCHEMA_VERSION)
            self.assertEqual(db.execute("PRAGMA integrity_check").fetchone()[0], "ok")
            self.assertEqual(db.execute("SELECT id, rating, themes FROM puzzles ORDER BY puzzle_key").fetchall(),
                             [("AbC02", 1500, "mate short"), ("third", 4000, "mate")])
            self.assertEqual(db.execute("SELECT theme, rating FROM puzzle_themes ORDER BY theme, rating").fetchall(),
                             [("mate", 1500), ("mate", 4000), ("short", 1500)])
            self.assertTrue(db.execute("SELECT 1 FROM sqlite_master WHERE name='puzzles_rating'").fetchone())
            self.assertEqual(dict(db.execute("SELECT id,random_order FROM puzzles")),
                             {puzzle_id: random_order(puzzle_id) for puzzle_id in ("AbC02", "third")})
            self.assertEqual([row[2] for row in db.execute("PRAGMA index_info(puzzles_random)")],
                             ["random_order", "puzzle_key"])
        pipeline.process(self.source, output=self.output)
        with closing(sqlite3.connect(self.output)) as db:
            self.assertEqual(db.execute("SELECT id FROM puzzles ORDER BY puzzle_key").fetchall(),
                             [("00001",), ("AbC02",), ("third",)])

    def test_empty_statistics_and_export_preserves_existing_file(self):
        self.rows = self.rows[:1]
        self.write_source()
        report = pipeline.process(self.source, 100, stats=True)
        self.assertEqual(report["puzzles"], 0)
        self.assertEqual(report["tags"], {})
        self.assertIsNone(report["popularity"]["mean"])
        self.output.write_text("existing")
        with self.assertRaisesRegex(ValueError, "No matching puzzles"):
            pipeline.process(self.source, 100, self.output)
        self.assertEqual(self.output.read_text(), "existing")

    def test_invalid_rows_and_duplicate_ids_preserve_existing_export(self):
        self.output.write_text("existing")
        for index, value in ((3, "bad"), (3, 4001), (5, 101), (0, "bad\0id"), (2, "e2e4"),
                             (6, "bad"), (6, ""), (6, -1)):
            with self.subTest(index=index, value=value):
                original = self.rows[-1][index]
                self.rows[-1][index] = value
                self.write_source()
                with self.assertRaisesRegex(ValueError, "CSV line"):
                    pipeline.process(self.source, output=self.output)
                self.assertEqual(self.output.read_text(), "existing")
                self.rows[-1][index] = original
        self.rows[-1][0] = self.rows[0][0]
        self.write_source()
        with self.assertRaises(sqlite3.IntegrityError):
            pipeline.process(self.source, output=self.output)
        self.assertEqual(self.output.read_text(), "existing")

    def test_missing_columns_and_invalid_threshold(self):
        self.source.write_text("PuzzleId,Rating\none,1000\n")
        with self.assertRaisesRegex(ValueError, "Missing required"):
            pipeline.process(self.source, stats=True)
        with self.assertRaisesRegex(ValueError, "Minimum popularity"):
            pipeline.process(self.source, 101)

    def test_rd_default_boundary_override_and_popularity_intersection(self):
        for row, rd in zip(self.rows, (77, 78, 79)):
            row[6] = rd
        self.write_source()
        report = pipeline.process(self.source, stats=True)
        self.assertEqual(report["max_rd"], 78)
        self.assertEqual(report["puzzles"], 2)
        self.assertEqual(pipeline.process(self.source, max_rd=79)["puzzles"], 3)
        self.assertEqual(pipeline.process(self.source, max_rd=77)["puzzles"], 1)
        self.assertEqual(pipeline.process(self.source, max_rd=0)["puzzles"], 0)
        report = pipeline.process(self.source, 80, self.output, True, limit=3, seed=42)
        self.assertEqual(report["available_puzzles"], 1)
        self.assertEqual(report["puzzles"], 1)
        with closing(sqlite3.connect(self.output)) as db:
            self.assertEqual(db.execute("SELECT id FROM puzzles").fetchall(), [("AbC02",)])

    def test_rd_filters_nested_census_and_preserves_containment(self):
        for row, rd in zip(self.rows, (0, 78, 79)):
            row[6] = rd
        self.write_source()
        result = pipeline.process_multiple(self.source, [1, 2, 3], self.output, stats=True, seed=42)
        self.assertEqual(result["max_rd"], 78)
        self.assertEqual(result["available_puzzles"], 2)
        previous = set()
        for entry in result["exports"]:
            self.assertEqual(entry["max_rd"], 78)
            with closing(sqlite3.connect(entry["output"])) as db:
                ids = {row[0] for row in db.execute("SELECT id FROM puzzles")}
            self.assertLessEqual(previous, ids)
            self.assertLessEqual(ids, {"00001", "AbC02"})
            self.assertEqual(len(ids), min(entry["limit"], 2))
            previous = ids
        zero = pipeline.process(self.source, output=self.output, max_rd=0)
        self.assertEqual(zero["puzzles"], 1)

    def test_rd_cli_aliases_defaults_and_validation(self):
        for row, rd in zip(self.rows, (77, 78, 79)):
            row[6] = rd
        self.write_source()
        for arguments, expected, maximum in (([], 2, 78), (["--max-rd", "77"], 1, 77),
                                             (["--max_rd", "79"], 3, 79)):
            stdout = io.StringIO()
            with redirect_stdout(stdout), redirect_stderr(io.StringIO()):
                pipeline.main(["--source", str(self.source), "--stats", *arguments])
            report = json.loads(stdout.getvalue())
            self.assertEqual((report["puzzles"], report["max_rd"]), (expected, maximum))
        for maximum in ("-1", "bad", "78.5"):
            with redirect_stderr(io.StringIO()), patch.object(pipeline, "download_latest") as download:
                with self.assertRaises(SystemExit) as error:
                    pipeline.main(["--download", "--max-rd", maximum])
                self.assertEqual(error.exception.code, 2)
                download.assert_not_called()

    def test_custom_rd_cli_nested_exports(self):
        for row, rd in zip(self.rows, (0, 78, 79)):
            row[6] = rd
        self.write_source()
        stdout = io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(io.StringIO()):
            pipeline.main(["--source", str(self.source), "--max_rd", "0", "--sizes", "1,2",
                           "--export", str(self.output), "--stats"])
        report = json.loads(stdout.getvalue())
        self.assertEqual(report["available_puzzles"], 1)
        for entry in report["exports"]:
            self.assertEqual(entry["max_rd"], 0)
            with closing(sqlite3.connect(entry["output"])) as db:
                self.assertEqual(db.execute("SELECT id FROM puzzles").fetchall(), [("00001",)])

    def test_rd_is_required_and_empty_filtered_export_is_atomic(self):
        self.output.write_text("existing")
        for row in self.rows:
            row[6] = 79
        self.write_source()
        with self.assertRaisesRegex(ValueError, "No matching puzzles"):
            pipeline.process(self.source, output=self.output)
        self.assertEqual(self.output.read_text(), "existing")
        with self.source.open("w", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(["PuzzleId", "FEN", "Moves", "Rating", "Themes", "Popularity"])
            writer.writerows(row[:6] for row in self.rows)
        with self.assertRaisesRegex(ValueError, "RatingDeviation"):
            pipeline.process(self.source, output=self.output)
        self.assertEqual(self.output.read_text(), "existing")

    def test_sampling_plan_rejects_different_rd_filter(self):
        plan = pipeline.SamplingPlan.census(self.source, max_rd=79)
        with self.assertRaisesRegex(ValueError, "Sampling plan does not match"):
            pipeline.process(self.source, output=self.output, limit=1, sampling_plan=plan)
        report = pipeline.process(self.source, output=self.output, limit=1,
                                  sampling_plan=plan, max_rd=79)
        self.assertEqual(report["puzzles"], 1)

    def test_cli_statistics_export_and_errors(self):
        stdout, stderr = io.StringIO(), io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(stderr):
            pipeline.main(["--source", str(self.source), "--min-popularity", "80",
                           "--stats", "--export", str(self.output)])
        self.assertEqual(json.loads(stdout.getvalue())["puzzles"], 2)
        self.assertIn("Wrote 2 puzzles", stderr.getvalue())
        for arguments in ([], ["--stats", "--min-popularity", "101"],
                          ["--stats", "--source", str(self.source), "--export", str(self.source)],
                          ["--download", "--source", str(self.source)]):
            with self.subTest(arguments=arguments), redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as error:
                    pipeline.main(arguments)
                self.assertEqual(error.exception.code, 2)

    def test_csv_zst_stream_when_optional_dependency_is_available(self):
        try:
            import zstandard
        except ImportError:
            self.skipTest("optional host zstandard is not installed")
        compressed = self.source.with_suffix(".csv.zst")
        compressed.write_bytes(zstandard.ZstdCompressor().compress(self.source.read_bytes()))
        self.assertEqual(pipeline.process(compressed, 80, stats=True),
                         pipeline.process(self.source, 80, stats=True))

    def test_missing_source_explains_download_without_accessing_network(self):
        missing = Path(self.folder.name) / "missing.csv.zst"
        stderr = io.StringIO()
        with patch.object(pipeline, "download_latest") as download, redirect_stderr(stderr):
            with self.assertRaises(SystemExit) as error:
                pipeline.main(["--source", str(missing), "--stats"])
        self.assertEqual(error.exception.code, 1)
        self.assertIn("Puzzle source not found", stderr.getvalue())
        self.assertIn("--download", stderr.getvalue())
        self.assertIn("--source", stderr.getvalue())
        download.assert_not_called()

    def test_limit_and_seed_cli_validation(self):
        for arguments in (["--stats", "--limit", "1"], ["--stats", "--seed", "7"],
                          ["--export", str(self.output), "--limit", "0"],
                          ["--export", str(self.output), "--limit", "-1"]):
            with self.subTest(arguments=arguments), redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as error:
                    pipeline.main(arguments)
                self.assertEqual(error.exception.code, 2)

    def test_multiple_sizes_cli_and_output_names(self):
        stdout = io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(io.StringIO()):
            pipeline.main(["--source", str(self.source), "--export", str(self.output),
                           "--limit", "3,1,2,1", "--seed", "42", "--stats"])
        report = json.loads(stdout.getvalue())
        previous = set()
        for entry, size in zip(report["exports"], (1, 2, 3)):
            self.assertEqual(entry["limit"], size)
            self.assertEqual(entry["puzzles"], size)
            self.assertEqual(Path(entry["output"]).name, f"puzzles-{size}.sqlite3")
            with closing(sqlite3.connect(entry["output"])) as db:
                ids = {row[0] for row in db.execute("SELECT id FROM puzzles")}
            self.assertLessEqual(previous, ids)
            previous = ids
        self.assertFalse(self.output.exists())

    def test_multiple_size_parser_and_templates(self):
        self.assertEqual(pipeline.parse_limits("100,5,5,50"), [5, 50, 100])
        self.assertEqual(pipeline.export_paths(Path("pack-{size}.sqlite3"), [5, 50]),
                         [Path("pack-5.sqlite3"), Path("pack-50.sqlite3")])
        for sizes in ("", "0,5", "5,-1", "5,", "5,no", "1.5,5"):
            with self.subTest(sizes=sizes), redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as error:
                    pipeline.main(["--export", str(self.output), "--limit", sizes])
                self.assertEqual(error.exception.code, 2)

    def test_limited_cli_statistics_describe_export(self):
        stdout = io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(io.StringIO()):
            pipeline.main(["--source", str(self.source), "--export", str(self.output),
                           "--limit", "1", "--seed", "42", "--stats"])
        report = json.loads(stdout.getvalue())
        self.assertEqual(report["puzzles"], 1)
        self.assertEqual(report["available_puzzles"], 3)
        self.assertEqual(report["limit"], 1)
        self.assertEqual(report["seed"], 42)
        self.assertEqual(sum(bucket["count"] for bucket in report["difficulty"]["histogram"]), 1)

    def test_limit_above_available_exports_entire_filtered_source(self):
        report = pipeline.process(self.source, 80, self.output, True, limit=100, seed=7)
        self.assertEqual(report["puzzles"], 2)
        self.assertEqual(report["available_puzzles"], 2)
        with closing(sqlite3.connect(self.output)) as db:
            self.assertEqual(db.execute("SELECT id FROM puzzles ORDER BY puzzle_key").fetchall(),
                             [("AbC02",), ("third",)])

    def test_limited_export_is_atomic_on_empty_or_changed_source(self):
        self.rows = self.rows[:1]
        self.write_source()
        self.output.write_text("existing")
        with self.assertRaisesRegex(ValueError, "No matching puzzles"):
            pipeline.process(self.source, 100, self.output, limit=1)
        plan = pipeline.SamplingPlan.census(self.source)
        self.source.write_text(self.source.read_text() + "broken\n")
        with self.assertRaisesRegex(ValueError, "source changed"):
            pipeline.process(self.source, output=self.output, limit=1, sampling_plan=plan)
        self.assertEqual(self.output.read_text(), "existing")


class SamplingTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.source = Path(self.folder.name) / "source.csv"
        self.output = Path(self.folder.name) / "sample.sqlite3"
        # Deliberately skewed difficulty, overlapping tags, rare/empty signatures,
        # and a low-popularity group that must not influence the filtered census.
        self.groups = [(900, "common short", 160), (900, "short common rare", 40),
                       (900, "other", 30), (900, "", 10),
                       (1600, "common long", 60), (1600, "long common rare", 20),
                       (4000, "rare long", 10)]
        with self.source.open("w", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(["PuzzleId", "FEN", "Moves", "Rating", "Themes", "Popularity", "RatingDeviation"])
            for group, (rating, themes, count) in enumerate(self.groups):
                for index in range(count):
                    writer.writerow([f"{group:02d}-{index:04d}", "fen", "e2e4 e7e5", rating, themes, 90, 78])
            for index in range(100):
                writer.writerow([f"excluded-{index}", "fen", "e2e4 e7e5", 300, "excluded", -10, 78])
        self.plan = pipeline.SamplingPlan.census(self.source, 80)

    def test_integer_apportionment_properties(self):
        rng = random.Random(7)
        for _ in range(100):
            counts = {key: rng.randrange(1, 1000) for key in range(12)}
            total = sum(counts.values())
            target = rng.randrange(total + 1)
            quotas = pipeline.proportional_quotas(counts, target, rng)
            self.assertEqual(sum(quotas.values()), target)
            for key, quota in quotas.items():
                self.assertLessEqual(quota, counts[key])
                self.assertLess(abs(quota * total - counts[key] * target), total)

    def test_hierarchical_quotas_and_overlapping_tag_frequencies(self):
        for limit in (1, 7, 50, 100, 329, 330, 1000):
            with self.subTest(limit=limit):
                quotas = self.plan.quotas(limit, random.Random(42))
                target, total = min(limit, 330), 330
                self.assertEqual(sum(quotas.values()), target)
                source_bins, sample_bins, sample_tags = Counter(), Counter(), Counter()
                for (difficulty, tags), count in self.plan.counts.items():
                    quota = quotas[difficulty, tags]
                    self.assertTrue(0 <= quota <= count)
                    source_bins[difficulty] += count
                    sample_bins[difficulty] += quota
                    sample_tags.update({tag: quota for tag in tags})
                for difficulty, count in source_bins.items():
                    self.assertLess(abs(sample_bins[difficulty] * total - count * target), total)
                for tag, count in self.plan.tags.items():
                    self.assertLessEqual(abs(sample_tags[tag] - count * target / total), 4)
                self.assertNotIn("excluded", sample_tags)

    def test_full_tag_set_quotas_are_floor_or_ceiling(self):
        rng = random.Random(7)
        for _ in range(40):
            limit = rng.randrange(1, 331)
            quotas = self.plan.quotas(limit, rng)
            populations, targets = Counter(), Counter()
            for (difficulty, tags), count in self.plan.counts.items():
                populations[difficulty] += count
                targets[difficulty] += quotas[difficulty, tags]
            for key, count in self.plan.counts.items():
                difficulty = key[0]
                self.assertLess(abs(quotas[key] * populations[difficulty] -
                                    targets[difficulty] * count), populations[difficulty])

    def test_systematic_rounding_does_not_systematically_drop_rare_tags(self):
        counts = Counter({(3, ("common",)): 100})
        for index in range(50):
            counts[3, ("common", f"rare-{index:02d}")] = 2
        tags = Counter({"common": 200, **{f"rare-{index:02d}": 2 for index in range(50)}})
        plan = pipeline.SamplingPlan(self.source, None, {}, counts, tags)
        selected = Counter()
        # Exhaust all equally likely systematic offsets: every rare stratum
        # must have exactly its ideal quota in expectation, not round to zero.
        for offset in range(200):
            rng = Mock()
            rng.random.return_value = 0.5
            rng.randrange.return_value = offset
            selected.update(plan.quotas(20, rng))
        for key, population in counts.items():
            self.assertEqual(selected[key], 20 * population)

    def test_sampling_exact_unique_reproducible_and_not_source_prefix(self):
        def sample_ids(seed):
            return [fields[0] for fields, _ in self.plan.sample(50, seed)]
        first = sample_ids(42)
        self.assertEqual(len(first), 50)
        self.assertEqual(len(set(first)), 50)
        self.assertEqual(first, sample_ids(42))
        self.assertNotEqual(first, sample_ids(43))
        self.assertTrue(any(puzzle_id.startswith("00-") and int(puzzle_id[3:]) > 50 for puzzle_id in first))
        selected = Counter(pipeline.stratum(fields) for fields, _ in self.plan.sample(50, 42))
        expected = self.plan.quotas(50, random.Random(42))
        self.assertEqual(selected, Counter({key: quota for key, quota in expected.items() if quota}))

    def test_each_row_can_be_selected_without_first_row_bias(self):
        counts = Counter()
        for seed in range(300):
            for fields, _ in self.plan.sample(1, seed):
                counts[fields[0]] += 1
        # The largest difficulty bin wins the single quota. Its rows are still
        # selected randomly, not from the beginning of the source.
        self.assertGreater(len(counts), 100)
        self.assertTrue(any(key.endswith("0159") for key in counts))

    def test_sampled_database_preserves_selected_content(self):
        report = pipeline.process(self.source, 80, self.output, True, 50, 42, self.plan)
        self.assertEqual(report["puzzles"], 50)
        expected = [tuple(fields[:3] + [int(fields[3]), fields[4]])
                    for fields, _ in self.plan.sample(50, 42)]
        with closing(sqlite3.connect(self.output)) as db:
            actual = db.execute("SELECT id, fen, moves, rating, themes FROM puzzles ORDER BY puzzle_key").fetchall()
            self.assertEqual(actual, expected)
            self.assertEqual(db.execute("PRAGMA integrity_check").fetchone()[0], "ok")

    def test_late_changes_abort_atomic_export(self):
        self.output.write_text("existing")
        original = pipeline.selected_rows

        def changed_rows(source, minimum, max_rd, **kwargs):
            yield from original(source, minimum, max_rd, **kwargs)
            source.touch()

        with patch.object(pipeline, "selected_rows", side_effect=changed_rows):
            with self.assertRaisesRegex(ValueError, "source changed"):
                pipeline.process(self.source, 80, self.output, limit=1, seed=42, sampling_plan=self.plan)
        self.assertEqual(self.output.read_text(), "existing")

    def test_nested_membership_exact_sizes_and_reproducibility(self):
        limits = [1, 2, 7, 20, 50, 100, 101, 329, 330, 1000]

        def collect(seed):
            samples = [set() for _ in limits]
            for first, fields, _ in self.plan.nested_sample(limits, seed):
                for sample in samples[first:]:
                    self.assertNotIn(fields[0], sample)
                    sample.add(fields[0])
            return samples

        samples = collect(42)
        for index, (limit, sample) in enumerate(zip(limits, samples)):
            self.assertEqual(len(sample), min(limit, 330))
            self.assertFalse(any(puzzle_id.startswith("excluded-") for puzzle_id in sample))
            if index:
                self.assertLessEqual(samples[index - 1], sample)
        self.assertEqual(samples, collect(42))
        self.assertNotEqual(samples, collect(43))

    def test_nested_exports_match_stats_and_remain_stratified(self):
        result = pipeline.process_multiple(self.source, [300, 30, 100], self.output, 80, True, 42)
        previous = set()
        for entry in result["exports"]:
            size = entry["limit"]
            with closing(sqlite3.connect(entry["output"])) as db:
                ids = {row[0] for row in db.execute("SELECT id FROM puzzles")}
                difficulty = dict(db.execute("SELECT rating / 250, count(*) FROM puzzles GROUP BY rating / 250"))
                tags = dict(db.execute("SELECT theme, count(*) FROM puzzle_themes GROUP BY theme"))
                self.assertEqual(db.execute("PRAGMA integrity_check").fetchone()[0], "ok")
                self.assertIsNone(db.execute("PRAGMA foreign_key_check").fetchone())
            self.assertEqual(len(ids), size)
            self.assertLessEqual(previous, ids)
            previous = ids
            self.assertEqual(entry["tags"], tags)
            for bin_index, population in ((3, 240), (6, 80), (16, 10)):
                self.assertLess(abs(difficulty.get(bin_index, 0) - size * population / 330), 3)
        self.assertFalse(list(self.output.parent.glob(".puzzle-family-*")))

    def test_nested_database_failure_preserves_all_destinations(self):
        limits = [30, 100]
        paths = pipeline.export_paths(self.output, limits)
        for path in paths:
            path.write_text("existing")
        writer = pipeline.write_database
        calls = 0

        def failing_writer(rows, output):
            nonlocal calls
            calls += 1
            if calls == 2:
                raise sqlite3.IntegrityError("test failure")
            return writer(rows, output)

        with patch.object(pipeline, "write_database", side_effect=failing_writer):
            with self.assertRaisesRegex(sqlite3.IntegrityError, "test failure"):
                pipeline.process_multiple(self.source, limits, self.output, 80, seed=42)
        self.assertEqual([path.read_text() for path in paths], ["existing", "existing"])
        self.assertFalse(list(self.output.parent.glob(".puzzle-family-*")))

    def test_nested_sampling_changed_source_fails(self):
        self.source.touch()
        with self.assertRaisesRegex(ValueError, "source changed"):
            list(self.plan.nested_sample([30, 100], 42))

    def test_nested_source_collision_is_rejected(self):
        source = self.source.with_name("pack-30.csv")
        source.write_text(self.source.read_text())
        with self.assertRaisesRegex(ValueError, "must all differ"):
            pipeline.process_multiple(source, [30, 100], source.with_name("pack.csv"), seed=42)


class SupplementalTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.source = Path(self.folder.name) / "source.csv"
        self.output = Path(self.folder.name) / "export.sqlite3"
        # Put supplemental rows before normal rows to catch filtered-position
        # mistakes and accidental append order in the combined catalog.
        self.rows = []
        for index in range(1105):
            for band, rating in (("upper", 2500), ("top", 2650)):
                self.rows.append([f"{band}-{index}", "fen", "e2e4 e7e5", rating + index % 150,
                                  band, 90, 79 + index % 4])
        self.rows += [[f"normal-{i}", "fen", "e2e4 e7e5", 1500, "fork", 90, 78] for i in range(60)]
        for band, rating in (("upper", 2500), ("top", 2650)):
            self.rows += [[f"normal-{band}-{i}", "fen", "e2e4 e7e5", rating, band, 90, 78] for i in range(5)]
        self.rows += [["reject-rd", "fen", "e2e4 e7e5", 2650, "top", 90, 83],
                      ["reject-pop", "fen", "e2e4 e7e5", 2500, "upper", 79, 82],
                      ["reject-low", "fen", "e2e4 e7e5", 2499, "upper", 90, 82],
                      ["reject-high", "fen", "e2e4 e7e5", 2800, "top", 90, 82]]
        self.write_source()

    def write_source(self):
        with self.source.open("w", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(["PuzzleId", "FEN", "Moves", "Rating", "Themes", "Popularity", "RatingDeviation"])
            writer.writerows(self.rows)

    def ids(self, path):
        with closing(sqlite3.connect(path)) as db:
            return [row[0] for row in db.execute("SELECT id FROM puzzles ORDER BY puzzle_key")]

    def test_adds_1000_new_ids_per_band_without_changing_normal_sample(self):
        normal = {fields[0] for fields, _ in pipeline.SamplingPlan.census(self.source, 80).sample(40, 42)}
        report = pipeline.process(self.source, 80, self.output, True, 40, 42)
        ids = self.ids(self.output)
        self.assertEqual((report["normal_puzzles"], report["supplemental_puzzles"], report["puzzles"]), (40, 2000, 2040))
        self.assertEqual(len(set(ids)), 2040)
        self.assertLessEqual(normal, set(ids))
        source = {row[0]: row for row in self.rows}
        extras = set(ids) - normal
        self.assertEqual(Counter("upper" if int(source[p][3]) < 2650 else "top" for p in extras),
                         {"upper": 1000, "top": 1000})
        self.assertTrue(all(source[p][5] >= 80 and source[p][6] <= 82 for p in extras))
        self.assertFalse(any(p.startswith("reject-") for p in ids))
        positions = {row[0]: i for i, row in enumerate(self.rows)}
        self.assertEqual(ids, sorted(ids, key=positions.get))
        self.assertEqual(sum(b["count"] for b in report["difficulty"]["histogram"]), 2040)
        self.assertEqual([band["added"] for band in report["supplemental"]["bands"]], [1000, 1000])
        pipeline.process(self.source, 80, self.output, limit=40, seed=42)
        self.assertEqual(ids, self.ids(self.output))
        pipeline.process(self.source, 80, self.output, limit=40, seed=43)
        self.assertNotEqual(ids, self.ids(self.output))
        self.assertFalse(list(self.output.parent.glob(".puzzle-export-*")))

    def test_only_largest_enriched_and_smaller_samples_use_enriched_parent(self):
        result = pipeline.process_multiple(self.source, [40, 100, 200], self.output, 80, True, 42)
        self.assertEqual(result["available_puzzles"], 70)
        self.assertEqual(result["normal_largest_puzzles"], 70)
        self.assertEqual(result["enriched_puzzles"], 2070)
        self.assertEqual([entry["puzzles"] for entry in result["exports"]], [40, 100, 2070])
        previous = set()
        first_family = []
        for entry in result["exports"]:
            ids = set(self.ids(entry["output"]))
            self.assertLessEqual(previous, ids)
            self.assertEqual(len(ids), entry["puzzles"])
            self.assertEqual(entry["normal_puzzles"] + entry["supplemental_puzzles"], len(ids))
            # Small children inherit RD 79-82 candidates from their enriched parent.
            self.assertGreater(entry["supplemental_puzzles"], 0)
            previous = ids
            first_family.append(ids)
        again = pipeline.process_multiple(self.source, [40, 100, 200], self.output, 80, True, 42)
        self.assertEqual(first_family, [set(self.ids(e["output"])) for e in again["exports"]])
        standalone = self.output.with_name("standalone.sqlite3")
        pipeline.process(self.source, 80, standalone, limit=200, seed=42)
        self.assertEqual(first_family[-1], set(self.ids(standalone)))

    def test_shortages_overlap_and_stats_only(self):
        self.rows = [["normal", "fen", "e2e4 e7e5", 1500, "fork", 90, 78],
                     ["overlap", "fen", "e2e4 e7e5", 2500, "upper", 90, 78],
                     ["extra-upper", "fen", "e2e4 e7e5", 2649, "upper", 90, 82],
                     ["extra-top", "fen", "e2e4 e7e5", 2650, "top", 90, 82],
                     ["top-end", "fen", "e2e4 e7e5", 2799, "top", 90, 82]]
        self.write_source()
        stats = pipeline.process(self.source, 80, stats=True)
        self.assertEqual(stats["puzzles"], 2)
        self.assertNotIn("supplemental", stats)
        report = pipeline.process(self.source, 80, self.output, stats=True)
        self.assertEqual((report["normal_puzzles"], report["supplemental_puzzles"], report["puzzles"]), (2, 3, 5))
        self.assertEqual([b["added"] for b in report["supplemental"]["bands"]], [1, 2])
        self.assertEqual([b["shortfall"] for b in report["supplemental"]["bands"]], [999, 998])
        # With a relaxed normal RD filter, all rows are already selected: no duplicates.
        report = pipeline.process(self.source, 80, self.output, max_rd=90)
        self.assertEqual((report["normal_puzzles"], report["supplemental_puzzles"]), (5, 0))
        result = pipeline.process_multiple(self.source, [10, 20, 30], self.output, 80, seed=42)
        self.assertEqual([e["puzzles"] for e in result["exports"]], [5, 5, 5])

    def test_supplement_duplicate_or_late_error_preserves_all_outputs(self):
        paths = pipeline.export_paths(self.output, [10, 40])
        for path in paths:
            path.write_text("existing")
        original = list(self.rows)
        for bad in (list(self.rows[0]), ["bad", "fen", "e2e4 e7e5", 2650, "top", 90, "invalid"]):
            self.rows = original + [bad]
            self.write_source()
            with self.assertRaises((ValueError, sqlite3.IntegrityError)):
                pipeline.process_multiple(self.source, [10, 40], self.output, 80, seed=42)
            self.assertEqual([path.read_text() for path in paths], ["existing", "existing"])
            self.assertFalse(list(self.output.parent.glob(".puzzle-family-*")))

    def test_cli_reports_additions_and_keeps_child_sizes(self):
        self.rows = [["normal", "fen", "e2e4 e7e5", 1500, "fork", 90, 78],
                     ["extra-upper", "fen", "e2e4 e7e5", 2500, "upper", 90, 82],
                     ["extra-top", "fen", "e2e4 e7e5", 2650, "top", 90, 82]]
        self.write_source()
        stdout, stderr = io.StringIO(), io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(stderr):
            pipeline.main(["--source", str(self.source), "--export", str(self.output),
                           "--limit", "1,2", "--min-popularity", "80", "--seed", "42", "--stats"])
        report = json.loads(stdout.getvalue())
        self.assertEqual([e["puzzles"] for e in report["exports"]], [1, 3])
        self.assertEqual(report["supplemental"]["max_rd"], 82)
        self.assertIn("2500-2649: added 1/1000", stderr.getvalue())
        self.assertIn("2650-2799: added 1/1000", stderr.getvalue())

    def test_source_change_after_supplement_scan_is_atomic(self):
        self.output.write_text("existing")
        original = pipeline.selected_rows
        def changed_rows(source, minimum, max_rd, **kwargs):
            yield from original(source, minimum, max_rd, **kwargs)
            if max_rd == pipeline.SUPPLEMENTAL_MAX_RD:
                source.touch()
        with patch.object(pipeline, "selected_rows", side_effect=changed_rows):
            with self.assertRaisesRegex(ValueError, "source changed"):
                pipeline.process(self.source, 80, self.output, limit=40, seed=42)
        self.assertEqual(self.output.read_text(), "existing")


class DownloadTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.destination = Path(self.folder.name) / "nested" / "puzzles.csv.zst"
        self.url = "https://example.invalid/puzzles.csv.zst"
        patcher = patch.object(pipeline, "urlopen")
        self.urlopen = patcher.start()
        self.addCleanup(patcher.stop)

    def test_default_download_uses_catalogs_directory(self):
        expected = Path(__file__).resolve().parents[1] / "catalogs/lichess_db_puzzle.csv.zst"
        with patch.object(pipeline, "download_latest", return_value=False) as download, redirect_stderr(io.StringIO()):
            pipeline.main(["--download"])
        download.assert_called_once_with(expected)

    def response(self, body=b"compressed archive", **headers):
        response = io.BytesIO(body)
        response.status = 200
        response.headers = {"ETag": '"v1"', "Last-Modified": "Wed, 21 Oct 2026 12:00:00 GMT",
                            "Content-Length": str(len(body)), **headers}
        self.urlopen.side_effect = None
        self.urlopen.return_value = response
        return response

    def download(self):
        return pipeline.download_latest(self.destination, self.url)

    def test_conditional_get_and_changed_version(self):
        self.response()
        self.assertTrue(self.download())
        stamp = pipeline.file_stamp(self.destination)
        self.urlopen.side_effect = HTTPError(self.url, 304, "Not Modified", {}, None)
        self.assertFalse(self.download())
        request = self.urlopen.call_args.args[0]
        self.assertEqual(request.get_header("If-none-match"), '"v1"')
        self.assertEqual(request.get_header("If-modified-since"), "Wed, 21 Oct 2026 12:00:00 GMT")
        self.assertEqual(pipeline.file_stamp(self.destination), stamp)
        self.response(b"new archive", ETag='"v2"')
        self.assertTrue(self.download())
        self.assertEqual(self.destination.read_bytes(), b"new archive")

    def test_last_modified_only(self):
        self.response(ETag=None)
        self.download()
        self.urlopen.side_effect = HTTPError(self.url, 304, "Not Modified", {}, None)
        self.assertFalse(self.download())
        request = self.urlopen.call_args.args[0]
        self.assertIsNone(request.get_header("If-none-match"))
        self.assertIsNotNone(request.get_header("If-modified-since"))

    def test_invalid_or_stale_cache_never_reuses_validators(self):
        self.response()
        self.download()
        metadata_path = self.destination.with_name(self.destination.name + ".http.json")
        original = metadata_path.read_text()
        for metadata in ("invalid json", "[]", original.replace(self.url, self.url + "other")):
            with self.subTest(metadata=metadata):
                metadata_path.write_text(metadata)
                self.response()
                self.download()
                self.assertIsNone(self.urlopen.call_args.args[0].get_header("If-none-match"))
        self.destination.write_bytes(b"user-modified archive")
        self.response()
        self.download()
        self.assertIsNone(self.urlopen.call_args.args[0].get_header("If-none-match"))
        self.destination.unlink()
        self.response()
        self.download()
        self.assertIsNone(self.urlopen.call_args.args[0].get_header("If-none-match"))

    def test_failed_download_preserves_archive_and_metadata(self):
        self.response()
        self.download()
        metadata_path = self.destination.with_name(self.destination.name + ".http.json")
        original = self.destination.read_bytes(), metadata_path.read_bytes()
        for failure in (URLError("offline"), OSError("connection reset")):
            self.urlopen.side_effect = failure
            with self.assertRaises((URLError, OSError)):
                self.download()
            self.assertEqual((self.destination.read_bytes(), metadata_path.read_bytes()), original)
        for body, length in ((b"partial", "100"), (b"", "0")):
            self.response(body, **{"Content-Length": length})
            with self.assertRaisesRegex(ValueError, "incomplete"):
                self.download()
            self.assertEqual((self.destination.read_bytes(), metadata_path.read_bytes()), original)
        self.assertFalse(list(self.destination.parent.glob(".puzzle-download-*")))

    def test_interrupted_response_preserves_previous_archive(self):
        self.response()
        self.download()
        response = self.response()
        response.read = Mock(side_effect=[b"partial", OSError("connection reset")])
        with self.assertRaises(OSError):
            self.download()
        self.assertEqual(self.destination.read_bytes(), b"compressed archive")


if __name__ == "__main__":
    unittest.main()
