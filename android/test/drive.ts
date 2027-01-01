// The trial app on a phone or an emulator, against the real Mac app over the network. 1 to 2 min.
// Run: android/gradlew -p android assembleTrial && mac/build.sh debug &&
// [SERIAL=emulator-5554] bun android/test/drive.ts [photo.jpg]. Pictures go to shots/.
import { readFileSync, writeFileSync } from 'fs'
import { mac, newFolder, ok, sha256, shotsIn, sleep, someFile, test } from '../../test/kit'
import { adb, anyDevice, packageName, phone } from './phone'

const photo = process.argv[2]
const photoThere = '/data/local/tmp/shlorp-trial.jpg'
const shots = shotsIn(import.meta.dir)
const device = phone(anyDevice())
if (device.isInUse()) {
  console.log('someone is using the phone, try again later')
  process.exit(2)
}
const macbook = mac('MacBook')

const megabytes = (kind: string, report: string) =>
  Math.round(Number(report.match(new RegExp(kind + ':\\s+(\\d+)'))?.[1] ?? 0) / 1024)
function memory() {
  const report = device.shell('dumpsys meminfo ' + packageName)
  const kinds = ['Java Heap', 'Native Heap', 'Graphics', 'TOTAL PSS']
  const words = kinds.map((kind) => `${kind} ${megabytes(kind, report)}`).join(', ') + ' MB'
  return { words, total: megabytes('TOTAL PSS', report) }
}

/** How much of the big card is not paper, in percent: an empty card is a bug we once had. */
function inkOnCard(shot: string) {
  const card = 'crop=iw*0.8:ih*0.24:iw*0.1:ih*0.15,scale=200:-1'
  const output = ['-f', 'rawvideo', '-pix_fmt', 'gray', '-']
  const { stdout } = Bun.spawnSync([
    ...['ffmpeg', '-v', 'error', '-i', `${shots}/${shot}.png`, '-vf', card],
    ...output,
  ])
  const pixels = [...stdout].sort((a, b) => a - b)
  const paper = pixels[pixels.length >> 1]
  return (pixels.filter((p) => Math.abs(p - paper) > 60).length / pixels.length) * 100
}

async function pairing() {
  await device.install()
  await sleep(900)
  const { id, port } = await macbook.about()
  await macbook.say('icon')
  await device.say()
  await sleep(1200)
  await device.shot('01-looking')
  await sleep(2200)
  await device.shot('01-address')
  await device.say(`pair ${id} ${device.thisMac()} ${port}`)
  await sleep(800)
  await device.shot('02-asking')
  await macbook.say('connect')
  const state = await device.until(/Code\(/, 'a code on the phone', 8000)
  const code = state.match(/code=(\d+)/)![1]
  ok('the same code on the Mac', (await macbook.say()).includes(code), state)
  await device.shot('03-code')
  device.press('^Connect"|Connect')
  await sleep(300)
  await device.shot('04-agreed')
  await macbook.say('yes')
  await device.until(/devices \[MacBook\]/, 'paired and connected')
}

const tile = `${packageName}/app.shlorp.Tile`

/** Setup only ends when something came here and something went back. */
async function firstMinutes() {
  await device.until(/lesson Copy/, 'then it waits for a first copy')
  await sleep(700)
  await device.shot('05-first-wait')
  await macbook.until(/first\(/, 'the Mac asks for one')
  await macbook.say('example')
  await device.until(/shown Who’s a good dog\?.*lesson Got/, 'it falls out of the camera hole')
  await sleep(1000)
  await device.shot('05-first-got')
  device.press('Now send one back')
  await sleep(600)
  await device.shot('05-first-send')
  device.press('Add the button')
  await sleep(1500)
  await device.shot('05-first-ask', true)
  device.press('Add tile')
  await sleep(1200)
  await device.shot('05-first-added')
  device.shell('cmd statusbar expand-settings')
  await sleep(1200)
  await device.shot('05-first-shade', true)
  device.shell('cmd statusbar click-tile ' + tile)
  await macbook.until(/news.*Who’s a good dog.*from: Optional/, 'the button sends it back')
  await device.until(/gone Who’s.*lesson null/, 'and that was all')
  device.shell(`cmd statusbar remove-tile ${tile}; cmd statusbar collapse`)
  await sleep(1200)
  await device.shot('05-first-done')
  await device.say('clear')
  await sleep(700)
  await device.shot('05-empty')
}

async function toTheMac() {
  await device.say('light on')
  await device.say('look K7Q 2LM')
  await sleep(1200)
  await device.shot('07-light')
  ok('nothing leaves by itself when Shlorp opens', !/K7Q/.test(await macbook.say()))
  await device.say('light off')
  device.press('Send to MacBook')
  await macbook.until(/board K7Q 2LM/, 'the button sends it')
  await sleep(700)
  await device.shot('06-on-mac')
  await device.until(/shown null.*gone K7Q.*left 0/, 'and the card has left')
  await device.say('look https://github.com/emilkowalski/skills')
  await sleep(400)
  device.swipe(540, 700, 540, 350, 120)
  await macbook.until(/board https:\/\/github/, 'a swipe up too')
}

async function fromTheMac() {
  for (const text of [
    'Oat milk, coriander, eggs, the good bread',
    'npm run build && npm run preview',
    '#2F6FED',
    'नमस्ते, कल मिलते हैं 👋',
    'Moved to 4:30, same room. Bring the charger please',
  ]) {
    await macbook.say('copy ' + text)
    await sleep(450)
  }
  const inOrder = /(?=.*board Moved).*clips \[Moved.*नमस्ते.*#2F6FED.*npm.*Oat/
  await device.until(inOrder, 'five copies, in order, the last one on the clipboard')
  await sleep(700)
  await device.shot('09-from-mac')
  await macbook.say('old From this morning')
  await device.until(/clips \[Moved.*From this morning/, 'a late one goes in the list')
  ok('and not on the clipboard', /shown Moved.*board Moved/.test(await device.say()))
  device.press('2F6FED')
  await sleep(500)
  await device.until(/board #2F6FED/, 'a tap on a row copies it')
  await device.shot('10-colour')
  device.press('npm run')
  await sleep(500)
  await device.shot('11-code')
}

/** What Shlorp notices by itself, and what it then leaves to you. */
async function smart() {
  await macbook.say('copy +91 98765 43210')
  await device.until(/shown \+91/, 'a phone number from the Mac')
  await sleep(900)
  await device.shot('19-call')
  device.press('^Call"|Call')
  await sleep(1500)
  ok('Call opens the phone app', /dialer/.test(device.frontApp()), device.frontApp())
  await device.say('look https://maya.example/menu?utm_source=mail&day=5')
  device.press('Send to MacBook')
  await macbook.until(/board https:\/\/maya.example\/menu\?day=5/, 'a link is sent clean')
  for (const [text, offer] of [
    ['https://maya.example/menu', 'Open'],
    ['12 Jan 2031 at 10:00', 'Calendar'],
    ['maya@mail.example', 'Mail'],
    ['Order 40-2291', ''],
  ]) {
    await macbook.say('copy ' + text)
    await sleep(900)
    const all = ['Call', 'Open', 'Maps', 'Mail', 'Calendar'].filter((o) => device.find(o))
    ok(`${text}: ${offer || 'nothing'}`, all.join() === offer, all)
  }
  await device.say('hurry 4000')
  await device.say('look 4242 4242 4242 4242')
  await device.until(/shown •••• 4242/, 'a card number shows as dots')
  await sleep(500)
  await device.shot('20-secret')
  await device.until(/shown null(?!.*4242)/, 'and is forgotten after a while', 8000)
  await device.say('hurry 600000')
  device.hold('Order 40-2291')
  await sleep(900)
  await device.shot('21-delete')
  device.press('^Delete"|Delete')
  await sleep(500)
  ok('one copy is deleted', !/clips \[[^\]]*40-2291/.test(await device.say()))
}

async function files() {
  const name = 'Tax return 2026.pdf'
  const { path, sum } = someFile()
  const there = '/data/local/tmp/' + name
  const saved = '/sdcard/Download/' + name
  const sumOf = (file: string) => device.shell(`sha256sum '${file}'`).slice(0, 64)
  adb(device.serial, 'push', path, there)
  device.shell(`chmod 644 '${there}'; rm -f '${saved}'`)
  /** Copies them on the Mac and presses Send there. */
  const send = async (files: string) => {
    await macbook.say('copyfile ' + files)
    await sleep(600) // it looks four times a second
    await macbook.say('open')
    await macbook.until(/rows \["(Tax|2 files).*offer Send/, 'the Mac offers to send it')
    await macbook.say('command 36')
    await macbook.say('close')
  }
  await device.say('board Something')
  await macbook.say('copyfile ' + path)
  await device.until(/shown Tax return 2026.pdf/, 'the name of a file from the Mac', 10000)
  await sleep(700)
  await device.shot('08-file-get')
  device.press('^Get"|Get')
  await device.until(/there \[\/.*Tax return 2026.pdf\]/, 'Get gets it')
  await sleep(700)
  ok('and then it can be opened', !!device.find('^Open"|Open'))

  await send(path)
  await device.until(/clips \[Tax return 2026.pdf.*files [1-9]/, 'Send brings it by itself')
  ok('the clipboard stays as it was', /board Something/.test(await device.say()))
  await sleep(700)
  await device.shot('08-file')
  device.press('^Save"|Save')
  await sleep(1500)
  ok('Save puts it in Downloads', sumOf(saved) === sum, sumOf(saved))
  device.shell(`pm grant ${packageName} android.permission.POST_NOTIFICATIONS`)
  device.shell(`rm -f '${saved}'; input keyevent KEYCODE_HOME`)
  await sleep(700)
  const told = () => device.shell(`dumpsys notification | grep 'pkg=${packageName}.*id=3'`).trim()
  await macbook.say('copy Between')
  await macbook.say('copyfile ' + path)
  await sleep(1500)
  ok('a file that is only copied says nothing', !told(), told())
  await send(path)
  await sleep(1500)
  device.shell('cmd statusbar expand-notifications')
  await sleep(1200)
  await device.shot('08-notification', true)
  const note = device.find(name)
  ok('a file that comes while Shlorp is closed says so', !!note)
  if (note && !device.find('^Save"|Save')) {
    // only the first notification is open by itself
    device.shell(`input swipe ${note.x} ${note.y} ${note.x} ${note.y + 400} 300`)
    await sleep(900)
  }
  const save = device.find('^Save"|Save')
  if (save) device.shell(`input tap ${save.x} ${save.y}`)
  await sleep(1500)
  ok('Save works from there', sumOf(saved) === sum, sumOf(saved))
  ok('and then it is gone', !told(), told())
  device.shell('cmd statusbar collapse')
  await macbook.say('copy Between two')
  await send(path)
  await sleep(1500)
  ok('a new one says so again', !!told())
  await device.until(/shown Tax return 2026.pdf/, 'it is on the big card too')
  ok('and once you see it there, that is enough', !told(), told())
  await sleep(700)
  device.press('^Open"|Open')
  await sleep(2500)
  ok('Open gives it to another app', !device.frontApp().includes(packageName), device.frontApp())
  await device.shot('08-open', true)

  await macbook.say('copy Between')
  await device.until(/shown Between/, 'back again')
  const all = device.shell('content query --uri content://media/external/downloads')
  const id = all
    .split('\n')
    .find((line) => line.includes(name))
    ?.match(/_id=(\d+)/)?.[1]
  const share = `am start -a android.intent.action.SEND -n ${packageName}/app.shlorp.Send`
  const uri = 'content://media/external/downloads/' + id
  device.shell(
    `${share} -t application/pdf --grant-read-uri-permission -d ${uri} ` +
      `--eu android.intent.extra.STREAM ${uri}`,
  )
  const state = await macbook.until(/board \S+\/Tax return 2026.pdf/, 'the share sheet sends files')
  const got = state.match(/board (\/.*?) \|/)![1]
  ok('byte for byte', got !== path && sha256(readFileSync(got)) === sum)
  await sleep(1000)
  await macbook.say('copy Between again')
  await device.until(/shown Between again/, 'a text')
  await device.say('load ' + there)
  await device.until(/gone Tax return 2026.pdf sent 1 left 0/, 'and it can be sent from Shlorp')
  await severalFiles(there, send)
  device.shell(`rm -f '${there}' '${saved}'`)
}

async function severalFiles(there: string, send: (files: string) => Promise<void>) {
  const folder = newFolder()
  const names = ['Notes for Maya.txt', 'Tickets.pdf']
  for (const name of names) writeFileSync(`${folder}/${name}`, 'This is ' + name)
  const saved = () => names.map((name) => device.shell(`cat '/sdcard/Download/${name}'`)).join()
  const remove = () => names.forEach((name) => device.shell(`rm -f '/sdcard/Download/${name}'`))
  remove()
  await send(names.map((name) => `${folder}/${name}`).join('|'))
  await device.until(/shown 2 files: Notes for Maya.txt, Tickets.pdf/, 'two files at once')
  await sleep(900)
  await device.shot('08-files')
  ok('they can only be saved', !device.find('^Open"|Open'))
  device.press('Save all')
  await sleep(1500)
  ok('Save puts both in Downloads', saved() === names.map((n) => 'This is ' + n).join(), saved())
  remove()
  const notes = '/data/local/tmp/notes.txt'
  adb(device.serial, 'push', `${folder}/${names[0]}`, notes)
  device.shell('chmod 644 ' + notes)
  await device.say(`load ${there}|${notes}`)
  await device.until(/gone 2 files: \S.* sent 1 left 0/, 'and two go back to the Mac')
  await macbook.until(/rows? \S*"?2 files: /, 'which has them')
  device.shell('rm -f ' + notes)
}

/** Android can end any app at any time. */
async function restart() {
  const listed = (state: string) => state.match(/clips \[(.*?)\] \|/)![1]
  await device.say('look 4242 4242 4242 4242')
  const before = await device.until(/clips \[•••• 4242/, 'a card number on top')
  await sleep(500)
  device.shell('am force-stop ' + packageName)
  const after = await device.until(/devices \[MacBook\]/, 'back after a restart', 10000)
  const kept = listed(before).split(', ').slice(1).join(', ')
  ok('with everything it had, but not the card number', listed(after) === kept, [kept, after])
  await sleep(900)
  await device.shot('19-restart')
}

/** One at a time, and only for who does it the long way. */
async function hints() {
  const byHand = async () => {
    for (const text of ['One', 'Two', 'Three']) {
      await device.say('look ' + text)
      await sleep(500)
      device.press('Send to MacBook')
      await sleep(500)
    }
  }
  await byHand()
  await device.until(/hint Button/, 'a hint about the quick settings button')
  await sleep(500)
  await device.shot('22-hint-button')
  device.press('Close')
  await device.until(/hint null/, 'which can be closed')
  await byHand()
  await device.until(/hint Words/, 'and later one about the text menu')
  await sleep(500)
  await device.shot('23-hint-words')
}

async function photos(photo: string) {
  adb(device.serial, 'push', photo, photoThere)
  device.shell('chmod 644 ' + photoThere)
  await device.say('load ' + photoThere)
  await macbook.until(/board public\.(jpeg|png)/, 'a photo on the Mac', 10000)
  await device.until(/gone Photo sent 1 left 0/, 'the phone knows it arrived')
  await sleep(600)
  await macbook.say('copyimage ' + photo)
  await device.until(/shown Photo/, 'a photo from the Mac', 10000)
  await sleep(800)
  await device.shot('13-photo-back')
}

async function smoothness() {
  device.shell(`dumpsys gfxinfo ${packageName} reset`)
  for (let i = 0; i < 4; i++) {
    await macbook.say('copy Smooth ' + i)
    await sleep(700)
  }
  for (let i = 0; i < 4; i++) {
    await device.say('copy Up ' + i)
    await sleep(900)
  }
  const wanted = 'Total frames|Janky frames:|50th|90th|99th'
  const report = device.shell(`dumpsys gfxinfo ${packageName} | grep -E "${wanted}"`)
  console.log('     ' + report.trim().replace(/\n\s*/g, ', '))
}

async function fromOtherApps() {
  const words = "-t text/plain --es android.intent.extra.PROCESS_TEXT 'From any app'"
  const send = `${packageName}/app.shlorp.Send`
  device.shell(`am start -a android.intent.action.PROCESS_TEXT -n ${send} ${words}`)
  await macbook.until(/board From any app/, 'the text menu sends')
  await device.until(/hint null/, 'and who uses it needs no hint')
  await device.say('board From the tile')
  device.shell('input keyevent KEYCODE_HOME')
  await sleep(500)
  device.shell('cmd statusbar add-tile ' + tile)
  await sleep(1500)
  device.shell('cmd statusbar click-tile ' + tile)
  await macbook.until(/board From the tile/, 'the quick settings button sends')
  device.shell(`cmd statusbar remove-tile ${tile}; cmd statusbar collapse`)
}

async function inTheBackground() {
  await device.say()
  console.log('     on the screen: ' + memory().words)
  device.shell('input keyevent KEYCODE_HOME')
  const left = Date.now()
  const seconds = () => Math.round((Date.now() - left) / 1000)
  const letGo = () => /Activities:\s+0/.test(device.shell('dumpsys meminfo ' + packageName))
  await sleep(20000)
  while (!letGo() && seconds() < 40) await sleep(500)
  ok('lets go of its screen within half a minute', letGo() && seconds() <= 30, seconds() + ' s')
  console.log(`     ${seconds()} s after leaving: ${memory().words}`)
  if (photo) {
    await macbook.say('copyimage ' + photo)
    await sleep(1500)
  }
  await macbook.say('copy While you were away')
  await sleep(2500)
  let after = memory()
  for (let i = 0; i < 10 && after.total >= 50; i++) {
    await sleep(500) // Android tidies up when it has time for it
    after = memory()
  }
  console.log('     after a photo and a text: ' + after.words)
  ok('gives the memory of a photo back', after.total < 50, after.total)
  await device.until(
    /(?=.*devices \[MacBook\]).*shown While you were away.*clips \[While you were away/,
    'received while closed',
  )
  await sleep(1200)
  await device.shot('18-back')
  const ink = inkOnCard('18-back')
  ok('the big card is there again', ink > 1, ink + '%')
  if (photo) {
    device.press('Photo')
    await sleep(900)
    await device.until(/board Photo/, 'a photo from the history')
  }
}

async function macLeaves() {
  await macbook.quit()
  await device.until(/MacBook away/, 'notices that the Mac is gone')
  await device.say('copy Flight lands 18:20, terminal 2')
  await sleep(900)
  await device.until(/waiting 1/, 'a copy waits')
  await device.shot('16-waiting')
  await device.say('forget MacBook')
  await sleep(400)
  await device.until(/devices \[\]/, 'without devices it starts over')
  await device.shot('17-setup')
}

await test(
  async () => {
    await pairing()
    await firstMinutes()
    await toTheMac()
    await fromTheMac()
    await smart()
    await files()
    await hints()
    if (photo) await photos(photo)
    await smoothness()
    await fromOtherApps()
    await inTheBackground()
    await restart()
    await macLeaves()
  },
  () => {
    macbook.kill()
    device.leave()
    device.shell('rm -f ' + photoThere)
  },
)
