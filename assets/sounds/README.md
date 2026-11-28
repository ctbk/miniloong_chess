# Sound assets

Runtime assets are signed 16-bit little-endian PCM WAV, 22,050 Hz, mono:
`move.wav` (Move.mp3), `solution.wav` (PuzzleStormGood.mp3), and
`streak-failure.wav` (PuzzleStormEnd.mp3).
They are decoded once offline, then loaded/converted to the SDL device format
once per session on first playback. No runtime MP3 library is needed.

The original sounds are by [EdinburghCollective](https://lichess.org/@/EdinburghCollective),
from Lichess's **lisp** sound set, licensed **CC BY-NC-SA 4.0**. The converted WAVs
retain that license. See [the bundled license](CC-BY-NC-SA-4.0.txt) and
[Lila's COPYING.md](../lichess-COPYING.md), which explicitly lists this set.
Redistribution must retain attribution, identify the conversion, be noncommercial,
and comply with ShareAlike; commercial use requires separate permission.

The user supplied the original MP3 files under `assets/`. Their Git blob hashes
exactly match these files at Lila revision `089ffa1402afbeb5b6370d4e2763e674cab43cae`:

- [public/sound/lisp/Move.mp3](https://github.com/lichess-org/lila/blob/089ffa1402afbeb5b6370d4e2763e674cab43cae/public/sound/lisp/Move.mp3)
- [public/sound/lisp/PuzzleStormGood.mp3](https://github.com/lichess-org/lila/blob/089ffa1402afbeb5b6370d4e2763e674cab43cae/public/sound/lisp/PuzzleStormGood.mp3)
- [public/sound/lisp/PuzzleStormEnd.mp3](https://github.com/lichess-org/lila/blob/089ffa1402afbeb5b6370d4e2763e674cab43cae/public/sound/lisp/PuzzleStormEnd.mp3)

The COPYING.md from that revision is byte-identical to the copy already bundled
under `assets/lichess-COPYING.md`.
The originals are retained for offline regeneration but excluded from CMake
installs and Leaf packages. Both packages include the WAV playback assets,
this attribution/conversion notice and the CC BY-NC-SA 4.0 license text.

Regenerate from the repository root with an existing host ffmpeg installation:

```sh
ffmpeg -i assets/Move.mp3 -map_metadata -1 -ac 1 -ar 22050 -c:a pcm_s16le -fflags +bitexact -flags:a +bitexact assets/sounds/move.wav
ffmpeg -i assets/PuzzleStormGood.mp3 -map_metadata -1 -ac 1 -ar 22050 -c:a pcm_s16le -fflags +bitexact -flags:a +bitexact assets/sounds/solution.wav
ffmpeg -i assets/PuzzleStormEnd.mp3 -map_metadata -1 -ac 1 -ar 22050 -c:a pcm_s16le -fflags +bitexact -flags:a +bitexact assets/sounds/streak-failure.wav
```

Builds and runtime never invoke ffmpeg. Conversion preserves the original
playback speed and levels; it only downmixes, resamples and removes metadata.

SHA-256 provenance for the supplied and converted files:

```text
2b161d54b1cbdb683175b09c29cc65a5575c635e9d946e52ae471dcbf69f727d  assets/Move.mp3
3ddd5aee9dd094c175e6dbcf47b408f8f4600d61ef0e01411790e91038dcc5d1  assets/PuzzleStormGood.mp3
d8ac17835a1b2541454fd75db4c4ea6774db8a3c6f11b541db9f5b81ab714f2a  assets/PuzzleStormEnd.mp3
7738e87e87ec42c6e93c2b521f6aa986f31681a84da55ff8a60d3317d71b3539  assets/sounds/move.wav
85b3fbb8ec1dacf01b33c04ea26ef145bd660c65f84d4c083f5c94c997a0c8ea  assets/sounds/solution.wav
36909187f5ef1dbcaea47bb79cc7f23e6502ca8a36441e7ab6a0975d4798f34a  assets/sounds/streak-failure.wav
```
