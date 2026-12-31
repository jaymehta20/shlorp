<img src="design/icon/icon-1024.png" width="96" alt="">

# Shlorp

> **Alpha.** It works, but expect a rough edge now and then.

Copy here, paste there. Shlorp puts what you copy on all your devices, straight over your Wi-Fi.
For Mac, Windows, Linux and Android. No account, no server, about 1 MB.

**[getshlorp.vercel.app](https://getshlorp.vercel.app)**, or on a Mac, in Terminal:

```sh
curl -fsSL https://getshlorp.vercel.app/install.sh | sh
```

![A copy on the Mac lands on the phone](design/readme.png)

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
| [`PROTOCOL.md`](PROTOCOL.md) | How the devices find each other and talk |
| [`NOTES.md`](NOTES.md) | How it works inside, and why |

## Build

On a Mac, with Xcode, the Android SDK and [Bun](https://bun.sh).

```sh
mac/build.sh                                  # mac/build/Shlorp.app
win/build.sh                                  # win/build/Shlorp.exe, needs: brew install mingw-w64
android/gradlew -p android assembleRelease    # android/app/build/outputs/apk/release
cd site && bun install && bun run dev
```

`mac/install.sh` builds the Mac app and puts it in Applications.

## Test

```sh
cd mac && swift test
android/gradlew -p android testDebugUnitTest
mac/build.sh debug && bun mac/test/drive.ts photo.jpg    # the real app, with its own clipboard
```

There are more, for several devices, Windows and updates: see [`NOTES.md`](NOTES.md#tests).

## Format

```sh
swift format -i -r mac/Sources mac/Tests
ktfmt --kotlinlang-style android/app/src
clang-format -i win/*.{cpp,h} win/test/*.cpp
bunx prettier --write .
uvx ruff format .
```

## A new version

```sh
release/tag.sh 0.4.0-alpha.2
```

That raises `VERSION` and pushes a tag. GitHub then tests, builds and signs all the apps, keeps them as a
[release](../../releases), and puts them online. From then on everybody's app updates.

The signing keys are not in this repository and must never be. See [`NOTES.md`](NOTES.md#updates-release).

## Licence

[MIT](LICENSE). The font and the kit in `site/kit` have their own.

## Thanks to

- [Google Sans Flex](https://github.com/google/fonts/tree/main/ofl/googlesansflex), SIL Open Font
  License
- [Phosphor](https://phosphoricons.com), the icons, MIT
- Stageshow by Benji Taylor, the kit behind the demos on the website, MIT
