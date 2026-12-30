#!/bin/bash
# A new version of everything: release/tag.sh 0.4.0-alpha.2
# Raises VERSION, commits, tags and pushes. GitHub then tests, builds, signs and publishes it.
set -euo pipefail
cd "$(dirname "$0")/.."

stop() {
  echo "$1" >&2
  exit 1
}
version=${1:-}
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+(-(alpha|beta)\.[0-9]+)?$ ]] || stop "Which version? Like 0.4.0-alpha.2 or 1.0.0"
[ "$(git branch --show-current)" = main ] || stop "Not on main"
[ -z "$(git status --porcelain)" ] || stop "Commit your changes first"
git fetch --quiet --tags origin
[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || stop "Push main first: this is not what is on GitHub"
[ -z "$(git tag --list "v$version")" ] || stop "$version is out already"

read -r _ build <VERSION # apps compare this number, so it only ever goes up
echo "$version $((build + 1))" >VERSION
git commit --quiet --message "Shlorp $version" VERSION
git tag "v$version"
git push --atomic origin main "v$version"
