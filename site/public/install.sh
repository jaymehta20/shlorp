#!/bin/sh
# Installs Shlorp on a Mac, or puts the newest version in place:
#   curl -fsSL https://getshlorp.vercel.app/install.sh | sh
# There is no disk image to clean up, and macOS does not stop the app: it does that only with what a
# browser downloaded. So this checks by itself that the app is signed with our certificate.
set -eu

site=https://getshlorp.vercel.app
ours='identifier "app.shlorp" and certificate leaf = H"973054bb5eca2e969af7bfa9bcaa4e74866ba947"'

stop() {
  echo "$1" >&2
  exit 1
}

main() {
  [ "$(uname -s)" = Darwin ] || stop "This is for Macs. The other apps are on $site"
  [ "$(sysctl -n hw.optional.arm64 2>/dev/null)" = 1 ] || stop "Shlorp needs a Mac with Apple silicon."
  [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 14 ] || stop "Shlorp needs macOS 14 or newer."

  apps=/Applications
  if [ ! -w "$apps" ]; then
    apps=$HOME/Applications
    mkdir -p "$apps"
  fi

  temp=$(mktemp -d)
  temp_app=$apps/.Shlorp-new.app
  trap 'rm -rf "$temp" "$temp_app"' EXIT
  echo "Fetching Shlorp"
  curl -fsSL "$site/Shlorp.zip" -o "$temp/Shlorp.zip"
  ditto -x -k "$temp/Shlorp.zip" "$temp"
  codesign --verify --strict -R="$ours" "$temp/Shlorp.app" 2>/dev/null ||
    stop "What arrived is not signed by us, so nothing was installed."

  if pkill -x Shlorp; then
    while pgrep -x Shlorp >/dev/null; do sleep 0.1; done
  fi
  # next to the old one first, which stays when there is no room
  ditto "$temp/Shlorp.app" "$temp_app"
  rm -rf "$apps/Shlorp.app"
  mv "$temp_app" "$apps/Shlorp.app"
  open "$apps/Shlorp.app"
  echo "Shlorp $(defaults read "$apps/Shlorp.app/Contents/Info" CFBundleShortVersionString) is in $apps, and open: look at the top of your screen."
}

main # at the very end, so that half a download does nothing
