#!/usr/bin/env python3
"""A new version of all three apps, in one go: ./release.py 0.2   (without a number: builds the version that is in ../VERSION again)
Puts Shlorp.dmg, .zip (the Mac's update), .apk, .exe and the signed latest.txt in ../site/public. Nothing goes online: that is a separate step.
Needs the keys in ~/.shlorp-release. Losing them means nobody can be updated any more, so keep a copy somewhere safe."""

import hashlib, plistlib, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from sign import public, sign

here = Path(__file__).resolve().parent
root = here.parent
out = root / 'site/public'
key = str(Path.home() / '.shlorp-release/update.pem')
SITE = 'https://getshlorp.vercel.app'


def run(*cmd, at=root):
    r = subprocess.run([str(c) for c in cmd], cwd=at, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f'{" ".join(map(str, cmd))}\n{r.stdout[-3000:]}{r.stderr[-3000:]}')
    return r.stdout


def mac(tmp):
    run('./build.sh', at=root / 'mac')
    app = root / 'mac/build/Shlorp.app'
    run('codesign', '--verify', '--strict', app)
    if (
        'certificate leaf'
        not in subprocess.run(['codesign', '-dr', '-', app], capture_output=True, text=True).stdout
    ):
        raise SystemExit('the Mac app is not signed with our certificate')
    info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
    assert (info['CFBundleShortVersionString'], info['CFBundleVersion']) == (name, str(build))
    run('ditto', '-c', '-k', '--keepParent', app, tmp / 'Shlorp.zip')
    run(
        'uvx',
        '-q',
        'dmgbuild',
        '-s',
        here / 'dmg.py',
        '-D',
        f'app={app}',
        '-D',
        f'window={here / "window.png"}',
        'Shlorp',
        tmp / 'Shlorp.dmg',
    )


def android(tmp):
    run('./gradlew', '-q', 'testDebugUnitTest', 'assembleRelease', at=root / 'android')
    apk = root / 'android/app/build/outputs/apk/release/app-release.apk'
    tools = sorted((Path.home() / 'Library/Android/sdk/build-tools').iterdir())[-1]
    assert f"versionCode='{build}' versionName='{name}'" in run(
        tools / 'aapt2', 'dump', 'badging', apk
    )
    if 'CN=Shlorp' not in run(tools / 'apksigner', 'verify', '--print-certs', apk):
        raise SystemExit('the APK is not signed with our key')
    shutil.copy(apk, tmp / 'Shlorp.apk')


def windows(tmp):
    run('./build.sh', at=root / 'win')
    exe = root / 'win/build/Shlorp.exe'
    assert name.encode('utf-16-le') in exe.read_bytes()
    shutil.copy(exe, tmp / 'Shlorp.exe')


version = root / 'VERSION'
before = version.read_text()
name, build = before.split()
build = int(build)
if len(sys.argv) > 1:
    if not re.fullmatch(r'\d+(\.\d+){1,2}', sys.argv[1]):
        raise SystemExit(__doc__)
    name, build = sys.argv[1], build + 1
for f in (
    'mac/Sources/Core/Update.swift',
    'android/app/src/main/kotlin/Update.kt',
    'win/version.h',
):
    if public(key) not in (root / f).read_text():
        raise SystemExit(f'{f} has another key, so it would refuse this update')
version.write_text(f'{name} {build}\n')
try:
    with tempfile.TemporaryDirectory() as t, ThreadPoolExecutor() as pool:
        t = Path(t)
        for job in [pool.submit(f, t) for f in (mac, android, windows)]:
            job.result()
        lines = ''
        for platform, file in (
            ('mac', 'Shlorp.zip'),
            ('android', 'Shlorp.apk'),
            ('windows', 'Shlorp.exe'),
        ):
            b = (t / file).read_bytes()
            digest = hashlib.sha256(b).hexdigest()
            lines += f'{platform} {build} {name} {len(b)} {digest} {SITE}/{file}\n'
        (t / 'latest.txt').write_bytes(sign(lines.encode(), key))
        for f in t.iterdir():
            shutil.copy(f, out / f.name)
            print(f'{f.stat().st_size:>9,}  site/public/{f.name}')
except BaseException:
    version.write_text(before)
    raise
print(f'Shlorp {name} ({build}) is ready. It is not online yet.')
