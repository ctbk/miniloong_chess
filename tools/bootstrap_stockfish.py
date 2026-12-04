#!/usr/bin/env python3
"""Build a native engine export from the pinned upstream Stockfish 11 source."""
import argparse
import json
from pathlib import Path
import platform
import shlex
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
EXPORT = ROOT / ".local" / "engine-export"
UPSTREAM = "https://github.com/official-stockfish/Stockfish.git"
COMMIT = "c3483fa9a7d7c0ffa9fcc32b467ca844cfb63790"
SOURCE_ARCHIVE = "corresponding-source.tar.gz"
BUILD_INFO = "build-info.json"


def native_profile():
    host = (platform.system(), platform.machine())
    if host == ("Darwin", "arm64"):
        # Stockfish 11 predates Apple Silicon; its Darwin defaults assume x86.
        flags = ("-Wall -Wcast-qual -Wextra -Wshadow -pedantic -fno-exceptions "
                 "-std=c++11 -O3 -flto -DNDEBUG -DIS_64BIT -DNO_PREFETCH -arch arm64")
        return "stockfish-11-macos-arm64", "clang++", [
            "ARCH=general-64", "COMP=clang", "COMPCXX=clang++",
            f"CXXFLAGS={flags}", f"LDFLAGS={flags} -lpthread",
        ]
    if host == ("Linux", "x86_64"):
        return "stockfish-11-linux-x86_64", "g++", ["ARCH=x86-64", "COMP=gcc", "COMPCXX=g++"]
    raise ValueError(f"No native Stockfish bootstrap for {' '.join(host)}. "
                     "Set POCKET_ENGINE_DIR in CMake to a complete target export.")


def bootstrap(jobs):
    binary, compiler, options = native_profile()
    if EXPORT.exists():
        info_path = EXPORT / BUILD_INFO
        required = (binary, SOURCE_ARCHIVE, "COPYING.txt", "README.md", BUILD_INFO)
        if (all((EXPORT / name).is_file() for name in required)
                and json.loads(info_path.read_text(encoding="utf-8")).get("source_commit") == COMMIT):
            print(f"Stockfish bundle already prepared at {EXPORT}")
            return
        raise ValueError(f"Move or remove the incomplete or outdated Stockfish export at {EXPORT}, then retry.")

    version = subprocess.check_output([compiler, "--version"], text=True).strip()
    EXPORT.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="stockfish-bootstrap-", dir=EXPORT.parent) as folder:
        work = Path(folder)
        source = work / "source.git"
        bundle = work / "bundle"
        bundle.mkdir()
        subprocess.run(["git", "init", "--quiet", "--bare", str(source)], check=True)
        git = ["git", "--git-dir", str(source)]
        subprocess.run([*git, "fetch", "--no-tags", "--depth", "1", UPSTREAM, COMMIT], check=True)
        fetched = subprocess.check_output([*git, "rev-parse", "FETCH_HEAD"], text=True).strip()
        if fetched != COMMIT:
            raise ValueError(f"Expected Stockfish commit {COMMIT}, fetched {fetched}")
        archive = bundle / SOURCE_ARCHIVE
        with archive.open("wb") as output:
            subprocess.run([*git, "archive", "--format=tar.gz", "--prefix=stockfish-11/", COMMIT],
                           stdout=output, check=True)
        subprocess.run(["tar", "-xzf", str(archive), "-C", str(work)], check=True)
        tree = work / "stockfish-11"
        build = ["make", "-C", "src", f"-j{jobs}", "build", *options]
        subprocess.run(build, cwd=tree, check=True)
        shutil.copy2(tree / "src" / "stockfish", bundle / binary)
        shutil.copyfile(tree / "Copying.txt", bundle / "COPYING.txt")
        (bundle / "README.md").write_text(
            f"Stockfish 11 from {UPSTREAM} at {COMMIT}.\n"
            f"Extract {SOURCE_ARCHIVE}, enter stockfish-11/, and rebuild with:\n\n"
            f"    {shlex.join(build)}\n", encoding="utf-8")
        (bundle / BUILD_INFO).write_text(json.dumps({
            "source_url": UPSTREAM, "source_commit": COMMIT, "binary": binary,
            "compiler": version, "build_command": build,
        }, indent=2) + "\n", encoding="utf-8")
        bundle.rename(EXPORT)
    print(f"Prepared Stockfish bundle at {EXPORT}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    try:
        bootstrap(args.jobs)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Stockfish bootstrap failed: {error}\n")


if __name__ == "__main__":
    main()
