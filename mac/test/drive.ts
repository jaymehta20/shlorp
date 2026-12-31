// The real Mac app with a pretend phone. About 45 s; the notch opens and closes while it runs.
// Run: mac/build.sh debug && bun mac/test/drive.ts photo.jpg. Pictures go to shots/.
import { existsSync, readdirSync, readFileSync, truncateSync, writeFileSync } from 'fs'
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
  await sleep(300)
  await firstCopy(pretend)
  const resting = await app.say()
  ok('at rest the window is only the notch', atRest(resting), resting)
  return pretend
}
/** Setup only ends when something went there and something came back. */
async function firstCopy(phone: ReturnType<typeof start>) {
  check('then it asks for a first copy', await app.say(), /first\(phone: true\)/)
  check('a card number does not count', await after('copy 4242 4242 4242 4242', 500), /first\(/)
  check(
    'the example is one',
    await after('example', 400),
    /news.*Who’s a good.*Sent to/,
    /board Who’s/,
  )
  await shot('3-first-copy')
  ok('and the phone has it', (await phone.say('got', /^got/)).includes('Who’s a good dog?'))
  phone.tell('text 14 Hill Road')
  await app.until(/news.*14 Hill Road/, 'one comes back')
  await app.until(/news.*You’re all set/, 'and it says how to open the list')
  await sleep(400)
  await shot('3-all-set')
  await app.until(/\| idle/, 'and that was all')
  await sleep(500)
  await app.say('clear')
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
  check('a folder stays here', await after('copyfile ' + folder, 500), /rows \[\]/)
  check('an older version does not get files', await after('copyfile ' + path, 500), /waiting 1/)
  ok('the old one is gone', !existsSync(got))
  await after('copy goes past it', 400)
  phone.tell('takesfiles')
  await sleep(700)
  check('a newer version does', await phone.say('got', /^got/), /goes past it.*type 3 of 31\d+/)

  const two = folder + '/Notes for Maya.txt'
  writeFileSync(two, 'Bring the charger, the blue folder and\nthe tickets.')
  await after(`copyfile ${path}|${two}`, 500)
  check(
    'it still does not get several at once',
    await phone.say('got', /^got/),
    /type 3 of \d+ bytes"\]$/,
  )
  phone.tell('takesseveral')
  await sleep(500)
  check('one that takes them does', await phone.say('got', /^got/), /type 4 of 31\d+ bytes"\]$/)
  phone.tell(`files ${path}|${path}|${two}`)
  await sleep(700)
  const several = await app.say()
  check(
    'several arrive together',
    several,
    /rows \["3 files: Tax return 2026.pdf, Tax return 2026 2.pdf, Notes/,
  )
  const place = onBoard(several).split('/').slice(0, -1).join('/')
  ok('and can all be pasted', readdirSync(place).length === 3, several)
  await after('open', 500)
  await shot('5-file')
  check('Space shows what is in it', await after('key 49', 500), /peek 3 files, /)
  await shot('5-files-big')
  await after('close', 400)
  await app.say('clear')
}

/** Space, and what else the keys do then. */
async function lookCloser() {
  const [space, esc, enter, up, down] = ['key 49', 'key 53', 'key 36', 'key 126', 'key 125']
  await after('copy ' + Array(60).fill('A long letter goes on, and on.').join(' '), 400)
  await after('copy Oat milk, coriander, eggs, the good bread', 400)
  await after('hotkey', 200)
  check('Space shows the copy big', await after(space, 500), /peek 41 letters/)
  await shot('19-look')
  check('the arrows go on to the next one', await after(down, 500), /peek 1,?859 letters/)
  await shot('20-look-long')
  if (photo) {
    for (let i = 0; i < 20 && !/peek .* × /.test(await app.say()); i++) await after(down, 60)
    await sleep(500)
    check('a photo too', await app.say(), /peek \d+ × \d+/)
    await shot('21-look-photo')
  }
  check('Esc goes back to the list', await after(esc, 400), /peek - .*/, /\| list/)
  check('typing goes back to the search', await after('find oat', 200), /peek -/, /rows \["Oat/)
  check('and there Space is a space', await after(space, 200), /peek -/)
  await app.say('find ')
  await app.say(up)
  await after(space, 300)
  check('Enter copies it', await after(enter, 500), /\| idle/, /board Oat milk/)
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
    app.lines.some((line) =>
      line.startsWith('menu ["Look closer", "Send to Pixel 7", "", "Delete"]'),
    ),
  )
  check('the list stays open', state, /\| list/, /key true/)
  const got = await phone.say('got', /^got/)
  ok('it is sent again', got.split('Hi from the phone').length === 2, got)
  await after('close', 500)
}

/** What Shlorp notices by itself, and what it then leaves to you. */
async function smart(phone: ReturnType<typeof start>) {
  await app.say('clear')
  await after('copy 4242 4242 4242 4242', 400)
  await after('open', 500)
  let state = await after('copy https://maya.example/menu?utm_source=mail&day=5', 400)
  check('a card number shows as dots', state, /rows \["maya.example\/menu\?day=5", "•••• 4242"\]/)
  let got = await phone.say('got', /^got/)
  ok('it is not sent, and links are sent clean', /menu\?day=5/.test(got) && !/4242/.test(got), got)
  check('your own clipboard keeps the link as it was', state, /board \S+utm_source/)
  check('a link can be opened', state, /offer Open/)
  await shot('13-link')
  check('the secret can be sent', await after('key 125', 100), /at 1 .*offer Send/)
  await shot('14-secret')
  state = await after('command 36', 500)
  await shot('15-sent')
  got = await phone.say('got', /^got/)
  ok('and then it is', /4242/.test(got), got)
  check('the list stays open', state, /\| list/)
  state = await after('command 51', 300)
  check('Command Backspace deletes one copy', state, /rows \["maya[^,]*"\]/, /at 0/)
  await after('command 36', 500)
  ok(
    'Command Enter opens the link',
    app.lines.some((l) => /^opens .*menu\?day=5/.test(l)),
  )
  await after('open', 400)
  for (const [text, offer] of [
    ['+91 98765 43210', 'Call'],
    ['14 MG Road, Bengaluru 560001', 'Maps'],
    ['maya@mail.example', 'Mail'],
    ['Dinner with Maya, tomorrow 7:30 pm', 'Calendar'],
    ['Moved to 4:30, same room', '-'],
    ['1767182400000', '-'],
  ])
    check(`${text}: ${offer}`, await after('copy ' + text, 450), RegExp(`offer ${offer} `))
  await after('command 36', 100)
  await after('close', 400)
  phone.tell('text +91 98765 43210')
  await sleep(600)
  await shot('16-call')

  // forgotten after a while: secrets, and the codes that come from a phone
  await app.say('forget 0.5')
  phone.tell('text 482913')
  await after('copy 5555 5555 5555 4444', 300)
  state = await after('copy 560001', 1200)
  ok('codes and secrets leave the list', !/482913|4444/.test(state), state)
  check('and other numbers do not', state, /rows \["560001"/)
  await app.say('forget 600')

  const big = folder + '/Holiday film.mov'
  writeFileSync(big, '')
  truncateSync(big, 65 << 20)
  await after('close', 400)
  state = await after('copyfile ' + big, 500)
  check('too big: says nothing', state, /\| idle/, /big Holiday film.mov/)
  await after('open', 500)
  await shot('17-too-big')
  check('until something else is copied', await after('copy small', 400), /big - /)

  await after('copyimage ' + shots + '/5-file.png', 900)
  await app.say('find TAX RETURN')
  // the very first time on a Mac, macOS needs a while to get ready
  const found = await app.wait(/rows \["Photo"\]/, 40000)
  check('finds words inside a picture', found, /rows \["Photo"\]/)
  await shot('18-words')
  state = await after('rowmenu Copy the text in it', 900)
  check('and copies them out', state, /board .*Tax return 2026/)
  await after('close', 400)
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

async function restart(phone: ReturnType<typeof start>) {
  await app.say('clear')
  const files = () => (existsSync(folder + '/history') ? readdirSync(folder + '/history') : [])
  await after('copy Still here tomorrow', 400)
  await after(`copyfile ${folder}/Notes for Maya.txt|${someFile().path}`, 500)
  await after('copy 4242 4242 4242 4242', 400)
  phone.tell('text 482913')
  await sleep(500)
  ok('codes and secrets are not on the disk', files().length === 2, files())
  await app.say('copy Copied last')
  await sleep(300) // it looks four times a second
  const cost = () => run('ps', '-o', 'rss=,time=', '-p', String(app.pid))
  const before = cost()
  await sleep(4000)
  console.log(`     at rest: memory in KB and processor time ${before} -> ${cost()}`)
  await app.quit()
  app.start()
  await app.until(/port [1-9]/, 'starts again')
  await sleep(500)
  check('remembers the phone', await app.say(), /idle/)
  check(
    'and what was copied',
    await app.say(),
    /rows \["Copied last", "2 files: Notes for Maya.txt, Tax[^"]*", "Still here tomorrow"\]/,
  )
  await after('open', 400)
  check('two files can still be pasted', await after('key 125', 50), /at 1/)
  check('from where they were', await after('key 36', 700), /board \/.*Notes for Maya.txt/)
  ok('Clear also empties the disk', (await after('clear', 400)) !== '' && !files().length, files())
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
    await lookCloser()
    await files(phone)
    await awayAndBack(phone)
    await rowMenu(phone)
    await smart(phone)
    await menuBarIcon(phone)
    await restart(phone)
  },
  () => {
    app.kill()
    phone?.kill()
  },
)
