#!/bin/bash
# A small Linux machine with Wine in it, to try the Windows app on a Mac. The first time takes
# about 3 minutes. Needs: brew install colima docker
# When you are done: colima stop. To remove all of it: colima delete
set -euo pipefail
cd "$(dirname "$0")/.."

DOCKER_CONFIG=$(mktemp -d)
export DOCKER_CONFIG DOCKER_HOST=unix://$HOME/.colima/default/docker.sock
if ! colima status 2>/dev/null; then
  colima start --vm-type vz --vz-rosetta --cpu 4 --memory 4 --disk 20 --mount "$(cd .. && pwd):w"
fi

if ! docker image inspect shlorp-wine >/dev/null 2>&1; then
  docker build -q -t shlorp-wine - <<'DOCKERFILE'
FROM --platform=linux/amd64 debian:trixie
RUN apt-get update -qq \
  && apt-get install -y -qq --no-install-recommends wine wine64 xvfb xauth openbox procps \
  && rm -rf /var/lib/apt/lists/*
DOCKERFILE
fi

# Two screens, because the tests run two PCs.
screens='for d in 8 9; do Xvfb :$d -screen 0 1440x900x24 >/dev/null 2>&1 & done; sleep infinity'
docker rm -f wine >/dev/null 2>&1 || true
docker run -d --name wine --platform linux/amd64 --network host \
  -e DISPLAY=:9 -e WINEDEBUG=-all -e LANG=C.UTF-8 -v "$PWD:/w" shlorp-wine sh -c "$screens" >/dev/null

docker exec -i wine sh >/dev/null 2>&1 <<'SETUP'
wineboot -i
explorer='HKCU\Software\Wine\Explorer'
wine reg add "$explorer" /v Desktop /d Default /f
wine reg add "$explorer\Desktops" /v Default /d 1440x900 /f
wineserver -w
SETUP
echo ready
