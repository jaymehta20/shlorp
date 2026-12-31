#!/bin/bash
# Makes build/shlorp on Linux. What it needs is in needs.txt. Run: ./build.sh [debug]
set -euo pipefail
cd "$(dirname "$0")"

out=${OUT:-build}
libraries=(gtk+-3.0 gtk-layer-shell-0 wayland-client x11 avahi-client libcrypto pangoft2 fontconfig)
flags=(
  -std=c++20 -Wall -Wextra -Wno-missing-field-initializers -Wno-psabi -fstack-protector-strong
  -I. -I../pc -I"$out"
)
files=(*.cpp ../pc/*.cpp)
if [ "${1:-release}" = debug ]; then
  flags+=(-DDEBUG -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined)
  files+=(test/remote.cpp)
  link=()
else
  flags+=(-Os -D_FORTIFY_SOURCE=2 -fPIE -ffunction-sections -fdata-sections)
  link=(-pie -s -static-libstdc++ -static-libgcc -Wl,-z,relro,-z,now,--gc-sections,--as-needed)
fi
# the headers of the libraries are not ours to check
read -ra headers <<<"$(pkg-config --cflags "${libraries[@]}" | sed 's/-I/-isystem /g')"
read -ra libs <<<"$(pkg-config --libs "${libraries[@]}")"

mkdir -p "$out/o"
rm -f "$out"/o/*
read -r name number <<<"${SHLORP_VERSION:-$(cat ../VERSION)}"
printf '#define SHLORP_VERSION "%s"\n#define SHLORP_BUILD %s\n' "$name" "$number" >"$out/number.h"
wayland-scanner client-header ext-data-control-v1.xml "$out/ext-data-control-v1.h"
wayland-scanner private-code ext-data-control-v1.xml "$out/ext-data-control-v1.c"

gcc -c -O2 -fPIE "${headers[@]}" "$out/ext-data-control-v1.c" -o "$out/o/protocol.o"
for f in "${files[@]}"; do
  while [ "$(jobs -rp | wc -l)" -ge "$(nproc)" ]; do wait -n; done
  o=${f#../}  # both folders have an input.cpp
  g++ "${flags[@]}" "${headers[@]}" -c "$f" -o "$out/o/${o//\//-}.o" &
done
while [ -n "$(jobs -p)" ]; do wait -n; done
g++ "${flags[@]}" "${link[@]}" "$out"/o/*.o -o "$out/shlorp" "${libs[@]}"
wc -c "$out/shlorp"
