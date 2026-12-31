#!/bin/bash
# Makes build/Shlorp.app. Run: ./build.sh [debug]
set -euo pipefail
cd "$(dirname "$0")"

kind=${1:-release}
flags=(-c "$kind" --product Shlorp)
app=build/debug/Shlorp.app
if [ "$kind" = release ]; then
  flags+=(-Xswiftc -Osize)
  app=build/Shlorp.app
fi

swift build "${flags[@]}" 2>&1 | grep -E "error:|warning:" || true
swift build "${flags[@]}" >/dev/null
[ "$kind" = debug ] && swift build --product fakephone >/dev/null # for the tests

rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$(swift build -c "$kind" --show-bin-path)/Shlorp" "$app/Contents/MacOS/"
[ "$kind" = release ] && strip -rSTx "$app/Contents/MacOS/Shlorp"
cp Resources/* ../shared/{GoogleSansFlex.ttf,GoogleSansFlex-OFL.txt} \
  ../shared/{dog.png,dog-blink.png,dog-menu.png,qr.png} "$app/Contents/Resources/"

read -r name number <<<"${SHLORP_VERSION:-$(cat ../VERSION)}"
cp Info.plist "$app/Contents/"
plutil -replace CFBundleShortVersionString -string "$name" "$app/Contents/Info.plist"
plutil -replace CFBundleVersion -string "$number" "$app/Contents/Info.plist"

# Signed with our own certificate, macOS sees every version as the same app and keeps its
# permissions. Without the keys, on another Mac, it is only signed for that Mac.
keys=$HOME/.shlorp-release
sign=(--force --options runtime --sign)
if [ -f "$keys/mac.crt" ]; then
  security unlock-keychain -p "$(cat "$keys/password")" "$keys/mac.keychain-db"
  certificate=$(openssl x509 -in "$keys/mac.crt" -noout -fingerprint -sha1 | cut -d= -f2 | tr -d :)
  sign+=("$certificate" --keychain "$keys/mac.keychain-db")
else
  sign+=(-)
fi
said=$(codesign "${sign[@]}" "$app" 2>&1) || {
  echo "$said" >&2
  exit 1
}
du -sk "$app"
