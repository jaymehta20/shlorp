#!/usr/bin/env python3
"""play.py with a pretend Google Play."""

from pathlib import Path
import play


def against(there, commit=None):
    """Publishes build 13 where `there` are the builds on the track, and says what Play was asked."""
    asked = []

    def call(method, path, body=None):
        asked.append((method, path.removeprefix(play.APP), body))
        if path.endswith('/tracks/alpha') and method == 'GET':
            return {'releases': [{'versionCodes': there}]} if there else {'track': 'alpha'}
        if ':commit' in path and commit:
            raise play.Refused(commit)
        return {'id': '7', 'versionCode': 13, 'defaultLanguage': 'en-GB'}

    play.call = call
    return play.publish(b'bundle', 13, 'New'), asked


for there in [], ['5'], ['5', '12']:
    said, asked = against(there)
    assert 'on its way' in said
    assert asked[2][:2] == ('POST', f'/upload{play.APP}/7/bundles?uploadType=media')
    release = asked[4][2]['releases'][0]
    assert release['versionCodes'] == ['13'] and release['status'] == 'completed'
    assert release['releaseNotes'] == [{'language': 'en-GB', 'text': 'New'}]
    assert asked[5][1] == '/7:commit?changesInReviewBehavior=ERROR_IF_IN_REVIEW'

for there in ['13'], ['14']:
    said, asked = against(there)
    assert 'already' in said and len(asked) == 2

assert 'waits' in against(['5'], 'reason: CHANGES_ALREADY_IN_REVIEW')[0]
try:
    against(['5'], '403')
except play.Refused:
    pass
else:
    raise SystemExit('a refusal went by without a word')

page = '<h2>Two &amp; more</h2><p>One\n  line</p><p>{}</p><time>x</time><h2>Old</h2>'
assert play.news(page.format('b' * 400)) == 'Two & more\n\nOne line\n\n' + 'b' * 400
assert play.news(page.format('b' * 500)) == 'Two & more\n\nOne line'
real = play.news((Path(__file__).resolve().parent.parent / 'site/new.html').read_text())
assert 0 < len(real) <= 500 and '<' not in real
print(real)
