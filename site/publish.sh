#!/bin/bash
# Puts the website, the downloads and the list of updates online at getshlorp.vercel.app.
# Everybody's apps update from there. First run ../release/release.py, then this.
set -euo pipefail
cd "$(dirname "$0")"

site=https://getshlorp.vercel.app
files=(latest.txt Shlorp.zip Shlorp.apk Shlorp.exe Shlorp.dmg)
# shortcut: only until the first version with Linux is online
grep -q ^linux- public/latest.txt && files+=(Shlorp.linux Shlorp.deb Shlorp.rpm)
for file in "${files[@]}"; do
  if [ ! -f "public/$file" ]; then
    echo "public/$file is missing: run ../release/release.py"
    exit 1
  fi
done

bun run build >/dev/null
vercel build --prod --yes >/dev/null 2>&1
rm -f .vercel/.env*.local
vercel deploy --prebuilt --prod --yes 2>&1 | grep -oE 'https://[^ "]+' | tail -1

# What people get has to be exactly what we made. For a moment the old files are still there.
same() { curl -sf "$site/$1" | cmp -s - "public/$1"; }
for file in "${files[@]}"; do
  for _ in {1..30}; do
    same "$file" && echo "ok $file" && continue 2
    sleep 2
  done
  echo "$site/$file is not what we made"
  exit 1
done
