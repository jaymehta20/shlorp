// The real Linux app on a real desktop, used with its keyboard and mouse: two computers. About 30 s.
// Run: linux/test/box.sh once, then: bun linux/test/drive.ts photo.jpg [wayland]
// Pictures go to shots/.
import { copyFileSync, rmSync, writeFileSync } from 'fs'
import { type App, newFolder, ok, sha256, shotsIn, sleep, test } from '../../test/kit'
import { at, bring, type Desktop, fetchFile, folderOf, linuxApp, removeScreens, shell } from './box'

const photo = process.argv[2]
const desktop: Desktop = process.argv[3] === 'wayland' ? 'wayland' : 'x11'
const shots = shotsIn(import.meta.dir)
const inBox = newFolder()
const pdf = inBox + '/Tax return.pdf'
const notes = inBox + '/Notes for Maya.txt'
copyFileSync(photo, inBox + '/photo.jpg')
writeFileSync(pdf, 'a tax return')
writeFileSync(notes, 'Bring the charger, the blue folder and\nthe tickets.')
for (const file of [inBox + '/photo.jpg', pdf, notes]) bring(file)

const bus = `unix:path=/tmp/bus-${process.pid}`
shell(`dbus-daemon --session --fork --address=${bus}`)
const pc = linuxApp('PC', 'none', desktop, { SHLORP_KEYS: '1', DBUS_SESSION_BUS_ADDRESS: bus })
const studio = linuxApp('Studio', 'none', desktop, { SHLORP_OLDER: '1' })
const here = (words: string) => at('PC', desktop, words)

/** A picture of the whole screen, and the part of it where the shape can be. */
async function shot(name: string, corner = '+440+0') {
  await sleep(700) // until nothing moves
  const file = `/tmp/${name}-${desktop}.png`
  here(desktop === 'wayland' ? `grim ${file}` : `import -window root ${file}`)
  shell(`convert ${file} -crop 560x640${corner} +repage ${file}`)
  const black = shell(
    `convert ${file} -fill white +opaque black -format '%[fx:100*(1-mean)]' info:`,
  )
  ok('is on the screen: ' + name, Number(black) > 4, black + '%')
  fetchFile(file, `${shots}/${name}-${desktop}.png`)
}
/** Names as xdotool knows them. */
function press(key: string) {
  const [last, ...held] = key.split('+').reverse()
  const hold = held.map((k) => '-M ' + k).join(' ')
  here(desktop === 'wayland' ? `wtype ${hold} -k ${last}` : `xdotool key ${key}`)
}
function type(text: string) {
  here(desktop === 'wayland' ? `wtype '${text}'` : `xdotool type '${text}'`)
}
/** x from the middle of the screen. */
function click(x: number, y: number) {
  const left = 720 + x
  here(
    desktop === 'wayland'
      ? `/build/click ${left} ${y}`
      : `xdotool mousemove ${left} ${y} sleep 0.1 click 1`,
  )
}
async function clickPlace(number: number) {
  const place = (await pc.say()).match(/places \[([^\]]*)\]/)![1].split(' ')[number]
  click(...(place.split(',').map(Number) as [number, number]))
}
/** What another app gets when it pastes. */
const pasted = (type: string) =>
  here(
    desktop === 'wayland' ? `wl-paste -n -t ${type}` : `xclip -selection clipboard -o -t ${type}`,
  )
const pastedSum = (type: string) =>
  here(
    (desktop === 'wayland'
      ? `wl-paste -n -t ${type}`
      : `xclip -selection clipboard -o -t ${type}`) + ' | sha256sum',
  ).split(' ')[0]

async function meet(x: App, y: App) {
  const { id, port } = await y.about()
  await x.say(`meet ${id} 127.0.0.1 ${port} 2 ${y.name}`)
}

async function pairing() {
  await Promise.all([pc.about(), studio.about()])
  await shot('1-start')
  await meet(pc, studio)
  await pc.until(/face looking.*|found \["Studio"/, 'the other one is found')
  await shot('2-found')
  await clickPlace(0)
  const state = await pc.until(/pairing 3 \d{6}/, 'a click on it gives a number')
  ok('the same on both', (await studio.say()).includes(state.match(/pairing 3 (\d{6})/)![1]))
  await shot('3-code')
  await studio.say('yes')
  await clickPlace(1)
  await pc.until(/devices \["Studio" \].*face first/, 'Connect pairs them, and asks for a copy')
  await shot('4-connected')
  await clickPlace(0)
  await studio.until(/board Who’s a good dog/, 'the example is one')
  await pc.until(/face news/, 'and it says where that went')
  await studio.say('copy Good dog')
  await pc.until(/board Good dog/, 'one comes back')
  await sleep(3300)
  await shot('4-all-set')
  await pc.until(/face idle/, 'and that was all')
  await studio.say('shut')
}

async function arrives() {
  await studio.say('copy नमस्ते, 14 Hill Road, second floor')
  await pc.until(/board नमस्ते, 14 Hill Road/, 'a copy arrives')
  await shot('5-arrived')
  ok('and can be pasted', pasted('UTF8_STRING').startsWith('नमस्ते, 14 Hill Road'), pasted('TARGETS'))
  await studio.say(`copyimage ${inBox}/photo.jpg`)
  await pc.until(/rows \["Photo"/, 'a photo arrives')
  await shot('6-photo')
  const type = pastedSum('image/jpeg')
  ok('the same photo is pasted', type === sha256(Buffer.from(await Bun.file(photo).bytes())), type)
  const png = here(
    (desktop === 'wayland'
      ? 'wl-paste -t image/png'
      : 'xclip -selection clipboard -o -t image/png') + ' | head -c 4 | tail -c 3',
  )
  ok('also by an app that only takes PNG', png === 'PNG', png)
  await pc.until(/face idle/, 'the news goes away')
  await studio.say('copyfile ' + notes)
  await pc.until(/rows \["Notes for Maya.txt"/, 'a file only says that it is there')
  const quiet = await pc.say()
  ok('without a word', /face idle/.test(quiet) && !/uri-list/.test(pasted('TARGETS')), quiet)
  await pc.say('toggle')
  await pc.until(/face list.*offer Get/, 'it can be fetched')
  await shot('6-file-get')
  press('Return')
  await pc.until(/face idle.*board Notes/, 'Enter gets it, and the list closes')
  const got = folderOf('PC') + '/Downloads/Notes for Maya.txt'
  const copied = pasted('text/uri-list').trim()
  ok('it can be pasted from Downloads', copied === 'file://' + encodeURI(got), copied)
  ok('all of it', shell(`cmp '${got}' '${notes}' && rm '${got}' && echo same`) === 'same')

  await studio.say('copyfile ' + pdf)
  await pc.until(/rows \["Tax return.pdf"/, 'another one')
  await studio.say('take')
  await pc.until(/face news/, 'Send brings it by itself')
  await shot('6-file')
  const uri = pasted('text/uri-list')
  const path = decodeURIComponent(uri.replace('file://', '')).trim()
  ok('it has a place of its own', path.startsWith(folderOf('PC')) && path !== pdf, uri)
  ok('byte for byte', shell(`cat '${path}'`) === 'a tax return')

  await studio.say(`copyfile ${pdf}|${notes}|${pdf}`)
  await pc.until(/rows \["3 files: Tax return.pdf, …"/, 'several at once')
  await studio.say('take')
  await pc.until(/rows \["3 files: Tax return.pdf, Notes for Maya.txt, Tax/, 'and Send')
  const shown = (await pc.say()).match(/shows \[.*?\] \|/)![0]
  ok('instead of their names', shown.match(/3 files/g)!.length === 1, shown)
  const all = pasted('text/uri-list').split(/\s+/).filter(Boolean)
  const second = decodeURIComponent(all[2]?.replace('file://', '') ?? '')
  ok('all of them can be pasted', all.length === 3 && second.endsWith('/Tax return 2.pdf'), all)
  ok('the last one too', shell(`cat '${second}'`) === 'a tax return')
}

/** Space, and what else the keys do then. */
async function lookCloser() {
  await sleep(300)
  await pc.say('copy ' + Array(90).fill('A long letter goes on, and on.').join(' '))
  await pc.until(/rows \["A long letter/, 'a long text')
  await pc.say('toggle')
  await pc.until(/face list/, 'the list')
  press('space')
  await pc.until(/peek 2,789 letters/, 'Space shows the copy big')
  await shot('15-look-long')
  press('Next')
  await shot('15-look-further')
  press('Down')
  await pc.until(/peek 3 files, /, 'the arrows go on to the next one')
  await shot('16-look-files')
  for (let i = 0; i < 3; i++) press('Down') // past the two files that came before
  await pc.until(/peek \d+ × \d+, /, 'a photo too')
  await shot('17-look-photo')
  press('Escape')
  await pc.until(/face list.*peek - /, 'Esc goes back to the list')
  press('space')
  await pc.until(/peek \d+ × /, 'and Space shows it again')
  type('dog')
  await pc.until(/peek - .*search \[dog\]/, 'typing goes back to the search')
  press('space')
  await pc.until(/peek - .*search \[dog \]/, 'and there Space is a space')
  press('Escape')
  press('Escape')
  await pc.until(/face idle/, 'closed')
}

/** The history is still there, and what is secret never was on the disk. */
async function again() {
  await pc.say('clear')
  await studio.say('copy Still here tomorrow')
  await pc.until(/rows \["Still here/, 'a copy')
  await studio.say(`copyfile ${pdf}|${notes}`)
  await studio.until(/rows \["2 files/, 'two files')
  await studio.say('take')
  await pc.until(/rows \["2 files: Tax return.pdf, Notes/, 'and two files')
  await pc.say('copy 4242 4242 4242 4242')
  await pc.until(/rows \["•••• 4242"/, 'and a secret')
  await sleep(200)
  const files = () =>
    shell(`ls '${folderOf('PC')}/history'`)
      .split('\n')
      .filter(Boolean).length
  ok('which is not on the disk', files() === 2, files())
  await pc.say('copy Copied last')
  await pc.until(/rows \["Copied last"/, 'one more')
  await pc.quit()
  pc.start()
  await pc.until(
    /rows \["Copied last" "2 files: [^"]*" "Still here tomorrow" \]/,
    'the history is there after a restart',
  )
  await pc.say('clear')
  await sleep(300)
  ok('Clear also empties the disk', files() === 0, files())
}

async function staysHere() {
  if (desktop === 'x11') {
    await pc.say('secret hunter2')
    await sleep(300)
    await pc.say('cutfile ' + pdf)
    await sleep(300)
  }
  ok('its own copies do not come back', !/rows .*rows|"Tax return.pdf" "Tax/.test(await pc.say()))
  const state = await studio.say()
  ok('passwords and what was cut stay here', !/hunter2/.test(state + (await pc.say())), state)
}

async function list() {
  for (const text of [
    '#2F6FED',
    'npm run build',
    'https://github.com/emilkowalski/skills',
    'A much longer line that does not fit in the list and has to end in three dots somewhere',
  ]) {
    await pc.say('copy ' + text)
    await pc.until(/./, 'copied')
    await sleep(250)
  }
  await studio.until(/rows \["A much longer/, 'all of them go to Studio')
  await sleep(3000)
  if (desktop === 'x11') press('super+alt+v')
  else await pc.say('toggle')
  await pc.until(/face list/, desktop === 'x11' ? 'the shortcut opens the list' : 'the list opens')
  await shot('7-list')
  press('Down')
  press('Down')
  await pc.until(/at 2/, 'arrow keys')
  type('hill')
  await pc.until(/shows \["नमस्ते, 14 Hill Road, second floor" \]/, 'typing searches')
  await pc.until(/tall 148 /, 'the list is as tall as what is in it')
  await shot('8-search')
  press(desktop === 'wayland' ? 'ctrl+a' : 'ctrl+a')
  await pc.until(/search \[\]/, 'Ctrl A starts again')
  press('ctrl+v')
  await pc.until(/search \[A much longer line/, 'Ctrl V pastes in the search')
  press('ctrl+BackSpace')
  await pc.until(/three dots \]/, 'Ctrl Backspace takes a word')
  press('Escape')
  await pc.until(/search \[\].*/, 'Esc empties the search')
  type('hill')
  await pc.until(/search \[hill\]/, 'and it works again')
  press('Return')
  await pc.until(/face idle.*board/, 'Enter copies and closes')
  ok('what was chosen can be pasted', pasted('UTF8_STRING').includes('14 Hill Road'))
  await pc.say('toggle')
  await pc.until(/face list/, 'open again')
  press('Escape')
  await pc.until(/face idle/, 'Esc closes')
  await pc.say('toggle')
  await sleep(400)
  click(-500, 700)
  await pc.until(/face idle/, 'a click next to it closes')
}

/** What Shlorp notices by itself, and what it then leaves to you. */
async function smart() {
  await pc.say('copy 4242 4242 4242 4242')
  await pc.until(/rows \["•••• 4242"/, 'a card number shows as dots')
  await sleep(300)
  await pc.say('copy https://maya.example/menu?utm_source=mail&day=5')
  await studio.until(/rows \["maya.example\/menu\?day=5"/, 'a link is sent clean')
  ok('and the secret is not', !/•••• 4242/.test(await studio.say()))
  const kept = pasted('"text/plain;charset=utf-8"')
  ok('your own clipboard keeps the link', kept.includes('utm_source=mail'), kept)
  await pc.say('toggle')
  await pc.until(/face list.*offer Open/, 'a link can be opened')
  await shot('13-link')
  press('Down')
  await pc.until(/at 1 .*offer Send/, 'a secret can be sent')
  press('ctrl+Return')
  await studio.until(/rows \["•••• 4242"/, 'and then it is')
  press('Delete')
  await pc.until(/at 1 .*shows \["maya[^"]*" (?!"••••)/, 'Delete deletes one copy')
  press('Up')
  press('ctrl+Return')
  await pc.until(/face idle/, 'Ctrl Enter opens the link')
  ok('the clean one', pc.lines.includes('opens https://maya.example/menu?day=5'))

  await pc.say('forget 1')
  await pc.say('copy 5555 5555 5555 4444')
  await pc.until(/shows \["•••• 4444"/, 'another secret')
  await pc.until(/shows \["maya/, 'is forgotten after a while', 4000)
  await pc.say('forget 600')
}

/** Over 64 MB, and folders: only offered, until somebody gets it. */
async function somethingBig() {
  const downloads = folderOf('PC') + '/Downloads'
  shell(`cd ${inBox}; truncate -s 2G 'Goa 2026.mov'; truncate -s 3G Long.mov; truncate -s 900G Huge.mov
    mkdir -p Trip/Day; for i in $(seq 300); do echo $i >Trip/Day/$i.txt; done`)
  await pc.say(`copyfile ${inBox}/Trip`)
  await studio.until(/rows \["Trip"/, 'a folder is offered')
  ok('and here it says nothing', /face idle/.test(await pc.say()))

  await studio.say(`copyfile ${inBox}/Goa 2026.mov`)
  await pc.until(/rows \["Goa 2026.mov".*face idle/, 'something big is offered here')
  await pc.say('toggle')
  await pc.until(/face list.*offer Get/, 'it can be fetched')
  await shot('21-big-get')
  press('Return')
  await pc.until(/offer Stop.*progress [\d.]+ of/, 'Enter gets it')
  await shot('22-big-moving')
  await pc.until(/face idle.*offer Show/, 'here, and the list closes', 60000)
  const file = downloads + '/Goa 2026.mov'
  ok('all of it', shell(`stat -c %s '${file}'`) === String(2 * 2 ** 30))
  const uri = 'file://' + encodeURI(file)
  ok('and it can be pasted', pasted('text/uri-list').trim() === uri, pasted('text/uri-list'))
  await pc.say('toggle')
  await pc.until(/offer Show/, 'it knows where it is')
  await shot('24-big-show')
  press('ctrl+Return')
  await pc.until(/face idle/, 'Ctrl Enter shows it')
  ok('the right one', pc.lines.includes('shows ' + file))
  shell(`rm '${file}'`)

  await studio.say('take')
  await pc.until(/rows \["Goa 2026.mov".*face news/, 'Send brings it by itself')
  await shot('20-big-sent')
  await pc.until(/rows \["Goa 2026.mov".*face idle/, 'the news goes away')
  await pc.until(/face news.*offer Show/, 'and comes back with all of it', 60000)
  await shot('23-big-here')
  shell(`rm '${file}'`)

  await studio.say(`copyfile ${inBox}/Long.mov`)
  await pc.until(/rows \["Long.mov"/, 'another one')
  await pc.say('toggle')
  await pc.until(/face list/, 'the list opens')
  press('Return')
  await pc.until(/offer Stop.*progress [1-9]/, 'on its way')
  press('ctrl+Return')
  await pc.until(/offer Get.*progress -/, 'Ctrl Enter stops it')
  await sleep(500)
  ok('nothing is left of it', shell(`ls -A ${downloads}`) === '', shell(`ls -A ${downloads}`))
  shell(`rm ${inBox}/Long.mov`)
  press('Return')
  await pc.until(/offer  \|/, 'it is not there any more')
  await shot('25-big-gone')

  await studio.say(`copyfile ${inBox}/Huge.mov`)
  await pc.until(/rows \["Huge.mov"/, 'more than fits here')
  press('Return')
  await sleep(500)
  ok('does not start', /offer Get.*progress -/.test(await pc.say()))
  await shot('26-big-no-room')
  press('Escape')
}

async function menus() {
  await pc.say('open')
  await sleep(600)
  await clickPlace(0)
  press('Down')
  await shot('9-menu')
  press('Escape')
  await sleep(300)
  await pc.until(/face list/, 'the list is still there after its menu')
  press('Down')
  await pc.until(/at 1/, 'and has the keyboard back')
  await clickPlace(0)
  await sleep(400)
  press('Down')
  press('Down')
  press('Return')
  await pc.until(/rows \[\]/, 'Clear history, from the menu')
  await shot('10-empty')
  await pc.say('shut')
  await pc.say('speed')
  console.log('     ' + pc.lines.findLast((line) => line.startsWith('speed open')))
}

/** What a panel says when the icon next to the clock is clicked, there. */
async function icon() {
  const call = (what: string) =>
    shell(`export DBUS_SESSION_BUS_ADDRESS=${bus}
      item=$(gdbus call --session -d org.freedesktop.DBus -o /org/freedesktop/DBus \
        -m org.freedesktop.DBus.ListNames | grep -o 'org.kde.StatusNotifierItem-[0-9-]*')
      gdbus call --session -d $item -o /StatusNotifierItem${what}`)
  const click = (y: number) => call(` -m org.kde.StatusNotifierItem.Activate 1420 ${y}`)
  const menu = (words: string) => call(`/menu -m com.canonical.dbusmenu.${words}`)
  const picture = call(
    ' -m org.freedesktop.DBus.Properties.Get org.kde.StatusNotifierItem IconPixmap',
  )
  ok('the icon has a picture', picture.includes('0xff'), picture.slice(0, 80))
  await sleep(600)
  click(890)
  await pc.until(/face list/, 'a click on the icon opens the list')
  await shot('11-icon-below', '+880+380')
  click(890)
  await pc.until(/face idle/, 'and one more closes it')
  click(10)
  await pc.until(/face list/, 'also at the top of the screen')
  await shot('12-icon-above', '+880+0')
  press('Escape')
  await pc.until(/face idle/, 'Esc closes it')
  const rows = menu('GetLayout -- 0 -1 []')
  ok('it has a menu', /Open Shlorp.*Quit Shlorp/.test(rows), rows)
  menu("Event 1 clicked '<0>' 0")
  await pc.until(/face list/, 'which opens the list too')
  press('Escape')
  await pc.until(/face idle/, 'and Esc closes it')
}

await test(
  async () => {
    await pairing()
    await arrives()
    await lookCloser()
    await staysHere()
    await list()
    await smart()
    await somethingBig()
    await menus()
    await icon()
    await again()
  },
  async () => {
    await Promise.all([pc.quit(), studio.quit()])
    removeScreens()
    shell(`pkill -f ${bus}`)
    shell(`rm -rf ${folderOf('')}*`)
    rmSync(inBox, { recursive: true, force: true })
  },
)
