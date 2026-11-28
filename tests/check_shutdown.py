"""Targeted native lifecycle test of the real Leaf launcher and application."""
import os
from pathlib import Path
import shutil
import signal
import sqlite3
import subprocess
import sys
import tempfile
import time
from contextlib import closing


def wait_for(predicate, process, log, seconds=8):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if predicate():
            return
        if process.poll() is not None:
            raise AssertionError(f"App exited early ({process.returncode}): {log.read_text()}")
        time.sleep(0.005)
    raise AssertionError(f"Readiness deadline: {log.read_text()}")


def main():
    binary, catalog = (Path(value).resolve() for value in sys.argv[1:])
    source = Path(__file__).resolve().parents[1]
    for phase in ("staging-failure", "startup-error", "idle", "mid-solution", "engine"):
        with tempfile.TemporaryDirectory(prefix="shutdown-fixture.", dir=binary.parent) as folder:
            root = Path(folder)
            pak = root / "pak"
            (pak / "engines").mkdir(parents=True)
            shutil.copy2(binary, pak / "pocket-chess")
            shutil.copy2(source / "packaging/leaf/launch.sh", pak / "launch.sh")
            engine_pid = root / "engine.pid"
            fake = pak / "engines/stockfish-11"
            fake.write_text(f'''#!{sys.executable}
import os, signal, sys
for line in sys.stdin:
    if line.strip() == 'uci': print('uciok', flush=True)
    elif line.strip() == 'isready': print('readyok', flush=True)
    elif line.startswith('go '):
        with open({str(engine_pid)!r}, 'w') as output: output.write(str(os.getpid()))
        signal.pause()
''')
            fake.chmod(0o700)
            if phase == "staging-failure":
                fake.unlink()
            # Redirect only mktemp's staging root, not the production script's
            # process structure. No device or real player history is involved.
            shim = root / "bin"
            shim.mkdir()
            (shim / "mktemp").write_text(f'#!/bin/sh\nexec /usr/bin/mktemp -d "{root}/pocket-chess.XXXXXX"\n')
            (shim / "mktemp").chmod(0o700)
            state = root / "userdata/PocketChess/progress.sqlite3"
            log = root / "logs/pocket-chess.txt"
            ready = root / "ready.bmp"
            args = ["/bin/sh", str(pak / "launch.sh"), "--pack", str(catalog), "--assets", str(source / "assets"),
                    "--software", "--order", "catalog", "--desktop"]
            if phase == "startup-error":
                args.append("--invalid-startup-option")
            if phase in ("mid-solution", "engine"):
                if phase == "engine":
                    # Production actions: choose evaluation, then reject a2b3.
                    commands = ["expect animation idle", "key Tab", "key Down", "key Down", "key Down", "key Return", "key Tab",
                                *(["key Left"] * 5), "key Down", "key Down", "key Return", "key Right", "key Up", "key Return",
                                "expect engine-eval Analyzing...", f"snapshot {ready}"]
                else:
                    commands = ["expect animation idle", *(["key Left"] * 5), "key Down", "key Down", "key Return",
                                *(["key Right"] * 4), *(["key Up"] * 4), "key Return", "expect ply 3",
                                f"snapshot {ready}", "wait 10000"]
                replay = root / "shutdown.replay"
                replay.write_text("\n".join(commands) + "\n")
                args += ["--replay", str(replay)]
            env = dict(os.environ, PATH=str(shim) + os.pathsep + os.environ["PATH"], LOGS_PATH=str(root / "logs"),
                       USERDATA_PATH=str(root / "userdata"), SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
            process = subprocess.Popen(args, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            child = None
            try:
                if phase in ("staging-failure", "startup-error"):
                    assert process.wait(timeout=5) != 0
                    assert not list(root.glob("pocket-chess.??????")), "Failure left staging files behind"
                    assert not state.exists(), "Failure should precede database initialization"
                    print(f"Leaf cleanup passed: {phase}")
                    continue

                def idle_ready():
                    if not state.exists():
                        return False
                    try:
                        with closing(sqlite3.connect(state.as_uri() + "?mode=ro", uri=True, timeout=0)) as db:
                            return db.execute("SELECT count(*) FROM progress").fetchone()[0] > 0
                    except sqlite3.Error:
                        return False

                def engine_ready():
                    return engine_pid.exists() and engine_pid.read_text().strip().isdigit() and ready.exists()

                wait_for(engine_ready if phase == "engine" else ready.exists if phase == "mid-solution" else idle_ready,
                         process, log)
                runtime, = root.glob("pocket-chess.??????")
                assert int((runtime / "owner.pid").read_text()) == process.pid
                name = subprocess.check_output(["ps", "-p", str(process.pid), "-o", "comm="], text=True)
                assert "pocket-chess" in name, f"Leaf still tracks a shell instead of the app: {name}"
                if engine_pid.exists():
                    child = int(engine_pid.read_text())
                process.send_signal(signal.SIGTERM)
                assert process.wait(timeout=5) == 0, log.read_text()
                assert not runtime.exists(), "App did not reclaim its staging directory"
                if child is not None:
                    try:
                        os.kill(child, 0)
                    except ProcessLookupError:
                        child = None
                    else:
                        raise AssertionError("Stockfish child survived app termination")
                with closing(sqlite3.connect(state.as_uri() + "?mode=ro", uri=True)) as db:
                    assert db.execute("PRAGMA integrity_check").fetchone()[0] == "ok"
                    attempted = db.execute("SELECT attempts FROM progress WHERE puzzle_id='00sHx'").fetchone()[0]
                    assert attempted == (1 if phase == "engine" else 0), "Shutdown finalized a clean unfinished attempt"
                print(f"Leaf exec/SIGTERM/cleanup passed: {phase}")
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)
                if child is not None:
                    try:
                        os.kill(child, signal.SIGKILL)
                    except ProcessLookupError:
                        pass


if __name__ == "__main__":
    main()
