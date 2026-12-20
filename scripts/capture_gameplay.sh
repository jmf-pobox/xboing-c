#!/usr/bin/env bash
# Prepare X11 objects for the Makefile's golden-gameplay target.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
work=${1:?Expected a new temporary directory from make golden-gameplay}
mkdir "$work/original"
git archive HEAD:original | tar -x -C "$work/original"
ln -s "$root/levels" "$work/levels"
cd "$work/original"
make -j4 >/dev/null
objcopy --redefine-sym main=xboing_main main.o
