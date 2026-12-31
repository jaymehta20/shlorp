# Security

Shlorp sees what you copy, so please tell me when something is wrong with it.

**[Report it privately](https://github.com/jaymehta20/shlorp/security/advisories/new)**, not in an
issue. Only I can read it there. You hear back within a few days, and once it is fixed you are named in
the release, if you like. Only the newest version gets fixes: the apps update themselves.

## What Shlorp promises

- Only devices you connected by comparing six digits get your copies, or can send you any.
- What goes between them is encrypted, and somebody on the same Wi-Fi can neither read nor change it.
- Nothing goes through a server, and an update only installs when our key signed it.
- What a password manager marks as secret is never sent or kept. Card numbers and known keys only leave
  when you send them, and are never written to the disk.

How that works is in [`PROTOCOL.md`](PROTOCOL.md).

## What it does not

- Protect you from a device you connected yourself. It gets your copies, and can bring in others, because
  you only connect a new device to one of yours. All of them are in the list, so remove what you do not know.
- Ask before another app on your phone shares a text through Shlorp. That is what the share sheet does.
- Protect you from a program that already runs as you. It can read your clipboard anyway, and the keys
  and the history of Shlorp too.
- Know a password that nothing marks as one. It looks like any other word.
- Hide that you use Shlorp: other devices on the same Wi-Fi can see that it is there, and its name.
