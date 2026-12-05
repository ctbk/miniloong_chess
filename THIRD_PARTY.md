# Third-party content

Pinned upstream dependency URLs and SHA-256 digests are recorded in
`sources.lock.json`. Puzzle data provenance is documented below.

| Content | Author / source | License |
| --- | --- | --- |
| Puzzle samples and imported packs | [Lichess open database](https://database.lichess.org/#puzzles) | [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) |
| Staunty pieces | sadsnake1, distributed by Lichess | [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/) |
| Move, puzzle-solution and Puzzle Streak failure sounds | EdinburghCollective, Lichess lisp sound set | CC BY-NC-SA 4.0; `assets/sounds/CC-BY-NC-SA-4.0.txt` |
| Checkmate and puzzle-outcome badges | Lichess Chessground contributors, v10.5.0 | GPL-3.0-or-later; `assets/ui/chessground.LICENSE` |
| Fire emoji | Twitter, Inc. and other Twemoji contributors | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); `assets/ui/twemoji.LICENSE` |
| Chess library | Disservin and contributors | MIT; `vendor/chess.LICENSE` |
| QR Code generator (C++) | Project Nayuki, v1.8.0 | MIT; `vendor/qrcodegen.LICENSE` |
| NanoSVG | Mikko Mononen and contributors | zlib; `vendor/nanosvg.LICENSE` |
| stb_easy_font and stb_truetype | Sean Barrett and contributors | MIT or public domain; `vendor/stb.LICENSE` |
| Noto Sans Condensed (Regular) | The Noto Project Authors | SIL Open Font License 1.1; `assets/fonts/OFL.txt` |
| SDL2 (external dependency) | SDL contributors | zlib |
| SQLite (external dependency) | SQLite authors | [Public domain](https://www.sqlite.org/copyright.html) |
| Stockfish 11 (bundled subprocess) | Stockfish contributors, upstream `sf_11`, commit `c3483fa9a7d7c0ffa9fcc32b467ca844cfb63790` | GPL-3.0-or-later; every bundle includes `engines/COPYING.txt` and corresponding source |

Puzzle details generate Lichess-link QR codes entirely offline using the unchanged
C++ implementation of [Nayuki's QR Code generator](https://www.nayuki.io/page/qr-code-generator-library),
v1.8.0 (commit `720f62bddb7226106071d4728c292cb1df519ceb`). The vendored source
files retain their full MIT notices; `vendor/qrcodegen.LICENSE` reproduces that
notice for redistribution. Its license is included by the existing vendor-license
packaging rule. No external QR service or runtime network access is used.

The UI font experiment bundles the unchanged static Noto Sans Condensed
Regular TTF from `notofonts/noto-fonts`, revision
`ffebf8c1ee449e544955a7e813c54f9b73848eac`. Its copyright notice and OFL 1.1
license are included in `assets/fonts/OFL.txt`. The runtime uses stb_truetype to
rasterize an ASCII glyph atlas at the drawable resolution; no system fonts or
SDL_ttf dependency are required. The sidebar, Options screens, subscreens and
confirmation dialogs all use this font, with separate cached body, row and title sizes.

The original SVGs are bundled unchanged. Leaf and RG35XX packaging also include RGBA
rasterizations generated with NanoSVG for direct texture loading; desktop runs
without these generated assets rasterize the originals at runtime. Rasterized
Staunty artwork retains the same CC BY-NC-SA 4.0 attribution and license.
The 640×480 drawable uses 60×60 rasters on the main board and separate 21×21
rasters for the History puzzle preview, instead of the default 90×90 and 32×32.
All sizes use the same unchanged Staunty SVGs.
The supplied `Move.mp3`, `PuzzleStormGood.mp3` and `PuzzleStormEnd.mp3` sources are pinned to Lila's
`public/sound/lisp/` files at revision `089ffa1402afbeb5b6370d4e2763e674cab43cae`.
The bundled sound derivatives are downmixed to mono, resampled to 22,050 Hz and
decoded to signed 16-bit PCM WAV, with metadata removed; they retain CC BY-NC-SA 4.0.
Attribution, the conversion notice and license accompany every package. The
NonCommercial and ShareAlike conditions apply; commercial use needs separate
permission. See `assets/sounds/README.md` for source links, hashes and regeneration.
Stockfish is not linked into the app; every application build bundles it as a
subprocess. The native export is prepared with `make stockfish`, or supplied
explicitly with `POCKET_ENGINE_DIR` (required when building for Leaf). Builds
carry its `corresponding-source.tar.gz`, build instructions (`README.md`),
upstream commit/compiler provenance (`build-info.json`) and bundle SHA-256 hashes.
Original application code is separately licensed under GPL-3.0-or-later; see
`LICENSE` and `LICENSING.md` for the license and its scope.
`assets/ui/fire.svg` is the unchanged U+1F525 artwork from
[Twemoji v14.0.2](https://github.com/twitter/twemoji/blob/v14.0.2/assets/svg/1f525.svg),
copyright Twitter, Inc. and other contributors. It is displayed at a smaller size
after positive streak counts; the CC BY 4.0 license and this attribution accompany packages.
`packaging/leaf/icon.png` is a centered, scaled rasterization of `assets/staunty/wP.svg`
by sadsnake1, under the same CC BY-NC-SA 4.0 license. The RG35XX package reuses
it as its App Center icon. It has no imported artwork or added background.
Regenerate with the host-only `render-leaf-icon` CMake target and
`tools/generate_leaf_icon.py`; see `docs/leaf.md`.
SQLite is linked from the host system or pinned Leaf SDK, not vendored or bundled
as a replacement firmware library. Generated catalog files contain the same CC0
Lichess data; the database format does not change the artwork or application licenses.
Staunty attribution must accompany redistributed packages; derivative artwork is
subject to ShareAlike, and commercial use needs separate permission. This is not
the same set as “Staunton”. See `assets/lichess-COPYING.md` for upstream credits.

`assets/ui/success.svg` is an original drawing inspired by Lichess's puzzle
feedback: a white tick on a `#22ac38` green circular badge with a soft shadow.
Reference: [Chessground glyphs](https://github.com/lichess-org/chessground/blob/master/src/glyph.ts)
and Lila's `ui/puzzle/src/autoShape.ts`. That original SVG contains no upstream glyph path or font.
`assets/ui/mate.svg` uses the exact white hash path and `#df5353` circle from
Chessground v10.5.0 (`b4f605018e1043640c917e82a74b214cb58e4a05`), the version
used by Lila `089ffa1402afbeb5b6370d4e2763e674cab43cae` in
`ui/lib/src/game/endgame.ts` and `glyphs.ts`. Copyright Lichess Chessground
contributors, GPL-3.0-or-later. The unchanged corresponding glyph source and
license are bundled as `assets/ui/chessground-glyph.ts` and `chessground.LICENSE`.
Our adaptation insets/scales the badge to match the solved badge and replaces
upstream's unsupported SVG drop-shadow filter with layered circles for NanoSVG.
Regenerate offline with `python3 tools/generate_mate_badge.py`.

`assets/ui/puzzle-success.svg` and `assets/ui/puzzle-failure.svg` use the exact
white tick/cross paths and green `#22ac38` / red `#df5353` circles from the same
pinned Chessground v10.5.0 source and GPL-3.0-or-later license above. They are
used in History and Puzzle detail, not as a replacement for the original board
success badge. The adaptation removes board-specific stacking/placement and the
unsupported SVG shadow filter, retaining the upstream circle and white path in
a 100x100 view box. Regenerate offline with
`python3 tools/generate_outcome_badges.py`; the unchanged source and license
remain bundled as `chessground-glyph.ts` and `chessground.LICENSE`.

`assets/ui/check.svg` is an original SVG recreation of Lichess's red king-in-check
halo, not an imported image or bundled Lila code. Its visual reference is
Lila `089ffa1402afbeb5b6370d4e2763e674cab43cae`,
`ui/lib/css/theme/board/_chessground.scss`, `square.check` (Lila's source is
AGPL-3.0-or-later). The SVG expresses the centered, farthest-corner gradient
with red stops at 0%, 25%, 89% and 100%, fading to transparent at 89%.
The transparent stops retain `#e70000` rather than upstream's darker reds:
NanoSVG interpolates RGB independently of alpha, so this compatibility adjustment
matches CSS's premultiplied-alpha fade without darkening the visible red.
The halo uses 75% of the reference opacity for a subtler board overlay.
Like our other original artwork it is GPL-3.0-or-later.

`assets/ui/promotion.svg` is an original companion drawing: a white question mark
on a blue circular badge, using the same shadow and dimensions as `success.svg`.

The ten bundled sample rows comprise the complete examples 00sHx, 00sJ9, and
00sO1 from the public database documentation, plus 00008, 0000D, 0000H, 0008Q,
0009B, 000Pw, and 001w5 from `https://database.lichess.org/lichess_db_puzzle.csv.zst`
(retrieved 2026-10-21 using a bounded prefix download). They include both playing
colors, mate-in-one, longer tactics, rook endgames, forks, and promotion.
The 10,000-puzzle desktop starter set (`data/starter.tsv`, CC0) preserves the
rows and catalog order of the project's existing 10K export from the Lichess
public puzzle database, prepared with
[`tools/puzzle_pipeline.py`](tools/puzzle_pipeline.py). The TSV contains
ID, FEN, moves, rating, and themes. Its SHA-256 is
`4a53029ade7d156bfa48275beab19f17f87c3cd40545ff9dd455dddd0a84b988`.

Imports retain Lichess IDs, allowing puzzle attribution
and source links via `https://lichess.org/training/<PuzzleId>`.

Original application code and original artwork are GPL-3.0-or-later, as described
in `LICENSING.md`. This does not relicense any third-party content listed above;
the artwork and sound redistribution obligations remain unchanged.
