# Bundled Stockfish explanations and play-on

Every application build includes Stockfish 11 as a subprocess: release, debug,
desktop, Leaf, RG35XX stock and sanitizer builds. There is no engine-free build option or
standalone analysis keybinding. Missing engine exports fail configuration, and
missing engine/license/source files fail packaging rather than omitting them.
SDL-free `POCKET_BUILD_APP=OFF` builds only test/model libraries, not an alternative app.

## Native engine setup

Run `make stockfish` once from the repository root on Apple Silicon macOS or
x86-64 Linux. It uses Git to fetch the pinned Stockfish 11 revision, builds with
`clang++` on macOS or `g++` on Linux, and writes the export to the ignored
`.local/engine-export/` directory. It records the compiler and build command
alongside the executable, license and exact source archive. Linux CI runs the
same target. Subsequent runs reuse the completed export; plain app builds do not
fetch or compile Stockfish.

CMake selects `stockfish-11-macos-arm64` on Apple Silicon,
`stockfish-11-linux-x86_64` on x86-64 Linux, and `stockfish-11-mlp1` on aarch64
Linux. Other platforms default to `stockfish-11`; `POCKET_ENGINE_BINARY` overrides
the filename within the export. The native bootstrap does not make a Leaf engine.
Use a target-compatible export and matching source/provenance for
[Leaf cross-builds](leaf.md) and other unsupported targets. All app builds stage
the selected binary as `engines/stockfish-11`.

Use **`make dev`** to launch this app in `build/native`. `make debug` builds that same executable without launching
it; `make` builds its release counterpart. For temporary history:

```sh
make dev ARGS='--desktop --progress :memory:'
```

Set `POCKET_ENGINE_DIR` through `CMAKE_ARGS` if your export lives elsewhere:
`make dev CMAKE_ARGS='-DPOCKET_ENGINE_DIR=/path/to/engines'`.

If upgrading an existing checkout, move `build/engine-export/` to
`.local/engine-export/` to reuse it without downloading or rebuilding Stockfish.
After saving any other files you want to keep from `build/`, run `make clean`
to discard CMake caches that point to the old path. To keep an existing build
directory instead, reconfigure it with `-DPOCKET_ENGINE_DIR="$PWD/.local/engine-export"`.

The equivalent manual commands after setup are:

```sh
cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=OFF
cmake --build build/native --parallel 4
./build/native/pocket-chess --desktop --progress :memory:
```

The initial comparison starts only for a legal wrong move with **Evaluation + takeback** or **Evaluation & Play on**
selected in Options. The removed E/ZR analysis controls and sidebar hint do not exist.
Each comparison starts the adjacent `engines/stockfish-11`, completes the UCI
handshake, sets **Threads=1**, **Hash=16** (MiB), **MultiPV=2**, sends the decision FEN, and
searches with **`go movetime 500 searchmoves <solution> <wrong>`**. This is one
process and one restricted search for both scores. The 500 ms is shared search time, not total startup
latency; the hash budget is not total process memory. No depth/node limit is added.

The UI stays responsive and idle screens remain event-driven. There is no engine
progress polling or search-time redraw loop: analysis start draws the status once,
and completion posts an SDL event to draw the result once. A result arriving behind
Options is retained without redrawing that unrelated screen. The comparison
appears at y=144 below the headline; the row is blank when there is no explanation.

Bounds are not presented as exact scores; no move notation/PV is displayed.
Engine work performs no additional history/rating/preferences writes beyond the
normal failed attempt for the wrong move. Use temporary history for development play.
Errors are logged, with a short sidebar message; no engine error ends gameplay.
Handshake/search stages have a five-second watchdog. Cancellation and shutdown
terminate/reap the child and join the worker before SDL teardown.

Controls remain fixed at y=498. Completion themes start at y=156 and retain the
nine-line limit at the shared 26px body spacing in all builds. The assessment
clears at final puzzle completion, so no evaluation row needs reserving there.

## On a wrong move

Open Options with Tab/Select (Menu on RG35XX stock) and select
**On a wrong move**. Confirm or Left/Right cycles these three options:

- **Take back** (default): unchanged out-and-back rejection, 220ms per leg; no engine work.
- **Evaluation + takeback**: the legal wrong move travels outward over 220ms,
  then holds the resulting position while the engine compares the **expected
  solution move and the player's move from the same current decision position**.
  The Lichess opponent setup move is already applied, exactly once. Both candidates
  are searched from that decision FEN in a single restricted MultiPV search, with
  16 MiB hash, one thread and a shared 500ms budget. This is not a comparison with
  the puzzle's final position, nor a guarantee of equal completed depths.
- **Evaluation & Play on**: the wrong move stays on the board immediately,
  with no take-back, replay viewer or extra reading pause. Once the initial
  comparison finishes, Stockfish replies with `go movetime 1000` (one second, Threads=1,
  Hash=16 MiB); subsequent legal player moves each receive another reply.
  Selected squares and both last-move endpoints stay error-red and the cursor
  stays dark red (#8b0000) throughout free play. The original mistake evaluation remains unchanged—there is no live
  evaluation or further puzzle scoring. Checkmate/draw ends the continuation;
  missing or illegal engine replies show an unavailable status without retrying.
  **R / handheld L restarts the puzzle from its beginning** and exits free play.
  Next and Quit remain available, including during searches and animations.
  Free play uses a separate board: it never advances or solves the real puzzle,
  reveals its rating/themes, or adds history/rating writes after the original
  failed attempt. Hint/Solution is inactive in this mode; normal board controls,
  Restart and Next are all that is needed.

The setting is saved immediately in history preferences and survives Next, Restart,
and app relaunch. It is available in every application build. Illegal
destinations remain harmless and never launch analysis; legal wrong moves fail the
visit and update history/rating exactly as before, without another write on completion.

The result wraps at normal text size beneath the headline and includes both evaluations:
`Solution: +3.2` / `Your move: +0.4`. **Positive favors the player**, including a Black
solver, irrespective of whose turn the analyzed position has. A legal rejected
move can still win or have a better score; puzzle disagreement is not engine proof
that the position loses. Scores are not subtracted or converted into piece labels.
Mate distances are shown from the original decision: a winning mating candidate
counts as the player's first move (`#1` for an immediately mating move). The
root PV and mate distance are adapted to the existing successor-position validator.

Feedback is deliberately limited to both numerical evaluations. Validated mate
scores use `#N` or `-#N` on the relevant line without an additional prose claim.
A mate score is displayed only when a legal PV ends in checkmate with the matching
winner and distance; otherwise it says `unavailable`. A short search not finding
mate never establishes its absence. The app does not convert evaluations or
principal-variation material changes into promotion, material, motif or outcome
prose. Missing centipawn scores also say `unavailable`.

Each exact score retains its own PV from the same UCI info line; bound-only scores
are ignored. Comparison scores are matched by the PV root move, not MultiPV rank
or the single bestmove (which belongs only to the top candidate). Missing candidate
scores are engine errors. Every move in a mate
PV is checked through the chess library. Illegal/overlong mate continuations are shown
as unavailable. The 500 ms search budget is not a device performance measurement.

The actual wrong board is shown during the hold, including captures, castling and
the chosen promotion. The real session board/ply/previous last move remain unchanged.
For **Evaluation + takeback**, the reading interval starts **after** the destination and evaluation is rendered:
hold for 1500ms without repainting, then return over 220ms and allow another try.
The explanation stays beneath the headline through subsequent correct moves and
demonstration plies, until the final solution move lands. Next/Restart clears it;
a new wrong move replaces it.
Options pauses this timer; a result arriving behind Options does not start it.
A ready but unpresented destination retains one frame deadline and a redraw
request, even if input noise caused the landing's first redraw to be throttled.
After presentation, only the reading boundary is scheduled; there is no repaint loop.
Next/Restart/Quit cancel pending work. Missing/crashing/timed-out engines show an
error/unavailable result and still release the hold rather than blocking gameplay.

Mate PVs are validated internally to support `#N`/`-#N`; they are not shown as a
separate viewer. See the [controls](../README.md#controls) for in-game shortcuts.

## Leaf package

The Leaf build needs an aarch64 Linux engine export containing
`stockfish-11-mlp1` plus its license, exact source archive and build provenance.
`make stockfish` only prepares a native export and cannot supply this binary
from macOS or x86-64 Linux. See the [SDK cross-build procedure](leaf.md#cross-build)
for mounting the ARM export read-only and passing it to CMake:

```text
-DPOCKET_ENGINE_DIR=/stockfish-export
```

Then package explicitly (choose a new output path):

```sh
cmake --build build/native --target render-assets
python3 tools/package_leaf.py build/leaf/pocket-chess \
  dist/PocketChess.mlp1.pak.zip
```

The engine must be the aarch64 Linux build, not the Mac executable. The launcher
stages both executables into its private temporary runtime directory to support
noexec SD cards and removes them on exit. Assets, source archive and provenance
stay in the pak. No installation, device access or ARM tests are implicit.

## Verification

`make check` and `make sanitize` include fast fake-UCI subprocess tests: requested
options/time budget, scores/perspective, malformed/bounded output, crashes,
timeouts, cancellation, repeat suppression and asynchronous result delivery.
Play-on regressions cover repeated turns, Black orientation, promotion/cancel,
terminal draws/checkmate, stale/illegal replies, a one-second bestmove budget,
and no additional history/rating writes. `tests/replays/dev-play-on.replay`
exercises the production input loop with the one-row `00sHx` explanation fixture;
it checks frozen feedback, red-highlight screenshots and returning through Restart.
Packaging tests check that the engine bundle is present, matches the target
architecture, and includes source and the correct permissions.
Application builds also register a small `dev-engine-idle` fast test. It
checks unchanged draw counts across event-free idle intervals and irrelevant input,
verifies removed E/ZR controls are inert, enables the explanation setting through
production menu input, and submits legal wrong moves. It lets the loop enter an
indefinite wait without replay redraws and checks completion/reading/return does
not create a search/hold repaint loop. It also checks that completed explanations
return to sleep and hidden results do not redraw Options.
The `dev-play-on-idle` fast test additionally checks the direct assessment-to-reply
handoff and sleeping during both searches and the player's turn. It can run on
the native desktop backend with `--native --play-on`.
The same test can run with `--native` for the actual Cocoa/Metal backend instead
of SDL's dummy driver; this is desktop testing, not handheld emulation.

```sh
ctest --test-dir build/native --output-on-failure -L fast
./build/native/test-dev-engine "$PWD/build/native/engines/stockfish-11"
./build/native/test-dev-engine-idle build/native/sample.sqlite3 --native
# Targeted native SDL/UCI replay, not the full UI suite:
SDL_VIDEODRIVER=dummy ./build/native/pocket-chess \
  --pack build/native/sample.sqlite3 --software \
  --replay tests/replays/dev-engine.replay
```

The replay assertion `expect engine-eval explanation` waits for the actual
comparison result while normal SDL events continue. `dev-engine.replay` verifies
that the removed E/ZR controls remain inert, including in the assistance modal.
All move handling still
uses the production event loop. See [test tiers](testing.md#test-tiers) for the full suites.

`tests/replays/dev-explanation.replay` and `dev-play-on.replay` are opt-in full
tests. CMake reproducibly generates their one-row `engine-fixtures/explanation.sqlite3`
catalog from `data/sample.tsv`'s first puzzle (`00sHx`). The explanation replay selects
the setting through production input, submits a legal wrong move, checks the held
result and later take-back, verifies retention through manual and demonstrated
completion (clearing only after the final landing), then restarts during another comparison to check
cancellation. It saves `build/dev-engine/wrong-move-explanation.bmp`.
Fast pure-model tests cover exact presentation/reading/return timing, frozen
deadlines, shared decision FENs, promotion, illegal destinations, stale completion
and immediate play-on without rejection/reading deadlines. Evidence-policy tests
cover score orientation, mate uncertainty, illegal/truncated PVs and both solver
colors; controller tests forbid extra
history/rating/preference writes throughout free play.
