#!/bin/bash
# Puts the website, the downloads and the list of updates online at getshlorp.vercel.app.
# Everybody's apps update from there. First run ../release/release.py, then this.
set -euo pipefail
cd "$(dirname "$0")"

site=https://getshlorp.vercel.app
files=(latest.txt Shlorp.{zip,apk,exe,dmg,linux,deb,rpm})
for file in "${files[@]}"; do
  if [ ! -f "public/$file" ]; then
    echo "public/$file is missing: run ../release/release.py"
    exit 1
  fi
done

env -u VERCEL_TOKEN bun run build >/dev/null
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

# Bing, DuckDuckGo and others look at the pages again at once. The key is not a secret: it only has to
# be on the website too. Google has the sitemap.
pages=$(grep -oE 'https://getshlorp[^<]*' public/sitemap.xml | sed 's/.*/"&"/' | paste -sd, -)
curl -fsS -o /dev/null https://api.indexnow.org/indexnow -H 'Content-Type: application/json' \
  -d "{\"host\":\"${site#https://}\",\"key\":\"7a20517cb89ff34f3bf2a48e28fe9989\",\"urlList\":[$pages]}" || echo "IndexNow did not answer"
