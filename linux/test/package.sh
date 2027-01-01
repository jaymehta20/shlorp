#!/bin/bash
# The packages, built where the release builds them, then installed on clean machines of others: does
# everything it needs come along, and does it start? About 2 minutes. Needs colima, see box.sh.
set -euo pipefail
cd "$(dirname "$0")/../.."

DOCKER_CONFIG=$(mktemp -d)
export DOCKER_CONFIG DOCKER_HOST=unix://$HOME/.colima/default/docker.sock
made=$(mktemp -d linux/build.XXXXXX) # colima only sees this folder
trap 'rm -rf "$made"' EXIT

docker run --rm -v "$PWD:/w:ro" -v "$PWD/$made:/made" ubuntu:22.04 sh -ec '
  export DEBIAN_FRONTEND=noninteractive OUT=/tmp/build
  apt-get update -qq
  apt-get install -y -qq --no-install-recommends file rpm $(cat /w/linux/needs.txt) >/dev/null 2>&1
  /w/linux/package.sh && cp $OUT/Shlorp.* /made
  cd /w && g++ -std=c++20 -static-libstdc++ -static-libgcc -Ipc win/test/peer.cpp pc/core.cpp pc/smart.cpp pc/big.cpp pc/carry.cpp linux/crypto.cpp linux/disk.cpp -lcrypto -o /made/peer
  rpm -qpR $OUT/Shlorp.rpm | grep -v rpmlib | xargs'

# `peer` tests the Core with the OpenSSL that is there: versions differ in more than their number.
# The app needs no screen to say that there is none, and by then all its libraries are loaded
starts='
  missing=$(ldd /usr/bin/shlorp | grep "not found" || true)
  said=$(shlorp 2>&1 || true)
  curl=$(ldconfig -p | grep -c "libcurl.so.4 " || true)
  [ -z "$missing" ] && [ "$curl" != 0 ] && echo "$said" | grep -q "needs a desktop" &&
    cd /w && /made/peer && exit
  echo "$missing $said curl $curl"; exit 1'
deb='export DEBIAN_FRONTEND=noninteractive
  apt-get update -qq; apt-get install -y -qq --no-install-recommends /made/Shlorp.deb >/dev/null 2>&1'
failed=0
try() {
  if docker run --rm -v "$PWD:/w:ro" -v "$PWD/$made:/made:ro" "$1" sh -c "$2; $starts"; then
    echo "ok   $1"
  else
    echo "FAIL $1"
    return 1
  fi
}
try ubuntu:22.04 "$deb" & all=($!)
try ubuntu:24.04 "$deb" & all+=($!)
try ubuntu:latest "$deb" & all+=($!)
try debian:12 "$deb" & all+=($!)
try fedora:latest 'dnf install -yq /made/Shlorp.rpm >/dev/null 2>&1' & all+=($!)
try opensuse/tumbleweed 'zypper -nq install --allow-unsigned-rpm /made/Shlorp.rpm >/dev/null 2>&1' & all+=($!)
for one in "${all[@]}"; do wait "$one" || failed=1; done
exit $failed
