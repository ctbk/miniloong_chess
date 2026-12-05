#!/bin/sh
set -eu
APPS_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
STATE_DIR="$APPS_DIR/../../PocketChess-Test"
mkdir -p "$STATE_DIR"
exec >"$STATE_DIR/pocket-chess.log" 2>&1

cd "$APPS_DIR/pocket-chess"
printf 'Pocket Chess RG35XX stock: '
uname -sm

# Stage only the executables so SD cards mounted noexec work.
RUNTIME_DIR=$(mktemp -d /tmp/pocket-chess.XXXXXX)
trap 'rm -f "$RUNTIME_DIR/owner.pid" "$RUNTIME_DIR/pocket-chess" "$RUNTIME_DIR/engines/stockfish-11"; if [ -d "$RUNTIME_DIR/engines" ]; then rmdir "$RUNTIME_DIR/engines"; fi; rmdir "$RUNTIME_DIR"' 0
mkdir "$RUNTIME_DIR/engines"
cp pocket-chess "$RUNTIME_DIR/pocket-chess"
cp engines/stockfish-11 "$RUNTIME_DIR/engines/stockfish-11"
chmod 700 "$RUNTIME_DIR/pocket-chess" "$RUNTIME_DIR/engines/stockfish-11"
printf '%s\n' "$$" > "$RUNTIME_DIR/owner.pid"
export POCKET_RUNTIME_DIR="$RUNTIME_DIR"
exec "$RUNTIME_DIR/pocket-chess" --fullscreen --handheld --menu-opens-options \
    --rg35xx-stock-volume --progress "$STATE_DIR/progress.sqlite3" "$@"
