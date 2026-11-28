# Leaf deployment target

The user's device runs **Leaf** on top of stock LoongOS. Leaf does not replace
the underlying OS; it reuses stock drivers and services. Keep the game portable
SDL2: Leaf-specific launch/package integration belongs in `packaging/leaf/`.
Adopting Leaf's Catastrophe UI toolkit is not necessary for the chess core.

Upstream references checked 2026-10-21:
- [Leaf introduction](https://leaf.game/guide/introduction/)
- [Building an app and pak manifest](https://leaf.game/develop/building-an-app/)
- [Current SD discovery layout](https://github.com/Utility-Muffin-Research-Kitchen/Leaf#sd-layout)
- [MLP1 toolchain and probed device baseline](https://github.com/Utility-Muffin-Research-Kitchen/mlp1-toolchain)

## Cross-build

Current source uses catalog schema **v4** and history schema **v15**. Runtime opens
catalogs read-only; upgrade exported v1–v3 catalogs on the host with
`tools/upgrade_puzzle_db.py` before using an updated executable. Older executables
and existing pak ZIPs are not upgraded automatically. Supported v6–v14 histories
migrate atomically to v15;
other versions are rejected, not silently replaced. Back up history before updating.
The versioned verification sections below describe historical artifacts, not the
current working tree. The latest recorded ARM test is linked from
[testing](testing.md#test-the-packaged-arm-executable); it is not device acceptance.

For the complete, verified Colima startup, fresh ARM build/test-package, and
headless ARM regression workflow, follow
[Test the packaged ARM executable](testing.md#test-the-packaged-arm-executable).
That procedure preserves existing release ZIPs and explains runtime diagnostics,
including Safehouse/permission failures that can make `colima status` report
"not running" despite a working VM. Check `docker info` before concluding Colima
is stopped. **Colima startup/shutdown is user-managed; agents must ask the user
rather than running `colima start` or `colima stop`.**

For the user, on macOS, a local Docker runtime can be prepared with Homebrew and Colima:

```sh
brew install docker colima cmake
colima start --cpu 4 --memory 4 --disk 30 --vm-type vz --mount-type virtiofs
```

The disk limit is a maximum, not an immediate allocation. Allow roughly 10–20 GB
for the VM, SDK, caches, and build tools. The user can run `colima stop` when
finished to release the VM's CPU and RAM; agents leave shutdown to the user.
Its disk and downloaded image remain for rebuilding.

Leaf publishes a public, multi-architecture Docker SDK image:
`ghcr.io/utility-muffin-research-kitchen/mlp1-toolchain:latest`.
Its documented baseline is aarch64/Cortex-A55, GCC 12.3, glibc 2.38, and SDL2.
This gives us a concrete SDK, but does not substitute for testing the user's
installed Leaf/stock versions. Resolve the moving tag to a local image ID:

```sh
docker pull ghcr.io/utility-muffin-research-kitchen/mlp1-toolchain:latest
toolchain_image="$(docker image inspect --format '{{.Id}}' ghcr.io/utility-muffin-research-kitchen/mlp1-toolchain:latest)"
docker run --rm -v "$PWD:/work" -v "$HOME/src/stockfish_mlp1/dist/engines:/stockfish-export:ro" -w /work "$toolchain_image" sh -c \
  'cmake -S . -B build/leaf -DPOCKET_ENGINE_DIR=/stockfish-export -DCMAKE_TOOLCHAIN_FILE="$CMAKE_TOOLCHAIN_FILE" -DPython3_EXECUTABLE=/usr/bin/python3 -DPOCKET_HANDHELD=ON -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release && cmake --build build/leaf --parallel'
```

The earlier app-only cross-build was run successfully on an Apple Silicon Mac
on 2026-10-21 using the SDK image recorded below. The current command additionally
requires the complete ARM Stockfish export; it has not been rerun for this change.
Do not ship a macOS binary or a generic
Linux ARM build in its place.
Shared-library resolution, the SDL display backend, and controller mappings
still need an on-device check. The package does not bundle SDK libraries or
stock firmware blobs, nor does it force a video driver or library search path.

## Package and install

For a step-by-step first install and device checklist, see
[First Miniloong hardware test](hardware-test.md).

```sh
# Prepare the default enriched 1M catalog.
# Use --download first if you have not already cached the source archive.
uv sync --locked
uv run tools/puzzle_pipeline.py --min-popularity 80 --limit 1000000 --seed 42 \
  --export 'build/puzzles-{size}.sqlite3'
./build/native/pocket-chess --validate-db build/puzzles-1000000.sqlite3

# The catalog contains 1,000,000 base puzzles plus up to 2,000 supplemental puzzles.

# Package the already cross-compiled executable with that catalog.
# Configures/builds the offline rasterizer on the HOST, not in the ARM SDK.
make pak
```

`make pak` packages the existing `build/leaf/pocket-chess` into
`dist/PocketChess-v<VERSION>.mlp1.pak.zip`, using the host rasterizer from
`DEBUG_BUILD` (default `build/native`). It does not cross-build the app, start
Docker/Colima, download puzzles, run full tests, or deploy to the device.
Override paths with `PAK_BINARY` and `PAK_OUTPUT`; pass additional packager
options with `PAK_ARGS`, for example:

```sh
make pak PAK_OUTPUT=dist/PocketChess-test.mlp1.pak.zip \
  PAK_ARGS='--catalog build/native/sample.sqlite3'
```

The ZIP contains `Apps/mlp1/PocketChess.pak/` with the executable, manifest,
Leaf launcher, graphics, the enriched 1M puzzle catalog, Stockfish, corresponding engine source,
source provenance, and license notices. The engine bundle is required and copied
automatically from `engines/` beside the executable; `--engine-dir DIR` overrides
its location, not whether the engine is included.
New builds also include the app icon described below.
Packaging rasterizes all twelve pieces at 90×90 and the success, mate, promotion,
check halo, puzzle-outcome badges and flame icons at 128×128, including the grayscale flame. It uses the same NanoSVG
code as the desktop fallback, preserving appearance and alpha. The generated
`*.svg.SIZE[.gray].rgba` files contain tightly packed RGBA8 pixels (no header),
under 900 KiB total before ZIP compression. Runtime loads these directly into
SDL textures instead of parsing/rasterizing SVGs. Original SVGs and notices remain
bundled; native source-tree runs fall back to SVG when no raster exists.
Use `--rasterizer FILE` for a different native `render-assets` build. No host
helper, Python, image decoder, or new dependency is needed on the handheld.
The packager rejects host binaries and refuses to overwrite existing ZIPs.
By default it bundles the existing `build/puzzles-1000000.sqlite3` as
`data/puzzles.sqlite3` (not TSV), checking that it contains 1,000,000–1,002,000 rows
(the base sample plus optional high-band enrichment).
The packager never downloads/imports content implicitly, and fails with preparation
instructions if the default catalog is missing; it does not fall back to ten rows.
Pass `--catalog FILE.sqlite3` to bundle another catalog of any nonzero size,
including `build/native/data/puzzles.sqlite3` for the desktop starter pack or
`build/native/sample.sqlite3` for the ten-puzzle fixture. Neither is a fallback for
the default Leaf ZIP. The earlier release records below describe historical ZIPs,
which retain their original ten-puzzle catalogs.

## Release checkpoint

This is a release procedure, not authorization to run full/ARM tests, publish a
package, or access the device during ordinary development. Packaging has no
automatic test-receipt gate; the following record is required for a release claim.

1. Freeze the source being released. Record `VERSION`, `git rev-parse HEAD`,
   `git status --short`, the SDK digest, and build flags in an ignored
   `build/release-records/<unique-run>/` directory. Prefer a clean committed tree.
   If using uncommitted source, retain `git diff --binary HEAD` and copies of any
   intended untracked source (not secrets or player history). A commit ID alone
   does not identify a dirty build. Recheck the source after testing; changes
   invalidate the record and require rebuilding/retesting.
2. With explicit approval for the relevant full tiers, run native verification
   (`make check-full`, `make sanitize-full`) and retain logs and exit statuses.
   Skips and blockers must be recorded, not treated as passes. Fast checks alone
   do not establish full release coverage.
3. Follow the [fresh ARM build and test-ZIP procedure](testing.md#test-the-packaged-arm-executable),
   including its standalone activity checks. Perform any stripping **before**
   packaging and testing. Never reuse a ZIP solely because its version matches.
4. Record SHA-256 hashes of the final ZIP, its extracted executable, and its
   extracted catalog, alongside test logs, source identity, build configuration,
   and toolchain digest. Check ZIP integrity, manifest version, permissions, and
   executable/catalog identity against the inputs. The ARM tests must use this
   exact ZIP. If promoting a test ZIP to `dist/`, copy it unchanged and verify
   the ZIP hash; do not silently repackage after the passing run.
5. Before a hardware-accepted release claim, obtain authorization and complete
   the [device acceptance checklist](hardware-test.md#quick-acceptance-test).
   Record the exact ZIP hash, Leaf/stock versions, display backend, physical
   mappings (including ZL/SELECT/X), suspend/resume/reconnect, and persistence
   results. Use isolated test history; do not experiment on real player history.
   ARM/headless passes cannot satisfy this gate.
6. Before public distribution, satisfy the original code's
   [GPL-3.0-or-later obligations](../LICENSING.md), including corresponding
   application source, and review the [third-party restrictions](../THIRD_PARTY.md). Staunty remains
   non-commercial CC BY-NC-SA 4.0 regardless of the code license. Until these
   obligations and checks are complete, describe the artifact as a test build,
   with remaining gates explicitly listed.

Keep the record with the release artifact. Old records and matching version
strings are historical evidence only, not proof that new source has been tested.

### Launcher icon

Leaf's [app packaging guide](https://leaf.game/develop/building-an-app/), checked
2026-10-24, specifies a **square PNG** selected by the manifest's `icon` property,
relative to the pak directory. It does not prescribe a fixed pixel size. We use
`"icon": "icon.png"` and a **256×256, 8-bit RGBA PNG**, with a centered white
Staunty pawn and transparent margins. The packager copies it into the pak root.
Desktop windows use the identical rasterization through `SDL_SetWindowIcon`,
which also sets the application Dock icon on macOS. Both paths share
`src/app_icon.hpp` and the same bundled pawn, without a runtime PNG dependency.
It is derived solely from the existing `assets/staunty/wP.svg`, retaining
sadsnake1's CC BY-NC-SA 4.0 attribution; see `THIRD_PARTY.md`.

The checked-in PNG needs no runtime rasterizer. To regenerate it offline without
installing image tools (host-only; do not run the helper from an ARM cross-build):

```sh
cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=OFF
cmake --build build/native --target render-leaf-icon
python3 tools/generate_leaf_icon.py build/native/render-leaf-icon packaging/leaf/icon.png
```

Use `--pack /path/to/puzzles.sqlite3` for an external imported pack when launching
manually; keep it outside the pak if app updates must not replace it.

Extract the ZIP at the **SD-card root** with the device powered off or the card
safely unmounted. Do not install into Leaf's release-managed `.system` directory.
The manifest uses the documented minimum `0.7.0`; this is a metadata baseline,
**not** a claim of tested compatibility. Check the installed Leaf version before
installation; older releases may use different discovery conventions.

The entry script inherits Leaf's platform environment and writes diagnostics to
`$LOGS_PATH/pocket-chess.txt` (with the documented userdata fallback). Each launch
replaces the previous session's log rather than appending indefinitely. Stock SD
mounts may be `noexec`, so it copies the executable to a unique `/tmp` directory,
then **execs** it with the pak as its working directory. Leaf tracks/signals the
actual app PID, not an intermediate shell that could leave the app orphaned during
shutdown. The engine is staged beside it. The launcher writes an ownership marker
containing its PID and exports `POCKET_RUNTIME_DIR`; the app validates the PID,
directory name and executable path before accepting cleanup ownership. On normal
exit, handled SIGTERM, or an exception, it removes only the known staged files after
engine, SDL and database teardown. The shell trap covers failures before exec.
SIGKILL/early unhandled signals may leave RAM-only staging files until reboot; no
recursive deletion or stale-directory scan is performed.
The script must be invoked by a shell on a noexec mount. Assets stay on SD.
The catalog also stays on SD and is opened read-only. The launcher explicitly
stores history in Leaf's persistent userdata, outside the pak; see
[SQLite storage and backups](storage.md). The runtime now also requires
`libsqlite3.so.0` (SQLite 3.24+), supplied by the target firmware/Leaf environment;
SDK replacement libraries are not bundled. The SDK's build-host `python3` lacks
the sqlite3 module, so the command above explicitly uses `/usr/bin/python3` for
offline catalog generation. Runtime does not use Python.

The progress query connection is also read-only after startup; each save uses and
closes a temporary writable connection. The session log remains writable while the
app is running and closes at process exit. Do not treat open handles as proof of
continuous writes, or bypass Leaf's storage shutdown barrier. Native shutdown tests
are not device acceptance or proof of meeting Leaf's short forced-kill deadline.

The launcher passes `--handheld --swap-ab`, and the cross-build above defaults to that
profile as well. Keyboard help is never displayed in this profile, including
solved-puzzle feedback. `PLATFORM=mlp1` or `DEVICE=mlp1` also selects it at startup.
`--desktop` is an explicit override for development, not tied to fullscreen mode.
`--swap-ab` corrects the built-in pad's observed A/B inversion; `--standard-ab`
overrides it for standard-layout external controllers. This is a launcher policy,
not a change to the SDL mapping database or to the generic handheld UI profile.

## Remaining acceptance checks

- Record Leaf version, stock firmware version, and working SDL video backend.
- Verify launch from Apps, display orientation, and return to Leaf on exit.
- Verify D-pad, printed A/B labels, shoulders, and reconnect behavior.
- Leaf recommends B/back and MENU/quit; the app uses B/cancel, M/Menu (SDL Guide)
  for quit, and both Start/Select for Options. Verify the physical MENU mapping;
  do not guess its raw input code. Exit is not advertised in navigation hints.
- Verify library dependencies and persistent history in Leaf's userdata; no firmware
  files should be changed. Seen/attempt/solve history is an intentional device write.

## First hardware-test build (2026-10-21)

The sections below retain checksums and verification history for earlier builds,
including the original [v0.4.0 package](#v040-player-rating-and-durable-puzzle-selection).
They do not describe current source behavior; see the README and storage guide.

- SDK image ID/digest:
  `sha256:3fa668ce6d399f57f1d391e8a8253f5017ab6d52e71b97ce5b1e955868124014`
  (arm64-host image, GCC 12.3.0).
- Release build: `build/leaf/pocket-chess`, handheld profile enabled, stripped
  with the SDK's `$STRIP` tool before packaging.
- Verified binary: aarch64 Linux ELF, interpreter `/lib/ld-linux-aarch64.so.1`;
  maximum required symbol versions GLIBC 2.38 and GLIBCXX 3.4.29.
- Direct dependencies: `libSDL2-2.0.so.0`, `libstdc++.so.6`, `libm.so.6`,
  `libgcc_s.so.1`, `libc.so.6`, and `ld-linux-aarch64.so.1`.
- Package: `dist/PocketChess.mlp1.pak.zip`, 139,740 bytes, 25 files; ZIP CRC check
  passed. SHA-256:
  `782faecdea87106b40c76634460913aa35cc6b398f1e9e83d52811054bd2c986`.
- Native `make check` passed (core and 21 tooling/UI tests). A smoke-test attempt
  with the ARM executable and SDK libraries could not initialize SDL because
  the SDK SDL build does not provide the `dummy` video driver. This is not a
  successful ARM runtime test or hardware emulation.
- Follow-up ARM runtime testing succeeded using the unchanged ZIP executable
  with a separate SDL 2.28.5 library compiled for headless testing: smoke test,
  all 21 tooling/UI tests, and ARM-compiled core tests passed. Reproduce with
  `sh tools/test_leaf_arm.sh`; see [ARM testing details](testing.md#test-the-packaged-arm-executable).
  The executable SHA-256 is
  `d502fcbcde5cfe86d5e853a69b7195a55383b1b9dcc9ee570bff4b369945d293`.

The ZIP and executable are generated, ignored local artifacts. No device was
accessed; installed firmware libraries, display, physical controls, and return
to Leaf remain unverified.

## User hardware feedback and v0.1.1

The user reports the v0.1.0 package works on native Miniloong hardware. Printed B
performed select/move instead of printed A, held D-pad did not repeat, and diagonal
movement was requested. Leaf/stock firmware versions and controller GUID have not
yet been recorded. This report verifies basic launch/play, not the complete
acceptance checklist above.

The v0.1.1 launcher corrects A/B, and the app adds 350ms-delayed, 100ms-interval
direction repeat plus diagonal movement. Keyboard and controller share this
logic; held directions are cleared during animations, restart/next, focus loss,
and controller disconnection. Recheck these changes on the device using
[the installation and acceptance guide](hardware-test.md).

Local verification passed: native `make check`, `make sanitize` (core ASan/UBSan
and app UBSan), and `sh tools/test_leaf_arm.sh` (ARM smoke, core, and all 26
tooling/UI tests). ARM UI testing still uses the separate headless SDL described
above, not the device's KMSDRM backend.

- Updated package: `dist/PocketChess-v0.1.1.mlp1.pak.zip`, 143,689 bytes; ZIP CRC
  check passed, with v0.1.1 metadata and `--swap-ab` in its launcher.
- ZIP SHA-256:
  `ec34fb651e343ada63183440f8847f521790d5faf7b9f1bfd0b888ce7c8333f5`.
- Packaged executable SHA-256:
  `dcc582327de4415503a9f7a2388db5f460fcc915b531dfaad5ae799756211992`.
- The original v0.1.0 ZIP is retained separately; it was not overwritten.

## v0.1.2: board-edge wrapping

Cursor movement now wraps at all four board edges, retaining the other coordinate.
Diagonal movement wraps both axes independently, and held-direction repeat keeps
circling the board. The first directional press still only reveals e4; wrapping
does not change a selected piece or apply a chess move.

Verified: native `make check`, `make sanitize`, and ARM smoke/core plus all 28
tooling/UI tests against the executable extracted from the v0.1.2 ZIP. Coverage
includes both board orientations, keyboard/controller input, all edges/corners,
held-repeat wrapping, and preserving piece selection. Hardware verification of
this update is still pending.

- Package: `dist/PocketChess-v0.1.2.mlp1.pak.zip`, 143,827 bytes; ZIP CRC check passed.
- ZIP SHA-256:
  `4bb0f30d9446fe7f4329c57af7e378bfe95a83230a543ac56ddf5e667d60e450`.
- Packaged executable SHA-256:
  `a13c1358c09b0991ebc793f428c336ff27d481ee6628253b0bcf4a2885ae2fb4`.
- Earlier test ZIPs are retained separately and were not overwritten.

## v0.1.3: legal destinations only

The session already rejected illegal moves without changing its board. The UI now
also checks the selected source and proposed destination against the library's
legal moves before submitting or opening promotion. An illegal destination shows
"Illegal move" without animation and retains selection for another attempt.
Legal-but-wrong puzzle moves retain the red out-and-back animation. Selecting a
different friendly piece still switches selection.

Native `make check`, `make sanitize`, and ARM smoke/core plus all 30 tooling/UI
tests passed. The ARM UI suite uses the test-only headless SDL, as described above;
this update has not yet been tested on the handheld.

- Package: `dist/PocketChess-v0.1.3.mlp1.pak.zip`, 143,622 bytes; ZIP CRC check passed.
- ZIP SHA-256:
  `0fc99b04c5a3df5ec9c6cacd9cad45ed496150c03dfd16aeb07ffb604d5cdf75`.
- Packaged executable SHA-256:
  `e74ec53707e2567506f1612660e975adb0a4601dd0c50b3e995f04f109faff25`.
- Earlier test ZIPs are retained separately and were not overwritten.

## v0.2.0: SQLite catalog and history

Runtime now fetches puzzles lazily from a read-only SQLite catalog. A separate
history DB in Leaf's userdata records seen puzzles and attempted/solved visits,
retained across pak/catalog updates. CLI rating, exact-theme, seen/unseen, and
attempted/unattempted filters are available. Options > Puzzles provides
a controller-operated theme picker and selection statistics. Theme choices apply
to future draws and survive app restart. Filtered draws record outcomes without
adjusting player rating.
See [storage](storage.md) for schemas, SD-card settings, imports, and backups.

Verified locally: native `make check`, `make sanitize` (core/database ASan/UBSan
and app UBSan), native CMake/CTest, and ARM smoke/full packaged-catalog validation,
core/database tests, and all **37 tooling/UI tests** against the ZIP executable.
The 100K synthetic catalog / 99,999 seen fixture's indexed query took about 0.03s
on the Mac/ARM VM, **not** on an SD card. Tests also assert the actual app's query
plan avoids temporary sorting for unseen, rating, and theme selections. Removing
a redundant all-ratings predicate fixed an older SQLite planner regression caught
in ARM testing. The runtime uses SDK SQLite 3.44.2; headless SDL remains test-only.

- Package: `dist/PocketChess-v0.2.0.mlp1.pak.zip`, 167,060 bytes; ZIP CRC check passed.
- Catalog: 28,672 bytes, containing the ten validated sample puzzles; no large real
  puzzle database was downloaded. History is not included in the ZIP.
- ZIP SHA-256:
  `6ef21e5fcc6ae318b8da523aa7c081324f5690a884955fe5fa9ab9d359ab7e9d`.
- Packaged executable SHA-256:
  `9554efa85e6dd9a1b898fddeb5d6ff5ac0569586a049e9b2069f8f80de14b3ae`.
- New direct runtime dependency: `libsqlite3.so.0` (3.24+). No SDK library is bundled
  or installed over firmware libraries. Installed-device availability and durable
  userdata behavior remain to be checked on hardware.
- Replace the entire pak, including its launcher and new `data/puzzles.sqlite3`.
  Earlier hardware-test ZIPs are retained separately.

## v0.3.0: recovery, model, solution, and idle loop

- A solve after failed Next upgrades the already-saved attempt without counting
  the visit twice. Repeated failed Next and restart are covered by regressions.
- Invalid FEN/move rows are skipped with a sidebar warning and bounded diagnostics;
  traversal wraps at most once. SQLite query/I/O errors still fail normally, and
  full offline validation remains strict. The catalog/history schema stays at v1.
- `Game::update(action, dt)` is SDL-free; App coordinates events/storage, View
  renders, and replay assertions are separate. Model tests can be configured with
  `-DPOCKET_BUILD_APP=OFF`, without finding/linking SDL.
- CMake owns all sources/options/tests, Make is a thin wrapper, and `VERSION`
  supplies the CMake/manifest versions. Native binaries now live in `build/native/`
  (debug) and `build/release/`, with `build/sanitize/` for sanitizer checks.
- Y (desktop H/Y) shows the remaining UCI solution, scrollable with D-pad. It marks
  the visit attempted and failed even after assisted completion; restart clears
  assistance. Showing it does not modify the board.
- Static screens block in SDL_WaitEventTimeout; dirty/animation/repeat deadlines
  wake the loop. No SDL_Delay-plus-vsync pacing. Render/presentation time counts
  toward the frame budget, including drivers that block despite no vsync request.

Native `make check` and `make sanitize` passed. The unchanged ZIP executable passed
ARM smoke, full ten-row catalog validation, and all **47 tooling/UI tests**. ARM
core/model/database/idle tests are built through the same CMake source definitions.
Native and ARM real-time idle runs produced 33 draws, including 13 interpolated
frames in the 220ms move, then blocked. This is not a hardware battery measurement;
the test-only SDL and installed-firmware caveats above still apply.

- Package: `dist/PocketChess-v0.3.0.mlp1.pak.zip`, 188,577 bytes; ZIP CRC check passed.
- ZIP SHA-256:
  `ab5700571685bd50be0b659fc556194e7ab1a51a049396893700ae0bd85f281a`.
- Packaged executable SHA-256:
  `6682e8db7375ca0d32a513c60c63c75b168b43f7fda20d9a20bda00a0763edc5`.
- Replace the complete pak. History remains outside it and needs no migration.
  Prior released test ZIPs are retained separately. Physical Y mapping, real SD
  latency, battery behavior, and this update's hardware acceptance remain to check.

## v0.3.1: controller, history resilience, and test checkpoints

- `PuzzleController` owns visit persistence and Next/Retry without SDL. Fast
  regressions use real SQLite catalogs and in-memory history, including failed
  Next followed by a solve, repeated navigation, assistance, and write failures.
- Statistics failures log/show **History not saved** and leave play available;
  catalog errors and incompatible/malformed history schemas remain fatal.
- Game state is externally read-only and updates return redraw/navigation requests.
- Routine checks are fast-only. Full native/sanitizer/ARM tiers are opt-in; the
  installed local pre-commit hook runs the native full tier at commit time.
- Idle integration observes an indefinite wait and queues quit rather than using
  a tight wall-clock frame-count limit.
- Catalog/history schema stays at v1. Replace the complete pak; existing history
  stays outside it and needs no migration. This update still needs device testing.

Release verification on 2026-10-22: `make check-full` and `make sanitize-full`
each passed all seven CTest groups, including all 49 tooling/UI tests and the
100K-catalog fixture. The ARM executable was clean-built with the pinned Leaf SDK.
`make check-arm` then passed smoke/ten-row catalog validation and all 49 tooling/UI
tests against the packaged executable, plus ARM core/game/database/controller/idle
tests. Fixture copying uses portable streams because optimized filesystem copying
was rejected by the VM shared mount. ARM tests use a separate headless SDL library;
they are not firmware emulation or on-device verification.

- Package: `dist/PocketChess-v0.3.1.mlp1.pak.zip`, 202,290 bytes; ZIP CRC, version,
  executable identity, and reference-PNG exclusion checks passed.
- ZIP SHA-256:
  `e6ec44c04f74acaa653210cafbfd6641a1da0deb941881a058578a24306e458c`.
- Packaged executable SHA-256:
  `176a4570fbe9a77533a817b7f0fbd6789c62ab94857a75d2aa7f12128d453a16`.

## v0.4.0: player rating and durable puzzle selection

**Historical package record:** the behavior and schemas below describe that ZIP,
not subsequent changes under the same `VERSION`. Current source adds Day streak
above the ratings, five persisted difficulty targets (Normal defaults to 70%),
Auto Adjust/Random selection, demonstrations and an activity calendar. It requires
catalog v2 and history v8 as described at the top of this page. Do not use this
old package's test results or hashes to certify a current build.

- Glicko-2 player rating now appears first as `Rating` (`Rating calibration` until
  calibration ends), with a signed update delta after calibration. The next line
  shows `Puzzle Rating ???` until the final solution move lands; demonstrations
  do not reveal it, and Next/Restart hides it again. Only first-ever solved/failed attempts affect
  rating; legal mistakes and solution assistance permanently fail the visit.
- Normal play targets 50% expected success during calibration, then 80%, using
  indexed nearest-difficulty selection. Explicit browsing overrides remain available.
- The shown puzzle is saved on presentation and reopened from the beginning until
  solved or failed, including after forced closure. Clean partial solutions remain
  unattempted on Restart and exit; Next records failure before selecting another puzzle.
- Catalog schema stays at v1. History migrates to v3, preserving existing attempts
  and any saved player rating. **Back up progress.sqlite3 before updating**; older
  app versions cannot open the migrated history. History remains outside the pak.
- The package now bundles the prepared 10,000-puzzle catalog rather than ten samples.
  Existing releases are retained; replace the complete pak, not userdata.

This update still requires on-device verification, including the unresponsiveness
reported in the desktop app; the rating/selection work does not claim to fix it.

Native verification on 2026-10-24: `make check-full` passed all seven CTest groups,
including the complete UI suite and 100K fixture. One stale recovery-test expectation
was corrected to retain failure after a legal mistake; no application change was
needed for that failure. The SDK executable was clean-built in Release mode with
the pinned image above and stripped before packaging.

`make check-arm` passed against the unchanged executable extracted from this ZIP:
ARM smoke, full 10,000-puzzle validation, all 97 tooling/UI tests (one optional
host-zstandard test skipped), and ARM core/game/database/controller/idle tests.
The native integration run had the same optional skip. ARM uses the separate
headless SDL library, not the device's display stack or firmware emulation.

- Package: `dist/PocketChess-v0.4.0.mlp1.pak.zip`, 1,299,590 bytes, 24 files,
  100,000 puzzles. ZIP CRC, version, executable/catalog identity, executable
  permissions, and reference-PNG/history exclusion checks passed.
- ZIP SHA-256:
  `623658ea79abe2fa2bd875706938999d152ece8d1a7c34b1d9f9d851401cae56`.
- Packaged executable SHA-256:
  `bbd127ea7598f8a79727e42306bb2939aba2a23fd173c5d53e43f9da00f41d5a`.
