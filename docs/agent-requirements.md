# Detailed project requirements for coding agents

These are product contracts, not a test inventory. Read the subsections relevant
to the change, using the task map in [AGENTS.md](../AGENTS.md#required-reading-by-task).
Preserve documented decisions unless the user requests a change. Inspect the owning
code/tests for implementation details; flag discrepancies rather than assuming
either stale prose or current behavior settles intent. Paths in backticks are
relative to the repository root.

## Goal and targets

- Build an offline, D-pad-first chess puzzle app for the Miniloong Pocket 1.
- The user's device runs Leaf on top of stock LoongOS. Keep the C++17/SDL2 app
  portable to other Linux handhelds; Android is not a target.
- Native macOS development is the primary fast feedback loop. Minimize device
  testing, but do not describe desktop tests as firmware/hardware emulation.

### Sound

- Sound is optional: Options > Sounds persists move sounds (default Off) and clean
  solution sounds (Off / Puzzle Streak only / Any puzzle solution, default Streak only).
  Play only on move landings; solution sound replaces the final move sound only
  for clean, unassisted visits. Failed/assisted completion never celebrates, even
  after Restart; ended Puzzle Streak boards cannot celebrate again.
  Bundle 22,050 Hz mono PCM WAVs, not the source MP3s; no runtime decoder or new
  audio dependency. A legal wrong move ending a live Puzzle Streak plays
  PuzzleStormEnd at its destination landing, replacing the move sound when the
  solution-sound preference is not Off. Normal failures, illegal moves, assistance,
  mode changes and retries of ended runs never trigger this failure sound. No new
  sound option is added. Missing audio devices/assets must remain nonfatal, without
  polling/redraw/retry loops. Runtime must not require networking,
  Python, a mouse, or a touchscreen. Every application build bundles Stockfish 11.

### Engine feedback and play-on

- Stockfish runs as an external subprocess for wrong-move explanations
  (Threads=1, Hash=16 MiB, one restricted MultiPV=2 search of 500 ms total) and play-on replies
  (movetime=1000 ms). There is no engine-free application build option. CMake
  requires a complete target engine export through `POCKET_ENGINE_DIR`; release,
  debug, dev, tests and Leaf packaging all use the same engine-enabled app.
  `make stockfish` is the explicit, networked setup for supported native hosts.
  Normal builds use the prepared export and never download it implicitly.
  Do not mutate the chess position or finalize history/rating through analysis. Keep cancellation/exit bounded,
  reap children, and wake SDL with an event rather than polling/redrawing at idle.
  Bundle GPL notice, corresponding source and provenance with every engine binary.
- Options includes persisted "On a wrong move":
  Take back (default) or Evaluation + takeback. See [engine operation](dev-engine.md#on-a-wrong-move-testing-setting):
  compare the expected solution move and legal wrong move from the SAME current
  decision FEN, with setup already applied (one 500ms MultiPV=2 search restricted
  to the two candidate moves, Hash=16 MiB/Threads=1). Associate scores with PV root
  moves, not changing MultiPV ranks. Show both evaluations from the solver's perspective,
  not a final-position diff. Mate notation requires a legal replayable mating PV
  matching the reported winner/distance. Do not add a prose mate claim alongside
  the `#N`/`-#N` evaluation or infer mate absence from a short search.
  Promotion/material claims require stable net piece-count evidence (captures,
  recaptures, promotions), with both lines for missed gains and conservative
  compensation gates. Otherwise fall back to both evaluations. Never equate
  scores to material.
  Hold the actual wrong position at the destination until the result is presented,
  then allow 1500ms reading time before the 220ms return. Engine errors must still
  release the hold. No repaint loop during search/reading; Next/Restart/Quit cancel
  pending work, and the real board, solution ply and prior last move stay unchanged.
  Retain the latest comparison through subsequent correct moves and demonstration
  plies; clear it when the final move lands (or on Next/Restart). A new wrong
  move replaces it. There is no standalone analysis hint, E binding or ZR binding.
  The third option, "Evaluation & Play on", retains the wrong
  position immediately on an isolated board, without take-back or a reading pause.
  There is no separate Show why viewer, X binding, line switching or PV stepping.
  Keep selection/last-move highlights error-red and the cursor dark red (#8b0000),
  retain the original comparison without
  live evaluation updates, and use Stockfish bestmove with movetime=1000,
  Threads=1/Hash=16 MiB for each opponent turn. Restart returns to the original
  puzzle beginning; Next/Quit cancel bounded work too. Never advance the actual
  puzzle or add history/rating writes through free play. Terminal positions and
  engine errors must stop searches without polling/retry loops.

## Read and navigate

- `README.md`: setup, controls, features, and current limitations.
- `docs/development.md`: source map and contribution/verification workflow.
- `docs/testing.md`: headless integration tests, replays, screenshots, sanitizers.
- `docs/hardware.md`, `docs/leaf.md`: hardware research and deployment assumptions.
- `THIRD_PARTY.md`, `sources.lock.json`: licenses and pinned upstream provenance.

## Build and verification

[AGENTS.md](../AGENTS.md#build-and-verification) owns test authorization and build
policy; [testing.md](testing.md#test-tiers) owns runnable test procedures. Full suites
remain opt-in, and only the user manages VM startup/shutdown. For authorized ARM
testing, follow the complete [fresh-build/test-ZIP procedure](testing.md#test-the-packaged-arm-executable).

The Leaf launcher must exec the staged app so Leaf signals its real PID. Transfer
cleanup to an app-lifetime owner validated against that PID and executable; remove
only known staging files, never recursively delete an environment-provided path.
SIGKILL may leave RAM-only staging files until reboot.

## Behavior to preserve

### Display and sidebar

- Logical layout: 960×720, full-height 720×720 board, 240-pixel right sidebar.
- Desktop startup: 960×720 **drawable pixels**, excluding chrome. Account for
  Retina scaling, and preserve 4:3 proportions when resizing the desktop window.
- Controls and feedback stay in the sidebar. Promotion previews the chosen piece
  (queen by default) on the destination, with a question-mark badge at its top-right.
  Left/Right cycles pieces; A/Enter confirms before evaluation, B/Backspace cancels.
  Up/Down and diagonals do not change the choice. Keep promotion hints in the sidebar.
  Do not display
  the app title or puzzle ID there. Day streak is the first sidebar line,
  followed by player rating (`Rating`) and puzzle rating (`Puzzle Rating`). Only
  puzzles picked with Random hide their rating as `???`, until a legal wrong move
  or the final solution move lands (including demonstrations). Adjust, review and
  Puzzle Streak show it immediately. Capture the policy at draw time and retain it
  on Restart and suspended-puzzle restoration; preference changes must not alter
  the current puzzle's policy. Restart resets Random secrecy. Positive rating adjustments use
  bright green #4ade80 for dark-background legibility; negative adjustments use the streak red.
  Keep the base player rating in the normal text color.
- The sidebar headline starts with the solving color, then shows Correct, keep
  going / Try another move after submitted moves. Piece selection must not erase
  this feedback. Once the last move lands, use Solved! for a clean solve and
  Completed for other completions, including demonstrations; do not duplicate it below.
- Show filtered puzzle themes below this headline only after the final move
  lands. Join their readable names with ", " and wrap the combined paragraph at normal text size; the limit
   is the available paragraph height, not a tag count. Use the shared 26px body
   line height (24px text + 2px), fitting nine lines. Stop at the last complete theme that fits,
  preserving catalog order. Keep controls below the list and clear of the footer.
  Controls stay fixed at y=498 across solving, promotion, and completion/demo states;
  completed auxiliary feedback starts at y=408, with Options fixed at y=666.
  Hide mate, oneMove, short, long, veryLong and mateIn1 through mateIn5 before applying
  the display cap; retain specific mating patterns and all catalog metadata unchanged.
  Next/Restart or demo rewind hides the themes again; puzzle-rating secrecy stays unchanged.
- Handheld profile hides all keyboard shortcuts, including solved feedback.
  Launchers pass `--handheld`; Leaf environment and CMake defaults can select it.
- Desktop profile hides handheld control hints too, including demonstrations,
   solved feedback, promotion, and difficulty. Both input paths remain usable.
   Sidebar navigation/control hints use the same muted color as Options helper text.
   Never advertise app-exit controls in navigation hints. Start and Select both open
   Options/return to the board; advertise only SELECT. Only handheld M (Guide/Menu)
   exits; desktop Escape and normal window-close events remain supported.

### Input and animation

- No yellow cursor at puzzle start/restart. First directional press reveals
  **e4**, regardless of direction or board orientation, without moving it.
  Later presses move normally. Do not select an invisible square on confirm.
- Show the board from the solving side's perspective for the whole puzzle.
- At solution ply 1, B/Backspace with no selected piece replays the initial
  opponent hold/move without changing session, assistance, failure, or history.
  Hide the cursor during this replay. With a piece selected, cancel only deselects.
- Lichess FEN precedes the opponent's setup move. At start/next/restart, show that
  position for 300ms, then animate the first UCI move over 220ms before accepting
  board input. Session state applies it once; the renderer presents the transition
  from the original FEN. Player solution begins at the second UCI move.
- Use the chess library for legality and special moves; accept alternative mates.
- Validate destinations against legal moves before submitting or opening promotion.
  Illegal destinations show "Illegal move", keep the piece selected, and do not
  animate. Legal-but-wrong puzzle moves retain the out-and-back rejection preview.
- Blue squares: `#dee3e6` / `#8ca2ad`; last-move overlay:
  `rgb(155 199 0 / 0.41)` on both endpoints, including the initial setup move.
- Accepted moves animate for 220ms; pause 90ms before the automatic opponent reply.
  A confirmed promotion commits the already displayed preview without replaying
  its travel; a rejected promotion returns from that square over 220ms.
  Castling animates both pieces; capture/promotion display must land correctly.
- Rejected pieces travel out and back, 220ms per leg, with both squares red
  throughout. The actual board, solution ply, and previous last move never change.
- Pause board input during animations; exit, restart, and Next paths that don't
  need confirmation stay responsive. Ignore a Next press that would open the
  skip confirmation until the board settles; the player must press Next again.
  Reset pending animations/feedback when changing or restarting a puzzle.
- After the final correct move lands, show the white-tick/green-circle badge at
  the destination's top-right corner; clear it on next/restart.
- Show a centered red check halo beneath the checked king's artwork, above square
  highlights, for either color. Derive it from the displayed board (including
  demonstrations, held rejected positions and Evaluation & Play on), not a future
  animation destination. Clear it as soon as Next/Restart navigation is requested,
  while the outgoing pieces are still in place. Suppress it throughout the incoming
  setup hold/move (also on restart/demo rewind); show genuine incoming check only
  once setup lands. Otherwise clear it when that displayed king escapes check;
  checkmate retains the halo alongside the mate badge. No idle redraws.
- After a mating move lands, show the Lichess/Chessground red hash badge at the
  checkmated king's top-right corner, for either color, including demonstrations
  and Evaluation & Play on. Do not show it during travel or for check/stalemate.
  Derive it from the current board so Next/Restart/demo rewind clears it.
- Use the same production event loop for replay tests; do not bypass controls
  with a test-only move application path. Replays use a deterministic 16ms clock.
- Keep gameplay in the SDL-free `Game::update(action, dt)` model with read-only
  state and explicit update results; navigation/history in `PuzzleController`,
  SDL input/presentation in `App`, drawing in `View`, assertions in replay.

### Menus and activity

- Keep More/Calendar/Credits navigation in SDL-free `MoreScreen`, with read-only
  state and explicit adapter effects. Its typed row list is the single source for
  row labels/help, destinations and preference actions; App and View must not
  duplicate row counts or index-to-action mappings. Cover menu behavior in fast tests.
  Activity has Calendar, Rating, By Theme and History as ordered tabs.
  History lists the latest 100 finalized attempts in descending activity-ID order,
  including repeat visits. Columns are local date (no time), outcome (Lichess's
  white tick on a green circle for success/white cross on a red circle for failure;
  explicitly unrated attempts use grayscale versions, while unknown legacy attempts
  retain the colored icons), explicit rated status (Yes/No/Unknown), current
  catalog puzzle rating, and Lichess ID, in that order. Keep missing
  catalog IDs with rating `--`; never infer unknown legacy eligibility. Center
  each column's header and values. Up/Down selects one row; Left/Right moves by
  the visible row count (12) and scrolls by a page, preserving the selected screen
  row where boundaries allow. Clamp at both ends without wrapping; preserve
  selection across tab switches.
  A/Enter opens a read-only Puzzle detail page with the same attempt information
  (outcome written as Solved/Failed rather than an icon), all current-catalog themes (not completion-filtered), and an offline-generated
  QR code encoding `https://lichess.org/training/<PuzzleId>`. Keep the History tab
  context; L/R shoulders and desktop Page Up/Page Down switch tabs from detail too. Up/Down in detail selects the
  previous/next cached history entry, clamping without wrapping. Keep the History
  selection and viewport synchronized so Back highlights the last viewed entry,
  without querying or writing; it does not start gameplay.
  Missing-catalog themes show Unavailable. The detail right column stacks a
  259×259 board followed by the QR code (7× integer module scaling for normal Lichess IDs).
  Show the initial solver position after setup, oriented toward the solver, using
  separate 32px Staunty rasters. Highlight the setup move's source and destination
  beneath the pieces with the main board's same green last-move overlay.
  Show the main board's red check halo beneath a checked king, above the markers,
  derived from the preview position for either solver color.
  Cache the validated position and setup move with History entry's
  existing query; missing/invalid catalog positions leave an empty preview. Put the puzzle URL in the left column
  with label Link, after ID and before Themes. Use the main
  board's square colors for the preview. QR rendering uses black modules on
  the board's light-square color (#dee3e6), including a four-module quiet zone; cache generation by URL, with no idle repaint loop.
  Query once on History entry, never per frame, scroll or detail entry/return.
  Activity panes start with the tab bar, without a redundant Activity heading,
  leaving the reclaimed header space for content.
  L/R shoulders and desktop Page Up/Page Down switch tabs with wraparound;
  Back returns directly to Options from any tab. D-pad/arrows retain per-tab
  day/period navigation; X toggles Calendar shading. Do not advertise the old
  Y/H view toggle or A/Enter performance navigation. All Activity navigation hints
  share one bottom line at the standard footer text size: Back, Puzzle, Tabs,
  then page-specific controls (day/period selection and Calendar's X shading toggle).
  Do not scatter controls above the content or onto a separate tab-hint line.
  Calendar selected-day details use one line: date, Rating, Rated puzzles
  (clean solves / attempts with explicit `rated=1`), Best streak for that date.
  Carry the last recorded rating forward through inactive days with indexed SQL,
  including snapshots before the visible range; show `--` if none exists.
  Append the broadest standing record to Best streak when applicable, e.g.
  `Best streak: 24 (all-time best)`; otherwise omit the parenthetical.
  Keep record-day markers, but do not show the records-summary header.
  Review periods include only the shortest nonempty period and longer periods that
  add distinct failed puzzles; skip Review practice mode entirely if none exist.
  Refresh cached counts on startup/Options entry and explicit selector changes,
  never per frame. Normalize redundant saved periods to their shortest equivalent.

### Assistance and demonstrations

- Y/H opens a board-centred Hint/Solution chooser in the SDL-free Game model.
  Cancel is selected by default; Left/Right moves between Cancel, Hint, Solution
  without wrapping. Hint marks only the next solution piece's source square with
  a cursor-yellow #ffcc3c fill at the green selection overlay's opacity, beneath
  the piece artwork (the usual green selection takes precedence once selected),
  without moving/selecting it or entering demonstration mode. It counts as
  assistance/failure, just like Solution; record the visit only once. Hide the
  failure warning when the encounter already has a solved or failed outcome,
  including after Restart. Restart never creates another attempt in that encounter;
  later hints, solutions or Next preserve its original outcome. Clear the
  hint on an accepted move, full solution, Next/Restart; retain it after rejection.
  A/Enter confirms, B/Backspace or focus loss cancels. Repeated H/Y, Up/Down,
  diagonals, More, Next/Restart and difficulty inputs do nothing in the modal.
  Preserve the position, selection/promotion preview and clean eligibility until
  explicit Hint/Solution confirmation; do not write history/rating/preferences on cancel.
  Dim only the board, show profile-specific controls, and clear held directions
  at dialog boundaries. Confirmed reveal demonstrates the remaining solution,
  animating the next move immediately. A/Enter or Right advances one further ply
  (including replies) after
  the previous animation lands. Left rewinds to the original FEN and replays the
  initial opponent hold/move, then waits for A/Right. Up/Down and diagonals do nothing.
  Rewind preserves assistance and the same failed visit without another rating write.
  Never display move notation. Keep the solver's
  orientation and hide the cursor during the demo; Restart exits/clears assistance.
  Demonstrations stay attempted/failed, even after completion. A/Enter after any
  completed solution navigates Next; board input stays paused during animations.

### Idle scheduling

- Idle screens wait for events. Schedule animation/repeat deadlines once; do not
  combine SDL_Delay with vsync or continuously redraw unchanged static screens.
  The 300ms setup hold and 90ms reply pause each use one boundary deadline, not
  repeated animation frames. Ignore no-op inputs without redrawing or retaining
  useless held-direction repeat deadlines. Hidden engine results must not redraw menus.

### Persistence and history

- Runtime puzzles come from read-only SQLite catalogs, fetched one at a time;
  TSVs are build inputs only. History is a separate, persistent SQLite DB outside
  the pak. Seen is distinct from attempted.
  Disk-backed history uses a long-lived read-only connection for catalog/history
  joins, and a temporary writable connection per save, closed immediately on success
  or failure. Initialization uses a startup writable handle then replaces
  it with the reader. Keep all attempt/rating/streak changes atomic on the writer;
  do not weaken FULL/PERSIST durability or defer saves. Memory-only history is exempt.
  History v15 has seven tables: progress, activity, player_state, preferences,
  streak_runs, active_streak, active_streak_puzzles.
  Keep full per-attempt rating snapshots for future progress graphs. New activity
  events explicitly record first_attempt and rated; uncertain legacy eligibility is NULL,
  never invented. Accept only the current history schema; reject older/newer files
  without modification and explain how to back up/start fresh with `--progress FILE`.
  There is no pre-release migration ladder. Only dedicated finalized-attempt writers
  may update summaries; summary writes stay private.

### Puzzle Streak

- Practice mode includes Puzzle Streak. A run preselects one fixed rating-ordered
  ladder using the bands in `thoughts_ideas/STREAK_SELECTION_SIMPLIFIED.md`, ignoring
  training filters/history/player rating, with no theme exclusions (`equality` is
  eligible). Use the shared `src/streak_bands.def` bounds/quotas and direct indexed
  `(streak_band,random_order,puzzle_key)` seeks with one pivot per run. Stop reading
  full bands; do not probe availability separately or traverse unrelated bands.
  Never materialize or randomly sort the catalog. Skip
  leading empty bands; after the ladder starts, take an understocked band and stop.
  Invalid saved entries skip without replacement. Persist the whole sequence and
  position so exit/power loss resumes at the current puzzle. Legal wrong moves and
  confirmed Hint/Solution end the run; illegal destinations and Restart do not, and
  Next is disabled while active. Solves advance automatically after a single 1000ms
  deadline. Streak attempts write ordinary progress/activity but never rating,
  calibration. Clean first-ever solves extend Day streak. Save positive finished runs and show rolling 30/365-day
  plus all-time records in Activity. Changing mode requires safe-default confirmation.
  After a mistake lands, show the end-of-run modal before starting engine evaluation;
  evaluate only if the player stays on that board. A non-record result shows the
  closest standing best score, using the broadest period label when best scores tie.
  Center modal button labels horizontally and vertically.

### Selection and rating

- Normal play randomly selects among the closest 15 eligible unattempted puzzles
  to the player's target difficulty, using all available candidates if fewer remain.
  Selection/shuffling happens in SQL: two indexed seeks of at most 15 keys each,
  distance-sort at most 30, random-sort at most 15. Never random-sort the catalog.
  Random mode ignores rating distance: draw one 63-bit pivot, seek the indexed
  `(random_order,puzzle_key)` order strictly above it, then wrap at most once
  through values at/below it. Preserve all eligibility filters and skip invalid
  rows with tuple cursors; never materialize or randomly sort the catalog.
  This gap-weighted selection is approximately, not exactly, uniform. Catalog
  exports include shuffle keys, the difficulty-band index and, in v4, a required
  rating/bitmap index for exact picker counts. Atomic host upgrades support v1–v3
  and preserve existing content and shuffle keys.
  No popularity tie-breaker is used; quality filtering remains import-time.
  X (desktop D) cycles easier (90%), easy (85%), normal (70%), hard (50%),
  harder (20%), wrapping in that order. Normal is the default for new histories.
  The chosen target also applies during calibration. Changing it affects the next
  adaptive draw and never replaces or fails the current puzzle. Persist each
  change immediately as one preference-row update; load/cache it on history open
  before initial selection. Do not write an unchanged preference or read per frame.
  Show one fixed-size profile-specific line, `D: difficulty hard` / `X: difficulty hard`,
  with the current lowercase mode, no brackets, and no percentage at the right sidebar's
  bottom, aligned with the rest of the sidebar; retain it across Next/Restart and
  relaunch. Puzzle Streak replaces player rating with the streak score and leaves
  this bottom line blank. ZL has no difficulty binding. Player Glicko-2 starts
  at 1500/RD350/volatility0.06, tau0.5; calibration ends permanently at RD<=150.
  Add 0.1 active rating period per rated attempt and additionally age prior RD
  using elapsed wall-clock time at one day/period, before the volatility solver.
  Apply the active fraction consistently in the volatility solver, its positive
  bracket and the final variance allowance; stored volatility remains per full
  period and tau remains 0.5 per update. One elapsed day adds ten puzzles' uncertainty
  allowance. Preserve existing saved states and historical ratings without recalculation.
  Persist nullable `last_rated_at` atomically with each successful rated update;
  new/legacy NULL baselines receive no historical aging. Clamp elapsed seconds to
  [0, 94608000] using overflow-safe subtraction, then rebase to current time even
  after clamping. Unrated events and reads never consume aging or reset this clock.
  Inactivity alone changes only RD and never restarts calibration. No timers,
  rating decay, new RD cap, selection heuristic or additional saves are added.
  Show `Rating calibration` above puzzle rating during calibration, hiding both
  the numeric player rating and its adjustment; rating updates continue internally.
  Show the numeric rating and signed adjustment only after calibration ends.
  Persist theme and rating filters immediately in preferences and load them before
  selecting/restoring a puzzle. All themes and All ratings are the defaults.
  A puzzle drawn from a theme-restricted set never adjusts rating, RD,
  volatility or calibration, even on its first-ever attempt: knowing its theme is
  a clue. Rating-range restrictions alone do not make a puzzle unrated. Still record
  progress, solves and activity normally. Capture eligibility at draw time, preserve
  it on Restart, and do not change it when filters change mid-visit.
  Only first-ever attempts without theme restrictions affect rating; puzzle ratings are fixed. Keep rating
  seeks indexed/keyset-paged and preserve explicit ID/catalog/history overrides.

### Day streak

- Show a hot-streak count of consecutive local calendar days with clean,
  unassisted successes on first-ever puzzle attempts only, using the same eligibility
  check as rating updates. Previously failed or solved puzzles never start/extend
  streaks, even after a clean retry; seen-only and clean unfinished visits remain
  eligible. Activity records clean successes on later revisits, but no additional
  attempts or successes from restarts within the same failed encounter. Do not retroactively
  rewrite stored streaks. Yesterday's streak remains active until today ends;
  today's first qualifying success extends it. Show a grayscale flame until
  today's first qualifying clean solve, then full color. A zero streak has no
  flame. Streak numbers use normal text color for 0–2, yellow for 3–6, orange
  for 7–13, and red for 14+. The label always uses normal text color. Cache streak state
  on history open and write only on the first qualifying success of a new date, within the
  existing attempt transaction. Normal updates, including failures, recheck the
  date without SQL; do not add midnight timers, polling, or expiry writes.

### Resumption and encounter finalization

- Normal play durably remembers the shown unattempted puzzle on presentation,
  together with seen status. Reopen that same puzzle from the beginning without
  rerolling, even after forced close. Do not restore a solved/failed puzzle: draw
  another eligible one instead. Catalog/filter changes and
  explicit browsing overrides may select differently. Closing must not finalize
  a clean unfinished attempt as failure. Retry also leaves clean partial solutions
  unattempted. Once the board settles, Next on a clean unsolved visit opens a
  board-centred warning with Keep solving preselected and Next puzzle as the other
  choice. Left/Right selects; A/Enter confirms, while a second Next (N/R) confirms
  Next puzzle directly.
  B/Backspace or focus loss cancels without changing the board, selection,
  promotion preview, assistance, eligibility or history/rating/preferences.
  Pause model time and idle deadlines while open, clear held directions at its
  boundaries, and ignore unrelated controls. Quit remains responsive without
  failing the unfinished visit. Solved/already-failed visits navigate directly;
  active Puzzle Streak still disables Next. Confirmed Next on any unsolved puzzle records failure before selecting another,
  even with no moves submitted or no other puzzle available. Do not double-count
  a visit already failed by a mistake, assistance, or earlier failed Next.
- Legal wrong moves or assistance permanently fail the encounter, even after later
  completion or Restart while staying on the same puzzle. Retrying that failed
  encounter adds no further activity, attempts or successes. Leaving and revisiting
  the puzzle starts a new encounter eligible to record success. Illegal destinations
  are harmless. Rating and history save atomically.
  Failed Next keeps the same failed visit without double-counting. Clean unfinished
  visits remain eligible only until a failure event. Invalid content is skipped/logged
  with bounded traversal; SQLite I/O/schema failures remain errors. Offline full
  validation stays strict.

### Failure handling

- Statistics-write failures log/show a warning and disable writes for the session,
  not gameplay. History-open failures may use warned in-memory history; incompatible
  or malformed history schemas and catalog/query failures remain fatal.
- Keep catalog/history queries indexed and keyset-paged; do not load all puzzles,
  use OFFSET-based browsing, or sort the entire catalog randomly. Preserve FULL
  synchronous history transactions and bounded PERSIST journaling for SD use.

## Code exploration and editing

- Prefer rg for exact text and filename searches.
- Prefer ast-grep for syntactic patterns and bulk rewrites.

## Data, licenses, and repository hygiene

- Puzzle pipeline exports first perform normal filtered sampling, then add up to
  1,000 new IDs in each of the two highest streak bands using RD <=82 and the
  same popularity filter. Exclude normal-sample IDs; add all available if short.
  For nested families enrich only the largest sample, then stratify exact-size
  smaller children from that enriched pool. Preserve nesting, source order,
  reproducible seeds and atomic failure behavior. Report normal/additional counts
  and shortages separately; stats-only, the basic importer and the ten-row sample
  builder remain unchanged. Never keep a million-ID set in memory; stage on disk
  and keep at most the 2,000 supplemental records in the reservoir.
- Keep `data/sample.tsv` at ten distinct real Lichess puzzles. Validate all setup
  and solution moves; the UI suite solves the complete fixture with both input paths.
- Keep 10,000 distinct Lichess puzzles in `data/starter.tsv` for the offline desktop
  default. Generate SQLite from it at build time and validate all moves when changing
  the pack. Keep the generated catalogs out of Git; the default Leaf ZIP still uses
  the separately prepared million-puzzle catalog.
- Puzzle data is CC0. Staunty artwork is **CC BY-NC-SA 4.0**, not CC0 or MIT.
  The bundled move/solution sounds are EdinburghCollective's Lichess **lisp** set,
  also **CC BY-NC-SA 4.0**. Retain the attribution, conversion notice, license text
  and pinned source hashes; do not treat other Lichess sound sets as identically licensed.
- `assets/ui/success.svg` is original artwork inspired by Lichess, not a copied
  upstream glyph. Do not silently import additional assets or their licenses.
- Leaf's root `icon.png` is a 256x256 transparent PNG rasterized from the existing
  white Staunty pawn, referenced by `packaging/leaf/pak.json` and bundled by the
  packager. Preserve its CC BY-NC-SA attribution and offline regeneration workflow.
- Original application code is GPL-3.0-or-later; see `LICENSE` and `LICENSING.md`.
  Preserve separate third-party licenses; do not represent the entire bundle as
  GPL-licensed or free of non-commercial asset restrictions.
- Do not hand-edit vendored upstream code. Dependency updates must deliberately
  update pins, source hashes, and license notices as applicable.
- Keep generated binaries, routine screenshots, debug symbols, imported packs,
  full database downloads, virtual environments, and secrets out of Git. The
  three curated README screenshots in `docs/images/` are the exception.
- Do not overwrite unrelated user work. Commit/push only when requested; never
  create a remote, publish a package, or touch the device without authorization.
