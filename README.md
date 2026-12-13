# Pocket Chess

Solve chess puzzles offline with the D-pad on your **Miniloong Pocket One** or
**Anbernic RG35XX 2024**. Both handheld downloads include **1,002,000 Lichess
puzzles** and **Stockfish 11**.

<p>
  <a href="docs/images/board.jpg"><img src="docs/images/board.jpg" width="240" alt="Puzzle board with controller hints"></a>
  <a href="docs/images/calendar.jpg"><img src="docs/images/calendar.jpg" width="240" alt="Puzzle activity calendar"></a>
  <a href="docs/images/rating.jpg"><img src="docs/images/rating.jpg" width="240" alt="Puzzle rating screen"></a>
</p>

- **Adaptive difficulty:** Solve puzzles matched to your rating, or filter by rating or theme.
- **Stockfish analysis:** Compare a wrong move with the solution or play on from the resulting position.
- **Puzzle Streak:** See how many puzzles you can solve in a row.
- **Activity:** Track your rating, review missed puzzles, and see how you perform by theme.

## Install on Miniloong Pocket One

1. Download the [Pocket Chess v0.5.0 Leaf PAK](https://github.com/ctbk/miniloong_chess/releases/download/v0.5.0/PocketChess-v0.5.0.mlp1.pak.zip).
2. Extract the ZIP at the root of the SD card so the app is at
   `Apps/mlp1/PocketChess.pak/`. Transfer the files over Wi-Fi with
   CentralScrutinizer, or power off the handheld and copy them directly to the card.
3. In Leaf, open **Apps → Pocket Chess**.

Requires Leaf 0.7.0 or newer. See the [handheld guide](docs/hardware-test.md)
to update, uninstall, or troubleshoot.

## Anbernic RG35XX 2024

1. Download the [Pocket Chess v0.5.0 RG35XX stock ZIP](https://github.com/ctbk/miniloong_chess/releases/download/v0.5.0/PocketChess-v0.5.0-rg35xx-stock.zip).
2. Power off the handheld and extract the ZIP at the root of the SD card.
   Merge the `Roms` folder with the one already on the card.
3. Open **App Center → APPS**, choose the card slot (**02** for TF2), and launch **PocketChess**.

Tested on the RG35XX 2024 (H700) with stock firmware V1.2.4. The **RG35XX Plus**
and custom firmware are unverified. On this port, **Menu** opens Options and
**Select** or **Start** quits. See the [RG35XX guide](docs/rg35xx.md) for updates,
troubleshooting, and build instructions.

## Playing Pocket Chess

In **Options**, choose adaptive or random puzzles, set filters, revisit missed
puzzles, or start **Puzzle Streak**. Open **Activity** for your calendar and puzzle history.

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
