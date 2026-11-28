# Pocket Chess licensing

SPDX-License-Identifier: GPL-3.0-or-later

Pocket Chess's original application code, build scripts, tools, tests,
documentation, and original artwork are licensed under the GNU General Public
License, version 3 or (at your option) any later version. This includes the
original `assets/ui/success.svg` and `assets/ui/promotion.svg` drawings.
Third-party content is excluded from this grant and retains its own licenses.

Pocket Chess is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later version.

Pocket Chess is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A
PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with
Pocket Chess, in [LICENSE](LICENSE). If not, see <https://www.gnu.org/licenses/>.

## Separately licensed content

See [THIRD_PARTY.md](THIRD_PARTY.md) for attribution and license locations, and
`sources.lock.json` for pinned provenance. In particular:

- Staunty pieces, the derived Leaf icon, and lisp move/solution sounds are
  **CC BY-NC-SA 4.0**, not GPL. Their non-commercial and ShareAlike conditions
  remain in force; this code license grants no additional rights to those assets.
- Puzzle data is CC0; the Twemoji flame is CC BY 4.0.
- The checkmate badge (`assets/ui/mate.svg`) and puzzle-outcome badges
  (`assets/ui/puzzle-success.svg`, `assets/ui/puzzle-failure.svg`) adapt the Lichess
  Chessground contributors' glyphs under **GPL-3.0-or-later**. Unlike the original
  board success and promotion drawings, they contain imported third-party artwork. Its unchanged
  corresponding glyph source and license are bundled as
  `assets/ui/chessground-glyph.ts` and `assets/ui/chessground.LICENSE`.
  See `THIRD_PARTY.md` for the pinned upstream revision, adaptation notice,
  and offline regeneration procedure.
- Vendored libraries retain their upstream licenses.
- Stockfish is a separately distributed GPL-3.0-or-later subprocess, accompanied
  by its own license, corresponding source, and build provenance.

The complete bundle must not be described as wholly GPL-licensed or as permitting
unrestricted commercial redistribution.

## Distributing application binaries

Provide the corresponding application source and build/install instructions in
accordance with the GPL, in addition to the separately required Stockfish source.
For GitHub releases, make the exact corresponding application source available
alongside each binary release and keep the release tag/source identity stable.
A license file alone does not satisfy the GPL's source-distribution requirements.
