# Notes

How Shlorp works, and why it is the way it is. How the devices talk to each other is in
[`PROTOCOL.md`](PROTOCOL.md).

## The idea

Copy on one device, paste on all the others. Fast, reliable, about 1 to 2 MB, easy to set up, and
nothing to pay for, by anyone: there is no server.

The camera hole of the phone and the notch of the Mac are two ends of one tube, and the husky
carries things through it.

- **Mac:** the notch is the whole app. It grows to say that something arrived, and grows further
  into a list you can search. On a Mac without a notch the same shape hangs from the menu bar.
- **Windows:** the same shape, from the top edge of the screen.
- **Phone:** the big card is what is on the clipboard, or a file that just came. Its button sends it,
  and so does a swipe up. Opening the app sends nothing by itself. A tap on a row puts that one on the
  clipboard, so it becomes the big card.
- One history, the same everywhere.
- On a computer the list is as tall as what is in it, up to seven copies.
- Colour comes from the copies themselves. Green is only for the main button and good news.
- Nothing animates that people do a hundred times a day: the shortcut, typing, Enter and Esc are
  instant, and after Enter the keyboard is back in your app at once.
  Everything else springs or eases out, and stands still when the system asks for less motion.
- One font, Google Sans Flex, and one icon set, Phosphor. Other scripts come from the system.

## The first five minutes

- **Each device helps you to the other.** A computer shows a code for the camera of a phone
  (`shared/qr.png`, the address of the website), and the phone a link to share. The phone first looks
  for 2.5 seconds, because the other one is often open already.
- **Setup ends when something went there and something came back,** not when two devices are connected.
  You copy on the computer, it falls out of the camera hole, and you send it back. Every step can be
  skipped, and only the first device of a phone or a computer starts it.
- **The quick settings button is learned there,** because it is the fast way from any app. Android puts
  a new button on the last page and has no way to ask for a better place, so the text says where it is.
- **After that one hint at a time** (`Guide.kt`): the notification for files, and after three copies
  sent with the button in the app a faster way. Who uses it or closes it does not see it again.

## Decisions

- **Native everywhere:** Swift on the Mac, Kotlin and Compose on Android, C++ on Windows
  and Linux. Small apps instead of one big framework.
- **No server and no account.** Devices find each other with Bonjour and talk over TCP on the same
  Wi-Fi. When one is away, copies wait for it.
- **Pairing is comparing six digits** on two screens, not a QR code, because two computers have no
  camera to scan it with. The code in the first window only opens the website.
- **A firewall on one side is no problem.** It lets a computer be found but not called, as `ufw` does on
  Ubuntu. Normally the phone calls. When it does not get through within three seconds, the computer calls
  the phone. Only the first pairing has to start on the computer then, and the phone says so.
- **A copy goes to all your devices.** Each device has a switch for that, and a single copy can go
  to a single device. Add a new device to any one of yours and all the others know it. Removing
  works the same way, and a removed device starts clean.
- **Text moves by itself, files move when you say so.** People copy files all day to move them on the
  same computer. Text, links and pictures from a computer go by themselves, also a screenshot.
- **From a phone everything takes one tap,** because Android does not let apps read the clipboard in
  the background: the text menu, the share sheet, the quick settings button, or opening the app. An
  Accessibility service could do it without the tap, but some banking apps refuse to run next to one.
- **A phone is woken before the copy is there.** Its Wi-Fi naps between messages, and a copy then
  waits a tenth of a second for it. So a computer sends it a few bytes every 0.1 s: for a second when
  ⌘ goes down on a Mac, and for five seconds after a copy. Only a phone whose screen is on asks for
  that. While Shlorp is on the screen of the phone, it asks Android for fast Wi-Fi too, which Android
  does not give to an app that is not.
- **Bluetooth is only for text without a shared Wi-Fi, and off until you switch it on,** on the phone
  and on the Mac. It speaks the same protocol over an L2CAP channel. The phone does the looking: six
  seconds when the screen goes on, at most once a minute, and it lets go 30 s after the screen goes
  off, because nobody pastes on a phone that is off. The Mac only calls out while a phone is away.
- **Login codes from text messages need no permission to read messages.** With it, Android would block
  the download from the website, and Google Play would refuse the app. Google's own service tells
  Shlorp that a message with a code came, a notification offers it, and Android shows that one
  message and asks. Only the code goes to your computers. That service listens for five minutes, and
  a phone on a desk sleeps too deeply to ask it again. So a computer that is in use pings a phone
  that wants codes every four minutes, and one that nobody uses lets it sleep. It is
  two taps for every code, and also off until you switch it on.
- **Passwords are never sent.** Password managers mark them, and all the apps respect the mark.
- **What comes in through Apple's Universal Clipboard stays on that Mac,** or two Macs would answer
  each other forever. So a copy from an iPhone does not travel on to Android. And what Shlorp puts on the
  clipboard of a Mac is only for that Mac, or Apple offers it back to where it was copied, and pasting
  there waits up to 22 seconds for a picture that was there all along.
- **Apple takes its offer back after two minutes,** and then macOS puts what was there before on the
  clipboard again, like a new copy. So after such an offer, or when the screen wakes, Shlorp compares:
  what it put there itself has a mark, and of what you copied last it remembers a checksum.
- **A copy that waited while something newer was copied** goes in the history, not on the clipboard.
- **What comes late does not surprise you.** A copy from a computer that is over five minutes old when
  it arrives goes in the history too, without a card, a notch or your clipboard.
- **Files have two buttons, the same everywhere.** Copying them on a computer only shows their name on
  the other devices, without any news. **Get** is there: on a computer Enter gets them, puts them in
  Downloads and on the clipboard, and closes the list. **Send** is where they were copied, with ⌘ or
  Ctrl Enter, and to one device in the menu of the row. Then they come by themselves, and a phone that
  is closed says so, without a sound. There is no limit but the disk. What is cut on Windows or Linux stays.
- **Up to 64 MB and 500 files, Send takes the short way,** in one message. A computer puts them in a
  temporary folder, marked as downloaded, and on the clipboard, and deletes them when something else
  is copied. A phone shows them with Open and Save, and leaves its clipboard alone.
- **Sharing from a phone asks for which device** when you have more than one. A tap sends at once, and
  the sheet stays a moment for a second tap. The fast ways do not ask: the text menu, quick settings,
  and a device that Android shows in the share sheet itself.
- **A device with an older version,** before 0.8, gets files by itself, up to 64 MB, as it always did.
- **It goes on where it was** after the Wi-Fi was gone or a laptop slept, and never starts over unless
  the file changed. It takes four connections of its own, so a text never waits behind a film.
- **An offer is not kept after a restart,** because the files may be gone by then. Android 10 cannot
  write to Downloads the way this needs, so files go there by themselves, up to 64 MB,
  and a copy that is too big waits.
- **Only one place shows how far it is:** the row in the list, and a small ring next to the notch on a
  Mac. Windows and Linux have no ring: it would cover the title bar of a window for minutes.
- **A copy that is good for one more thing gets one button:** Open, Mail, Call, Maps or Calendar. It
  only offers, never does it by itself, and there is no button when it is not clear. All of it is
  found on the device. Windows and Linux know links and email addresses, and nothing else yet.
- **Keys and card numbers stay where they are.** Shlorp knows the keys of the big services by how they
  begin, and card numbers by their check digit. The list shows dots and the last four, they are only
  sent when you say so, and leave the list after ten minutes. So does a login code from a phone.
  A password looks like any other word, so only the mark of a password manager tells.
- **Links lose what only follows you** (`utm_`, `fbclid` and the like) in the list and on the other
  devices. The clipboard you copied to is left alone.
- **Deleting a copy is only for that list.** The other devices keep theirs, and the clipboard too.
- **Space shows a copy big,** all of a text, a photo or the names of the files, and the arrows go on to
  the next one. In the search it is a space as soon as something is typed. Only on computers: on a phone
  the big card does that.
- **The history is still there after a restart.** It holds 100 copies or 128 MB, and one copy can be
  64 MB. Every copy is a file of its own that is gone as soon as the copy leaves the list. Keys, card
  numbers and login codes never get there. On a computer the files are sealed with a key made from the
  one of the device. That key is on the same disk, in a file only its user can read, so this helps
  against who finds only the files, and not against a program that runs as you. On a phone Android
  encrypts everything an app keeps, and no other app can read it. No backup of the Mac or the phone
  takes the history with it. Which clips still wait for which device is kept too: only their
  ids, sealed the same way, and for 24 hours at most.

## Mac (`mac/`)

- `Sources/Core` is keys, connections, pairing, the waiting line and the history. `Device.swift` is
  who is yours, `Link.swift` the connections, `Shelf.swift` the history on the disk. `Big.swift` is
  something big on the disk, `Carry.swift` how it gets there and `Lane.swift` its connections.
  `Sources/Shlorp` is the clipboard, the notch and the views. `Sources/PhoneSide` and `fakephone`
  are a pretend phone for the tests.
- `Smart.swift` in Core is what a text is, and the one in Shlorp what to offer for it. The examples in
  `test/copies.txt` are shared by the tests of all the apps.
- Searching also finds words in pictures. Reading them takes over 100 MB, so the app starts itself
  once more with `--read` for that: when it is done, all of the memory is back. Pictures are only read
  when somebody searches, or asks to copy the text, and each one once.
- The lanes for something big are plain sockets with a thread each, not Apple's Network framework. That
  one measured 4 to 10 MB/s to a phone where plain sockets do 15, the same as without encryption.
- The window server animates the shape (`Notch.swift`); what is in it is SwiftUI. Everything but
  photo work runs on the main thread, which rules out races.
- macOS asks before an app may read the clipboard, and again at every copy unless it is set to
  Allow. So setup has a step for it, and Shlorp reads nothing before that.
- macOS does not tell when something is copied. The app looks at a counter every 0.25 s, every
  second when nobody has touched the Mac for a minute, and not at all while the screens sleep. For
  1.5 s after ⌘ goes down it looks every 0.01 s. It does the same for 0.3 s after a mouse button goes
  up, for copies made from a menu. macOS tells any app about ⌘ and the mouse without a permission,
  but about no key that is typed.
- `log show --last 1d --predicate 'subsystem == "app.shlorp"'` says when a device came and left, and
  nothing about what was copied.
- The settings menu opens on mouse **up**. On the way down it swallows the way up, and AppKit then
  waits for that forever.
- Photos over 256 KB sit in a mapped file that is deleted at once, so they cost no memory.
- The husky in the menu bar is a template picture, so macOS makes it black or white.

## Android (`android/`)

- `Wire.kt` is keys and messages, `Device.kt` who is yours, `Link.kt` the connections, `Model.kt`
  the history and the clipboard, `Shelf.kt` the history on the disk, `Big.kt` something big on the
  disk and `Carry.kt` how it gets there, `Hole.kt` the camera hole, `Look.kt` colours and cards,
  `Main.kt` and `Parts.kt` the screens, `Send.kt` and `Tile.kt` sending from other apps
  and choosing the device, `App.kt` the service that keeps it alive, and `Trial.kt` what the tests say to the trial build.
- `Smart.kt` is what a text is and what to offer for it. Addresses and dates come from Android itself,
  and not every phone knows them.
- `Guide.kt` is what a new user sees, and the hints after that. `Files.kt` is the notification.
- `Air.kt` is Bluetooth and `Codes.kt` the login codes. The switch for Bluetooth needs Android 12:
  before that, Android asks for your location to look for a device.
- Google's library for the codes is the only one that is not from Android itself. A phone without
  Google's services never gets an offer.
- `targetSdk` is 36 on purpose: 37 needs a new permission for the local network.
- The history comes off the disk away from the main thread. Whatever adds to it or saves it waits for
  `Link.restored`.
- Memory: photos are files in private storage, a big picture is only decoded while it is on the
  screen, and the screen itself is closed 20 s after you leave.
- Battery: it looks for devices for 20 s when you open it, and in the background at most 8 s in
  10 minutes, or when it joins another network.

## Windows and Linux together (`pc/`)

- `core.cpp` is the Core of the Mac again. It has nothing of a system in it, so it also builds on a
  Mac, where the tests run it against the real Mac app.
- `smart.cpp` is what a text is, by hand, because the regular expressions of C++ are slow and big.
- `shelf` is the history on the disk, and `peek` a copy shown big.
- `big` is something big on the disk, `carry` how it gets there, `pipe.h` one connection. `disk.h`
  is what they need of files, and each system has its own `disk.cpp`. A connection with unsent data
  and no movement either way for 10 s is closed; a slow one that moves is not.
- A computer can be on two networks, so a device has up to 8 addresses. It tries the one that worked
  last, then the next after 250 ms, and the first that opens is the one.
- `app` is what the app does, `shape` how big it is, `view` what is in it, `input` and `menu` what the
  mouse and the keys mean, `update` looks for a new version. `draw.h` and the end of `app.h` say what
  each system has to bring: drawing, a window, the clipboard, menus, files.

## Windows (`win/`)

- Plain Win32, and Direct2D in a layered window. No GPU, which would cost 40 MB, and no packages.
- `shape` is where the window is and the icon next to the clock, `voice` Narrator, `install` moving in
  and updating, `board` the clipboard, `net` Bonjour and downloads.
- `_load_config_used` in `main.cpp` tells Windows to take libraries only from its own folder, not from
  the Downloads folder the exe may be in. `build.sh` names it, or the linker throws half of it away.
- One exe that installs itself: opened from Downloads it moves to `%LOCALAPPDATA%\Programs\Shlorp`,
  adds itself to the Start menu and to login, and can be removed in Settings.
- The shortcut is Win Alt V, or Ctrl Alt V when that is taken.
- Files copied on this PC are pasted from where they are, as long as name, size and date still match.
  Those are never tidied away.
- What came from another device stays out of the cloud clipboard.

- Windows says that somebody calls with a message to the window. With many calls at once that message
  sometimes did not come, and then never again. So `main.cpp` asks for it anew after each one.

## Linux (`linux/`)

- It works on X11, and on Wayland with KDE, Sway, Hyprland and others that have
  layers (`wlr-layer-shell`) and data control. Still missing: GNOME, which has neither of the two and
  needs an extension. Until then it runs there as an X11 app, and only sees some of the copies.
- On GNOME the list is a normal window without a frame, because only those get the keyboard there. It
  hangs under the bar, and clear windows around it notice a click next to it.
- GTK 3 for the window and what is typed, because it can still put an X11 window at a place. Cairo and
  Pango draw into a picture, and GTK only shows it. OpenSSL, and Avahi to find devices.
- The window is clear, at the top of the screen, and always has the same size. Only the black shape
  gets clicks. Without a compositor the window is cut out in that shape, and has no shadow.
- `board` has the rules of the clipboard, `x11` and `wayland` reach it. Data control exists under two
  names with the same content: KDE only has the new one since Plasma 6.5, and others only the old one.
- The menu is drawn in our own window (`menu.cpp`). The menus of GTK do not always open next to a layer.
- The shortcut on X11 is Super Alt V, or Ctrl Alt V. On Wayland no app can take one: there you give
  `shlorp` a shortcut in the settings of the desktop, because starting it again opens the list.
- `tray` is the icon next to the clock, a StatusNotifierItem. The panel says where it was clicked, and
  the list opens there. It is black when the desktop is light, and white otherwise, and always white on
  GNOME, where the bar is dark. It has a small menu because Ubuntu hides an icon without one: there a
  click opens the menu, and a double click the list.
- `package.sh` makes a `.deb` and an `.rpm` of 0.3 MB. Releases build them on Ubuntu 22.04, so they run
  on that and on everything newer, such as Debian 12, Fedora and openSUSE. Only for Intel processors.
- A package is where only an administrator can write, so updates go in `~/.local/share/shlorp/app`, and
  the program of the package starts the newest one there (`install.cpp`). No password, and nothing of
  it starts any more once the package is removed.
- To the others it says that it is a Windows computer. Older versions refuse a kind they do not know,
  and for them it only matters that it is a computer and not a Mac.

## Website (`site/`)

- Vite, with React only for the parts that move. The words are plain HTML in `index.html`.
- `kit/` has the parts we use of Stageshow, by Benji Taylor (MIT).
- `src/theme.js` makes the page dark when the system is, and the button in the header turns it around.
  `vite.config.ts` puts it in the head of every page, so nothing flashes.
- The page has a notch of its own that reacts when you copy something, and the list on it works.
- `android-mac.html` and the three like it are for people who search for exactly that. Each is written by
  hand and says something of its own, because search engines ignore pages that only swap a name. A new
  page goes in `vite.config.ts` and `public/sitemap.xml`, and `check.mjs` looks at all of them.
- `clipboard-sync-apps.html` puts Shlorp next to other apps. What it says about them comes from their own
  pages, and the day we read them is at the end. Look again now and then, and say where they are better.
- `public/google*.html` tells Google Search Console that the website is ours. It has to stay.
- `new.html` is What's new, written by hand: a version gets a few lines when people would notice it.
- `art/land.py` draws the landscapes. `release/window.py` uses the same one for the window of the
  disk image, which has to look right with and without the bars at the bottom of Finder.

## Updates (`release/`)

- `VERSION` has the version (semver, with `-alpha.1` until it is no longer young) and a build number
  that only ever goes up. Everything reads it: the apps, the names of the downloads and the website.
  The word Alpha in the apps comes from it too, so it leaves by itself.
- `tag.sh 0.4.0-alpha.2` raises it, commits, tags and pushes. `.github/workflows/release.yml` then
  runs the tests and, at the same time, builds the Linux packages and then runs `release.py` (builds and
  signs the others, and puts them all into `site/public`). When both are good it makes a release on
  GitHub and runs `site/publish.sh`. The two scripts also work by hand on a Mac with the keys and the
  Linux files, but `release.py` does not test anything.
- A change in `site/` goes online by itself when it is pushed (`site.yml`), with the downloads of the
  newest release on GitHub. Vercel does not build anything: the apps are not in the repository, so a
  page it built would have no downloads. `vercel.json` at the top switches that off.
- Everything from others that a build runs has an exact version, because the build has the keys.
  Dependabot asks once a month to raise them.
- GitHub needs six secrets: `SHLORP_KEYS` (`tar cz -C ~/.shlorp-release . | base64`),
  `VERCEL_TOKEN`, `VERCEL_ORG_ID` and `VERCEL_PROJECT_ID`. For Google Play there is no key, only two
  names: `PLAY_PROVIDER` and `PLAY_ACCOUNT`, kept out of the logs.
- The keys are in `~/.shlorp-release`: `update.pem` signs the list of versions, `mac.*` is the
  certificate for the Mac, `android-play.jks` the Android key. **Without them nobody can be updated
  any more.**
- `android.jks` is the Android key up to 0.4.0-alpha.4, of a kind that Google Play refuses. With
  `android.lineage` it vouches for the new one in the website's APK, or Android would not update
  those apps.
- `latest.txt` has a signature and a line for each platform. An app takes only what this key has
  signed, only something newer, and only a file that is the same byte for byte.
- Mac, Windows and Linux look 15 s after starting and every hour, fetch quietly, and say once that it is
  ready. They go on looking while one waits, so a restart gives the newest. Who never clicks Restart
  gets the update when the app quits. Android looks when you open the app, at most once an hour.
  It downloads on mobile data only when you ask, and keeps the download across restarts. The signature
  is checked again before it installs.
  "Check for updates" in the menu, or under your devices on a phone, looks at once.
- An update on the Mac keeps the old app beside the new one, as `.Shlorp.app.kept`, until the new one
  has run for 10 s or somebody quits it. If it ends before that, a small shell puts the old one back,
  and that build does not come again by itself. So every version has to answer `--try` and `--restore`.
- The certificates are our own. The Mac keeps its clipboard permission across updates that way, but
  macOS and Windows say once that they do not know the maker. The website explains what to click.
- **Google Play** gets its own build, `bundlePlay`: Play updates the app itself and forbids an app to
  do it, so that build cannot install anything, and "Check for updates" opens Play. It has the same
  key and name as the one from the website and installs over it.
- What Google Play shows and asks is in `release/store/`.
- A release also goes to the closed test on Google Play (`play.yml`, `play.py`), with the newest part of
  What's new as its notes. While Google reviews an older version the new one waits, because sending it
  would start that review again. `play.yml` looks once a day, so it goes when the review is done.
- `install.sh` on the website installs the Mac app from Terminal, without that warning: macOS only
  stops what a browser downloaded. It takes only an app with our certificate.
- Opened from Applications, the Mac app ejects the disk image it came in and puts it in the Bin.

## Tests

The apps are tested whole: a script starts the real app, tells it things through a door that only
test builds have, and looks at the answer and at the screen. In those builds the app has its own
folder and its own clipboard, never yours. The scripts share `test/kit.ts` and run with
[Bun](https://bun.sh). `photo.jpg` can be any photo.

| | |
|---|---|
| `cd mac && swift test` | The Core |
| `bun mac/test/drive.ts photo.jpg` | Everything in the Mac app, with a pretend phone |
| `bun mac/test/many.ts` | Three Macs that find each other |
| `bun mac/test/big.ts` | A folder and a film between two Macs |
| `bun mac/test/update.ts` | An update, from the list to the new app |
| `bun mac/test/speed.ts` | Opening time, memory, processor |
| `android/gradlew -p android testDebugUnitTest` | The same numbers as on the Mac |
| `bun android/test/drive.ts photo.jpg` | Everything in the Android app, with the real Mac app |
| `bun android/test/big.ts` | A film and a folder to a phone and back, with the Wi-Fi going away |
| `bun android/test/many.ts emulator-5554 emulator-5556` | Two phones and two Macs |
| `bun android/test/network.ts small.jpg` | Android on a bad network, and among strangers |
| `bun android/test/air.ts small.jpg` | A slow line without Wi-Fi, and login codes, in an emulator with Google Play |
| `bun android/test/update.ts` | An update on Android |
| `bun win/test/core.ts photo.jpg` | The Windows Core on a Mac, with the real Mac app and on a bad network |
| `bun win/test/again.ts` | 48 restarts, connected again every time |
| `linux/test/box.sh`, then `bun win/test/core.ts photo.jpg linux` | The Linux app in a small Linux machine, with the real Mac app and on a bad network |
| `bun linux/test/find.ts` | Two Linux computers that find each other, and a phone |
| `bun linux/test/drive.ts photo.jpg`, and again with `wayland` | The Linux app on an X11 and a Wayland desktop, used with keys and a mouse |
| `bun linux/test/update.ts` | An update on Linux, next to an installed package |
| `linux/test/package.sh` | The packages, installed on six clean Linux machines |
| `win/test/wine.sh`, then `bun win/test/drive.ts photo.jpg` | The Windows app in Wine |
| `bun win/test/real.ts` | The Windows app on a real Windows. GitHub runs it at every push |
| `bun win/test/update.ts` | Moving in and updating, in Wine |
| `cd site && node check.mjs` | The website, used like a visitor |

- They need test builds: `mac/build.sh debug`, `win/build.sh debug` and
  `android/gradlew -p android assembleTrial`.
- Do not run the Mac and the Android `drive.ts` at the same time: they fight over the focus.
- `SERIAL=emulator-5554` picks a device. An emulator is best started with `-read-only
  -no-snapshot-save -no-window`, and fresh: Android is sometimes slow with the quick settings button
  after the app was removed and installed again. On a real phone the test stops when somebody uses
  it.
- A picture has to come from the screen itself. When the app drew its own test pictures, the list
  was once outside its window for a day and every test passed.
- Wine cannot show Bonjour, soft shadows, Hindi letters, or a window that hangs over the edge of
  the screen, such as the list next to the clock. A photo of 12 megapixels copied as a bitmap
  crashes it. Those need a real PC.
- Wine also forgives what a real Windows does not. A clip closed in the wrong order once made the
  whole list invisible, and a name inside the font hid our font. So look at the pictures of
  `real.ts`, which GitHub keeps with every run.
- On a Mac, Rosetta sometimes ends a program in Wine with "invalid gdt selector": the app then does
  not answer. That is not ours, so run the test again.

## Numbers

Release builds, Apple silicon and a Pixel 7.

| | Mac | Android |
|---|---|---|
| Size | 1.4 MB | 2.1 MB |
| From ⌘C to the phone has it, another app open | 81 ms on a Pixel 7, 119 on a Poco F1 | |
| Opens in | 13 ms | 0.15 to 0.4 s, from nothing |
| Memory at rest | 31 MB | 11 MB, or 35 after you have opened it |
| Processor at rest | 0.01 s in 6 s | nothing until something happens |

Something big goes as fast as the Wi-Fi. To a Poco F1 on 2.4 GHz that was 15 MB/s, and `curl` without
encryption took as long. A Mac to itself does 970 MB/s with 42 MB of memory, and 10,000 small files in
0.7 s. On a phone each new file in Downloads costs 3 ms, because Android writes it in its list of media.

The Windows and Linux apps are 0.8 MB each: built for size (`-Os`), without the names of types that
C++ keeps for a crash. Before 0.5.0-alpha.2 a copy took 0.37 s to a phone. One in ten still takes
twice as long as usual, because the Wi-Fi of the Mac itself pauses now and then, also to the router.
Of the Android app, 4% is ours. The rest is mostly Compose.

## Not done yet

- Not tried on real devices: Bluetooth, a day of use with several of them, phones other than the
  Pixel 7, a Mac without a notch, and files between a real Windows PC and a phone.
- The keys of a device are in a file that only its user can read. With an Apple certificate they can
  move to the Keychain, which now would ask again after every update.
- The Mac app is for Apple silicon only.
- Windows does not have Bluetooth yet. Login codes do arrive there, like any other copy.
