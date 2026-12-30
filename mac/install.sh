#!/bin/bash
# Builds Shlorp, puts it in Applications and opens it.
set -euo pipefail
cd "$(dirname "$0")"

./build.sh
pkill -x Shlorp || true
sleep 0.5
rm -rf /Applications/Shlorp.app
ditto build/Shlorp.app /Applications/Shlorp.app
open /Applications/Shlorp.app
