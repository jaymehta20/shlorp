#!/bin/bash
# Makes build/shlorp on Linux. Needs g++, libssl-dev and libavahi-client-dev. Run: ./build.sh [debug]
set -euo pipefail
cd "$(dirname "$0")"

out=${OUT:-build}
files=(*.cpp ../win/core.cpp)
flags=(-std=c++20 -Wall -Wextra -Wno-missing-field-initializers -fstack-protector-strong)
if [ "${1:-release}" = debug ]; then
  flags+=(-DDEBUG -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined)
  files+=(test/remote.cpp)
else
  flags+=(-O2 -D_FORTIFY_SOURCE=2 -fPIE -pie -s -Wl,-z,relro,-z,now)
fi

mkdir -p "$out"
g++ "${flags[@]}" "${files[@]}" -o "$out/shlorp" -lcrypto -lavahi-client -lavahi-common
wc -c "$out/shlorp"
