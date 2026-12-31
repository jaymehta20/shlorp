#!/usr/bin/env python3
"""Gives the testers on Google Play a new version: play.py Shlorp.aab 13, with a token of Google in TOKEN.
Does nothing when they have that build already, or while Google still reviews the one before."""

import html, json, os, re, sys, urllib.error, urllib.request
from pathlib import Path

API = 'https://androidpublisher.googleapis.com'
APP = '/androidpublisher/v3/applications/app.shlorp/edits'
TRACK = 'alpha'  # what the API calls the closed test


class Refused(Exception):
    pass


def call(method, path, body=None):
    file = isinstance(body, bytes)
    request = urllib.request.Request(
        API + path,
        method=method,
        data=body if file or body is None else json.dumps(body).encode(),
        headers={
            'Authorization': f'Bearer {os.environ["TOKEN"]}',
            'Content-Type': 'application/octet-stream' if file else 'application/json',
        },
    )
    try:
        with urllib.request.urlopen(request, timeout=300) as answer:
            return json.loads(answer.read() or '{}')
    except urllib.error.HTTPError as error:
        raise Refused(f'{method} {path}: {error.code} {error.read().decode()}') from None


def news(page):
    """The newest part of What's new, as many whole paragraphs as fit in the 500 characters of Play."""
    newest = re.search(r'<h2>.*?(?=<time|</main>)', page, re.S)[0]
    text = ''
    for part in re.findall(r'<(?:h2|p)>(.*?)</(?:h2|p)>', newest, re.S):
        longer = f'{text}\n\n{" ".join(html.unescape(part).split())}'.strip()
        if len(longer) > 500:
            break
        text = longer
    return text


def publish(bundle, build, text):
    edit = f'{APP}/{call("POST", APP)["id"]}'
    track = call('GET', f'{edit}/tracks/{TRACK}')
    there = [int(code) for r in track.get('releases', []) for code in r.get('versionCodes', [])]
    if max(there, default=0) >= build:
        return f'Google Play has build {build} already'
    uploaded = call('POST', f'/upload{edit}/bundles?uploadType=media', bundle)['versionCode']
    if uploaded != build:
        raise SystemExit(f'this file is build {uploaded}, not {build}')
    language = call('GET', f'{edit}/details')['defaultLanguage']
    release = {
        'versionCodes': [str(build)],
        'status': 'completed',
        'releaseNotes': [{'language': language, 'text': text}],
    }
    call('PUT', f'{edit}/tracks/{TRACK}', {'track': TRACK, 'releases': [release]})
    try:
        # by default a new version throws the running review away, and with many versions none gets through
        call('POST', f'{edit}:commit?changesInReviewBehavior=ERROR_IF_IN_REVIEW')
    except Refused as error:
        if 'CHANGES_ALREADY_IN_REVIEW' not in str(error):
            raise
        return f'Google still reviews an older version, so build {build} waits until tomorrow'
    return f'Build {build} is on its way to the testers, after a review by Google'


if __name__ == '__main__':
    page = Path(__file__).resolve().parent.parent / 'site/new.html'
    print(publish(Path(sys.argv[1]).read_bytes(), int(sys.argv[2]), news(page.read_text())))
