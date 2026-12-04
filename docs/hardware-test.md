# Install and troubleshoot on Miniloong Pocket One

Pocket Chess runs in Leaf on stock LoongOS. The latest app build has been
installed and tested on the handheld with Leaf 0.7.0. The app runs offline once
installed; you do not need to download an engine or puzzles separately.

## Install or update

1. Get the PAK ZIP from the [README](../README.md#install-on-miniloong-pocket-one),
   or [build your own](leaf.md) if you want to test changes.
2. Extract the ZIP at the root of the SD card. You can transfer the files over
   Wi-Fi using CentralScrutinizer, or shut down the handheld, remove the card,
   and copy them from a computer. The finished layout should include
   `Apps/mlp1/PocketChess.pak/pak.json` directly under the card root. Merge with
   the existing `Apps` folder; do not copy the ZIP itself into Apps, add an extra
   `Apps` folder, or put the app in Leaf’s `.system` directory.
3. If you removed the card, eject it safely before reinserting it and booting the
   handheld. In Leaf, open **Apps → Pocket Chess**.

To update, close the app, [back up your progress](storage.md#history-location-updates-and-backups),
and replace the whole `PocketChess.pak` folder, not Leaf’s userdata. To uninstall,
remove only `Apps/mlp1/PocketChess.pak`. The log and progress database are stored
outside that folder and remain on the card.

## If the app is missing or won’t open

- **No Apps entry:** Check the folder layout and make sure Leaf is running. The
  PAK manifest requires Leaf 0.7.0 or newer.
- **Returns to Leaf or shows a black screen:** Look for SDL errors or missing
  libraries in the launch log. The app requires `libsqlite3.so.0` (SQLite 3.24+)
  from the device environment. Do not replace stock firmware libraries to fix a launch error.
- **Buttons are reversed or unresponsive:** The Leaf launcher swaps SDL’s A/B
  mapping for the built-in controller. If you launch manually with a standard
  external controller, `--standard-ab` disables the swap app-wide. When reporting
  an issue, say which physical buttons respond and what each one does.

The launcher writes a fresh `pocket-chess.txt` for each launch in `$LOGS_PATH`,
falling back to `$SHARED_USERDATA_PATH/logs` or `$HOME/.userdata/shared/logs`.
Check it before trying another launch. When [reporting a bug](../CONTRIBUTING.md#report-a-bug),
include the app, Leaf and LoongOS versions and the relevant log lines, with any
personal paths removed.

## Device smoke test

If you’re testing a new PAK, use disposable progress and record which ZIP and
firmware versions you tested. For a quick check after installation:

- Launch from **Apps**. The board should fill the screen height with the sidebar
  on the right. Once the opening move lands, the first D-pad press reveals **e4**.
- Exercise selection (**A**), cancel (**B**), held and diagonal D-pad input,
  restart (**L1**), and next (**R1**). Try **SELECT** to open Options and return to
  the board. See the [full controls](../README.md#controls) for more.
- Solve a puzzle, exit using **M/Menu**, and relaunch. Verify the solve is still
  in Activity. An unfinished puzzle reopens from its beginning, not mid-solution.
- Check suspend/resume and controller reconnect. If you changed the launcher,
  also check that it returns cleanly to Leaf on an SD card mounted `noexec`.

For repeatable checks of gameplay, menus and input, see the
[developer testing guide](testing.md). Desktop and headless ARM tests do not
exercise the device’s display driver or physical controls.
