#!/usr/bin/env bash
# Generate independent X11 reference pixels for test_gameplay_pixels.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
mkdir -p .tmp
work=$(mktemp -d "$root/.tmp/gameplay.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/original"
git archive HEAD:original | tar -x -C "$work/original"
ln -s "$root/levels" "$work/levels"
cd "$work/original"
make -j4 >/dev/null
objcopy --redefine-sym main=xboing_main main.o
cc -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Wdouble-promotion -Wformat=2 \
    -Wnull-dereference -Wuninitialized -Wstrict-prototypes -Wold-style-definition \
    -Werror -Iinclude "$root/tools/capture_gameplay.c" ./*.o -lXpm -lX11 -lm -o capture
HOME="$work" xvfb-run -a -s '-screen 0 1280x1024x24' ./capture
out="$root/tests/golden/original/gameplay"
mkdir -p "$out"
for f in *.ppm; do
    convert "$f" -strip "PNG24:$out/${f%.ppm}.png"
done
