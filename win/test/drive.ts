// The real Windows app in Wine: two PCs, and the real Mac app. About 40 s.
// Run: win/test/wine.sh once, then: win/build.sh debug && mac/build.sh debug &&
// bun win/test/drive.ts photo.jpg (a small one). Pictures go to shots/.
// Wine cannot show Bonjour, the real taskbar, soft shadows or Hindi letters: those need a real PC.
import { copyFileSync, rmSync, truncateSync, writeFileSync } from 'fs'
import { type App, mac, ok, sha256, shotsIn, sleep, test } from '../../test/kit'
import { shell, thisMac, windowsApp } from './wine'

const photo = process.argv[2]
const shots = shotsIn(import.meta.dir)
copyFileSync(import.meta.dir + '/../build/debug/Shlorp.exe', shots + '/run.exe')
copyFileSync(photo, shots + '/photo.jpg')
const inWine = (file: string) => 'Z:/w/test/shots/' + file

shell('pkill -f [r]un.exe; rm -rf /tmp/shl-*')
const pcCalled = (name: string, display: number) => {
  const [prefix, folder] = ['/tmp/wine-' + name, '/tmp/shl-' + name]
  shell(`mkdir -p ${folder}; [ -d ${prefix} ] || cp -r /root/.wine ${prefix}`)
  const env = { SHLORP_SERVICE: 'none', SHLORP_TEST: 'Z:' + folder }
  return windowsApp(name, '/w/test/shots/run.exe', { prefix, display, env })
}
const pc = pcCalled('PC', 9)
const studio = pcCalled('Studio', 8)
const macbook = mac('Mac')
const [aMac, aPc] = [1, 2]

/** There is no Bonjour in Wine, so the test tells `x` where `y` is. */
async function meet(x: App, y: App, kind: number, host = '127.0.0.1') {
  const { id, port } = await y.about()
  await x.say(`meet ${id} ${host} ${port} ${kind} ${y.name}`)
}
const shot = (name: string) => pc.shot(inWine(name + '.png'), 20)
const code = (state: string) => state.match(/code (\d+)/)![1]

async function pairing() {
  await Promise.all([pc.about(), studio.about()])
  await sleep(500)
  await shot('1-start')
  await meet(pc, studio, aPc)
  await meet(pc, macbook, aMac, thisMac)
  await pc.until(/looking.*found \["Mac" "Studio"/, 'the others are found')
  await sleep(500)
  await shot('2-found')
  await pc.say('tap Studio')
  const state = await pc.until(/code \d+/, 'a number')
  ok('the same on both', (await studio.say()).includes(code(state)))
  await sleep(500)
  await shot('3-code')
  await studio.say('yes')
  await pc.say('click 1')
  await pc.until(/first.*devices \["Studio" \]/, 'Connect pairs them, and asks for a copy')
  await sleep(500)
  await shot('4-connected')
  await pc.say('click 0')
  await studio.until(/board Who’s a good dog/, 'the example is one')
  await pc.until(/news/, 'and it says where that went')
  await studio.say('copy Good dog')
  await pc.until(/board Good dog/, 'one comes back')
  await sleep(3300)
  await pc.shot(inWine('4-all-set.png'), 15)
  await pc.until(/idle/, 'and that was all')
  await studio.say('close')
}

async function copies() {
  await pc.say('copy नमस्ते, 14 Hill Road, second floor')
  await studio.until(/board नमस्ते, 14 Hill Road/, 'a copy lands on the other clipboard')
  await studio.shot(inWine('5-arrived.png'), 15)
  await studio.say('copyimage ' + inWine('photo.jpg'))
  await pc.until(/rows \["Photo".*board image/, 'a picture arrives and can be pasted')
  await sleep(500)
  await shot('6-photo')
  writeFileSync(shots + '/Tax return.pdf', 'a tax return')
  await studio.say('copyfile ' + inWine('Tax return.pdf'))
  const sum = sha256(Buffer.from('a tax return')).slice(0, 12)
  const pasted = new RegExp(`board (?!Z:)\\S+\\\\Tax return.pdf ${sum}`)
  await pc.until(pasted, 'a file arrives and can be pasted')
  await sleep(500)
  await shot('6-file')
  writeFileSync(shots + '/Notes.txt', 'Bring the charger, the blue folder and\nthe tickets.')
  const [pdf, notes] = [inWine('Tax return.pdf'), inWine('Notes.txt')]
  await studio.say(`copyfile ${pdf}|${notes}|${pdf}`)
  await pc.until(
    /rows \["3 files: Tax return.pdf, Notes.txt, Tax return 2.pdf" .*board (?!Z:)\S+Tax return.pdf \w+ of 3/,
    'several at once, and all of them can be pasted',
  )
  await pc.say('secret hunter2')
  await sleep(200)
  await pc.say('local hunter2')
  await sleep(200)
  const here = await pc.say()
  const there = await studio.say()
  ok('passwords stay here', !/rows \[[^\]]*hunter2/.test(here) && !/hunter2/.test(there), here)
  for (const text of [
    '#2F6FED',
    'npm run build',
    'https://github.com/emilkowalski/skills',
    'A much longer line that does not fit in the list and has to end in three dots somewhere',
  ]) {
    await pc.say('copy ' + text)
    await sleep(150)
  }
  await sleep(3300)
}

async function list() {
  const [arrowDown, enter, escape] = ['key 40', 'key 13', 'key 27']
  await pc.say('open')
  await pc.until(/list/, 'the list opens')
  await sleep(500)
  await shot('7-list')
  await pc.say(arrowDown)
  await pc.say(arrowDown)
  await pc.until(/at 2/, 'arrow keys')
  await pc.say('type hill')
  await pc.until(/rows \["नमस्ते, 14 Hill Road, second floor" \]/, 'typing searches')
  await pc.until(/tall 148 /, 'the list is as tall as what is in it')
  await sleep(500)
  await shot('8-search')
  await pc.say(enter)
  await pc.until(/idle.*board नमस्ते/, 'Enter copies and closes')
  await pc.say('icon')
  await pc.until(/list/, 'the list opens next to the clock')
  await sleep(400)
  await shot('9-icon')
  await pc.say('update 0.2')
  await sleep(100)
  await shot('10-update')
  await pc.say(escape)
  await pc.until(/idle/, 'Esc closes')
  await pc.say('speed')
  console.log('     ' + pc.lines.findLast((line) => line.startsWith('speed open')))
  await pc.say('close')
}

/** Space, and what else the keys do then. */
async function lookCloser() {
  const [escape, down, next] = ['key 27', 'key 40', 'key 34']
  await pc.say('copy ' + Array(90).fill('A long letter goes on, and on.').join(' '))
  await pc.until(/rows \["A long letter/, 'a long text')
  await pc.say('hotkey')
  await pc.say('type  ')
  await pc.until(/peek 2,789 letters/, 'Space shows the copy big')
  await sleep(500)
  await shot('14-look-long')
  await pc.say(next)
  await sleep(100)
  await shot('14-look-further')
  for (const what of [/ files, /, /\d+ × \d+, /]) {
    for (let i = 0; i < 12 && !what.test(await pc.say(down)); i++);
    await sleep(700)
    ok('the arrows go on to ' + what, what.test(await pc.say()), await pc.say())
    await shot(/files/.test(String(what)) ? '15-look-files' : '16-look-photo')
  }
  await pc.say(escape)
  await pc.until(/list.*peek - /, 'Esc goes back to the list')
  await pc.say('type  ')
  await pc.until(/peek \d+ × /, 'and Space shows it again')
  await pc.say('type hill')
  await pc.until(/rows \["[^"]*Hill Road[^"]*" \].*peek - /, 'typing goes back to the search')
  await pc.say('type  ')
  await pc.until(/peek - /, 'and there Space is a space')
  await pc.say(escape)
  await pc.say(escape)
  await pc.until(/idle/, 'closed')
}

/** The history is still there, and what is secret never was on the disk. */
async function again() {
  await pc.say('clear')
  await studio.say('copy Still here tomorrow')
  await pc.until(/rows \["Still here/, 'a copy')
  await studio.say(`copyfile ${inWine('Tax return.pdf')}|${inWine('Notes.txt')}`)
  await pc.until(/rows \["2 files/, 'and two files')
  await pc.say('copy 4242 4242 4242 4242')
  await pc.until(/rows \["•••• 4242"/, 'and a secret')
  await sleep(300)
  const files = () => shell('ls /tmp/shl-PC/history').split('\n').filter(Boolean).length
  ok('which is not on the disk', files() === 2, files())
  await pc.say('copy Copied last')
  await pc.until(/rows \["Copied last"/, 'one more')
  await pc.quit()
  pc.start()
  await pc.until(
    /rows \["Copied last" "2 files: [^"]*" "Still here tomorrow" \]/,
    'the history is there after a restart',
    20000,
  )
  await pc.say('clear')
  await sleep(400)
  ok('Clear also empties the disk', files() === 0, files())
}

/** What Shlorp notices by itself, and what it then leaves to you. */
async function smart() {
  const [arrowDown, arrowUp, enter, remove] = [40, 38, 13, 46]
  await pc.say('copy 4242 4242 4242 4242')
  await pc.until(/rows \["•••• 4242"/, 'a card number shows as dots')
  await pc.say('copy https://maya.example/menu?utm_source=mail&day=5')
  await studio.until(/rows \["maya.example\/menu\?day=5"/, 'a link is sent clean')
  ok('and the secret is not', !/•••• 4242/.test(await studio.say()))
  await pc.say('open')
  await pc.until(/offer Open.*board \S+utm_source/, 'a link can be opened, the clipboard keeps it')
  await sleep(500)
  await shot('12-link')
  await pc.say('key ' + arrowDown)
  await pc.until(/at 1 .*offer Send/, 'a secret can be sent')
  await pc.say('control ' + enter)
  await studio.until(/rows \["•••• 4242"/, 'and then it is')
  await pc.say('key ' + remove)
  await pc.until(/rows \["maya[^"]*" (?!"••••)/, 'Delete deletes one copy')
  await pc.say('key ' + arrowUp)
  await pc.say('control ' + enter)
  await pc.until(/idle/, 'Ctrl Enter opens the link')
  ok(
    'the clean one',
    pc.lines.some((l) => l.trim() === 'opens https://maya.example/menu?day=5'),
  )
  await pc.say('forget 1')
  await pc.say('copy 5555 5555 5555 4444')
  await pc.until(/rows \["•••• 4444"/, 'another secret')
  await pc.until(/rows \["maya/, 'is forgotten after a while', 4000)
  await pc.say('forget 600')
  writeFileSync(shots + '/Holiday film.mov', '')
  truncateSync(shots + '/Holiday film.mov', 65 << 20)
  await pc.say('copyfile ' + inWine('Holiday film.mov'))
  await pc.until(/idle.*big Holiday film.mov/, 'too big: says nothing')
  await pc.say('open')
  await sleep(500)
  await shot('13-too-big')
  await pc.say('copy small')
  await pc.until(/big  \|/, 'until something else is copied')
  await pc.say('close')
}

/** The keys that Windows makes have to work with the ones of the Mac. */
async function withTheMac() {
  await pc.say('pair')
  await macbook.say('pair')
  await meet(pc, macbook, aMac, thisMac)
  await sleep(200)
  await pc.say('tap Mac')
  const state = await pc.until(/code \d+/, 'a number with the Mac')
  ok('the same on the Mac', (await macbook.say()).includes(code(state)))
  await macbook.say('yes')
  await pc.say('yes')
  await pc.until(/"Mac"/, 'Windows and Mac are paired')
  await macbook.say('copy From the Mac')
  await pc.until(/board From the Mac/, 'Mac to Windows')
  await pc.say('copy From Windows')
  await macbook.until(/board From Windows/, 'Windows to Mac')
}

async function awayAndBack() {
  await studio.quit()
  await pc.until(/Studio away/, 'Studio left')
  await pc.say('copy While you slept')
  await pc.until(/waiting 1/, 'it waits')
  await pc.say('open')
  await sleep(500)
  await shot('11-waiting')
  await pc.say('close')
  studio.start()
  await meet(pc, studio, aPc)
  await meet(studio, pc, aPc)
  await studio.until(/board While you slept/, 'and arrives when Studio is back', 20000)
}

await test(
  async () => {
    await pairing()
    await copies()
    await list()
    await lookCloser()
    await smart()
    await withTheMac()
    await awayAndBack()
    await again()
  },
  () => {
    for (const app of [macbook, pc, studio]) app.kill()
    shell('pkill -f [r]un.exe')
    for (const file of ['run.exe', 'photo.jpg', 'Tax return.pdf', 'Notes.txt', 'Holiday film.mov'])
      rmSync(`${shots}/${file}`, { force: true })
  },
)
