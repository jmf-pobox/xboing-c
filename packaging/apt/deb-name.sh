#!/usr/bin/env bash
# Reject a package whose game version differs from CMake or the release tag.
set -euo pipefail
source_dir=${2:-.}
version=$(dpkg-parsechangelog -l "$source_dir/debian/changelog" -S Version)
if [[ ! $version =~ ^([0-9]+\.[0-9]+\.[0-9]+)-[0-9]+$ ]]; then
    echo "Expected MAJOR.MINOR.PATCH-REVISION, got $version" >&2
    exit 1
fi
upstream=${BASH_REMATCH[1]}
game=$(bash packaging/game-version.sh "$source_dir")
if [[ $upstream != "$game" ]]; then
    echo "Debian upstream $upstream differs from game version $game" >&2
    exit 1
fi
if [[ $# -gt 0 && $upstream != "$1" ]]; then
    echo "Debian upstream $upstream differs from release $1" >&2
    exit 1
fi
arch=$(dpkg --print-architecture)
printf 'xboing_%s_%s.deb\n' "$version" "$arch"
