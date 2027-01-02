# Shlorp protocol, version 2

Every device listens on TCP and announces `_shlorp._tcp` over Bonjour: the service name is the device's name,
TXT `v` = 2, `id` = 32 hex characters, `k` = kind. Kinds: 1 Mac, 2 Windows or Linux, 3 phone.
Older versions refuse any other kind, so a new sort of computer says 2.
A name loses control characters, line separators and the letters that turn the writing direction (the joiner inside an
emoji stays) and the spaces around it, and is cut to 40 letters and 120 bytes, by who sends it and by who reads it.
Every device has a 16-byte id and a P-256 identity key, made once. All your devices know each other's id and
public key (the roster) and connect directly to each other. There is no server and no main device.
Every message is a 4-byte big-endian length, then the body. Until the other side has proved who it is,
512 bytes at most (64 KB while the numbers are compared, for ROSTER). After that, 64 MB of clip plus 1 KB.
It has 5 seconds to send a HELLO that is right, also while pairing. Of 16 connections that have not, the oldest closes.
Keys are P-256 (65-byte uncompressed points). HKDF and hashes use SHA-256. Ids and nonces are 16 bytes.

## Who calls whom

A phone calls a computer. Between two of the same sort, the lower id calls. The one that is called can ask for a
call by connecting, sending `13 | id` (hex 13) and hanging up. That proves nothing and only makes the other try now.
When no call comes within 3 seconds and the other is still on the network, the called one calls itself, with `12` below:
a firewall keeps calls out, but lets them leave. It stops as soon as the other gets through.
If the other still has a session with that id, it sends PING, and closes the session after 3 seconds without a sound.
When it hears nothing for 0.7 seconds, it calls again, or sends `13`, while the old session still exists.

## Over Bluetooth

A person can switch on a second way, for text only, for when a phone and a computer are near but not on the same Wi-Fi.
The computer opens an L2CAP channel (LE, without Bluetooth's own encryption, since we have ours) and, while one of its phones is away, advertises one service UUID:
`"shlorp2a" (8 bytes) | first 6 bytes of SHA256(computerId | day) | PSM (2)`, where `day` is a 4-byte count of days since 1970 in UTC.
So only somebody who knows the id can recognise the computer, and it has another name every day. The phone accepts yesterday and tomorrow too.
The phone looks for a few seconds at a time, and calls. The channel then carries a session, the same as over TCP. Pairing and `13` are refused.
A clip over 64 KB waits until there is Wi-Fi, and smaller ones go past it. No ACK in 5 seconds plus 1 second per 5000 bytes closes the
connection. An address learned over the network stays as it was. As soon as TCP works again, that session replaces this one.

## Pairing (only while the called device shows its "add a device" screen)

1. caller: `11 | callerId`
2. called: `commit = SHA256(calledPub | calledNonce)`, or the single byte `00` if it is not adding devices
3. caller: `callerPub | callerNonce`
4. called: `calledId | calledPub | calledNonce`. The caller checks the commitment.

`transcript = SHA256(callerId | commit | callerPub | callerNonce | calledId | calledPub | calledNonce)`
`pairSecret = HKDF(ecdh, transcript, "shlorp2 pair")`
`code = HKDF(ecdh, transcript, "shlorp2 code", 4 bytes) mod 1000000`

After step 4 the caller could work out the code, hang up, and try again until it fits. So the called one takes five tries
in a minute, and then answers `00`.

These are throwaway keys. Both sides send HELLO (which carries the identity key), and both screens show the code.
Each side sends CONFIRM after its user confirms. A side that has both CONFIRMs sends ROSTER, and remembers the other
when it has the other's ROSTER. If that says one of the two was removed earlier, nothing is remembered, and the removed
one starts clean and can pair again; both do if both were removed. Then a session starts. If two devices call each other at once, the call from the lower id counts.
Only one attempt at a time gets as far as the code. Choosing a device ends the one of somebody who asked meanwhile,
and an attempt that was overtaken stops after HELLO.

## Session

1. caller: `12 | callerId | callerEphemeral`
2. called: `calledEphemeral`, or the single byte `00` if it does not know this device

`transcript = SHA256(callerId | callerEphemeral | calledId | calledEphemeral)`
`pairSecret = HKDF(ecdh of the two identity keys, callerId | calledId, "shlorp2 pair")`

## Encrypted messages (both modes)

Keys: `HKDF(ecdh | pairSecret, transcript, "shlorp2 caller>called")` and `"shlorp2 called>caller"`, where `ecdh` is
of the throwaway keys. AES-256-GCM, nonce = 4 zero bytes and an 8-byte message counter per direction.
Plaintext is one kind byte and a body:

| Kind | Body |
|---|---|
| 1 HELLO | kind (1), listening port (2), identity key (65), device name in UTF-8. Sent first by both sides, proves the key. |
| 2 CLIP | clip id (16), age in milliseconds (4), type (1 = UTF-8 text, 2 = image file: PNG, JPEG, WebP, HEIC, 3 = any other file, 4 = several files, 5 = files that are only offered), bytes. Type 3 starts with its name: length (1), UTF-8. Type 4 is for each file: name length (1), name, size (4), bytes. Type 5: see below |
| 3 ACK | clip id |
| 4 CONFIRM | empty, pairing only |
| 5 PING / 6 PONG | empty. PING with one byte `1`, from a phone to a computer: "send me a PING every 4 minutes while somebody uses you". PING with one byte `2`, from everyone, right after ROSTER: "I take files", with one byte `6`: "also several at once", and with one byte `7`: "also an offer". PING with byte `3` or `4`, from a phone: "somebody looks at me", or "not any more". PING with byte `5`, from a computer to a phone that said `3`: only to keep its Wi-Fi awake, every 100 ms around a copy |
| 7 ROSTER | entries: `1`, id (16), kind (1), identity key (65), port (2), host length (1), host, name length (1), name; or `0`, id (16) for a removed device |
| 8 GET | clip id (16), ticket (16), key (32), first piece that is missing (4), port (2) |
| 9 FILES | ticket (16), port (2), and for each file or folder: path length (2), path in UTF-8, size (8), changed in milliseconds since 1970 (8). Without any: it is not there any more |
| 10 END | ticket (16), why (1): 0 all of it is here, 1 somebody stopped it |

A clip goes from the device it was copied on straight to each other device; nobody passes it on. It stays queued
per device until that device's ACK arrives, one at a time: first the clips whose wire size is at most 256 KB (an offer
counts as small), newest first, then the larger ones, newest first. The same id can arrive twice after a lost ACK:
answer it, but do not add it again. No ACK in 5 seconds plus 4 seconds per MB closes the connection, but not while
something has come in during the last 3 seconds: the ACK can be behind a big clip. An empty clip is never sent.
A clip was copied its age before its first byte arrived (not its last: a photo can take seconds).
A clip that is older than the newest one a device already has goes in its history, not on its clipboard. The same goes
for one from a computer that was copied more than 5 minutes before it arrived: by then nobody is waiting for it.

Older versions hang up on types 3 and 4. So a file waits until the other side has said that it takes files, or several,
and other clips go past it. A file without bytes or without a name is refused. Type 4 has 2 to 500 files, of which some
can be empty but not all, and its 64 MB count the names too. Two with the same name, whatever the capitals: the later
one gets a number. The receiver never trusts the name: letters that turn the
writing direction go, control characters and `/\:*?"<>|` become `_`, spaces in front and dots and spaces at the end go,
an empty one becomes `File`, and it is cut to 180 bytes, keeping an extension of up to 20. Without one, dots and spaces
at the new end go too.
A new session from the same device replaces the old one, but only after its HELLO has been checked.

Both sides send ROSTER when a session starts and whenever theirs changes. Unknown members are added, a known id never
changes its key, and removed wins for good: a removed id never comes back. A device that was just removed still has its
connection for a moment, to hear so, and nothing it says counts any more. A ROSTER over 64 KB is refused, and after 1000
removed ids only those of devices one knows are added. A damaged ROSTER changes nothing. A device that reads that it was removed itself
forgets everyone and takes a new id and key.

## Offers

Files that somebody copies on a computer are not sent but offered, whatever their size, to a device that has said `7`.
So are, from any device, over 64 MB, over 500 files, or a folder. An offer never goes over Bluetooth. Type 5 of CLIP is:
size of everything (8), how many things were copied (2), flags (1), name length (1), name of the first. Flag 1: the
first is a folder. Flag 2: somebody pressed Send. An offer is acknowledged and queued like any other clip. The bytes
only go when somebody asks for them. The receiver does that by itself with flag 2, and for what a phone offers, because
there too somebody chose to send it. Older versions do not know flag 2, and show it with a Get button.

The first PONG of a session comes after everything the other side said at the start. Until then files wait. A device
that has not said `7` by then is an older one, and gets files up to 64 MB and 500 as types 3 and 4, like before.

When somebody presses Send for files of up to 64 MB and 500, they go as a new clip of type 3 or 4. The receiver then
takes away an offer from the same device with the same first name, count and size, if it has not asked for it.

1. The one who wants it sends GET with a new random ticket and a new random AES-256 key.
2. The other looks at the disk and sends FILES. Folders end with `/`, and a path has `/` between its names. Links
   are left out.
3. The side that called for the session opens four TCP connections to the other, called lanes. So they get through
   the same firewalls. The port is the one in GET or FILES, from the side that is called, and 0 from the side that
   calls. The first and only message on a lane in the clear is `14 | ticket` (hex 14), with its length in front.
4. All the files, one after the other, are one long line of bytes, cut in pieces of 512 KB. Only the last one is shorter.
   Each lane takes the next piece that has not gone: number (4), then AES-256-GCM of it with its tag. The nonce is
   4 zero bytes and the number in 8 bytes, and a piece goes once at most with a key.
5. The receiver hangs up when it has everything, and sends END. The sender never hangs up first, or the last bytes could
   get lost.

When a lane breaks, or nothing came for 8 seconds, the receiver starts again at 1 with the first piece that is
missing, as often as it takes, also when the session itself was gone in between. If the list is not the same any
more, something changed there, and it starts from the beginning, twice at most. A GET gets its answer in the same
session, so when that one is over before FILES came, the receiver asks again. Looking at the disk can take as long as
it needs. Only the first FILES for a ticket counts. When one side removes the other, both end it at once. The sender looks at the size and the
date of a file after reading from it, and hangs up when they changed. A ticket is good for one try, and for 16 lanes
at most.

The receiver trusts no path. Each name in it goes through the same rules as the name of a file above, so none leads
out of the folder, and two that are the same get a number. It checks that there is room, writes everything in a
hidden folder next to where it will be, and gives it its real name when all of it is there. Nothing that is there
already is ever replaced.
