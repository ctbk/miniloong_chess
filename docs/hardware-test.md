# First Miniloong hardware test

This package targets **Miniloong Pocket 1 running Leaf on stock LoongOS**.
It is an experimental hardware-test build, not a firmware update. Physical
controls, installed-library compatibility, and display behavior need testing.
The user reported that the original v0.1.0 package works on native hardware;
v0.1.1 adds an A/B correction, direction repeat, and diagonal cursor movement.
v0.1.2 additionally wraps the cursor at all board edges, Pac-Man style.
v0.1.3 validates destination legality before attempting a move or opening promotion.
v0.2.0 moves puzzle storage to SQLite and saves seen/attempt/solve history separately.
v0.3.0 fixes failed-Next history and bad-row recovery, adds Y/show-solution, and
waits instead of continuously redrawing when the screen is idle.
v0.3.1 keeps play running when statistics writes fail and adds fast controller/history
regressions.
v0.4.0 adds Glicko-2 player ratings, adaptive puzzle difficulty, signed rating
changes, and durable active-puzzle selection. Only a clean solve, legal mistake,
solution reveal, or Next on an unsolved puzzle counts as an attempt; clean partial
solutions remain unattempted on restart or exit.

Those version notes describe historical packages. Current source also includes
persisted difficulty and Auto Adjust/Random selection, daily streaks, promotion
previews, and the activity calendar. Use the exact artifact identified by the
[release checkpoint](leaf.md#release-checkpoint), not an old ZIP with a matching
version string. Current hardware acceptance remains pending; headless ARM tests
do not certify the device's drivers or physical controls.

## Install from a Mac

1. Check that the handheld runs Leaf **0.7.0 or newer**. This is the manifest's
   minimum version, not a guarantee that every newer release is compatible.
2. Shut down the handheld completely, remove its SD card, and connect it to the Mac.
3. Extract the verified release/test ZIP into a temporary folder on the Mac.
   Match its SHA-256 to the release record before installation.
4. Copy the extracted `Apps/mlp1/PocketChess.pak` folder to the SD card, preserving
   that path. The result must be:

   ```text
   <SD card>/Apps/mlp1/PocketChess.pak/pak.json
   <SD card>/Apps/mlp1/PocketChess.pak/launch.sh
   <SD card>/Apps/mlp1/PocketChess.pak/pocket-chess
   <SD card>/Apps/mlp1/PocketChess.pak/data/puzzles.sqlite3
   ```

   Merge the `Apps` directories; do not replace the card's existing Apps folder.
   If PocketChess already exists, back up that specific folder before updating it.
   Do not put the ZIP itself in Apps, nest an extra `Apps` directory, or modify
   Leaf's `.system` directory.
5. Eject the SD card safely, put it back in the powered-off handheld, and boot.
6. Open **Apps → Pocket Chess**. No network, Python, engine, or extra puzzle
   download is needed. The v0.4.0 ZIP bundles 10,000 puzzles
   (see [packaging instructions](leaf.md#package-and-install)).

## Quick acceptance test

- The board should fill the screen height, with a sidebar on the right.
- Wait about half a second for the opponent's opening move to finish.
- Press any D-pad direction once: the yellow cursor should appear on **e4**.
  Subsequent presses should move it one square each. Hold a direction: after
  350ms it should repeat every 100ms. Release to stop. Press two perpendicular
  directions together for diagonal movement; check this while tapping and holding.
- At the left/right edge, move outward: the cursor should appear at the opposite
  edge on the same row. Top/bottom does the same on the same file. Check diagonal
  corner wrapping too; holding a direction should keep circling the board.
- **A** selects a piece, then its destination; **B** cancels selection.
- **R1** fails the current puzzle if unsolved, then advances; **L1** restarts.
- **X** cycles difficulty for the next adaptive draw: harder 20%, hard 50%,
  normal 70% (initial default), easy 85%, easier 90%. Reopening must retain the
  selected mode. Check the label at the bottom
  of the right sidebar, aligned with the other text. Holding X must not keep cycling;
  release and press again. ZL must not change difficulty. Physical mappings still
  require verification on the device.
- **SELECT** opens Options. Check the practice mode, calendar, **X** activity-view toggle, and
  Auto Adjust/Random selection. Random hides difficulty and disables its X shortcut; switching
  back restores the saved difficulty. B goes back; SELECT returns to the board.
  Opening Options must pause animations without failing or replacing the puzzle.
- **Y** opens the Hint/Solution chooser, initially on Cancel. Check Left/Right
  selection, B cancellation and A confirmation. A confirmed Hint highlights only
  the next piece; a confirmed Solution starts a board demonstration. The first move
  animates automatically; A or D-pad Right advances exactly one more move, including
  opponent replies. Left rewinds to the original puzzle position, replays the
  opponent's setup move, and waits for A/Right again. Up/Down do nothing. Rewind
  must not add attempts or rating updates. The visit remains failed after completion; L1 exits
  the demonstration and starts a new unassisted visit. Verify the printed Y
  mapping on the device; desktop H/Y is available for local development only.
- Try an illegal move (for example, a bishop moving straight): the sidebar should
  say "Illegal move", with no piece animation, and the piece should stay selected.
  You can choose another destination without selecting the piece again.
- Try a legal but incorrect puzzle move: the piece should travel out and back
  with red squares.
- Solve a puzzle without mistakes or assistance: a green check badge should appear
  on the final destination. Completion after a mistake must remain failed.
- Press A after completion: it should advance to the next puzzle.
- Below Day streak, check that the player line says "Rating calibration" during calibration, without
  a numeric rating or adjustment. After calibration ends, label it "Rating" and show
  the numeric rating, plus a signed delta after a first-ever completed/failed attempt.
  Previously attempted puzzles must not change rating again. Next/Restart clears
  the delta. Restart or exit on a clean partial solution must not change attempts
  or rating; Next must record failure.
- Below the player rating, check that "Puzzle Rating ???" hides the puzzle's
  difficulty until the final solution move lands. Completing the sequence after
  a mistake also reveals it, but watching the demonstration does not. Next and
  Restart must hide it again. Day streak stays above both rating lines.
- **Start** and **Select** both open Options/return to the board; hints show only
  SELECT. **M/Menu** (SDL Guide) exits back to Leaf, without an on-screen exit hint.
  Verify the physical mapping on the device.
- Reopen after solving/skipping a puzzle and confirm `progress.sqlite3` is retained
  in Leaf's userdata, outside the pak (locations below). Seen history should include
  a viewed-only puzzle with zero attempts, but a skipped puzzle must be failed.
  Reopening must show the previously shown
  unattempted puzzle, including after a forced close; it starts from the
  beginning rather than resuming mid-puzzle positions. Back up history before testing.
- With `--unseen`, try a wrong move on the last matching puzzle, fail to advance,
  then complete it: history should keep one failed attempt and zero successes.
  Invalid catalog rows should be skipped with a sidebar warning, not close the app.
- Check that the static board remains responsive after idling; animations and held
  directions should still be smooth. Desktop idle tests are not a battery benchmark.

The Leaf launcher now swaps SDL's A/B names to match the built-in pad's printed
labels, based on the first hardware test. Verify printed A selects and printed B
cancels in this update. For external controllers using standard SDL labels,
launch with `--standard-ab` to override this swap (it applies to all controllers
in the app, not just the built-in pad). If input does not work, do not assume the
device has frozen or guess raw button mappings.
Report which buttons respond. Seen/attempt/solve history is saved. Options includes
activity history and Puzzles theme filtering; mid-puzzle resume is not implemented.

## If it does not launch or controls fail

Record the Leaf version, stock firmware version, and exactly what happened:
no Apps entry, immediate return to Leaf, black screen, wrong orientation, or
unresponsive controls. Include a photo if helpful.

The launcher appends diagnostics to `$LOGS_PATH/pocket-chess.txt`. When Leaf
does not supply that variable, it uses `$SHARED_USERDATA_PATH/logs/pocket-chess.txt`,
or `$HOME/.userdata/shared/logs/pocket-chess.txt` as the final fallback. Use
Leaf's file manager or inspect the card on the Mac; the exact mounted path is
firmware-dependent. Send the log, especially any missing-library or SDL errors.
Do not replace firmware libraries to work around a launch failure.
In v0.2.0, include any `libsqlite3.so.0` or SQLite-version error in that log. SQLite
3.24+ must be available in the installed firmware/Leaf environment; it has been
tested in the SDK runtime, not yet on the device.

For a noexec SD mount, the launcher automatically stages only the executable
under `/tmp`, then cleans it up on normal exit; assets stay on the card.

To uninstall, power off and remove only `Apps/mlp1/PocketChess.pak` from the card.
The launcher retains its log and history outside the pak. History is at
`$USERDATA_PATH/PocketChess/progress.sqlite3`, falling back to
`$SHARED_USERDATA_PATH/PocketChess/progress.sqlite3`, then
`$HOME/.userdata/shared/PocketChess/progress.sqlite3`. Back it up after a clean
exit before deleting userdata. Updating/replacing the pak must not remove it.
See [storage](storage.md) for read-only catalogs, SD-card settings, CLI filters,
and safe backup procedures.

See [Leaf deployment](leaf.md) for rebuild commands and SDK details.
