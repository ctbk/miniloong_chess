# Historical release verification

These records describe specific packages and the verification available at the
time. They do not describe current installation requirements or hardware status.
See [Leaf packaging](leaf.md) for current build and release instructions.

## First hardware-test build (2026-10-21)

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

## v0.1.1: controller layout and repeat

The v0.1.0 package was reported to work on a Miniloong Pocket One. Printed B
performed select/move instead of printed A, held D-pad did not repeat, and diagonal
movement was requested. Leaf/stock firmware versions and controller GUID have not
yet been recorded. This report verifies basic launch/play, not the complete
[device smoke test](hardware-test.md#device-smoke-test).

The v0.1.1 launcher corrects A/B, and the app adds 350ms-delayed, 100ms-interval
direction repeat plus diagonal movement. Keyboard and controller share this
logic; held directions are cleared during animations, restart/next, focus loss,
and controller disconnection. Recheck these changes on the device using
[the handheld guide](hardware-test.md).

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
not subsequent changes under the same `VERSION`. See the [storage guide](storage.md) for current schema versions. These checks
apply to the artifact identified by the hashes below, not to later builds.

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
  ZIP CRC, version, executable/catalog identity, executable
  permissions, and reference-PNG/history exclusion checks passed.
- ZIP SHA-256:
  `623658ea79abe2fa2bd875706938999d152ece8d1a7c34b1d9f9d851401cae56`.
- Packaged executable SHA-256:
  `bbd127ea7598f8a79727e42306bb2939aba2a23fd173c5d53e43f9da00f41d5a`.
