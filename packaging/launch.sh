#!/bin/sh
# Firmware-neutral entry point. Place beside pocket-chess, assets/, and data/.
set -eu
cd "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
exec ./pocket-chess --fullscreen --handheld "$@"
