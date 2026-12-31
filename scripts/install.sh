#!/bin/sh
set -eu

MOD_DIR="${HERDR_APP_HOME:-${XDG_CONFIG_HOME:-$HOME/.config}/herdr-app}/mods/dictate"
BIN_DIR="$HOME/.local/bin"
DATA_DIR="$HOME/.local/share/tinyasr"
SRC_DIR="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"

mkdir -p "$MOD_DIR" "$BIN_DIR"
cp "$SRC_DIR/mod.json" "$SRC_DIR/main.js" "$SRC_DIR/mic.svg" "$MOD_DIR/"
install -m 755 "$SRC_DIR/scripts/herdr-tinyasr" "$BIN_DIR/herdr-tinyasr"

echo "Installed mod to $MOD_DIR"
echo "Installed helper to $BIN_DIR/herdr-tinyasr"
if [ ! -x "$DATA_DIR/herdr_tinyasr" ]; then
  echo "Note: build native/herdr_tinyasr.c into $DATA_DIR/herdr_tinyasr (see README.md)."
fi
echo "Next: add the dictate-bar block to your Herdr layout and run:"
echo "  herdr-app check \"$MOD_DIR\""
