#!/bin/bash
# A small Linux machine with the test build of the app in it, to try it on a Mac.
# Needs: brew install colima docker. When you are done: colima stop
set -euo pipefail
cd "$(dirname "$0")/../.."

DOCKER_CONFIG=$(mktemp -d)
export DOCKER_CONFIG DOCKER_HOST=unix://$HOME/.colima/default/docker.sock
if ! colima status 2>/dev/null; then
  colima start --vm-type vz --vz-rosetta --cpu 4 --memory 4 --disk 20 --mount "$PWD:w"
fi

# the desktops: Xvfb with openbox and picom for X11, and Sway for Wayland
docker build -q --pull --platform "linux/$(uname -m)" -t shlorp-linux -f - linux >/dev/null <<'DOCKERFILE'
FROM debian:forky
COPY needs.txt /
ADD https://gitlab.freedesktop.org/wlroots/wlr-protocols/-/raw/master/unstable/wlr-virtual-pointer-unstable-v1.xml /mouse.xml
RUN apt-get update -qq \
  && apt-get install -y -qq --no-install-recommends $(cat /needs.txt) \
    avahi-daemon dbus dbus-x11 libglib2.0-bin procps python3 \
    xvfb picom xclip xdotool imagemagick hsetroot \
    sway swaybg grim wl-clipboard wtype libgl1-mesa-dri fonts-noto-core \
  && rm -rf /var/lib/apt/lists/*
DOCKERFILE

docker rm -f linux >/dev/null 2>&1 || true
docker run -d --init --name linux --network host -v "$PWD:/w:ro" -e OUT=/build shlorp-linux \
  sh -c 'mkdir -p /run/dbus && dbus-daemon --system && avahi-daemon -D && sleep infinity' >/dev/null
docker exec -e OUT=/build/release linux /w/linux/build.sh
docker exec linux /w/linux/build.sh debug
docker exec linux /w/linux/test/tools.sh
# the small tests of the Core, on Linux
docker exec linux sh -c \
  'cd /w && g++ -std=c++20 -Wall -Wextra -Wno-bidi-chars -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Ipc win/test/peer.cpp pc/core.cpp pc/smart.cpp pc/big.cpp pc/carry.cpp linux/crypto.cpp linux/disk.cpp -lcrypto -o /build/peer && /build/peer'
