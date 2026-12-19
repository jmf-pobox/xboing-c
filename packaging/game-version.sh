#!/usr/bin/env bash
# Read the version compiled into xboing for both packaging systems.
set -euo pipefail
version=$(sed -n 's/^project(xboing VERSION \([0-9.]*\) .*/\1/p' "${1:-.}/CMakeLists.txt")
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo 'Invalid XBoing version' >&2; exit 1; }
printf '%s\n' "$version"
