# Project guide for coding agents

## Goal and targets

- Build an offline, D-pad-first chess puzzle app for the Miniloong Pocket 1,
  running Leaf on stock LoongOS. Keep C++17/SDL2 portable to Linux handhelds,
  including the separate [RG35XX 2024 stock port](docs/rg35xx.md). Android is not a target.
- Native macOS is the primary fast feedback loop. Minimize device testing;
  desktop tests are not firmware/hardware emulation.
- Runtime must not require networking, Python, a mouse, or a touchscreen.
  Every application build bundles Stockfish 11; there is no engine-free app.

## Required reading by task

Read the applicable contracts below before editing, not entire guides by default.
They remain **mandatory**; preserve documented decisions unless the user requests a
change. For implementation details, inspect the owning source and tests (mapped in
[development](docs/development.md#architecture) and [testing](docs/testing.md#what-is-automated)).
If prose and code disagree, flag the discrepancy rather than silently treating one
as authority for a behavior change. Follow other rows when a change crosses areas.

| Task | Contracts and procedures |
| --- | --- |
| Rendering, window, sidebar | [Display](docs/behavior.md#display-and-sidebar); animation changes also use [input/animation](docs/behavior.md#input-and-animation) |
| Gameplay, input, animations, hints or demonstrations | [Input/animation](docs/behavior.md#input-and-animation), [assistance](docs/behavior.md#assistance-and-demonstrations), [encounters](docs/behavior.md#resumption-and-encounter-finalization) |
| Menus, Calendar, History or performance | [Menus/activity](docs/behavior.md#menus-and-activity); queries also use [storage design](docs/storage.md#two-databases-one-query-engine) |
| Selection, rating, filters | [Selection/rating](docs/behavior.md#selection-and-rating), [indexed selection](docs/storage.md#indexed-selection) |
| History, schema, resumption or save failures | [Persistence](docs/behavior.md#persistence-and-history), [encounters](docs/behavior.md#resumption-and-encounter-finalization), [errors](docs/behavior.md#failure-handling), [storage schemas](docs/storage.md#schemas) |
| Either streak type | [Day streak](docs/behavior.md#day-streak) or [Puzzle Streak](docs/behavior.md#puzzle-streak), plus [streak persistence](docs/storage.md#puzzle-streak-selection) when affected |
| Sounds, Stockfish, evaluation or play-on | [Sound](docs/behavior.md#sound) or [engine contracts](docs/behavior.md#engine-feedback-and-play-on); [engine procedures](docs/dev-engine.md) |
| Event loop, deadlines or asynchronous work | [Idle scheduling](docs/behavior.md#idle-scheduling), [redraw checks](docs/testing.md#battery-conscious-redraw-checks) |
| Build, testing, CI, packaging, ARM/VM or deployment | [Build policy below](#build-and-verification), relevant [test procedure](docs/testing.md) / [Leaf procedure](docs/leaf.md) / [RG35XX procedure](docs/rg35xx.md); launcher changes also use [lifecycle contract](docs/behavior.md#build-and-verification) |
| Assets, dependencies, imports, licensing or redistribution | [Data/licenses](docs/behavior.md#data-licenses-and-repository-hygiene), `THIRD_PARTY.md`, `sources.lock.json`; imports also use [pipeline](docs/storage.md#puzzle-import-pipeline) |

Navigation: `README.md` covers setup, controls and limitations;
`docs/development.md` maps the source and development workflow;
`docs/testing.md` covers integration tests, replays, screenshots and sanitizers;
`docs/hardware.md` and `docs/leaf.md` cover hardware/deployment assumptions.

## Build and verification

Run from the repository root; content paths are relative to it.

```sh
make                         # release-style native executable
make dev                     # debug build and interactive app, Stockfish included
make dev ARGS='--handheld'    # controller-only hint preview
make check                   # fast native tests + lightweight tooling
make sanitize                # fast native sanitized tests
```

- Run `make check` often; add regression coverage for behavior changes.
  `make test` aliases the fast tier. Run `make sanitize` for C++
  state/animation/rendering/input changes.
- **Only execute full suites when explicitly requested by the user:**
  `check-full`, `sanitize-full`, `check-arm`, `check-all`, full-app ASan,
  the complete SDL replay suite, the 100K fixture and `tools/test_leaf_arm.sh`.
  Do not start Colima/Docker or cross-build/run ARM tests automatically after
  edits or merely to prepare a commit. Report full tiers as not run.
- Exception: the user-authorized `.githooks/pre-commit` runs `make check-full`
  at an actual commit checkpoint. Do not run it manually after routine edits;
  it never authorizes starting a VM. Packaging has no full-pass receipt gate yet.
- Keep `POCKET_FULL_TESTS=OFF` by default, CTest `fast`/`full` labels and the
  `POCKET_CHESS_FULL_TESTS=1` Python UI/100K gate. Raw discovery must not run full tiers.
- Before authorized ARM tests, read the complete linked build/test-ZIP procedure;
  rebuild current code and a fresh test ZIP, not a version-matching old artifact.
  Colima startup/shutdown is user-managed: never run `colima start`/`colima stop`;
  ask the user. Safehouse permissions can make `colima status` falsely report
  "not running"; check `docker info` before concluding the VM is stopped.
  Never touch the device or real player history without authorization.
- Full-app `make asan` can hang with macOS `sdl2-compat`; use `make sanitize`
  and report blockers. Do not download the full puzzle database or install host
  dependencies merely to test; vendored sources and ten bundled puzzles suffice.
- Claim Linux CI, cross-builds or device verification only when actually run.
  The latest app was installed and tested with Leaf 0.7.0; do not infer coverage
  of specific physical mappings or later artifacts from that report.

## Architecture and editing

- CMake alone owns build lists/options; Make is a thin wrapper. `VERSION` is
  the only version source; `pak.json` is a template. Cocoa-specific code belongs
  in `src/window_macos.mm` and must not enter Linux builds.
- Gameplay belongs in SDL-free `Game::update(action, dt)` with read-only state
  and explicit results; navigation/history in `PuzzleController`, SDL input and
  presentation in `App`, drawing in `View`, assertions in replay.
- Keep menu navigation in SDL-free `MoreScreen`; its typed rows are the single
  source of labels/help, destinations and preference actions. App/View must not
  duplicate row counts or index-to-action mappings. Cover menus in fast tests.
- Use the production event loop for replays, with a deterministic 16ms clock;
  do not bypass controls with test-only move application. Idle screens wait for
  events; do not add polling, retries or redraw loops.
- Avoid magic numbers: use self-explanatory named constants for dimensions,
  spacing, timing and other values whose purpose is not obvious. Reuse shared
  constants rather than repeating literals, and derive dependent values from
  their source dimensions (for example, center tabs using `logicalScreenWidth`,
  not `960`). Shared screen/board/sidebar geometry belongs in `src/layout.hpp`;
  component-specific values should stay local. Keep explicit numeric test fixtures
  when they independently verify the intended values; do not replace every
  obvious literal with a constant merely for its own sake.
- Prefer rg for exact text/filename searches and ast-grep for syntactic patterns
  and bulk rewrites. Follow surrounding structure, naming and style.

## Safety, data and licensing

- Do not overwrite unrelated user work. Commit/push only when requested; never
  create a remote, publish a package or touch the device without authorization.
- Keep generated binaries, routine screenshots, debug symbols, imported packs,
  full database downloads, virtual environments and secrets out of Git. The
  three curated README screenshots in `docs/images/` are the exception.
- Do not hand-edit vendored upstream code. Dependency changes must deliberately
  update pins, source hashes and license notices.
- Keep `data/sample.tsv` at ten distinct real Lichess puzzles; validate all setup
  and solution moves. Preserve separate third-party licenses and attribution:
  puzzle data is CC0; Staunty and lisp sounds are **CC BY-NC-SA 4.0**.
- Original application code is GPL-3.0-or-later; see `LICENSE` and `LICENSING.md`.
  Preserve separate third-party licenses; do not represent the entire bundle as
  GPL-licensed or free of non-commercial asset restrictions.
- Read the detailed asset/licensing requirements before changing assets or
  packaging; do not silently import artwork or additional licenses. Every engine
  binary must include its GPL notice, corresponding source and provenance.

### Coding Standards

- when adding comments, do not include specific details that are only relevant to this project (unless it's the head of a module, or a list of params/return values)
- reduce large blocks to 2 lines max
- drop comments entirely when the code is self-explanatory.
- commit messages needs to be very concise and terse. Use only the subject preferably. If you need to use the comment body too, stay short and to the point
