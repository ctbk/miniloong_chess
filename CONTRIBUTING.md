# Contributing to Pocket Chess

## Report a bug

Open a [GitHub issue](https://github.com/ctbk/miniloong_chess/issues) with the
app version or commit, your OS (and Leaf and LoongOS versions on handheld),
steps to reproduce, and what you expected to happen. On a handheld, identify
the physical buttons you used. For a puzzle-specific issue, include the public
Lichess puzzle ID if available.

Copy only relevant log lines after removing personal paths or other private
information. Do not attach your progress database, backups, or full logs.
If possible, reproduce with the bundled sample catalog and `--progress :memory:`.

## Send a change

See the [development guide](docs/development.md) for setup and run
`make check` before opening a pull request. Include regression coverage when
changing behavior and say what you tested. Desktop tests do not verify physical
controller mappings or firmware behavior.

Keep generated catalogs, builds, ZIPs, and local settings out of commits.
Review [LICENSING.md](LICENSING.md) and [THIRD_PARTY.md](THIRD_PARTY.md)
before proposing new assets or dependencies.
