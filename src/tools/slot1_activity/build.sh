#!/bin/sh
# Rebuild the optional experimental launcher in a BlocksDS environment with git and Python 3.
set -eu
base=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
output=${1:?Give an output path for slot1-activity.nds}
case "$output" in /*) ;; *) output="$PWD/$output" ;; esac
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
git clone --quiet https://github.com/Lorenzooone/Simple-DS-Slot-1-Launcher.git "$work/launcher"
git -C "$work/launcher" checkout --quiet 4c0d93a6ff7bde39f27300608ef94779d931826c
git -C "$work/launcher" apply "$base/launcher.patch"
make -C "$work/launcher" slot1launch.dsi
cp "$work/launcher/slot1launch.dsi" "$output"
