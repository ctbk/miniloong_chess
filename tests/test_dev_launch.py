from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class DevLaunchTests(unittest.TestCase):
    def plan(self, target, *variables, cwd=ROOT):
        return subprocess.run(["make", "--no-print-directory", "--dry-run", "-f", str(ROOT / "Makefile"),
                               target, "CMAKE_ARGS=", *variables],
                              cwd=cwd, text=True, capture_output=True, check=True).stdout

    def launch_arguments(self, *variables, cwd=ROOT):
        # Dry-run only: no compilation, GUI, downloads, or catalog dependency.
        commands = [shlex.split(line) for line in self.plan("dev", *variables, cwd=cwd).splitlines()
                    if line.startswith("./") and shlex.split(line)[0].endswith("/pocket-chess")]
        self.assertEqual(len(commands), 1)
        return commands[0]

    def test_dev_uses_app_default_even_with_a_million_puzzle_export(self):
        for build in ("build/native", "build/alternate"):
            with self.subTest(build=build), tempfile.TemporaryDirectory() as folder:
                catalog = Path(folder) / "catalogs/puzzles-1000000.sqlite3"
                catalog.parent.mkdir()
                catalog.touch()  # Presence only; dry-run never opens it.
                args = self.launch_arguments("ARGS=", "DEV_CATALOG=", f"DEBUG_BUILD={build}", cwd=folder)
                self.assertEqual(args, [f"./{build}/pocket-chess"])

    def test_explicit_pack_overrides_dev_catalog(self):
        with tempfile.TemporaryDirectory() as folder:
            args = self.launch_arguments("ARGS=--pack build/custom.sqlite3 --handheld",
                                         "DEV_CATALOG=build/chosen.sqlite3", "DEBUG_BUILD=build/alternate", cwd=folder)
        self.assertEqual(args, ["./build/alternate/pocket-chess", "--pack", "build/chosen.sqlite3",
                                "--pack", "build/custom.sqlite3", "--handheld"])

    def test_dev_catalog_can_be_overridden(self):
        with tempfile.TemporaryDirectory() as folder:
            args = self.launch_arguments("ARGS=", "DEV_CATALOG=build/chosen.sqlite3", cwd=folder)
        self.assertEqual(args[-2:], ["--pack", "build/chosen.sqlite3"])

    def test_dev_uses_the_same_required_engine_build_as_debug(self):
        variables = ("DEBUG_BUILD=build/test-engine",
                     "ARGS=--progress :memory: --handheld")
        plan = self.plan("dev", *variables)
        self.assertTrue(plan.startswith(self.plan("debug", *variables)))
        self.assertIn("./build/test-engine/pocket-chess", plan)
        self.assertIn("--progress :memory: --handheld", plan)
        self.assertEqual(plan.count("--build"), 1)
        self.assertIn("--target pocket-chess", plan)

    def test_stockfish_setup_is_explicit(self):
        self.assertIn("tools/bootstrap_stockfish.py --jobs 2", self.plan("stockfish", "JOBS=2"))
        for target in ("all", "debug", "check"):
            with self.subTest(target=target):
                self.assertNotIn("bootstrap_stockfish.py", self.plan(target))

    def test_app_configuration_requires_the_engine_export(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            result = subprocess.run(
                ["cmake", "-S", str(ROOT), "-B", folder, "-DBUILD_TESTING=OFF",
                 f"-DPOCKET_ENGINE_DIR={folder}/missing"],
                text=True, capture_output=True, timeout=20,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("every app build requires Stockfish", " ".join(result.stderr.split()))


if __name__ == "__main__":
    unittest.main()
