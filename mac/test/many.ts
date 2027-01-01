// Three real copies of the Mac app that find each other over Bonjour, like at home. About 20 s.
// Run: mac/build.sh debug && bun mac/test/many.ts. Pictures go to shots/.
import { type App, mac, ok, shotsIn, sleep, test } from '../../test/kit'

const shots = shotsIn(import.meta.dir)
const photo = shots + '/20-found.png'
const a = mac('Mac A')
const b = mac('Mac B')
const studio = mac('Studio')
const all = [a, b, studio]

async function pair(x: App, y: App) {
  await x.until(new RegExp(`found \\[[^\\]]*"${y.name}"`), `${x.name} finds ${y.name}`)
  await x.say('tap ' + y.name)
  const state = await x.until(/code\("\d+/, 'a code on ' + x.name)
  const code = state.match(/code\("(\d+)/)![1]
  ok('the same code on ' + y.name, (await y.say()).includes(code))
  await y.say('yes')
  await x.say('yes')
}
const knows = (names: string[]) =>
  new RegExp(`devices \\[${names.map((name) => `(?=[^\\]]*"${name}")`).join('')}[^\\]]*\\]`)

/** Two minutes after a copy on another Mac, Apple brings back what was on the clipboard before. */
async function comesBack() {
  const offer = async () => {
    await b.say('remote On another Mac')
    await sleep(700)
    await b.say('uncover')
    await sleep(700)
  }
  for (const copy of ['copy Once', 'copyfile ' + photo, 'copyimage ' + photo]) {
    await b.say(copy)
    await a.until(
      copy.startsWith('copy ') ? /rows \["Once"/ : /rows \["(?!Once)/,
      copy.split(' ')[0],
    )
    await a.say('clear')
    await offer()
    ok('comes only once', /rows \[\]/.test(await a.say()), await a.say())
  }
  await b.say('copy Twice')
  await a.until(/rows \["Twice"/, 'a copy')
  await a.say('clear')
  await b.say('copy Twice')
  await a.until(/rows \["Twice"/, 'the same again, by hand')

  // what Shlorp itself put there
  for (const copy of ['copy From A', 'copyimage ' + photo, 'copyfile ' + import.meta.path]) {
    await b.say('clear')
    await a.say(copy)
    await b.until(/rows \["/, 'from A: ' + copy.split(' ')[0])
    await a.say('clear')
    await offer()
    ok('B does not send it back', /rows \[\]/.test(await a.say()), await a.say())
  }
}

await test(
  async () => {
    await a.until(/looking.*found \["Mac B", "Studio"\]/, 'the others are in the list')
    await sleep(400)
    await a.shot(shots + '/20-found.png')
    await pair(a, b)
    await a.until(/devices \["Mac B"\]/, 'A and B are connected')
    await sleep(350)
    await a.shot(shots + '/21-connected.png')
    await b.say('pair')
    await pair(b, studio)
    for (const x of all) {
      const others = all.filter((y) => y !== x).map((y) => y.name)
      await x.until(knows(others), x.name + ' is connected to both')
    }

    await b.say('copy For everyone')
    await a.until(/board For everyone/, 'a copy reaches A')
    await studio.until(/board For everyone/, 'and the one it was never paired with')
    await sleep(350)
    await studio.shot(shots + '/22-from.png')
    await a.say('copy K7Q 2LM')
    await b.until(/board K7Q/, 'and back')
    await studio.until(/board K7Q/, 'to both')

    await b.say('mute Studio')
    await b.say('copy Not for Studio')
    await a.until(/board Not for Studio/, 'switched off for Studio: A still gets it')
    ok('Studio does not', !/Not for/.test(await studio.say()))
    await b.say('sendto Studio')
    await studio.until(/board Not for Studio/, 'sent to Studio by hand')
    await b.say('mute Studio')
    await b.say('remote From an iPhone')
    await sleep(500)
    ok("copies from Apple's Universal Clipboard stay here", !/iPhone/.test(await a.say()))
    await comesBack()

    await studio.quit()
    await a.until(/"Studio away"/, 'A sees Studio leave')
    await a.say('copy While Studio slept')
    await a.until(/waiting 1/, 'waits for Studio')
    await b.say('copy Newer')
    await a.until(/board Newer/, 'a newer one')
    studio.start()
    await studio.until(/board Newer/, 'Studio is back, with the newest on its clipboard', 12000)
    await studio.until(/rows \["Newer", "While Studio slept"/, 'and both in order')

    await a.say('remove Studio')
    await b.until(/devices \["Mac A"\]/, 'removed on B too')
    await studio.until(/devices \[\]/, 'Studio starts clean')
    await b.say('copy Private')
    await sleep(500)
    ok('and gets nothing any more', !/Private/.test(await studio.say()))
  },
  () => all.forEach((x) => x.kill()),
)
