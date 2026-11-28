# Local development and testing

Use native macOS for fast feedback. These are tests of the portable app, not
Miniloong firmware, physical input mappings, GPU performance or battery life.
Run commands from the repository root. Tests use isolated histories, never the
player's real progress database.

## Fast loop

```sh
make check       # compile app + fast tests, then run CTest's fast label
make sanitize    # fast tier with ASan/UBSan unit tests and a UBSan app
make dev ARGS='--pack build/native/sample.sqlite3 --progress :memory:'
```

Stockfish is included in every app build. On a fresh checkout, run
`make stockfish` once or supply an existing [engine export](dev-engine.md).
Native app builds generate the 10,000-row starter catalog and ten-row test
fixture offline. Gameplay tests use the fixture; a startup smoke test exercises
the starter default. Do not download the full database or install host
dependencies merely to test.

Fast includes small production-loop SDL/menu/engine/lifecycle checks as well as
SDL-free models and tooling. It does **not** run the complete replay/UI suite or
100K fixture. This distinction is owned by [CMakeLists.txt](../CMakeLists.txt),
not a fixed test count in this guide.

## Test tiers

**Full tiers require explicit user approval.** Routine edits and commit preparation
do not authorize full tests, cross-builds, starting Docker/Colima or device access.

| Command | Scope |
| --- | --- |
| `make check` / `make test` | Fast native tests |
| `make sanitize` | Fast sanitizer profile |
| `make check-full` | Full native UI/replay/idle/100K tier |
| `make sanitize-full` | Full native sanitizer tier |
| `make check-arm` | Packaged ARM suite; fresh ZIP and an available VM required |
| `make check-all` | All three full tiers |

Compilation and CTest use `JOBS` (default 4); use `JOBS=1` for serial debugging.
Profiles are `build/native`, `build/full`, `build/sanitize` and
`build/sanitize-full`. CMake defaults to `POCKET_FULL_TESTS=OFF`; labels
`fast`/`full` select tiers. Python UI/100K tests also require
`POCKET_CHESS_FULL_TESTS=1`. Do not export that flag globally or weaken discovery
gates. [Gate tests](../tests/test_test_tiers.py) protect this policy.

For an explicitly requested individual UI regression:
```sh
POCKET_CHESS_FULL_TESTS=1 POCKET_CHESS_BINARY=build/native/pocket-chess \
  python3 -m unittest discover -s tests -p test_ui.py -k promotion -v
```

UI groups have separate `test-artifacts/UI<Class>Tests/` directories beneath
their build profile. Report skipped/not-run tiers separately from passes.
CI configuration is not evidence that a remote run passed.

### Local commit checkpoint

The user-authorized `.githooks/pre-commit` runs `make check-full` at an actual
commit checkpoint; do not invoke it manually after routine edits. It never starts
a VM. It tests the working tree, not an isolated staged snapshot. Fresh clones
can opt in with `git config --local core.hooksPath .githooks`.

Packaging has no automatic full-pass receipt gate. For an authorized release,
follow the [release checkpoint](leaf.md#release-checkpoint): retain source/build
identity, exact ZIP/executable/catalog hashes and logs, and test the final artifact.

## What is automated

Use the test source for individual cases and assertions; keep product contracts
in [agent requirements](agent-requirements.md), not a second prose inventory here.

| Area | Main coverage |
| --- | --- |
| Chess legality, model timing, animation, hints, demonstrations | [core](../tests/test_core.cpp), [game](../tests/test_game.cpp) |
| Encounter finalization, rating, resumption, streaks, errors | [controller](../tests/test_controller.cpp) |
| SQLite schema, indexed selection, aggregates | [database](../tests/test_database.cpp), [activity](../tests/test_activity.cpp) |
| Reader/writer lifetimes, fsync, rollback | [progress connections](../tests/test_progress_connections.cpp) |
| Typed menu rows, tab/picker navigation and effects | [MoreScreen](../tests/test_more.cpp) |
| Engine protocol and evidence policy | [UCI](../tests/test_dev_engine.cpp), [feedback](../tests/test_engine_feedback.cpp) |
| Real-loop engine/modal idling | [engine idle](../tests/test_dev_engine_idle.cpp) |
| Graphics, sound, window/input policy | [graphics](../tests/test_graphics.cpp), [audio](../tests/test_audio.cpp), [sounds](../tests/test_sounds.cpp), [window events](../tests/test_window_events.cpp) |
| Full UI and catalog scale | [UI groups](../tests/test_ui.py), [catalog](../tests/test_database.py), [replays](../tests/replays/) |
| Import, sampling, backup, packaging | [pipeline](../tests/test_puzzle_pipeline.py), [backup](../tests/test_progress_backup.py), [package](../tests/test_package_leaf.py) |
| Leaf launch/exit cleanup | [shutdown](../tests/check_shutdown.py), [runtime ownership](../tests/test_runtime_directory.cpp) |

Synthetic SDL controller events exercise handlers, not controller discovery,
GUID mappings or physical driver events. Pixel assertions are bounded render checks,
not whole-screen visual-quality guarantees. VM instruction/query-plan budgets are
not SD-card benchmarks. See [hardware acceptance](hardware-test.md).

## Screenshots and reproducible input

F12 (Fn+F12 if intercepted by macOS) captures a uniquely named BMP in ignored
`screenshots/` and prints its absolute path. It works in both profiles and menus,
does not change gameplay/history, and ignores repeats, unfocused and modified keys.
Captures include drawable output/letterboxing, not window chrome.

```sh
make dev ARGS='--handheld --pack build/native/sample.sqlite3 --progress :memory:'
sips -s format png screenshots/FILE.bmp --out screenshots/FILE.png
```

For a reproducible headless capture:
```sh
SDL_VIDEODRIVER=dummy build/native/pocket-chess \
  --pack build/native/sample.sqlite3 --software --all-puzzles --order catalog \
  --replay tests/replays/select-cancel.replay --screenshot build/selection.bmp
```

Omit `SDL_VIDEODRIVER=dummy` to see a window; never export it globally for
interactive work. `--smoke-test --window-size 640x480 --screenshot build/640.bmp`
captures one settled opening frame instead of a replay. Native windows request
drawable pixels, not macOS points; handheld previews do not emulate device density.

Replays use the **production event loop**, never a test-only move application path,
with a deterministic 16ms clock and no real-time sleeps. Start with an existing
[replay](../tests/replays/); the syntax/assertion authority is
[src/replay.cpp](../src/replay.cpp). A minimal sequence:
```text
key Left
expect cursor e4
```

- `key` uses SDL key names; `button` uses SDL controller names. Each sends a
  press/release pair. `key-down`/`key-up` and `button-down`/`button-up` test held
  input; `+` combines simultaneous directions.
- Ordinary input and `expect` wait for accepted animations to settle.
  `expect-now`, `snapshot PATH`, and `wait N` can inspect motion immediately;
  `wait N` advances N replay frames. Snapshot parent directories must exist.
- `focus lost`/`focus gained` and `resize W H` queue production window events.
  Dummy-backend resize tests do not validate native Cocoa dragging/fullscreen.
- `#` starts a comment. EOF exits; malformed commands, failed assertions,
  missing assets and premature exit fail the run.
- Assertion-only FEN/UCI values inspect state; they never bypass controls or expose
  notation in the player UI. See [engine replay notes](dev-engine.md#verification)
  for asynchronous evaluation assertions.

## Debugging and sanitizers

```sh
lldb -- ./build/native/pocket-chess --pack build/native/sample.sqlite3 --progress :memory:
```

Startup logs identify SDL driver/renderer and window/drawable dimensions.
The installed macOS `sdl2-compat` can hang during full-app ASan startup.
Use `make sanitize`; full-app `make asan` is separately opt-in, not a workaround
to run automatically. Report blockers rather than silently dropping checks.

### Battery-conscious redraw checks

Static screens wait for events. Only motion needs frame deadlines; stationary
opening/reply/reading holds sleep to their next boundary. Regression tests check
no-op inputs, hidden engine results and return to idle. A deterministic replay
forces frames, so use real-loop idle tests for scheduling evidence. Wall-clock
frame counts are load-dependent and are not battery measurements.

## Model, recovery, solution assistance, and idle scheduling

To build SDL-free model tests without configuring an application:
```sh
cmake -S . -B build/model-only -DPOCKET_BUILD_APP=OFF -DPOCKET_FULL_TESTS=OFF
cmake --build build/model-only --target test-game test-controller test-more
ctest --test-dir build/model-only -R '^(game|controller|more)$' --output-on-failure
```

The [game](../src/game.cpp), [controller](../src/controller.cpp) and
[menu](../src/more.cpp) models own behavior; tests use real actions and isolated
SQLite rather than a second gameplay implementation. Regression changes should
exercise the layer owning the decision and, where needed, the production adapter.

## Test the packaged ARM executable

Only when ARM testing (or all three test tiers) is explicitly requested, use this procedure from the
project root. On this Apple Silicon Mac, **Colima is the installed open-source
container runtime**; `docker` is its command-line client. Docker Desktop is not
required. A missing `/var/run/docker.sock` does not mean the tools are missing:
Colima may simply be stopped, or the client may be using the wrong context.

### 1. Check the existing runtime (user-managed lifecycle)

**The user starts and stops Colima. Agents must not run `colima start` or
`colima stop`.** Check Docker connectivity first:

```sh
docker context ls
docker info
# Supplemental diagnostic only; a failure is not proof the VM is stopped:
colima status
```

Under Safehouse/sandbox permissions, `colima status` can report "not running"
even when Colima is running. Access to Lima's status socket (`ha.sock`) may be
denied with `operation not permitted`, while the Docker socket remains usable.
A successful `docker info` confirms the runtime is available; proceed without
attempting to start it.

If `docker info` fails, check the Docker context and `DOCKER_HOST` /
`DOCKER_CONTEXT` overrides before concluding the VM is stopped. If startup is
needed, ask the user to start their existing Colima VM, then retry `docker info`.
Do not install Docker Desktop or replace/recreate the existing VM just because
a socket is unavailable.

### 2. Rebuild the ARM executable from the current working tree

The test runner does **not** rebuild the app. An old ZIP tests old code, even if
its version string matches `VERSION`. Rebuild with the pinned SDK image:

```sh
toolchain_image='ghcr.io/utility-muffin-research-kitchen/mlp1-toolchain@sha256:3fa668ce6d399f57f1d391e8a8253f5017ab6d52e71b97ce5b1e955868124014'
docker run --rm -v "$PWD:/work" -v "$HOME/src/stockfish_mlp1/dist/engines:/stockfish-export:ro" -w /work "$toolchain_image" sh -c \
  'cmake -S . -B build/leaf -DPOCKET_ENGINE_DIR=/stockfish-export -DCMAKE_TOOLCHAIN_FILE="$CMAKE_TOOLCHAIN_FILE" -DPython3_EXECUTABLE=/usr/bin/python3 -DPOCKET_HANDHELD=ON -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release && cmake --build build/leaf --parallel 4'
```

The image is cached locally after the first use. The app build uses vendored
dependencies and generates its own ten-row test catalog; no puzzle download is
needed.

### 3. Create a separate, current test ZIP

Packaging defaults to `build/puzzles-1000000.sqlite3`; it must match the current
catalog schema. See [catalog upgrades](storage.md#upgrade-existing-exported-catalogs)
for an existing older export. Do not download/reimport the database just to test.
For an offline ten-puzzle package, append `--catalog build/leaf/sample.sqlite3`
to the packaging command below.

```sh
mkdir -p build/leaf-arm-test
cmake --build build/native --target render-assets
package="build/leaf-arm-test/PocketChess-arm-check-$(date +%Y%m%dT%H%M%S).mlp1.pak.zip"
python3 tools/package_leaf.py build/leaf/pocket-chess "$package"
```

This preserves existing `dist/` packages. The packager refuses to overwrite a
file. A package is stale when its executable/catalog predates the changes being
tested; inspecting the current source or merely finding an existing ZIP is not
proof that its contents are current.

### 4. Run the packaged ARM suite

```sh
TOOLCHAIN_IMAGE="$toolchain_image" sh tools/test_leaf_arm.sh "$package"
```

`make check-arm` calls the same script, but uses the default
`dist/PocketChess-v$(cat VERSION).mlp1.pak.zip`; use it only when that exact ZIP
has been rebuilt for the current code. The explicit test-ZIP invocation above
avoids overwriting or accidentally testing an older release.

The script extracts the **unchanged executable from the ZIP**, prints its SHA-256,
and runs the existing Python suite against it, plus a smoke test, full validation
of the packaged catalog, and ARM-compiled core/game/controller/database/idle tests. The smoke/validation
uses the catalog extracted from the ZIP. Integration tests build isolated SQLite
fixtures from the repository's ten TSV source rows, assets, and replay fixtures.
The UI suite solves all ten puzzles via both input paths and checks rendering,
animations, promotion, rejection, cursor behavior, and profiles.

The production SDK SDL 2.28.5 enables KMSDRM but not a headless backend. The script
downloads the matching SDL 2.28.5 source, verifies its Buildroot-published SHA-256,
and uses the SDK to build a **separate test-only SDL** with the dummy video driver.
A wrapper selects this library and the SDK's loader/runtime; neither the package
nor its executable is rebuilt or modified. Source, build cache, extracted binary,
and test wrapper stay under ignored `build/leaf-arm-test/`. No test library is
installed on the Mac or bundled for the device. The first run needs network
access for SDL and the SDK image; subsequent runs reuse the local caches.
ARM screenshots use `build/leaf-arm-test/test-artifacts/`, separate from native
screenshots so the two suites can run concurrently without overwriting them.

### 5. Include the separate activity checks

The current runner does not include the standalone activity unit target or the
calendar-navigation replay registered in native CTest. Run these too for complete
calendar coverage; this uses the same SDK/runtime and the packaged executable:

```sh
docker run --rm -i -v "$PWD:/work" -v "$HOME/src/stockfish_mlp1/dist/engines:/stockfish-export:ro" -w /work "$toolchain_image" sh -s <<'CONTAINER'
set -eu
cmake --build build/leaf-arm-test/unit-build --target test-activity --parallel 4
"$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$SYSROOT/lib:$SYSROOT/usr/lib" build/leaf-arm-test/unit-build/test-activity
SDL_VIDEODRIVER=dummy build/leaf-arm-test/run-app --pack build/leaf-arm-test/unit-build/sample.sqlite3 --software --replay tests/replays/activity.replay
CONTAINER
```

### 6. Report precisely; leave shutdown to the user

Do not stop Colima after testing; its lifecycle is user-managed, including when
the user started it for this run. Report completion so the user can decide when
to stop it.

Report skipped tests separately from passes, and distinguish ARM VM checks from
physical handheld verification. These
commands do not deploy to the device or open the player's real history database.

## Activity calendar

For an explicitly requested focused calendar replay:
```sh
SDL_VIDEODRIVER=dummy build/native/pocket-chess \
  --pack build/native/sample.sqlite3 --software --replay tests/replays/activity.replay
```

It uses session history and writes `build/activity-*.bmp`. Calendar aggregation
and menu navigation have fast [activity](../tests/test_activity.cpp) and
[MoreScreen](../tests/test_more.cpp) coverage.

### Puzzle options

Filter queries/persistence belong to [database](../tests/test_database.cpp) and
[controller](../tests/test_controller.cpp) tests; picker effects belong to
[MoreScreen](../tests/test_more.cpp). Full UI tests cover SDL input, relaunch and
screenshots. Do not duplicate their assertions as another feature specification.

For picker latency measurements, launch with `--profile-picker`. It logs
preference-save and count-refresh wall times separately to stderr on overview
entry, filter edits, and nearby refreshes. Use a disposable history and compare
the first edit with subsequent edits using the same catalog and filters. The
timings stop before drawing/presenting the frame.

## Import-pipeline checks

Fast pipeline tests use tiny offline fixtures and mocked HTTP; optional zstandard
round trips skip when the host package is absent. If deliberately using the locked
host environment:
```sh
uv sync --locked
uv run python -m unittest discover -s tests -p test_puzzle_pipeline.py -v
```

Large real-archive sampling checks are **explicit opt-in**, not discovery/fast tests:
```sh
uv run tools/test_pipeline_sampling.py
```

This uses an existing archive (no downloads) and writes ignored
`build/pipeline-sampling/` catalogs/reports. Consult `--help` for sizes/filter/seed
overrides. It checks sampling distributions and SQLite integrity, not chess legality;
run the app's `--validate-db` separately. It authorizes no other full suite.

## Keep device testing small

Routine changes use native fast tests. Authorized ARM/VM checks validate ARM
instructions and the packaged app with a test SDL, **not** LoongOS, KMSDRM, GPU,
physical mappings or battery behavior. No trustworthy full device emulator is
configured. Device access itself requires authorization.

Reserve short on-device acceptance for Leaf discovery/launch/exit, library resolution,
display legibility, actual controls/repeat, suspend/reconnect and noexec SD handling.
See [Leaf deployment](leaf.md) and [hardware checklist](hardware-test.md).
