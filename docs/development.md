# Development guide

## Architecture

The production app and desktop testing app are the same executable. SDL2 isolates
display/controller differences; there is no alternate web UI or simulated chess
implementation. C++ owns runtime behavior, and Python is host tooling only.

| Path | Responsibility |
| --- | --- |
| `src/main.cpp`, `src/options.hpp` | CLI/profile selection and startup |
| `src/runtime_directory.hpp` | PID/executable-validated ownership of handheld staging files, cleaned after app teardown |
| `src/game.hpp`, `src/game.cpp` | SDL-free model, read-only `state()`, explicit redraw/navigation update result |
| `src/controller.hpp`, `src/controller.cpp` | SDL-free visit/navigation/history coordinator, including durable Puzzle Streak lifecycle and deadlines, with borrowed SQLite stores for fast tests |
| `src/more.hpp`, `src/more.cpp` | SDL-free More/menu/calendar navigation, read-only state, shared typed rows and explicit adapter effects |
| `src/app.hpp`, `src/app.cpp` | SDL event loop, input/presentation adapter, deadline waits |
| `src/view.hpp`, `src/view.cpp` | Board/sidebar/solution rendering and SDL resources |
| `src/audio.hpp`, `src/audio.cpp`, `src/sound_settings.hpp` | Lazy, nonfatal SDL queued PCM playback and SDL-free sound policy |
| `src/puzzle.hpp` | FEN/solution validation, puzzle turn progression, small TSV test fixtures |
| `src/database.hpp`, `src/database.cpp` | Lazy SQLite catalog queries, filters, fixed-ladder sampling, and durable normal/Puzzle Streak history |
| `src/rating.hpp` | Glicko-2 player update, calibration state, and target difficulty |
| `src/streak.hpp` | Local calendar-day arithmetic and cached daily hot-streak rules |
| `src/animation.hpp` | Opening setup sequence, accepted-move queue, and reversible rejected-move previews |
| `src/input.hpp` | Shared held-direction state, diagonal combination, and delayed keyboard/controller repeat |
| `src/controls.hpp` | Profile-specific sidebar hints, with no mixed desktop/handheld keys |
| `src/sidebar.hpp` | SDL-free theme label formatting, width-based wrapping and completed-sidebar spacing |
| `src/dev_engine.hpp`, `src/dev_engine.cpp` | Production UCI searches and asynchronous result delivery |
| `src/engine_process.hpp` | Shared subprocess byte transport and bounded child lifetime for production and the corpus audit |
| `src/engine_coordinator.hpp` | SDL-free request identity, stale-result rejection, invalidation and retained explanation policy |
| `src/engine_feedback.hpp`, `src/engine_feedback.cpp` | Shared-decision numerical feedback, legal mate-PV validation and player-perspective scores |
| `src/graphics.cpp`, `src/graphics.hpp` | SVG rasterization, native-resolution Noto UI text and size-specific glyph caches, success-badge drawing |
| `src/svg_pixels.hpp`, `tools/render_assets.cpp` | Shared SVG rasterization and host-only handheld RGBA asset generation |
| `src/window.cpp`, `src/window.hpp` | Drawable-pixel sizing, Retina conversion, bounded event-driven 4:3 negotiation |
| `src/window_macos.mm` | Native Cocoa content-aspect constraint; macOS only |
| `src/replay.hpp`, `src/replay.cpp` | Script parsing, SDL event injection, assertions, BMP capture |
| `tests/test_core.cpp` | Chess/session, animation timing, special moves, window-sizing math |
| `tests/test_game.cpp`, `tests/test_idle.cpp` | Pure model/action/deadline tests; condition-based real-loop idle observation |
| `tests/test_controller.cpp` | Fast navigation/history regressions using real SQLite catalogs and `:memory:` history |
| `tests/test_more.cpp` | Fast SDL-free More navigation, conditional rows, activation effects and calendar refresh/selection |
| `tests/test_sounds.cpp`, `tests/test_audio.cpp` | Fast landing/clean-solve sound policy and dummy-device WAV playback/failure tests |
| `tests/test_graphics.cpp` | Fast raster/SVG equivalence, gradient batching, static-layer reuse/invalidation and malformed-raster checks |
| `tests/test_ui.py` | Headless production-app input, rendering, feedback, cursor, resize, and ten-puzzle solve tests |
| `tests/test_import.py`, `tests/test_package_leaf.py` | Offline import and Leaf package regression tests |
| `tests/test_database.cpp`, `tests/test_database.py` | SQLite schema/read-only/filters and synthetic 100K mostly-seen query tests |
| `tests/replays/` | Small editable replay examples |
| `tools/` | Pinned dependency retrieval, streaming puzzle importer, handheld ZIP assembly |
| `tools/puzzle_pipeline.py`, `tests/test_puzzle_pipeline.py` | Conditional Lichess download, popularity filtering, streaming statistics/catalog export, offline regressions |
| `tools/test_pipeline_sampling.py` | Explicit opt-in large stratified-export checks against a local Lichess archive |
| `tools/evaluate_explanations.cpp` | Host-only Stockfish corpus audit using the production explanation classifier |
| `packaging/` | Generic handheld launcher and separate Leaf and RG35XX stock packaging |
| `assets/`, `vendor/`, `sources.lock.json` | Bundled artwork, dependency sources/licenses, upstream pins and hashes |
| `data/starter.tsv`, `data/sample.tsv` | 10,000-puzzle desktop starter catalog and ten-puzzle test fixture (CC0) |

## Work locally first

Requirements: C++17 compiler, CMake 3.16+, Make, SDL2 development files (2.0.12 or later), SQLite
3.24+ development files, and Python 3.8+ for catalog generation/host tools. No Python
packages are needed for normal tests. See [storage architecture](storage.md).

For compressed puzzle imports, `uv sync --locked` creates the ignored Python 3.12 `.venv/`
and installs host tooling dependencies from `uv.lock`. Use
`uv run tools/puzzle_pipeline.py --help` to run the pipeline in that environment.
The uv project is not packaged or versioned separately from the app; `VERSION`
remains the only application version source. Builds/runtime do not invoke uv.

`make dev` uses the 10,000-puzzle starter set generated from `data/starter.tsv`.
To use an imported catalog, pass `DEV_CATALOG=FILE` or explicit `--pack` in `ARGS`.
See the [puzzle import pipeline](storage.md#puzzle-import-pipeline) to prepare the
optional desktop or default Leaf million-puzzle export. Builds never download it.
Run `make stockfish` once on supported native hosts, or supply an existing export
(see [engine setup](dev-engine.md)). Debug and release builds include the same
engine integration and do not fetch it implicitly. Gameplay tests
still use the separate ten-row `data/sample.tsv` fixture.

```sh
make
make check
make sanitize
make dev
```

C++ formatting is defined by `.clang-format` (four spaces, 120 columns):
`clang-format -i src/*.cpp src/*.hpp src/*.mm`, or `xcrun clang-format` on macOS.
Do not format vendored sources. Check without edits using
`clang-format --dry-run --Werror src/*.cpp src/*.hpp src/*.mm`.

Run from the repository root. Treat `build/` as disposable: `make clean` removes
it in full, including ARM builds, test artifacts, and custom profiles inside it.
It does not follow a symlinked `build/` or delete a `DEBUG_BUILD` path outside
`build/`. Keep the native Stockfish export in `.local/engine-export/`, imported
puzzle packs in `catalogs/`, packages in `dist/`, and any screenshots, scripts,
or reports you want to retain in `artifacts/`. These directories are ignored by
Git and untouched by `make clean`. The target refuses to run if it finds an
engine export or puzzle data in the old default locations under `build/`.

`make deps` is only needed when deliberately restoring missing pinned files;
ordinary builds use the committed copies and do not access the network.

CMake owns all sources, compiler options, and test registration. `make debug/dev`
builds only the application target; `make check` builds the fast test targets.
Repeated unchanged builds still print CMake/target status but do not compile or link. Make only selects
build profiles and invokes CMake/CTest. Output directories are `build/release/`
(`make`), `build/native/` (`make debug/dev/check/test`), and `build/sanitize/`.
`make dev` includes Stockfish; there is no separate engine-enabled build variant.
The full-app ASan profile is `build/asan/` and remains optional. `VERSION` supplies
both the CMake project version and Leaf's generated manifest; do not hand-set a
second version in the manifest template. The ARM test script also builds unit/idle
targets through CMake instead of duplicating compiler commands or source lists.
Project targets keep `-Wall -Wextra -Wpedantic` enabled with Clang/GCC. The
`vendor/` directory is a CMake `SYSTEM` include path: diagnostics originating in
bundled upstream headers (such as NanoSVG and stb_easy_font) are suppressed without
editing those files or disabling warnings for application code. Incremental builds
only report diagnostics for files they recompile, so header warnings can first
become visible after an otherwise unrelated edit to an including source file.

### Explanation corpus audit

The host-only `evaluate-explanations` target researches explanation policies
without changing app behavior or player history. For each puzzle it applies
the stored setup move, uses a MultiPV search to select Stockfish's rank-2 move at
the first solver decision, then searches the positions after the stored solution
and rank-2 move with the same budget. Production numerical/mate formatting still
feeds through `src/engine_feedback.cpp`; experimental forcing/material analysis is
contained in this host tool and is not part of the app. Each search
uses Stockfish 11 with one thread, a 16 MiB hash, and a cleared hash table.

Build and run a 200 ms-per-position audit with:

```sh
cmake --build build/native --target evaluate-explanations --parallel 4
./build/native/evaluate-explanations \
  --database catalogs/puzzles-100000.sqlite3 \
  --engine build/native/engines/stockfish-11 \
  --output build/explanation-audit.tsv \
  --movetime 200 \
  --jobs 4
```

The TSV is flushed after every puzzle and contains candidate moves, production
evaluations, and audit-only forcing/material diagnostics. The adjacent
`.summary.json` groups numerical and mate results and summarizes the experimental
forcing prototype. Add `--resume`
to continue an interrupted ordered catalog run. A completed puzzle normally costs
three searches (rank-2 discovery and two successor evaluations), or 600 ms of
requested engine time at the settings above. `--limit N` is useful for smoke tests.
The default worker count is the host's reported hardware concurrency; use `--jobs`
to cap CPU and memory use. Every worker owns one persistent, single-threaded
Stockfish process. Results are written in puzzle-key order even when workers finish
out of order, and the terminal progress bar shows completion, throughput, elapsed
time, and ETA.

Routine `make check`/`make test` and `make sanitize` are fast-only. For broader
coverage, opt in with `make check-full`, `make sanitize-full`, `make check-arm`,
or `make check-all`. The native full profiles use
`build/full/` and `build/sanitize-full/`. CMake defaults to `POCKET_FULL_TESTS=OFF`;
full registration is opt-in, with `fast`/`full` labels. See [test tiers](testing.md#test-tiers).

Keep C++ changes consistent with the small existing codebase; avoid introducing
runtime dependencies when SDL2 or the bundled libraries already cover the need.
Drawing must not resize windows. App forwards resize events to View; Cocoa uses
its native aspect constraint alone when available. The portable fallback requests
correction only on RESIZED, accepts the next actual size even if refused/clamped,
and ignores duplicate observations. SIZE_CHANGED may acknowledge but never initiate
a request. Fullscreen/maximized/minimized windows suspend correction; logical-size
letterboxing remains available for any accepted aspect ratio.
Keep platform-specific code behind its platform/build boundary. Add tests that
exercise production behavior, not a second implementation of that behavior.
`MoreScreen::update(action)` owns More/Calendar/Credits navigation. Its single
typed row list supplies labels, contextual help, preference actions and screen
destinations to both navigation and drawing. App only clears held input, fetches
calendar data on an explicit refresh request, applies preference effects through
PuzzleController, and synchronizes cached menu preferences. View receives the
read-only model; it must not reconstruct a second conditional row list.
Activity includes a cached rating-trend series: SQLite averages post-attempt
rating snapshots by local day over the rolling 365-day window, independently of
the calendar's Monday-aligned quilt. MoreScreen owns Activity tab navigation and
bounded Left/Right selection; see the authoritative [controls](../README.md#controls).
View draws the gradient chart without idle animation or additional database reads.
Empty, single-day and flat series are supported.
View caches the fixed chart (gradient, stroke, dots, axes and date bounds) as a
logical-resolution texture; selection redraws copy it and draw the marker and
changing labels. The layer is rebuilt when trend data changes or SDL resets its
render resources, not when selection or window size changes. A temporary software
canvas makes cache generation independent of handheld render-target support;
only the cropped chart texture (about 1.26 MiB) persists. Cache allocation failure
falls back to direct batched drawing without repeated allocation attempts.

For native CMake builds when CMake is installed:

```sh
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Debug
cmake --build build/cmake --parallel
ctest --test-dir build/cmake --output-on-failure
```

Python/SDL integration tests are registered only with `-DPOCKET_FULL_TESTS=ON`.
`.github/workflows/build.yml` uses fast checks on push/PR and a manual full opt-in;
the workflow's presence is not evidence that a remote CI run has succeeded.

## Verification expectations

1. Check the [behavior reference](behavior.md) for the feature you’re changing.
2. Add/update core tests for chess state, timing, or sizing calculations.
3. Add/update SDL replay and screenshot assertions for input/rendering changes.
4. Run `make check` and use `make sanitize` for C++ behavior changes. See the
   [test tiers](testing.md#test-tiers) for broader coverage.
5. Keep [testing instructions](testing.md), README controls/features, and any
   affected deployment/license documentation consistent with the implementation.
6. Review the diff and ensure generated files and secrets are not staged.

The sample pack contains ten unique real puzzles with both solver colors,
one-move mates, longer tactics, rook endgames, forks, and promotion. Tests validate
every line and solve the entire pack through both keyboard and controller input.
Artificial special-move positions in tests are fixtures, not claimed Lichess rows.

For changes to the launcher, display, or physical controls, use the
[device smoke test](hardware-test.md#device-smoke-test). Desktop and headless
ARM runs don’t exercise the handheld’s display driver or controller.

## Repository and licensing

The repository uses `main`. Commit source, tests, documentation, the small sample
pack, and the pinned third-party files needed for offline builds. Keep imported
packs, database archives/CSV, build products, virtual environments, and secrets
untracked. Use focused commits describing the change and its purpose.

Read [third-party notices](../THIRD_PARTY.md) before adding dependencies, replacing
artwork, packaging, or distributing. See [LICENSING.md](../LICENSING.md) for the
original code's GPL-3.0-or-later license and the separate third-party restrictions.
