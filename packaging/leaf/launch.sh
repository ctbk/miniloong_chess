#!/bin/sh
set -eu
PAK_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$PAK_DIR"

LOG_ROOT=${LOGS_PATH:-"${SHARED_USERDATA_PATH:-${HOME:-/tmp}/.userdata/shared}/logs"}
mkdir -p "$LOG_ROOT"
# Keep only the latest launch, including driver diagnostics and application errors.
# Appending here would grow the log indefinitely on the SD card.
exec >"$LOG_ROOT/pocket-chess.txt" 2>&1

# History is separate from the replaceable pak, never staged in /tmp.
STATE_ROOT=${USERDATA_PATH:-${SHARED_USERDATA_PATH:-${HOME:?Missing Leaf userdata environment}/.userdata/shared}}/PocketChess
# The app creates this directory and can show a warning/use session-only history
# if it is unavailable. Do not exit here for an optional statistics failure.

# Stock SD mounts can be noexec. Stage executables, not assets or history.
RUNTIME_DIR=$(mktemp -d /tmp/pocket-chess.XXXXXX)
trap 'rm -f "$RUNTIME_DIR/owner.pid"; rm -f "$RUNTIME_DIR/pocket-chess"; if [ -d "$RUNTIME_DIR/engines" ]; then rm -f "$RUNTIME_DIR/engines/stockfish-11"; rmdir "$RUNTIME_DIR/engines"; fi; rmdir "$RUNTIME_DIR"' 0
cp "$PAK_DIR/pocket-chess" "$RUNTIME_DIR/pocket-chess"
chmod 700 "$RUNTIME_DIR/pocket-chess"
mkdir "$RUNTIME_DIR/engines"
cp "$PAK_DIR/engines/stockfish-11" "$RUNTIME_DIR/engines/stockfish-11"
chmod 700 "$RUNTIME_DIR/engines/stockfish-11"

# Inherit Leaf's display, library, and controller environment unchanged.
# The built-in MLP1 pad reports the printed A/B labels opposite SDL's names.
# Leaf signals this PID, not an ordinary app's entire process tree. Replace the
# shell instead of leaving an app child behind when Leaf terminates the launcher.
# The app takes cleanup ownership after exec; the trap covers staging failures.
printf '%s\n' "$$" > "$RUNTIME_DIR/owner.pid"
export POCKET_RUNTIME_DIR="$RUNTIME_DIR"
exec "$RUNTIME_DIR/pocket-chess" --fullscreen --handheld --swap-ab --progress "$STATE_ROOT/progress.sqlite3" "$@"
