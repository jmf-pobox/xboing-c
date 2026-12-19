#!/usr/bin/env bash
# Build a fresh, single-package repository. The caller owns GNUPGHOME.
set -euo pipefail
: "${GNUPGHOME:?Use a dedicated signing keyring}"
deb=$(realpath -e "$1")
output=$2
key=$(realpath -e "$3")
uri=$4
version=$(dpkg-deb -f "$deb" Version)
[[ $(dpkg-deb -f "$deb" Package) == xboing ]]
[[ $(dpkg-deb -f "$deb" Architecture) == amd64 ]]
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+-[0-9]+$ ]]
dpkg --compare-versions "$version" gt 2.4-2
fingerprint=$(gpg --batch --show-keys --with-colons "$key" | awk -F: '$1 == "fpr" && !seen++ { print $10 }')
[[ $fingerprint =~ ^[A-F0-9]{40}$ ]]

# Refuse to publish a directory that might contain unrelated files.
mkdir "$output"
cd "$output"
dist=dists/stable
index=$dist/main/binary-amd64
mkdir -p "$index" pool/main/x/xboing
cp "$deb" "pool/main/x/xboing/xboing_${version}_amd64.deb"
apt-ftparchive packages pool > "$index/Packages"
gzip -n -9 -c "$index/Packages" > "$index/Packages.gz"
apt-ftparchive -o APT::FTPArchive::Release::Origin=XBoing \
    -o APT::FTPArchive::Release::Label=XBoing \
    -o APT::FTPArchive::Release::Suite=stable \
    -o APT::FTPArchive::Release::Codename=stable \
    -o APT::FTPArchive::Release::Components=main \
    -o APT::FTPArchive::Release::Architectures=amd64 \
    release "$dist" > Release
mv Release "$dist/Release"
gpg --batch --local-user "$fingerprint" --digest-algo SHA256 --clearsign \
    --output "$dist/InRelease" "$dist/Release"
gpg --batch --local-user "$fingerprint" --digest-algo SHA256 --armor --detach-sign \
    --output "$dist/Release.gpg" "$dist/Release"
gpg --batch --dearmor --output "$GNUPGHOME/archive.gpg" "$key"
gpgv --keyring "$GNUPGHOME/archive.gpg" "$dist/InRelease"
gpgv --keyring "$GNUPGHOME/archive.gpg" "$dist/Release.gpg" "$dist/Release"

# APT 2.4+ accepts a key embedded in a deb822 source. It trusts this key
# only for this repository. An empty line in the armor is written as a dot.
{
    printf 'Types: deb\nURIs: %s\nSuites: stable\nComponents: main\n' "$uri"
    printf 'Architectures: amd64\nSigned-By:\n'
    sed -e 's/^$/./' -e 's/^/ /' "$key"
} > xboing.sources
