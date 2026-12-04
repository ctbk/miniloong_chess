"""Check the build and test workflow without executing slow suites."""
import ast
import importlib.util
import os
import subprocess
import tempfile
from pathlib import Path
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent


def load_probe(name):
    spec = importlib.util.spec_from_file_location("tier_probe_" + name, ROOT / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class TestTierTests(unittest.TestCase):
    def test_commit_checkpoint_is_native_full_only(self):
        hook = ROOT.parent / ".githooks/pre-commit"
        self.assertTrue(hook.stat().st_mode & 0o111)
        self.assertIn("exec make check-full", hook.read_text())
        self.assertNotIn("make check-all", hook.read_text())

    def test_native_checks_parallelize_ctest_with_requested_jobs(self):
        for target in ("check", "check-full", "sanitize", "sanitize-full", "asan"):
            with self.subTest(target=target):
                result = subprocess.run(
                    ["make", "--no-print-directory", "-n", target, "JOBS=3", "CTEST=ctest"],
                    cwd=ROOT.parent, capture_output=True, text=True, check=True,
                )
                commands = [line.split() for line in result.stdout.splitlines()
                            if line.startswith("ctest ")]
                self.assertEqual(len(commands), 1)
                command = commands[0]
                self.assertEqual(command[command.index("--parallel") + 1], "3")
                self.assertIn("--output-on-failure", command)
                if target in ("check", "sanitize"):
                    self.assertEqual(command[command.index("-L") + 1], "fast")

    def test_clean_removes_only_build_tree(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            preserved = tuple(root / name for name in
                              ("catalogs", ".local/engine-export", "artifacts", "dist", "external profile"))
            for path in (root / "build/native", root / "build/leaf", root / "build/custom", *preserved):
                path.mkdir(parents=True)
                (path / "artifact").touch()

            subprocess.run(["make", "-f", str(ROOT.parent / "Makefile"), "clean",
                            "DEBUG_BUILD=external profile"], cwd=root, capture_output=True, check=True)

            self.assertFalse((root / "build").exists())
            for path in preserved:
                self.assertTrue((path / "artifact").is_file(), path)

    def test_clean_protects_legacy_inputs(self):
        for name in ("engine-export/build-info.json", "puzzle-import/lichess_db_puzzle.csv.zst",
                     "puzzles-1000000.sqlite3"):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as folder:
                root = Path(folder)
                legacy = root / "build" / name
                legacy.parent.mkdir(parents=True)
                legacy.touch()

                result = subprocess.run(["make", "-f", str(ROOT.parent / "Makefile"), "clean"],
                                        cwd=root, capture_output=True, text=True)

                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Refusing to delete legacy input", result.stderr)
                self.assertTrue(legacy.is_file())

    def test_clean_refuses_symlinked_build_directory(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            profile = root / "elsewhere/native"
            profile.mkdir(parents=True)
            (root / "build").symlink_to(profile.parent, target_is_directory=True)

            result = subprocess.run(["make", "-f", str(ROOT.parent / "Makefile"), "clean"],
                                    cwd=root, capture_output=True, text=True)

            self.assertNotEqual(result.returncode, 0)
            self.assertIn("symlinked build directory", result.stderr)
            self.assertTrue(profile.is_dir())

    def test_ui_groups_partition_all_tests_without_running_them(self):
        ui = load_probe("test_ui")
        groups = ("Menus", "Presentation", "Input", "History", "Assistance")
        all_ids = set()
        for group in groups:
            loader = unittest.TestLoader()
            loader.testNamePatterns = [f"*.UI{group}Tests.*"]
            suite = loader.loadTestsFromModule(ui)
            ids = {test.id() for cases in suite for test in cases}
            self.assertTrue(ids, group)
            self.assertTrue(all_ids.isdisjoint(ids), group)
            all_ids.update(ids)
        loader = unittest.TestLoader()
        discovered = {test.id() for cases in loader.loadTestsFromModule(ui) for test in cases}
        self.assertEqual(all_ids, discovered)
        self.assertEqual(len(all_ids), 70)
        self.assertEqual(loader.getTestCaseNames(ui.UIAppTestCase), [])

    def test_ui_groups_have_separate_catalogs_and_artifacts(self):
        ui = load_probe("test_ui")
        with tempfile.TemporaryDirectory() as folder, \
                patch.dict(os.environ, {"POCKET_CHESS_ARTIFACTS": folder}), \
                patch.object(ui, "BINARY", "not-executed"), \
                patch.object(ui, "write_database") as write_database:
            paths = set()
            for group in (ui.UIMenusTests, ui.UIPresentationTests, ui.UIInputTests,
                          ui.UIHistoryTests, ui.UIAssistanceTests):
                group.setUpClass()
                self.assertEqual(group.artifacts, Path(folder) / group.__name__)
                self.assertEqual(group.catalog, group.artifacts / "sample.sqlite3")
                self.assertTrue(group.artifacts.is_dir())
                paths.add(group.catalog)
            self.assertEqual(len(paths), 5)
            self.assertEqual({call.args[1] for call in write_database.call_args_list}, paths)

    def test_sqlite_contexts_explicitly_close_connections(self):
        for name in ("test_ui.py", "test_database.py"):
            tree = ast.parse((ROOT / name).read_text())
            for node in ast.walk(tree):
                if not isinstance(node, ast.With):
                    continue
                for item in node.items:
                    context = item.context_expr
                    bare_connection = (isinstance(context, ast.Call)
                                       and isinstance(context.func, ast.Attribute)
                                       and isinstance(context.func.value, ast.Name)
                                       and context.func.value.id == "sqlite3"
                                       and context.func.attr == "connect")
                    self.assertFalse(bare_connection, f"{name}:{node.lineno}: use closing()")

    def test_slow_tests_only_enable_for_explicit_opt_in(self):
        for flag in (None, "0", "false", "1"):
            with self.subTest(flag=flag), patch.dict(os.environ, {"POCKET_CHESS_BINARY": "not-executed"}):
                if flag is None:
                    os.environ.pop("POCKET_CHESS_FULL_TESTS", None)
                else:
                    os.environ["POCKET_CHESS_FULL_TESTS"] = flag
                ui = load_probe("test_ui")
                catalog = load_probe("test_database")
                expected_skip = flag != "1"
                for group in (ui.UIMenusTests, ui.UIPresentationTests, ui.UIInputTests,
                              ui.UIHistoryTests, ui.UIAssistanceTests):
                    self.assertEqual(getattr(group, "__unittest_skip__", False), expected_skip)
                self.assertEqual(getattr(catalog.CatalogTests.test_100k_mostly_seen_catalog,
                                         "__unittest_skip__", False), expected_skip)
