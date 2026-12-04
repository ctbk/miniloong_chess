# Building and packaging for Leaf

To install a downloaded PAK, start with the [handheld guide](hardware-test.md).
This page is for developers building an aarch64 Linux package for Leaf on stock
LoongOS. Leaf uses the stock drivers and services; the app uses SDL2 rather than
Leaf’s Catastrophe UI toolkit.

Upstream references: [Leaf introduction](https://leaf.game/guide/introduction/),
[app packaging](https://leaf.game/develop/building-an-app/),
[SD layout](https://github.com/Utility-Muffin-Research-Kitchen/Leaf#sd-layout), and
[MLP1 toolchain](https://github.com/Utility-Muffin-Research-Kitchen/mlp1-toolchain).

## Cross-build

Use the [packaged ARM test procedure](testing.md#test-the-packaged-arm-executable)
to build and test a separate ZIP. That procedure uses a pinned SDK image for
reproducibility. You’ll also need an [aarch64 Stockfish export](dev-engine.md#leaf-package).

On macOS, you can set up a Docker runtime with Homebrew and Colima:

```sh
brew install docker colima cmake
colima start --cpu 4 --memory 4 --disk 30 --vm-type vz --mount-type virtiofs
```

The disk limit is a maximum, not an immediate allocation. Allow roughly 10–20 GB
for the VM, SDK, caches, and build tools. When finished, you can run `colima stop`
to free CPU and RAM. Its disk and downloaded images remain available for rebuilding.

Leaf publishes a public, multi-architecture Docker SDK image:
`ghcr.io/utility-muffin-research-kitchen/mlp1-toolchain:latest`.
Its documented baseline is aarch64/Cortex-A55, GCC 12.3, glibc 2.38, and SDL2.
Use a local image ID so subsequent commands keep using the image you selected.
Set `engine_export` to the absolute path of your ARM engine export:

```sh
docker pull ghcr.io/utility-muffin-research-kitchen/mlp1-toolchain:latest
toolchain_image="$(docker image inspect --format '{{.Id}}' ghcr.io/utility-muffin-research-kitchen/mlp1-toolchain:latest)"
engine_export='/absolute/path/to/arm-engine-export'
docker run --rm -v "$PWD:/work" -v "$engine_export:/stockfish-export:ro" -w /work "$toolchain_image" sh -c \
  'cmake -S . -B build/leaf -DPOCKET_ENGINE_DIR=/stockfish-export -DCMAKE_TOOLCHAIN_FILE="$CMAKE_TOOLCHAIN_FILE" -DPython3_EXECUTABLE=/usr/bin/python3 -DPOCKET_HANDHELD=ON -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release && cmake --build build/leaf --parallel'
```

## Package and install

To install the finished ZIP, follow the [handheld guide](hardware-test.md).
For the current catalog and progress formats, see the [storage guide](storage.md#schemas).
The example below assumes a native debug build (`make debug` after
[engine setup](dev-engine.md#native-engine-setup)) and [uv](https://docs.astral.sh/uv/).

```sh
# Prepare the default enriched 1M catalog.
# Use --download first if you have not already cached the source archive.
uv sync --locked
uv run tools/puzzle_pipeline.py --min-popularity 80 --limit 1000000 --seed 42 \
  --export 'catalogs/puzzles-{size}.sqlite3'
./build/native/pocket-chess --validate-db catalogs/puzzles-1000000.sqlite3

# The catalog contains 1,000,000 base puzzles plus up to 2,000 supplemental puzzles.

# Package the already cross-compiled executable with that catalog.
# Configures/builds the offline rasterizer on the HOST, not in the ARM SDK.
make pak
```

`make pak` packages the existing `build/leaf/pocket-chess` into
`dist/PocketChess-v<VERSION>.mlp1.pak.zip`, using the host rasterizer from
`DEBUG_BUILD` (default `build/native`). It does not cross-build the app, start
Docker/Colima, download puzzles, run full tests, or deploy to the device.
Override paths with `PAK_BINARY` and `PAK_OUTPUT`; pass additional packager
options with `PAK_ARGS`, for example:

```sh
make pak PAK_OUTPUT=dist/PocketChess-test.mlp1.pak.zip \
  PAK_ARGS='--catalog build/native/sample.sqlite3'
```

The ZIP contains `Apps/mlp1/PocketChess.pak/` with the executable, manifest,
Leaf launcher, graphics, the enriched 1M puzzle catalog, Stockfish, corresponding engine source,
source provenance, and license notices. The engine bundle is required and copied
automatically from `engines/` beside the executable; `--engine-dir DIR` overrides
its location, not whether the engine is included.
New builds also include the app icon described below.
Packaging rasterizes all twelve pieces at 90×90 and the success, mate, promotion,
check halo, puzzle-outcome badges and flame icons at 128×128, including the grayscale flame. It uses the same NanoSVG
code as the desktop fallback, preserving appearance and alpha. The generated
`*.svg.SIZE[.gray].rgba` files contain tightly packed RGBA8 pixels (no header),
under 900 KiB total before ZIP compression. Runtime loads these directly into
SDL textures instead of parsing/rasterizing SVGs. Original SVGs and notices remain
bundled; native source-tree runs fall back to SVG when no raster exists.
Use `--rasterizer FILE` for a different native `render-assets` build. No host
helper, Python, image decoder, or new dependency is needed on the handheld.
The packager rejects host binaries and refuses to overwrite existing ZIPs.
By default it bundles the existing `catalogs/puzzles-1000000.sqlite3` as
`data/puzzles.sqlite3` (not TSV), checking that it contains 1,000,000–1,002,000 rows
(the base sample plus optional high-band enrichment).
The packager never downloads/imports content implicitly, and fails with preparation
instructions if the default catalog is missing; it does not fall back to ten rows.
Pass `--catalog FILE.sqlite3` to bundle another catalog of any nonzero size,
including `build/native/data/puzzles.sqlite3` for the desktop starter pack or
`build/native/sample.sqlite3` for the ten-puzzle fixture. Neither is a fallback for
the default Leaf ZIP.

## Release checkpoint

Before publishing a package, verify the exact ZIP you intend to distribute:

1. Record the source commit, `VERSION`, SDK digest, and build flags. Prefer a
   clean working tree. If building with local changes, save the diff and any
   untracked source needed to reproduce the build.
2. Run `make check-full` and `make sanitize-full`. Follow the
   [ARM procedure](testing.md#test-the-packaged-arm-executable), including its
   activity checks, against the final package. Strip the binary before packaging
   if needed. Record the results and any skipped or blocked checks.
3. Check the ZIP's integrity, manifest version, executable permissions, and
   that the executable and catalog match the build inputs. Record SHA-256 hashes
   of the ZIP, executable, and catalog. If copying the ZIP to `dist/`, verify
   the copy's hash rather than repackaging after testing.
4. For hardware verification, run the [device smoke test](hardware-test.md#device-smoke-test)
   on that ZIP with disposable progress. Record the ZIP hash, Leaf and LoongOS
   versions, and which checks passed. Headless ARM runs do not test display,
   physical controls, suspend/resume, or SD-card behavior.
5. Before distribution, provide the corresponding source and notices required by
   [LICENSING.md](../LICENSING.md), and check the
   [third-party restrictions](../THIRD_PARTY.md), including the non-commercial
   asset licenses.

Keep the record with the release artifact. See the
[historical verification records](release-verification.md) for examples.

### Launcher icon

Leaf's [app packaging guide](https://leaf.game/develop/building-an-app/), checked
2026-10-24, specifies a **square PNG** selected by the manifest's `icon` property,
relative to the pak directory. It does not prescribe a fixed pixel size. We use
`"icon": "icon.png"` and a **256×256, 8-bit RGBA PNG**, with a centered white
Staunty pawn and transparent margins. The packager copies it into the pak root.
Desktop windows use the identical rasterization through `SDL_SetWindowIcon`,
which also sets the application Dock icon on macOS. Both paths share
`src/app_icon.hpp` and the same bundled pawn, without a runtime PNG dependency.
It is derived solely from the existing `assets/staunty/wP.svg`, retaining
sadsnake1's CC BY-NC-SA 4.0 attribution; see `THIRD_PARTY.md`.

The checked-in PNG needs no runtime rasterizer. To regenerate it offline without
installing image tools (host-only; do not run the helper from an ARM cross-build):

```sh
cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=OFF
cmake --build build/native --target render-leaf-icon
python3 tools/generate_leaf_icon.py build/native/render-leaf-icon packaging/leaf/icon.png
```

Use `--pack /path/to/puzzles.sqlite3` for an external imported pack when launching
manually; keep it outside the pak if app updates must not replace it.

## How the launcher works

The entry script inherits Leaf's platform environment and writes diagnostics to
`$LOGS_PATH/pocket-chess.txt` (with the documented userdata fallback). Each launch
replaces the previous session's log rather than appending indefinitely. Stock SD
mounts may be `noexec`, so it copies the executable to a unique `/tmp` directory,
then **execs** it with the pak as its working directory. Leaf tracks/signals the
actual app PID, not an intermediate shell that could leave the app orphaned during
shutdown. The engine is staged beside it. The launcher writes an ownership marker
containing its PID and exports `POCKET_RUNTIME_DIR`; the app validates the PID,
directory name and executable path before accepting cleanup ownership. On normal
exit, handled SIGTERM, or an exception, it removes only the known staged files after
engine, SDL and database teardown. The shell trap covers failures before exec.
SIGKILL/early unhandled signals may leave RAM-only staging files until reboot; no
recursive deletion or stale-directory scan is performed.
The script must be invoked by a shell on a noexec mount. Assets stay on SD.
The catalog also stays on SD and is opened read-only. The launcher explicitly
stores history in Leaf's persistent userdata, outside the pak; see
[SQLite storage and backups](storage.md). The runtime now also requires
`libsqlite3.so.0` (SQLite 3.24+), supplied by the target firmware/Leaf environment;
SDK replacement libraries are not bundled. The SDK's build-host `python3` lacks
the sqlite3 module, so the command above explicitly uses `/usr/bin/python3` for
offline catalog generation. Runtime does not use Python.

The progress query connection is also read-only after startup; each save uses and
closes a temporary writable connection. The session log remains writable while the
app is running and closes at process exit. Do not treat open handles as proof of
continuous writes, or bypass Leaf's storage shutdown barrier. Native shutdown tests
are not device acceptance or proof of meeting Leaf's short forced-kill deadline.

The launcher passes `--handheld --swap-ab`, and the cross-build above defaults to that
profile as well. Keyboard help is never displayed in this profile, including
solved-puzzle feedback. `PLATFORM=mlp1` or `DEVICE=mlp1` also selects it at startup.
`--desktop` is an explicit override for development, not tied to fullscreen mode.
`--swap-ab` corrects the built-in pad's observed A/B inversion; `--standard-ab`
overrides it for standard-layout external controllers. This is a launcher policy,
not a change to the SDL mapping database or to the generic handheld UI profile.
