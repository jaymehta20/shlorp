#!/bin/bash
# Puts the website, the downloads and the list of updates online at getshlorp.vercel.app.
# Everybody's apps update from there. First run ../release/release.py, then this.
set -euo pipefail
cd "$(dirname "$0")"

site=https://getshlorp.vercel.app
files=(latest.txt Shlorp.zip Shlorp.apk Shlorp.exe Shlorp.dmg)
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

# What people get has to be exactly what we made. A new version needs a moment to be everywhere.
fetch() { curl -sf --retry 10 --retry-all-errors --retry-delay 2 "$site/$1"; }
for file in "${files[@]}"; do
  cmp <(fetch "$file") "public/$file"
  echo "ok $file"
done
