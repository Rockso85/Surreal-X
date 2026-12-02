#!/usr/bin/env bash
# Copies the Unreal Gold game folder onto a USB drive as <drive>:\Unreal - the layout the UWP
# build expects on Xbox, where Dev Mode maps the USB drive to E: (D: is where apps install).
#
# The drive must be NTFS for Xbox Dev Mode. Nothing is bundled with the app; the data stays on
# the user's own drive and the engine only reads it (saves are written next to the game).
#
# Usage: bash scripts/copy-game-to-usb.sh <drive-letter> [source-folder]
#        bash scripts/copy-game-to-usb.sh f
set -euo pipefail

DRIVE="${1:-}"
SRC="${2:-/c/Heroic/Unreal Gold}"

if [ -z "$DRIVE" ]; then
    echo "usage: $0 <drive-letter> [source-folder]" >&2
    echo "example: $0 f      (copies to F:\\Unreal)" >&2
    exit 1
fi

LETTER="$(echo "$DRIVE" | tr -d ':' | tr '[:lower:]' '[:upper:]')"
DEST="/$(echo "$LETTER" | tr '[:upper:]' '[:lower:]')/Unreal"

[ -d "/$(echo "$LETTER" | tr '[:upper:]' '[:lower:]')" ] || { echo "drive $LETTER: not found" >&2; exit 1; }
[ -d "$SRC" ] || { echo "source folder not found: $SRC" >&2; exit 1; }

# A game folder must contain the System packages and the intro map, or the engine will refuse it.
# (The intro map lives in Maps\, not System\, in the GOG layout.)
for probe in "$SRC/Maps/Unreal.unr" "$SRC/System/Engine.u" "$SRC/System/Core.u"; do
    [ -e "$probe" ] || { echo "source does not look like Unreal Gold (missing ${probe#$SRC/})" >&2; exit 1; }
done

echo "[copy] $SRC  ->  $LETTER:\\Unreal"
mkdir -p "$DEST"
cp -r "$SRC/." "$DEST/"

echo "[copy] verify:"
ls -1 "$DEST" | head -12
system_files=$(find "$DEST/System" -maxdepth 1 -iname "*.u" | wc -l)
maps=$(find "$DEST/Maps" -maxdepth 1 -iname "*.unr" | wc -l)
size=$(du -sh "$DEST" | cut -f1)
echo "[copy] System packages: $system_files   maps: $maps   size: $size"
[ "$system_files" -gt 0 ] && [ "$maps" -gt 0 ] || { echo "[copy] FAILED: layout incomplete" >&2; exit 1; }
echo "[copy] OK - on the console this is E:\\Unreal"
