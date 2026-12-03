#!/bin/sh
set -eu
PAK_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$PAK_DIR"

LOG_ROOT=${LOGS_PATH:-"${SHARED_USERDATA_PATH:-${HOME:-/tmp}/.userdata/shared}/logs"}
mkdir -p "$LOG_ROOT"
# Truncate on launch to bound log growth.
exec >"$LOG_ROOT/pocket-chess.txt" 2>&1

STATE_ROOT=${USERDATA_PATH:-${SHARED_USERDATA_PATH:-${HOME:?Missing Leaf userdata environment}/.userdata/shared}}/PocketChess
# Let the app handle persistence failures so startup can continue.

# Stage binaries on an executable filesystem in case the source is mounted noexec.
RUNTIME_DIR=$(mktemp -d /tmp/pocket-chess.XXXXXX)
trap 'rm -f "$RUNTIME_DIR/owner.pid"; rm -f "$RUNTIME_DIR/pocket-chess"; if [ -d "$RUNTIME_DIR/engines" ]; then rm -f "$RUNTIME_DIR/engines/stockfish-11"; rmdir "$RUNTIME_DIR/engines"; fi; rmdir "$RUNTIME_DIR"' 0
cp "$PAK_DIR/pocket-chess" "$RUNTIME_DIR/pocket-chess"
chmod 700 "$RUNTIME_DIR/pocket-chess"
mkdir "$RUNTIME_DIR/engines"
cp "$PAK_DIR/engines/stockfish-11" "$RUNTIME_DIR/engines/stockfish-11"
chmod 700 "$RUNTIME_DIR/engines/stockfish-11"

# Preserve the PID so termination signals reach the app, not an intermediate shell.
# The app takes over cleanup after exec; the trap covers staging failures.
printf '%s\n' "$$" > "$RUNTIME_DIR/owner.pid"
export POCKET_RUNTIME_DIR="$RUNTIME_DIR"
exec "$RUNTIME_DIR/pocket-chess" --fullscreen --handheld --swap-ab --progress "$STATE_ROOT/progress.sqlite3" "$@"
