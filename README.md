# Pocket Chess

Offline, D-pad-first chess puzzles for the **Miniloong Pocket One** and **Anbernic RG35XX Plus/2024**.

## Install on Miniloong Pocket One

1. Download the [Pocket Chess v0.4.0 PAK ZIP](https://github.com/ctbk/miniloong_chess/releases/download/v0.4.0/PocketChess-v0.4.0.mlp1.pak.zip).
2. Extract the ZIP at the root of the SD card so the app is at
   `Apps/mlp1/PocketChess.pak/`. Transfer the files over Wi-Fi with
   CentralScrutinizer, or power off the handheld and copy them directly to the card.
3. Once installed, open **Apps → Pocket Chess**.

Tested on the Miniloong Pocket One with Leaf 0.7.0. See the
[handheld guide](docs/hardware-test.md) to update, uninstall, or troubleshoot.

## Anbernic RG35XX 2024

See the [RG35XX stock firmware guide](docs/rg35xx.md) to build and install a
separate ZIP for the H700 RG35XX 2024 (tested on stock V1.2.4). On that build,
**Menu** opens Options and **Select** or **Start** quits.

## Screenshots

<p>
  <a href="docs/images/board.jpg"><img src="docs/images/board.jpg" width="240" alt="Puzzle board with controller hints"></a>
  <a href="docs/images/calendar.jpg"><img src="docs/images/calendar.jpg" width="240" alt="Puzzle activity calendar"></a>
  <a href="docs/images/rating.jpg"><img src="docs/images/rating.jpg" width="240" alt="Puzzle rating screen"></a>
</p>

## Playing Pocket Chess

Use **Options** to switch between adaptive and random puzzle selection, filter by
rating or theme, revisit puzzles you’ve failed, or try **Puzzle Streak**.
**Activity** shows your calendar, rating, performance by theme, and puzzle history.

A legal wrong move or a confirmed hint or solution reveal counts as a failed
attempt. An illegal destination does not. If you quit with a clean, unfinished
puzzle, it opens again from the beginning the next time you play.

See the [controls](#controls) and [progress backup guide](docs/storage.md#history-location-updates-and-backups).

## Build and run on a computer

**Apple Silicon macOS:** If needed, install Apple’s Command Line Tools with
`xcode-select --install` and set up [Homebrew](https://brew.sh/). Then run:

```sh
brew install cmake sdl2-compat python3
```

**Debian or Ubuntu (x86-64):**

```sh
sudo apt install build-essential cmake git libsdl2-dev libsqlite3-dev python3
```

For other setups, see the [build requirements](docs/development.md#work-locally-first).
Then, from the project root:

```sh
make stockfish                 # one-time setup; uses Git and the network
make                           # build offline after setup
./build/release/pocket-chess
```

`make stockfish` fetches and builds Stockfish 11 and puts
the executable, GPL notice, corresponding source, and build information in
`.local/engine-export/`.

Native builds turn the bundled 10,000-puzzle Lichess starter set into a SQLite
catalog offline. The separate ten-puzzle fixture is used to keep the tests fast.
`make test` aliases the fast `make check` tier.

```sh
make dev                           # starter pack and Stockfish
make dev ARGS='--handheld'          # controller-only hints
make sanitize                      # fast sanitizer checks
```

Use `--pack FILE` (or `make dev DEV_CATALOG=FILE`) to open a different catalog.
See [how to import a catalog](docs/storage.md#buildimport-and-validate-on-the-development-computer)
or [build a Leaf PAK](docs/leaf.md#package-and-install). Builds and tests do not
download puzzle data. Use `--progress :memory:` to try changes without touching
saved progress.

Use `make backup-progress` to snapshot your current progress and
`make restore-progress` to restore it (**close the app before restoring**).
The backup defaults to `progress.backup.sqlite3` beside your normal progress file;
see [backup paths and overrides](docs/storage.md#history-location-updates-and-backups).


## Controls

| Action | Controller | Keyboard |
| --- | --- | --- |
| Reveal e4 / move cursor | D-pad | Arrows |
| Select piece / destination | A | Enter / Space |
| Cancel selection / back | B | Backspace |
| Hint / solution | Y | H / Y |
| Next demonstration move | A / Right | Enter / Right |
| Rewind demonstration | Left | Left |
| Next puzzle / next after completion | Right shoulder / A | N / Enter |
| Restart puzzle | Left shoulder | R |
| Cycle next-puzzle difficulty (Auto Adjust only) | X | D |
| Open Options / return directly to board | SELECT / Start | Tab |
| Toggle calendar All activity / Solved only | X | X |
| Previous / next Activity tab | L / R shoulders | Page Up / Page Down |
| Exit (not shown in navigation hints) | M (Guide/Menu) | Escape |

- First directional input reveals **e4**, without moving or selecting it.
  Later inputs move and wrap at the board edges. Held directions repeat;
  perpendicular directions combine diagonally.
- Promotion: Left/Right chooses queen, rook, bishop, or knight; A/Enter confirms;
  B/Backspace cancels.
- At the beginning of a solution, B/Backspace with no selected piece replays the
  opponent's setup move without restarting the attempt.
- Under **Options → On a wrong move**, use [Stockfish 11](docs/dev-engine.md#on-a-wrong-move)
  to compare your move with the solution or to play on from the resulting position.

## License

Original application code is licensed under **GPL-3.0-or-later**; see
[LICENSE](LICENSE) and [licensing scope](LICENSING.md).
Puzzle data is **CC0**. Staunty artwork and lisp sounds remain
**non-commercial CC BY-NC-SA 4.0**. Read
[THIRD_PARTY.md](THIRD_PARTY.md) before redistribution.

## Feedback and contributions

Report bugs in [GitHub Issues](https://github.com/ctbk/miniloong_chess/issues).
See [Contributing](CONTRIBUTING.md) for bug reports and pull requests.

## Detailed guides

- [Handheld setup](docs/hardware-test.md): install, update, uninstall, and troubleshoot.
- [Progress and catalogs](docs/storage.md): back up saves and import puzzles.
- [Development](docs/development.md) and [behavior reference](docs/behavior.md): architecture and gameplay details.
- [Testing](docs/testing.md): fast checks, full suites, replays, and screenshots.
- [Leaf packaging](docs/leaf.md) and [hardware notes](docs/hardware.md): build a PAK or port to another firmware.
