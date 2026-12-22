#!/usr/bin/env bash
# Install the exact same release artifact with only the declared runtime deps.
set -euo pipefail
deb=$(realpath -e "$1")
version=$(bash packaging/game-version.sh)
images=(
    ubuntu:22.04@sha256:f8094bc50f643efc04935a4bc01e4050c7e117cfaefc6653c8215aa876f7762f
    ubuntu:24.04@sha256:b70dd3c4c01054b2d52f59986b17a9b070612a0a8eee1bc8a8dde885bd120e18
    ubuntu:26.04@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd
    debian:13-slim@sha256:353279db7fe205451ab3aaf24621c31ce51c344b72fc8a1e9e8003dc03833747
)
for image in "${images[@]}"; do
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
# sys_priv_init drops the games group before reading personal data. A
# symlinked HOME must work, while the shared score override stays ignored.
[[ -g /usr/games/xboing ]]
profile=$(mktemp -d)
mkdir -p "$profile/real/.local/share/xboing"
ln -s real "$profile/home"
echo '{"version":1,"master_name":"PrivatePlayer","master_text":"Personal","entries":[]}' \
    > "$profile/real/.local/share/xboing/personal-scores.dat"
chown -R nobody:nogroup "$profile"
scores=$(runuser -u nobody -- env HOME="$profile/home" XDG_DATA_HOME= \
    XBOING_SCORE_FILE="$profile/ignored" /usr/games/xboing -scores)
[[ $scores == *'Master: PrivatePlayer'* ]]
[[ $scores == *'Global high scores (/var/games/xboing/scores.dat)'* ]]
echo 'Linked personal profile and setgid global score path verified.'
# Even a zero exit before timeout can mean initialization failed.
rc=0
runuser -u nobody -- env HOME=/tmp SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    timeout -k 3 3 /usr/games/xboing || rc=$?
echo "Headless launch status: $rc"
test "$rc" = 124
EOF
done
