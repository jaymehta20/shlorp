// The connection code of the Windows app against the real Mac app, and against itself. About 40 s.
// Run: mac/build.sh debug && bun win/test/core.ts photo.jpg
// Or the same with the real Linux app: linux/test/box.sh && bun win/test/core.ts photo.jpg linux
import { randomBytes } from 'crypto'
import { mkdirSync, readFileSync, renameSync, rmSync, truncateSync, writeFileSync } from 'fs'
import {
  type App,
  mac,
  newFolder,
  ok,
  run,
  service,
  sha256,
  sleep,
  someFile,
  start,
  test,
} from '../../test/kit'
import { guesses, idlers, network, slowStranger } from '../../test/network'
import { bring, linuxApp, removeScreens, thisMac } from '../../linux/test/box'
import { buildPeer } from './peer'

const photo = process.argv[2]
const onLinux = process.argv[3] === 'linux'
const host = onLinux ? thisMac : '127.0.0.1'
let computer = (name: string) => linuxApp(name)
if (onLinux) bring(photo)
else {
  const peer = await buildPeer()
  ok('its own small tests', run(peer).includes('self test ok'))
  computer = (name) => start(name, [peer, name, newFolder()])
}

const macbook = mac('Mac', { SHLORP_TEST: newFolder() })
const pc = computer('PC')
const studio = computer('Studio')
const [aMac, aPc] = [1, 2]

/** Puts a PC on Bonjour, where the Mac looks. */
const announced: Bun.Subprocess[] = []
async function announce(x: App) {
  const { id, port } = await x.about()
  const command = ['dns-sd', '-R', x.name, service, 'local', port, 'v=2', 'id=' + id, 'k=2']
  announced.push(Bun.spawn(command, { stdout: 'ignore', stderr: 'ignore' }))
}
/** The PCs do not look on Bonjour here, so the test tells `x` where `y` is. */
async function meet(x: App, y: App, kind: number, at: string = host) {
  const { id, port } = await y.about()
  await x.say(`meet ${id} ${at} ${port} ${kind} ${y.name}`)
}
async function pair(x: App, y: App, stranger?: () => Promise<boolean>) {
  await x.until(new RegExp(`found \\[[^\\]]*"${y.name}"`), `${x.name} finds ${y.name}`)
  await x.say('tap ' + y.name)
  const codeIn = /(?:code\("|pairing 3 )(\d{6})/
  const state = await x.until(codeIn, 'a code on ' + x.name)
  const code = state.match(codeIn)![1]
  ok('the same code on ' + y.name, (await y.say()).includes(code))
  if (stranger) {
    ok('a slow stranger is too late', !(await stranger()))
    ok('and the code stays', (await x.say()).includes(code))
  }
  await y.say('yes')
  await x.say('yes')
}

async function pcAndMac() {
  await Promise.all([announce(pc), announce(studio)])
  await meet(pc, macbook, aMac)
  await pc.say('pair')
  // before the PC tells it about Studio, for the same reason as below
  await macbook.until(/found \[(?=[^\]]*"PC")(?=[^\]]*"Studio")/, 'the Mac finds both')
  await pair(macbook, pc)
  await pc.until(/devices \["Mac" \]/, 'the PC knows the Mac')
  await macbook.until(/devices \["PC"\]/, 'and the Mac knows the PC')
  await macbook.say('copy From the Mac')
  await pc.until(/board From the Mac/, 'a copy reaches the PC')
  await pc.say('copy नमस्ते from the PC')
  await macbook.until(/board नमस्ते from the PC/, 'and back, in any script')
  await pc.say('copyimage ' + photo)
  await macbook.until(/rows \["Photo"/, 'a photo reaches the Mac')
  const { path, sum } = someFile()
  if (onLinux) bring(path)
  await pc.say('copyfile ' + path)
  if (onLinux) {
    await macbook.until(/rows \["Tax return 2026.pdf"/, 'the name of a file')
    await pc.say('take') // Send
  }
  const state = await macbook.until(/board \S+\/Tax return 2026.pdf/, 'a file with its name')
  const there = state.match(/board (\/.*?) \|/)![1]
  ok('byte for byte', there !== path && sha256(readFileSync(there)) === sum)
  await macbook.say('copy Between')
  await pc.until(/board Between/, 'a text')
  await macbook.say('copyfile ' + path)
  await pc.until(/rows \["Tax return 2026.pdf"/, 'the name of a file from the Mac')
  if (!onLinux) {
    await pc.say('get')
    await pc.until(/ended here/, 'which it can get')
  } // drive.ts does that with the real Linux app
  await macbook.say('sendto PC')
  await pc.until(new RegExp('board Tax return 2026.pdf ' + sum.slice(0, 12)), 'a file from the Mac')
}

async function threeDevices() {
  await meet(pc, studio, aPc, `192.0.2.1,${host}`) // the first address leads nowhere
  await meet(studio, macbook, aMac) // in a machine of its own, the address that the PC saw is wrong
  await studio.say('pair')
  await pc.say('pair')
  await pair(pc, studio, await slowStranger((await pc.about()).port))
  await studio.until(/devices \[(?=[^\]]*"PC")(?=[^\]]*"Mac")/, 'Studio is connected to both')
  await macbook.until(/devices \[(?=[^\]]*"PC")(?=[^\]]*"Studio")/, 'and the Mac knows Studio')
  await studio.say('copyimage ' + photo)
  const sum = sha256(readFileSync(photo)).slice(0, 12)
  await pc.until(new RegExp('board image ' + sum), 'a photo from PC to PC, byte for byte')
  await macbook.say('copy To everyone')
  await pc.until(/board To everyone/, 'one copy to the PC')
  await studio.until(/board To everyone/, 'and to Studio')
}

/** Over the limit, and a folder: only offered, until somebody gets it. */
async function somethingBig() {
  const folder = newFolder()
  const film = folder + '/Goa 2026.mov'
  writeFileSync(film, Buffer.concat(Array(150).fill(randomBytes(1 << 20))))
  const trip = folder + '/Trip'
  for (let day = 0; day < 10; day++) {
    mkdirSync(`${trip}/Day ${day}`, { recursive: true })
    for (let i = 0; i < 50; i++) writeFileSync(`${trip}/Day ${day}/${i}.jpg`, randomBytes(9000 * i))
  }
  const same = (a: string, b: string) => Bun.spawnSync(['diff', '-r', a, b]).exitCode === 0
  const there = (state: string) => state.match(/there \[(.*?)\]/)![1]
  /** The same copy must get from one to the other, whoever of the two called. */
  const fetched = async (x: App, path: string, name: string) => {
    await x.until(new RegExp(`rows \\["${name}"`), `${x.name} hears about ${name}`)
    await x.say('get')
    return there(
      await x.until(new RegExp(`ended here \\| there \\[\\S*.*${name}`), 'gets it', 30000),
    )
  }

  await macbook.say('copyfile ' + film)
  ok('the same as on the Mac', same(film, await fetched(pc, film, 'Goa 2026.mov')))
  ok('and on the other one', same(film, await fetched(studio, film, 'Goa 2026.mov')))
  await macbook.say('copyfile ' + trip)
  ok('a whole folder', same(trip, await fetched(pc, trip, 'Trip')))

  await pc.say('offer ' + film)
  ok('from PC to PC', same(film, await fetched(studio, film, 'Goa 2026.mov')))
  await pc.until(/ended sent/, 'the PC knows that it is there')
  for (const [path, name] of [
    [film, 'Goa 2026.mov'],
    [trip, 'Trip'],
  ]) {
    await pc.say('offer ' + path)
    await macbook.until(new RegExp(`rows \\["${name}".*far [1-9]`), 'the Mac hears about ' + name)
    await macbook.say('open')
    await macbook.say('key 36')
    const state = await macbook.until(
      new RegExp(`board \\S*Downloads/${name}`),
      'and gets it',
      30000,
    )
    ok('the same as on the PC', same(path, state.match(/board (\/.*?) \|/)![1]))
    await macbook.say('close')
  }

  const long = folder + '/Long.mov'
  writeFileSync(long, 'long')
  truncateSync(long, 4e9)
  for (const giver of [pc, macbook]) {
    await giver.say((giver === pc ? 'offer ' : 'copyfile ') + long)
    await studio.until(/rows \["Long.mov"/, 'something long from ' + giver.name)
    await studio.say('get')
    await studio.until(/progress [1-9]\d{6}/, 'on its way')
    await studio.say('cut')
    await sleep(300)
    const far = Number((await studio.say()).match(/progress (\d+)/)![1])
    await studio.until(/progress (?!0\b)\d+/, 'a line broke')
    await sleep(1200)
    const now = Number((await studio.say()).match(/progress (\d+)/)?.[1] ?? 4e9)
    ok('it goes on from there', now > far, [far, now])
    await studio.say('stop')
    await studio.until(/ended stopped/, 'stopped')
    await giver.until(giver === pc ? /ended stopped/ : /progress \[\]/, 'there too')
    await giver.say('copy Something else')
    await studio.until(/rows \["Something else"/, 'and a text')
  }
  rmSync(long)
  await pc.say('offer ' + film)
  await studio.until(/rows \["Goa/, 'an offer')
  renameSync(film, film + '.old')
  await studio.say('get')
  await studio.until(/ended gone/, 'but it is not there any more')
}

async function awayAndBack() {
  await studio.quit()
  await macbook.until(/Studio away/, 'the Mac sees Studio leave')
  await pc.until(/Studio away/, 'the PC too')
  await pc.say('copy While you slept')
  await pc.until(/waiting 1/, 'it waits')
  await macbook.say('copy Newer')
  await pc.until(/board Newer/, 'a newer one')
  studio.start()
  await studio.until(/board Newer/, 'Studio is back, with the newest on its clipboard', 15000)
  await studio.until(/rows \["Newer" "While you slept"/, 'and both in order', 12000)
}

async function onlySome() {
  await pc.say('mute Mac')
  await pc.say('copy Not for the Mac')
  await studio.until(/board Not for the Mac/, 'switched off for the Mac')
  ok('the Mac does not get it', !/Not for/.test(await macbook.say()))
  await pc.say('sendto Mac')
  await macbook.until(/board Not for the Mac/, 'sent there by hand')
  await pc.say('mute Mac')
  const long = newFolder() + '/Long.mov'
  writeFileSync(long, 'long')
  truncateSync(long, 20e9)
  if (!onLinux) {
    await macbook.say('copyfile ' + long)
    await studio.until(/rows \["Long.mov"/, 'something long')
    await studio.say('get')
    await studio.until(/progress [1-9]\d{6}/, 'on its way')
  }
  await macbook.say('remove Studio')
  await pc.until(/devices \["Mac" \]/, 'removed on the PC too')
  const studioNow = await studio.until(/devices \[\]/, 'Studio starts clean')
  if (!onLinux) {
    ok('nothing comes any more', /progress - \| ended gone/.test(studioNow), studioNow)
    await macbook.until(/progress \[\]/, 'and nothing goes there')
  }
  await pc.say('remove Mac')
  await macbook.until(/devices \[\]/, 'the PC can remove the Mac')
}

/** Two PCs of their own, with a network between them that the test can spoil. */
const left = computer('Left')
const right = computer('Right')
const front = computer('Front')
const behind = computer('Behind')
let networks: Awaited<ReturnType<typeof network>>[] = []
async function introduce() {
  const [toLeft, toRight] = networks
  const [aboutLeft, aboutRight] = [await left.about(), await right.about()]
  await left.say(`meet ${aboutRight.id} ${host} ${toRight.port} ${aPc} Right`)
  await right.say(`meet ${aboutLeft.id} ${host} ${toLeft.port} ${aPc} Left`)
  await right.say('pair')
  await left.say('pair')
  await pair(left, right)
}
const connected = (name: string) => new RegExp(`devices \\["${name}" \\]`)

async function badNetwork() {
  networks = [await network((await left.about()).port), await network((await right.about()).port)]
  await introduce()
  await left.until(connected('Right'), 'Left and Right')
  const connections = () => networks[0].connections() + networks[1].connections()
  const before = connections()
  for (const n of networks) n.slow(250_000)
  await left.say('copyimage ' + photo)
  await sleep(1000)
  await right.say('copy Meanwhile')
  await right.until(/rows \["Meanwhile" "Photo"/, 'a slow photo and a copy the other way', 25000)
  await left.until(/board Meanwhile/, 'both arrive')
  ok('without connecting again', connections() === before, connections() - before)
  for (const n of networks) n.slow(Infinity)

  // whoever has to call depends on the ids, so both of them get their turn
  for (const [x, y] of [
    [left, right],
    [right, left],
  ]) {
    for (const n of networks) n.cut()
    await x.kill(9)
    x.start()
    await x.until(connected(y.name), `${x.name} is back, ${y.name} noticed nothing`, 9000)
  }
}

async function bothRemoved() {
  await right.quit()
  await left.until(/Right away/, 'Right leaves')
  await left.say('remove Right')
  await left.quit()
  right.start()
  await right.say('remove Left')
  left.start()
  await introduce()
  const clean = /pairing 1 .*devices \[\]/
  await left.until(clean, 'they removed each other: Left starts clean')
  await right.until(clean, 'and Right too')
  await introduce()
  await left.until(connected('Right'), 'and then they can pair again')
}

/** A firewall keeps out whoever calls, and lets its own calls leave. */
async function firewall() {
  const ids = [(await front.about()).id, (await behind.about()).id]
  // the lower id calls, and here it cannot get through
  const [caller, blocked] = ids[0] < ids[1] ? [front, behind] : [behind, front]
  const nowhere = `${[...ids].sort()[1]} ${host} 1 ${aPc} ${blocked.name}`
  await caller.say('meet ' + nowhere)
  await caller.say('pair')
  await caller.say('tap ' + blocked.name)
  await caller.until(/pairing 1 +unanswered/, 'it says that nobody answers')
  await meet(blocked, caller, aPc)
  await blocked.say('pair')
  await pair(blocked, caller)
  await caller.until(connected(blocked.name), 'the one behind the firewall calls instead')
  await caller.say('copy In')
  await blocked.until(/board In/, 'a copy gets in')
  await blocked.say('copy Out')
  await caller.until(/board Out/, 'and out')
  await blocked.kill(9)
  blocked.start()
  await meet(blocked, caller, aPc)
  await blocked.until(connected(caller.name), 'and after a restart', 9000)
}

async function strangers() {
  const { port } = await left.about()
  const stop = idlers(port)
  await right.quit()
  right.start()
  await right.until(connected('Left'), 'idle strangers keep nobody out')
  stop()
  await left.say('pair')
  const tries = await guesses(port)
  ok('a stranger gets five tries at the number', tries === 5, tries)
  await left.until(/pairing 1/, 'and you can still add a device')
}

await test(
  async () => {
    const friendly = async () => {
      await pcAndMac()
      await threeDevices()
      if (!onLinux) await somethingBig() // drive.ts does that with the real Linux app
      await awayAndBack()
      await onlySome()
    }
    const unfriendly = async () => {
      await badNetwork()
      await bothRemoved()
      await strangers()
    }
    await Promise.all([friendly(), unfriendly(), firewall()])
  },
  () => {
    for (const app of [macbook, pc, studio, left, right, front, behind]) app.kill()
    for (const service of announced) service.kill()
    for (const n of networks) n.stop()
    if (onLinux) removeScreens()
  },
)
