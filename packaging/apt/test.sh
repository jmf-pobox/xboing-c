#!/usr/bin/env bash
# Test a signed upgrade without changing installed packages or system sources.
set -euo pipefail
deb=$(realpath -e "$1")
version=$(dpkg-deb -f "$deb" Version)
[[ $version == "$(dpkg-parsechangelog -l "${2:-.}/debian/changelog" -S Version)" ]]
dpkg --compare-versions "$version" gt 1.0.13-1
mkdir -p .tmp
work=$(mktemp -d "$PWD/.tmp/apt.XXXXXXXX")
export GNUPGHOME="$work/keys"
mkdir -m 700 "$GNUPGHOME"
trap 'gpgconf --kill all; rm -rf -- "$work"' EXIT
gpg --batch --pinentry-mode loopback --passphrase '' --quick-generate-key \
    'XBoing ephemeral test key' ed25519 sign 1d
gpg --armor --export > "$work/test.asc"
bash packaging/apt/publish.sh "$deb" "$work/site" "$work/test.asc" "file:$work/site"
cd "$work"
mkdir -p lists/partial archives/partial
printf 'Package: xboing\nStatus: install ok installed\nArchitecture: amd64\nVersion: 2.4-2\nDescription: previous release\n\n' > status
options=(-o "Dir::Etc::sourcelist=$work/site/xboing.sources" -o Dir::Etc::sourceparts=-
         -o "Dir::State::lists=$work/lists" -o "Dir::State::status=$work/status"
         -o "Dir::Cache=$work" -o Dir::Etc::trustedparts=- -o Dir::Etc::trusted=-
         -o Acquire::Languages=none -o APT::Update::Error-Mode=any)
export LC_ALL=C
apt-get "${options[@]}" update
apt-cache "${options[@]}" policy xboing | tee policy
grep -Fq "Candidate: $version" policy
apt-get "${options[@]}" download xboing
cmp "$deb" ./xboing_*.deb
sed -i 's/^Origin: XBoing/Origin: Invalid/' site/dists/stable/InRelease
if apt-get "${options[@]}" update > rejected.log 2>&1; then
    echo 'APT accepted tampered metadata' >&2
    exit 1
fi
grep -Ei 'BADSIG|bad signature|invalid signature|signatures were invalid' rejected.log
