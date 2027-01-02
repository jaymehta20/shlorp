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

# whatever stops this, there is an app afterwards: the old one comes back, and the rest is thrown away
tidy() {
  if [ -e "$old" ]; then
    if [ -e "$app" ]; then rm -rf "$old"; else mv "$old" "$app"; fi
  fi
  rm -rf "$new"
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

  app=$apps/Shlorp.app new=$apps/.Shlorp-new.app old=$apps/.Shlorp-old.app
  tidy # also what an earlier run left when it was cut off
  temp=$(mktemp -d)
  trap 'tidy; rm -rf "$temp"' EXIT
  trap 'exit 1' HUP INT TERM
  echo "Fetching Shlorp"
  curl -fsSL "$site/Shlorp.zip" -o "$temp/Shlorp.zip"
  ditto -x -k "$temp/Shlorp.zip" "$temp"
  codesign --verify --strict -R="$ours" "$temp/Shlorp.app" 2>/dev/null ||
    stop "What arrived is not signed by us, so nothing was installed."

  # next to the old one first, which stays when there is no room
  ditto "$temp/Shlorp.app" "$new"
  # what an update of the app kept: gone before the app is stopped, or stopping it would put that back
  rm -rf "$apps/.Shlorp.app.kept"
  if pkill -x Shlorp; then
    for _ in $(seq 100); do
      pgrep -x Shlorp >/dev/null || break
      sleep 0.1
    done
    ! pgrep -x Shlorp >/dev/null || stop "Shlorp did not quit, so nothing was changed. Quit it and try again."
  fi
  [ ! -e "$app" ] || mv "$app" "$old"
  if ! mv "$new" "$app"; then
    tidy
    open "$app" || true
    stop "The new Shlorp could not be put in $apps."
  fi
  open "$app"
  echo "Shlorp $(defaults read "$apps/Shlorp.app/Contents/Info" CFBundleShortVersionString) is in $apps, and open: look at the top of your screen."
}

main # at the very end, so that half a download does nothing
