# Pocket Chess

Offline, D-pad-first chess puzzles for the **Miniloong Pocket 1**.

## Screenshots

<p>
  <a href="docs/images/board.jpg"><img src="docs/images/board.jpg" width="240" alt="Puzzle board with controller hints"></a>
  <a href="docs/images/calendar.jpg"><img src="docs/images/calendar.jpg" width="240" alt="Puzzle activity calendar"></a>
  <a href="docs/images/rating.jpg"><img src="docs/images/rating.jpg" width="240" alt="Puzzle rating screen"></a>
</p>

Chess pieces: Staunty by sadsnake1, distributed by Lichess under
[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/).
See [third-party credits](THIRD_PARTY.md).

## Build and run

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
`build/engine-export/`.

Native builds turn the bundled 10,000-puzzle Lichess starter set into a SQLite
catalog offline. The separate ten-puzzle fixture is used to keep the tests fast.
`make test` aliases the fast `make check` tier.

```sh
make dev                           # starter pack and Stockfish
make dev ARGS='--handheld'          # controller-only hints
make sanitize                                     # fast ASan/UBSan unit checks
```

Native launches and `make dev` use the starter catalog by default. Use
`--pack FILE` (or `make dev DEV_CATALOG=FILE`) to open a different catalog, in case you've prepared it. The default Leaf ZIP will
requires a million-puzzle catalog. See
[catalog import and upgrades](docs/storage.md#buildimport-and-validate-on-the-development-computer).
Large database downloads require an explicit `--download`; builds/tests never
download them. `--assets DIR` and `--progress FILE` also override paths.

Use `make backup-progress` to snapshot your current progress and
`make restore-progress` to restore it (**close the app before restoring**).
The backup defaults to `progress.backup.sqlite3` beside your normal progress file;
see [backup paths and overrides](docs/storage.md#history-location-updates-and-backups).


## Handheld installation

Follow the
[build/package guide](docs/leaf.md) and [SD-card installation checklist](docs/hardware-test.md).
Extract the verified ZIP at the SD-card root so the app is at
`Apps/mlp1/PocketChess.pak/`. 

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
- The [included Stockfish 11](docs/dev-engine.md) is used to show the player why their move was worse than the one expected in the solution.


## License

Original application code is licensed under **GPL-3.0-or-later**; see
[LICENSE](LICENSE) and [licensing scope](LICENSING.md).
Puzzle data is **CC0**. Staunty artwork and lisp sounds remain
**non-commercial CC BY-NC-SA 4.0**. Read
[THIRD_PARTY.md](THIRD_PARTY.md) before redistribution.

## Feedback and contributions

Report bugs in [GitHub Issues](https://github.com/ctbk/miniloong_chess/issues).
See [Contributing](CONTRIBUTING.md) if you feel like it.

## Detailed guides

- [Development](docs/development.md): architecture and build workflow.
- [Testing](docs/testing.md): fast checks, opt-in full suites, replays and screenshots.
- [Storage](docs/storage.md): schemas, rating/selection/history, puzzle import pipeline and backups.
- [Leaf deployment](docs/leaf.md): packaging, exact-artifact release checkpoints and historical results.
- [Hardware](docs/hardware.md): device research and ABI assumptions.
