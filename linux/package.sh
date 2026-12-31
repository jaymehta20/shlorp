#!/bin/bash
# Makes build/Shlorp.deb and build/Shlorp.rpm around a release build. Needs file and rpm next to needs.txt.
# It runs on what is as new as the machine that builds it, or newer: releases come from Ubuntu 22.04.
set -euo pipefail
cd "$(dirname "$0")"
export OUT=${OUT:-build}

./build.sh
read -r name _ <<<"${SHLORP_VERSION:-$(cat ../VERSION)}"
version=${name/-/\~} # so that an alpha is older than the version after it
files=$OUT/files
rm -rf "$files"
install -D "$OUT/shlorp" "$files/usr/bin/shlorp"
install -Dm644 package/app.shlorp.desktop -t "$files/usr/share/applications"
install -Dm644 ../design/icon/icon.svg "$files/usr/share/icons/hicolor/scalable/apps/app.shlorp.svg"
install -Dm644 ../LICENSE "$files/usr/share/doc/shlorp/copyright"
install -Dm644 ../shared/GoogleSansFlex-OFL.txt -t "$files/usr/share/doc/shlorp"

sed "s/@version@/$version/" package/shlorp.spec >"$OUT/shlorp.spec"
rpmbuild -bb --quiet --define "tree $(realpath "$files")" --define "_topdir $(realpath "$OUT")/rpm" \
  --define "_rpmdir $(realpath "$OUT")" --define '_rpmfilename Shlorp.rpm' \
  "$OUT/shlorp.spec"

mkdir "$files/DEBIAN"
sed "s/@version@/$version/; s/@processor@/$(dpkg --print-architecture)/" package/control >"$files/DEBIAN/control"
dpkg-deb --build --root-owner-group -Zxz "$files" "$OUT/Shlorp.deb" >/dev/null
wc -c "$OUT/Shlorp.deb" "$OUT/Shlorp.rpm"
