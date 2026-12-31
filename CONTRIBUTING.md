# Contributing

Thank you for looking. Shlorp is made by one person, so a small change is much easier to take than a
big one.

- **Something is broken:** [open an issue](https://github.com/jaymehta20/shlorp/issues/new/choose). A small
  fix can come right away as a pull request.
- **An idea, or something bigger:** talk about it first in
  [Discussions](https://github.com/jaymehta20/shlorp/discussions). Shlorp stays small and simple on
  purpose, so the answer can be no, and that is better before the work than after it.
- **A security problem:** [privately](SECURITY.md), please.

One thing per pull request. Say how you tried it, with a picture when it looks different. What you send
is under the [MIT licence](LICENSE), like the rest.

[`NOTES.md`](NOTES.md) is how it works inside, and why. [`PROTOCOL.md`](PROTOCOL.md) is how the devices
talk: a change there has to work with every app, and with the versions people already have.

## What is where

| | |
|---|---|
| [`mac/`](mac) | Swift and SwiftUI. macOS 14, Apple silicon |
| [`android/`](android) | Kotlin and Compose. Android 10 |
| [`win/`](win) | C++ and Direct2D, built on a Mac. Windows 10 |
| [`linux/`](linux) | C++ and GTK 3. Ubuntu 22.04, or as new |
| [`pc/`](pc) | What the Windows and the Linux app share |
| [`site/`](site) | The website |
| [`release/`](release) | Makes and signs a new version of all the apps |
| [`shared/`](shared) | The font and the husky, used by every app |
| [`design/`](design) | The icon, and the scripts that make its pictures |
| [`test/`](test) | What the tests of all the apps share |

## Build

On a Mac, with Xcode, the Android SDK and [Bun](https://bun.sh).

```sh
mac/build.sh                                  # mac/build/Shlorp.app
win/build.sh                                  # win/build/Shlorp.exe, needs: brew install mingw-w64
android/gradlew -p android assembleRelease    # android/app/build/outputs/apk/release
cd site && bun install && bun run dev
```

`mac/install.sh` builds the Mac app and puts it in Applications. The Linux app is built on Linux:
`linux/needs.txt` has the packages for Ubuntu, and `linux/build.sh` does the rest.

## Test

```sh
cd mac && swift test
android/gradlew -p android testDebugUnitTest
mac/build.sh debug && bun mac/test/drive.ts photo.jpg    # the real app, with its own clipboard
```

There are more, for several devices, Windows, Linux and updates: see [`NOTES.md`](NOTES.md#tests).

## Format

```sh
swift format -i -r mac/Sources mac/Tests
ktfmt --kotlinlang-style android/app/src
clang-format -i win/*.{cpp,h} win/test/*.cpp
bunx prettier --write .
uvx ruff format .
```

## A new version

Only for the maintainer.

```sh
release/tag.sh 0.7.0-alpha.1
```

That raises `VERSION` and pushes a tag. GitHub then tests, builds and signs all the apps, keeps them as a
[release](https://github.com/jaymehta20/shlorp/releases), and puts them online. From then on everybody's
app updates. The signing keys are not in this repository and must never be. See
[`NOTES.md`](NOTES.md#updates-release).
