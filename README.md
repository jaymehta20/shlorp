<p align="center">
  <a href="https://getshlorp.vercel.app"><img src="design/icon/icon-1024.png" width="96" alt=""></a>
</p>

<h1 align="center">Shlorp</h1>

<p align="center">Copy here, paste there.</p>

<p align="center">
  <a href="https://getshlorp.vercel.app"><strong>Website</strong></a> ·
  <a href="https://getshlorp.vercel.app/Shlorp.dmg">Mac</a> ·
  <a href="https://getshlorp.vercel.app/Shlorp.exe">Windows</a> ·
  <a href="https://getshlorp.vercel.app/Shlorp.deb">Linux</a> ·
  <a href="https://getshlorp.vercel.app/Shlorp.apk">Android</a> ·
  <a href="https://getshlorp.vercel.app/new">What’s new</a>
</p>

![A copy on the Mac lands on the phone](design/readme.png)

Shlorp syncs your clipboard between Mac, Windows, Linux and Android, straight over your own Wi-Fi. Text,
links, pictures and files. No account, no server, no ads, and each app is 1 to 2 MB.

Not sure it is the right one? [Shlorp next to KDE Connect, LocalSend, Phone Link and others](https://getshlorp.vercel.app/clipboard-sync-apps).

> **Alpha.** It works, but expect a rough edge now and then.

## Install

You need it on at least two devices.

| | |
|---|---|
| **Mac**, macOS 14, Apple silicon | [Shlorp.dmg](https://getshlorp.vercel.app/Shlorp.dmg), or in Terminal: `curl -fsSL https://getshlorp.vercel.app/install.sh \| sh` |
| **Windows** 10 or 11 | [Shlorp.exe](https://getshlorp.vercel.app/Shlorp.exe) |
| **Linux**, Intel or AMD | [Shlorp.deb](https://getshlorp.vercel.app/Shlorp.deb) for Ubuntu and Debian, [Shlorp.rpm](https://getshlorp.vercel.app/Shlorp.rpm) for Fedora |
| **Android** 10 | [Shlorp.apk](https://getshlorp.vercel.app/Shlorp.apk) |

Apple and Microsoft don’t know Shlorp yet, so a Mac and a Windows PC warn you once.
[What to click](https://getshlorp.vercel.app/#questions). After that it updates itself. The only real
downloads are on **getshlorp.vercel.app** and in the
[releases](https://github.com/jaymehta20/shlorp/releases) here.

## Use

1. Open Shlorp on both. If the two show the same six digits, press Connect.
2. Copy something on a computer, and paste it on the others. From a phone it takes one tap: the button in
   quick settings, the text menu, the share sheet or the app.
3. Everything you copied is one shortcut away: ⌃⌘V on a Mac, Win Alt V on Windows, Super Alt V on
   Linux. Type to search, Enter to copy, Space to see it big.

## What happens to your copies

They go from one device to the other, encrypted, and nowhere else. The last 100 stay on your device. What
a password manager marks is never sent, and card numbers and keys only when you say so. How that works is
in [`PROTOCOL.md`](PROTOCOL.md), and what it does and does not protect you from in
[`SECURITY.md`](SECURITY.md).

## Help make it better

Tell me [what is broken](https://github.com/jaymehta20/shlorp/issues/new/choose), or
[what you miss](https://github.com/jaymehta20/shlorp/discussions). How to build it, and what to know before
a pull request, is in [`CONTRIBUTING.md`](CONTRIBUTING.md).

## Licence

The code is [MIT](LICENSE). The name Shlorp, the husky and the icon are not part of that: if you publish
your own version, give it your own name and face, so nobody mistakes it for this one.

Thanks to [Google Sans Flex](https://github.com/google/fonts/tree/main/ofl/googlesansflex),
[Phosphor](https://phosphoricons.com) and Stageshow by Benji Taylor. Their licences are in
[`THIRD-PARTY.md`](THIRD-PARTY.md).
