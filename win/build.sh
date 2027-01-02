#!/bin/bash
# Makes build/Shlorp.exe on the Mac. Needs `brew install mingw-w64`. Run: ./build.sh [debug]
set -euo pipefail
cd "$(dirname "$0")"

kind=${1:-release}
out=build/$kind
gcc=x86_64-w64-mingw32
files=(*.cpp ../pc/*.cpp)
flags=(
  -std=c++20 -Wall -Wextra -I. -Ibuild -I../pc
  -Wno-missing-field-initializers -Wno-cast-function-type -Wno-misleading-indentation
  -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A00000B
)
link=(
  -static -municode -mwindows
  -Wl,--gc-sections,--dynamicbase,--nxcompat,--high-entropy-va
  -Wl,-u,_load_config_used  # in main.cpp. Nothing calls it, so it would go
)
libs=(
  d2d1 dwrite ole32 oleaut32 windowscodecs shlwapi bcrypt crypt32 dnsapi winhttp ws2_32
  dwmapi shcore uiautomationcore gdi32 shell32 uuid advapi32 iphlpapi
)
if [ "$kind" = debug ]; then
  flags+=(-DDEBUG -O1 -g)
  files+=(test/remote.cpp)
else
  # without the last one, -Os needs something the library does not have
  flags+=(-Os -ffunction-sections -fdata-sections -fno-ident -fno-declone-ctor-dtor)
  link+=(-s)
fi

rm -rf "$out"
mkdir -p "$out"
read -r name number <<<"${SHLORP_VERSION:-$(cat ../VERSION)}"
printf '#define SHLORP_VERSION "%s"\n#define SHLORP_BUILD %s\n' "$name" "$number" >build/number.h

$gcc-windres -Ibuild shlorp.rc -O coff -o "$out/res.o"
pids=()
for f in "${files[@]}"; do
  o=${f#../}  # both folders have an input.cpp
  $gcc-g++ "${flags[@]}" -c "$f" -o "$out/${o//\//-}.o" &
  pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
$gcc-g++ "${link[@]}" "$out"/*.o -o "$out/Shlorp.exe" "${libs[@]/#/-l}"

[ "$kind" = release ] && cp "$out/Shlorp.exe" build/Shlorp.exe
wc -c "$out/Shlorp.exe"
