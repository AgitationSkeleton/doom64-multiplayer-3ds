#!/bin/sh
# prepare_game_src.sh ROOT OUT
# Copies the game sources from the game/ submodule (never edited in place) to OUT/doom64 and applies
# patches/*.patch, the shared-code changes still waiting to be merged into the N64 tree.
set -e
root="$1"; out="$2"
rm -rf "$out/doom64"
mkdir -p "$out/doom64"
cp "$root"/game/doom64/*.c "$root"/game/doom64/*.h "$out/doom64/"
cd "$out"
for p in "$root"/patches/*.patch; do
    [ -f "$p" ] || continue
    git apply --whitespace=nowarn "$p" || { echo "patch failed: $p"; exit 1; }
done
touch "$out/stamp"
