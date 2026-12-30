// The real Mac app with a pretend phone. About 45 s; the notch opens and closes while it runs.
// Run: mac/build.sh debug && bun mac/test/drive.ts photo.jpg. Pictures go to shots/.
import { existsSync, readFileSync } from 'fs'
import {
  mac,
  newFolder,
  ok,
  run,
  sha256,
  shotsIn,
  sleep,
  someFile,
  start,
  test,
} from '../../test/kit'

const photo = process.argv[2]
const shots = shotsIn(import.meta.dir)
const folder = newFolder()
const app = mac('Mac', { SHLORP_TEST: folder })
let phone: ReturnType<typeof start> | undefined

/** Tells the app something, gives it time to move, and looks. */
async function after(words: string, ms: number) {
  await app.say(words)
  await sleep(ms)
  return app.say()
}
const check = (what: string, state: string, ...want: RegExp[]) =>
  ok(
    what,
    want.every((w) => w.test(state)),
    state,
  )
const shot = (name: string) => app.shot(`${shots}/${name}.png`)

/** Where the open shape and the menu bar icon are. */
function places(state: string) {
  const [middle, top, iconX, iconY] = state
    .match(/middle (-?\d+) top (-?\d+) icon (-?\d+) (-?\d+)/)!
    .slice(1)
    .map(Number)
  const underIcon = top - 24 === iconY - 5
  return { underIcon, nearIcon: Math.abs(middle - iconX) < 200 }
}

async function withoutPhone() {
  await app.until(/looking/, 'the first start shows how to connect')
  await sleep(700)
  await shot('1-looking')
  check('opening the app shows the list', await after('reopen', 400), /\| list/)
  check(
    'works without a phone',
    await after('copy No phone needed', 400),
    /rows \["No phone needed/,
  )
  await shot('0-no-phone')
  await app.say('clear')
  check('Connect asks for the phone', await after('connect', 400), /looking/)
  check('the icon always opens the list', await after('icon', 300), /\| list/)
}

async function pairing() {
  const state = await after('connect', 300)
  const port = state.match(/port (\d+)/)![1]
  const pretend = start('phone', [import.meta.dir + '/../.build/debug/fakephone', port])
  phone = pretend
  const code = (await pretend.say('pair', /^code/)).slice('code '.length)
  await sleep(500)
  ok('the same code on both', (await app.say()).includes(code))
  await shot('2-code')
  await app.say('yes')
  await sleep(300)
  await shot('3-connected')
  ok(
    'they are paired',
    pretend.lines.some((line) => line.startsWith('paired')),
  )
  await pretend.say('connect', /^connected/)
  await sleep(4000)
  const resting = await app.say()
  ok('at rest the window is only the notch', atRest(resting), resting)
  return pretend
}
const atRest = (state: string) => /\| idle/.test(state) && !/window 500/.test(state)

async function copies(phone: ReturnType<typeof start>) {
  phone.tell('text Order 40-2291')
  await sleep(500)
  check('text arrives, ready to paste', await app.say(), /news/, /board Order 40-2291/)
  await shot('4-news')
  for (const text of [
    'Oat milk, coriander, eggs, the good bread',
    'npm run build && npm run preview',
    '#2F6FED',
    'https://github.com/emilkowalski/skills',
    'Moved to 4:30, same room. Bring the charger please',
    'नमस्ते, कल मिलते हैं 👋',
  ])
    await after('copy ' + text, 420)
  const got = await phone.say('got', /^got/)
  check('six copies reach the phone in order', got, /Oat milk.*npm.*2F6FED.*github.*Moved.*नमस्ते/)
  const state = await after('secret hunter2', 400)
  ok('passwords are left alone', !/rows \[[^\]]*hunter2/.test(state), state)
  if (photo) {
    console.log('     ' + (await phone.say('image ' + photo, /^image/)))
    await sleep(600)
    await shot('5-photo')
    check('a photo is on the clipboard', await app.say(), /board public\.(jpeg|png)/)
  }
}

async function files(phone: ReturnType<typeof start>) {
  const { path, sum } = someFile()
  const onBoard = (state: string) => state.match(/board (\/.*?) \|/)?.[1] ?? ''
  phone.tell('file ' + path)
  await sleep(700)
  const state = await app.say()
  const got = onBoard(state)
  check('a file arrives with its name', state, /news.*title: "Tax return 2026.pdf"/)
  ok('and can be pasted', got !== path && sha256(readFileSync(got)) === sum, state)
  ok('macOS treats it like a download', run('xattr', got).includes('quarantine'))
  await app.say('clear')
  ok('it can still be pasted after Clear', existsSync(got))
  await after(`copyfile ${path}|${folder}`, 500)
  check('several at once stay here', await after('copyfile ' + folder, 500), /rows \[\]/)
  check('an older version does not get files', await after('copyfile ' + path, 500), /waiting 1/)
  ok('the old one is gone', !existsSync(got))
  await after('copy goes past it', 400)
  phone.tell('takesfiles')
  await sleep(700)
  check('a newer version does', await phone.say('got', /^got/), /goes past it.*type 3 of 31\d+/)
  await after('open', 500)
  await shot('5-file')
  await after('close', 400)
  await app.say('clear')
}

async function keyboard() {
  const [arrowDown, enter] = ['key 125', 'key 36']
  check('the shortcut opens at once', await after('hotkey', 120), /\| list/, /key true/)
  await shot('6-list')
  await app.say(arrowDown)
  check('arrow keys', await after(arrowDown, 0), /at 2/)
  await shot('7-down')
  check('search', await after('find emil', 200), /rows \["github.com/)
  check('the list is as tall as what is in it', await app.say(), /tall 100 /)
  await shot('8-search')
  check('Enter copies and closes', await after(enter, 900), /idle/, /board https:\/\/github/)
}

async function awayAndBack(phone: ReturnType<typeof start>) {
  await phone.tell('leave')
  await sleep(300)
  await after('copy Flight lands 18:20, terminal 2', 500)
  check('waits while the phone is away', await after('open', 600), /waiting 1/)
  await shot('9-away')
  await phone.say('connect', /^connected/)
  await sleep(400)
  check('and then goes by itself', await phone.say('got', /^got/), /Flight/)
  check('nothing waits any more', await app.say(), /waiting 0/)
  phone.tell('text Hi from the phone')
  await sleep(500)
  check('arrives in the open list', await app.say(), /rows \["Hi from/)
  await shot('10-arrived-open')
}

async function rowMenu(phone: ReturnType<typeof start>) {
  const state = await after('rowmenu Send to Pixel 7', 900)
  ok(
    'a right click on a row has a menu',
    app.lines.some((line) => line.startsWith('menu ["Send to Pixel 7"]')),
  )
  check('the list stays open', state, /\| list/, /key true/)
  const got = await phone.say('got', /^got/)
  ok('it is sent again', got.split('Hi from the phone').length === 2, got)
  await after('close', 500)
}

async function menuBarIcon(phone: ReturnType<typeof start>) {
  let state = await after('icon', 400)
  const { underIcon, nearIcon } = places(state)
  check('the icon opens the list', state, /\| list/, /key true/)
  ok('right under the icon', underIcon && nearIcon, state)
  await shot('12-under-icon')
  await app.say(`iconshot ${shots}/icon.png`)
  state = await after('icon', 400)
  ok('a second click closes it, the notch is back', atRest(state), state)

  await after('icon', 200)
  phone.tell('text While open')
  await sleep(400)
  check('arrives in the drop-down', await app.say(), /rows \["While open/, /\| list/)
  await after('icon', 400)
  phone.tell('text After')
  await sleep(400)
  state = await app.say()
  ok('news still comes from the notch', /news/.test(state) && !places(state).underIcon, state)
  state = await after('icon', 400)
  ok('and the icon still opens under itself', places(state).underIcon, state)

  await after('close', 400)
  await after('open', 500)
  await after('close', 400)
  await after('click right', 500)
  await after('menuoff', 500)
  check('answers clicks after a right click', await after('click left', 500), /\| list/)
  check('a second click closes', await after('click left', 500), /\| idle/)
  await after('open', 400)
  await after('clear', 300)
  await shot('11-empty')
  await after('close', 500)
}

async function restart() {
  const cost = () => run('ps', '-o', 'rss=,time=', '-p', String(app.pid))
  const before = cost()
  await sleep(4000)
  console.log(`     at rest: memory in KB and processor time ${before} -> ${cost()}`)
  await app.quit()
  app.start()
  await app.until(/port [1-9]/, 'starts again')
  await sleep(500)
  check('remembers the phone', await app.say(), /idle/)
  const mode = run('stat', '-f', '%Lp', folder + '/devices.json')
  ok('the keys can only be read by you', mode === '600', mode)
  await app.quit()
}

await test(
  async () => {
    await withoutPhone()
    const phone = await pairing()
    await copies(phone)
    await keyboard()
    await files(phone)
    await awayAndBack(phone)
    await rowMenu(phone)
    await menuBarIcon(phone)
    await restart()
  },
  () => {
    app.kill()
    phone?.kill()
  },
)
