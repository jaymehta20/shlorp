#!/usr/bin/env python3
"""Builds and signs the apps, in the version that is in ../VERSION. GitHub does this for every new version (see tag.sh).
Linux has to be there already, from ../linux/package.sh on an Ubuntu 22.04 with an Intel processor.
Puts Shlorp.dmg, .zip (the Mac's update), .apk, .exe, .deb, .rpm, .linux (its update) and the signed latest.txt in ../site/public. Nothing goes online: that is a separate step.
Needs the keys in ~/.shlorp-release. Losing them means nobody can be updated any more, so keep a copy somewhere safe."""

import hashlib, os, plistlib, shutil, subprocess, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from sign import public, sign

here = Path(__file__).resolve().parent
root = here.parent
out = root / 'site/public'
keys = Path.home() / '.shlorp-release'
key = str(keys / 'update.pem')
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
    leaf = run('codesign', '-dr', '-', app).split('H"')[1].split('"')[0]
    if leaf not in (out / 'install.sh').read_text():
        raise SystemExit('install.sh knows another certificate, so it would refuse this app')
    info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
    assert (info['CFBundleShortVersionString'], info['CFBundleVersion']) == (name, str(build))
    run('ditto', '-c', '-k', '--keepParent', app, tmp / 'Shlorp.zip')
    run(
        'uvx',
        '-q',
        '--exclude-newer',
        '2026-12-01',  # also for what it needs itself
        'dmgbuild@2.0.0',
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
    run('./gradlew', '-q', 'assembleRelease', 'bundlePlay', at=root / 'android')
    apk = root / 'android/app/build/outputs/apk/release/app-release.apk'
    tools = sorted((Path.home() / 'Library/Android/sdk/build-tools').iterdir())[-1]
    assert f"versionCode='{build}' versionName='{name}'" in run(
        tools / 'aapt2', 'dump', 'badging', apk
    )
    # Up to 0.4.0-alpha.4 the app had another key, of a kind that Google Play refuses. The old key vouches
    # for the new one here, or Android would not update those apps. 28: also on Android 10 to 12.
    os.environ['SHLORP_PASSWORD'] = (keys / 'password').read_text().strip()
    password = '--ks-pass', 'env:SHLORP_PASSWORD'
    old = '--ks', keys / 'android.jks', *password
    new = '--ks', keys / 'android-play.jks', *password
    vouch = '--lineage', keys / 'android.lineage', '--rotation-min-sdk-version', '28'
    signer = tools / 'apksigner'
    signed = tmp / 'Shlorp.apk'
    run(
        signer,
        'sign',
        *vouch,
        '--v4-signing-enabled',
        'false',
        '--out',
        signed,
        *old,
        '--next-signer',
        *new,
        apk,
    )
    run(signer, 'verify', signed)
    if run(signer, 'lineage', '--in', signed, '--print-certs').count('CN=Shlorp') != 2:
        raise SystemExit('the APK is not signed with our two keys')


def windows(tmp):
    run('./build.sh', at=root / 'win')
    exe = root / 'win/build/Shlorp.exe'
    assert name.encode('utf-16-le') in exe.read_bytes()
    shutil.copy(exe, tmp / 'Shlorp.exe')


def linux(tmp):
    made = root / 'linux/build'
    program = (made / 'shlorp').read_bytes()
    if program[:4] != b'\x7fELF' or program[18] != 0x3E or name.encode() not in program:
        raise SystemExit('linux/build/shlorp is not this version for Intel processors')
    shutil.copy(made / 'shlorp', tmp / 'Shlorp.linux')
    for package in 'Shlorp.deb', 'Shlorp.rpm':
        shutil.copy(made / package, tmp / package)


name, build = (root / 'VERSION').read_text().split()
build = int(build)
for f in (
    'mac/Sources/Core/Update.swift',
    'android/app/src/main/kotlin/Update.kt',
    'pc/update.h',
):
    if public(key) not in (root / f).read_text():
        raise SystemExit(f'{f} has another key, so it would refuse this update')
with tempfile.TemporaryDirectory() as t, ThreadPoolExecutor() as pool:
    t = Path(t)
    for job in [pool.submit(f, t) for f in (linux, mac, android, windows)]:
        job.result()
    lines = ''
    for platform, file in (
        ('mac', 'Shlorp.zip'),
        ('android', 'Shlorp.apk'),
        ('windows', 'Shlorp.exe'),
        ('linux-x86_64', 'Shlorp.linux'),
    ):
        b = (t / file).read_bytes()
        digest = hashlib.sha256(b).hexdigest()
        lines += f'{platform} {build} {name} {len(b)} {digest} {SITE}/{file}\n'
    (t / 'latest.txt').write_bytes(sign(lines.encode(), key))
    for f in t.iterdir():
        shutil.copy(f, out / f.name)
        print(f'{f.stat().st_size:>9,}  site/public/{f.name}')
print(f'Shlorp {name} ({build}) is ready. It is not online yet.')
