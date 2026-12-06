# Anbernic RG35XX stock firmware

Pocket Chess has been tested on the **RG35XX 2024 (Allwinner H700)** with stock
firmware **V1.2.4 (20260522)**, launched from App Center on TF2. Gameplay input
and the physical volume keys work on that setup. Other H700 models, including
the RG35XX Plus, and custom firmware such as muOS and KNULLI are unverified.
The original non-H700 RG35XX is not a target.

## Install or update

Use an RG35XX stock ZIP built as described below, not the Miniloong Leaf PAK.

1. Power off the handheld and extract the ZIP at the root of a writable,
   stock-readable card. Merge `Roms` and replace Pocket Chess files if upgrading.
   The entry point is `Roms/APPS/PocketChess.sh`.
2. Eject the card safely. On the handheld, select **App Center → APPS**, choose
   the card slot (**02** for TF2), and open **PocketChess**.
3. Use **Menu** to open or close Options and **Select** or **Start** to quit.
   Other gameplay buttons follow the [controller controls](../README.md#controls).
   Volume +/− adjusts the shared stock speaker level; it does not enable move
   sounds if they are off in **Options → Sounds**.

Progress lives separately at `PocketChess-Test/progress.sqlite3` at the card
root. Replacing the app or catalog does not overwrite that file. To uninstall,
remove `Roms/APPS/PocketChess.sh`, `Roms/APPS/pocket-chess/`, and
`Roms/APPS/Imgs/PocketChess.png`. Keep or remove `PocketChess-Test/` separately.
If the app fails to start or the engine fails, copy
`PocketChess-Test/pocket-chess.log` before relaunching; each launch replaces it.

## Build and package

Use a Linux AArch64 environment targeting Cortex-A53, with CMake, GCC, SDL2,
SQLite and Python (see [development requirements](development.md#work-locally-first)).
The tested build used Ubuntu 22.04 AArch64; the VM is not stock firmware
emulation. For a cross-build instead, supply a CMake toolchain file and an
SDK/sysroot compatible with the target firmware. Do not reuse the Leaf
Cortex-A55 SDK or engine.

Prepare a [complete target-compatible Stockfish 11 export](dev-engine.md#native-engine-setup)
with its source, license and provenance. Set `POCKET_ENGINE_DIR` to that directory
and `POCKET_ENGINE_BINARY` to the executable filename in the export:

```sh
cmake -S . -B build/rg35xx-stock -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS=-mcpu=cortex-a53 -DPOCKET_HANDHELD=ON -DPOCKET_FULL_TESTS=OFF \
  -DPOCKET_ENGINE_DIR="$POCKET_ENGINE_DIR" -DPOCKET_ENGINE_BINARY="$POCKET_ENGINE_BINARY"
cmake --build build/rg35xx-stock --target pocket-chess --parallel 4
```

Compare `file` and `readelf -h -l -d -V` for the app and engine against the
loader and libraries of the target firmware. The
[Anbernic V1.2.4 image](https://win.anbernic.com/download/318.html) is an ABI
reference; never bundle firmware or replace stock libraries. Stock on the
verified device used SDL 2.0.12, Mali video with the GLES2 renderer, and ALSA.

Build the host `render-assets` target (for example,
`cmake --build build/native --target render-assets` after configuring the native
build). Then assemble the ZIP on the host:

```sh
python3 tools/package_rg35xx.py build/rg35xx-stock \
  "dist/PocketChess-v$(tr -d '\r\n' < VERSION)-rg35xx-stock.zip" \
  --source-archive /path/to/corresponding-app-source.tar.gz
```

The archive supplied with `--source-archive` must contain the exact app sources
and build instructions. The packager bundles that archive and all engine
provenance. Runtime artwork is pre-rendered for both supported drawables, with
no loose SVGs in the package. It uses `sample.sqlite3` from the build directory
by default; pass `--catalog PATH` for a larger validated SQLite catalog or
`--rasterizer PATH` if the host tool is not at `build/native/render-assets`.

## Stock integration

- The launcher stages the two executables in `/tmp` so it works on cards mounted
  `noexec`. Assets and the catalog stay on the card. The app owns staging cleanup
  and the launcher preserves the existing progress location.
- The [stock-only controller mapping](../packaging/rg35xx/gamecontrollerdb.txt)
  covers the `ANBERNIC-keys` GUID exposed by the tested firmware. The launcher
  selects the matching Menu/Options layout; Leaf keeps its own layout.
- The stock launcher opts into software gain backed by the firmware's
  `openbor_volume` setting under `/sys/class/power_supply/axp2202-battery/`,
  like stock PPSSPP and RetroArch. It shares the 0–10 speaker level, honors
  mute and does not change ALSA controls or Leaf settings.
- The 640×480 drawable uses native-size 60px board pieces and 21px History
  preview pieces without changing the app's logical board, text or palette.
  Stock performance and Stockfish play-on on the handheld have not been
  separately verified; the ARM64 VM checks do not substitute for those tests.
