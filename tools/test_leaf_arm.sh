#!/bin/sh
# Run the packaged ARM executable with a separate, headless test SDL library.
set -eu
cd "$(dirname "$0")/.."
IMAGE=${TOOLCHAIN_IMAGE:-ghcr.io/utility-muffin-research-kitchen/mlp1-toolchain@sha256:3fa668ce6d399f57f1d391e8a8253f5017ab6d52e71b97ce5b1e955868124014}
PACKAGE=${1:-dist/PocketChess-v$(cat VERSION).mlp1.pak.zip}
test -f "$PACKAGE"
mkdir -p build/leaf-arm-test
python3 - "$PACKAGE" <<'PY'
from pathlib import Path
import hashlib
import sys
import zipfile
with zipfile.ZipFile(sys.argv[1]) as archive:
    binary = archive.read("Apps/mlp1/PocketChess.pak/pocket-chess")
    catalog = archive.read("Apps/mlp1/PocketChess.pak/data/puzzles.sqlite3")
Path("build/leaf-arm-test/pocket-chess").write_bytes(binary)
Path("build/leaf-arm-test/packaged.sqlite3").write_bytes(catalog)
print("Packaged executable SHA256:", hashlib.sha256(binary).hexdigest(), flush=True)
PY
docker run --rm -i -v "$PWD:/work" -v "$HOME/src/stockfish_mlp1/dist/engines:/stockfish-export:ro" -w /work "$IMAGE" sh -s <<'CONTAINER'
set -eu
test "$(uname -m)" = aarch64
TEST_ROOT=/work/build/leaf-arm-test
cd "$TEST_ROOT"
if [ ! -f SDL2-2.28.5.tar.gz ]; then
    curl -fL --retry 3 https://www.libsdl.org/release/SDL2-2.28.5.tar.gz -o SDL2-2.28.5.tar.gz
fi
# Buildroot 2024.02 package/sdl2/sdl2.hash, matching the SDK's SDL version.
echo '332cb37d0be20cb9541739c61f79bae5a477427d79ae85e352089afdaf6666e4  SDL2-2.28.5.tar.gz' | sha256sum -c -
if [ ! -f sdl-install/lib/libSDL2-2.0.so.0 ]; then
    tar -xzf SDL2-2.28.5.tar.gz
    cmake -S SDL2-2.28.5 -B sdl-build \
        -DCMAKE_TOOLCHAIN_FILE="$CMAKE_TOOLCHAIN_FILE" \
        -DCMAKE_INSTALL_PREFIX="$TEST_ROOT/sdl-install" \
        -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=ON -DSDL_STATIC=OFF \
        -DSDL_TEST=OFF -DSDL_TESTS=OFF -DSDL_DUMMYVIDEO=ON \
        -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF \
        -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_VULKAN=OFF \
        -DSDL_ALSA=OFF -DSDL_PULSEAUDIO=OFF -DSDL_JACK=OFF -DSDL_PIPEWIRE=OFF
    cmake --build sdl-build --parallel 4
    cmake --install sdl-build
fi
# Only this wrapper substitutes SDL; the ZIP and extracted executable are untouched.
cat > run-app <<EOF
#!/bin/sh
exec "$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$TEST_ROOT/sdl-install/lib:$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/pocket-chess" --pack "$TEST_ROOT/packaged.sqlite3" "\$@"
EOF
chmod +x run-app pocket-chess
cd /work
SDL_VIDEODRIVER=dummy build/leaf-arm-test/run-app --handheld --software --smoke-test
build/leaf-arm-test/run-app --validate-db "$TEST_ROOT/packaged.sqlite3"
cmake -S . -B "$TEST_ROOT/unit-build" -DCMAKE_TOOLCHAIN_FILE="$CMAKE_TOOLCHAIN_FILE" \
    -DPOCKET_ENGINE_DIR=/stockfish-export \
    -DPython3_EXECUTABLE=/usr/bin/python3 -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DPOCKET_FULL_TESTS=ON
cmake --build "$TEST_ROOT/unit-build" --target render-assets --parallel 4
cat > "$TEST_ROOT/run-rasterizer" <<EOF
#!/bin/sh
exec "$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/unit-build/render-assets" "\$@"
EOF
chmod +x "$TEST_ROOT/run-rasterizer"
# Use the SDK host Python for sqlite3 and the ARM rasterizer for packaging tests.
POCKET_CHESS_BINARY=build/leaf-arm-test/run-app \
    POCKET_CHESS_FULL_TESTS=1 \
    POCKET_CHESS_ARTIFACTS=build/leaf-arm-test/test-artifacts \
    POCKET_ASSET_RASTERIZER="$TEST_ROOT/run-rasterizer" \
    PYTHON=/usr/bin/python3 \
    /usr/bin/python3 -m unittest discover -s tests -p 'test_*.py' -v
cmake --build "$TEST_ROOT/unit-build" --target test-core test-game test-more test-window-events test-database test-controller test-idle --parallel 4
"$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/unit-build/test-core"
"$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/unit-build/test-game"
"$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/unit-build/test-more"
"$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/unit-build/test-window-events"
"$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/unit-build/test-database" "$TEST_ROOT/unit-build/sample.sqlite3"
"$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/unit-build/test-controller" "$TEST_ROOT/unit-build/sample.sqlite3"
SDL_VIDEODRIVER=dummy "$SYSROOT/lib/ld-linux-aarch64.so.1" --library-path "$TEST_ROOT/sdl-install/lib:$SYSROOT/lib:$SYSROOT/usr/lib" "$TEST_ROOT/unit-build/test-idle" "$TEST_ROOT/unit-build/sample.sqlite3"
CONTAINER
