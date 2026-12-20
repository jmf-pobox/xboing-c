#!/usr/bin/env bash
# Install the exact same release artifact with only the declared runtime deps.
set -euo pipefail
deb=$(realpath -e "$1")
version=$(bash packaging/game-version.sh)
for image in ubuntu:22.04 ubuntu:24.04 ubuntu:26.04 debian:13-slim; do
    echo "Testing $deb on $image"
    docker run --rm --init -i --platform linux/amd64 \
        -v "$deb:/xboing.deb:ro" -e DEBIAN_FRONTEND=noninteractive \
        "$image" bash -es -- "$version" <<'EOF'
apt-get -o APT::Update::Error-Mode=any update -qq
apt-get install -y --no-install-recommends /xboing.deb > /tmp/install.log || {
    tail -40 /tmp/install.log >&2
    exit 1
}
cd /tmp
test -f /usr/share/xboing/fonts/LiberationSans-Regular.ttf
out=$(runuser -u nobody -- /usr/games/xboing -version)
echo "$out"
[[ $out == "xboing $1 "* || $out == "xboing $1" ]]
# Even a zero exit before timeout can mean initialization failed.
rc=0
runuser -u nobody -- env HOME=/tmp SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    timeout -k 3 3 /usr/games/xboing || rc=$?
echo "Headless launch status: $rc"
test "$rc" = 124
EOF
done
