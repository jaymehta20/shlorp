// Things over 64 MB and folders, between the trial app and the real Mac app.
// Run: [SERIAL=emulator-5554] bun android/test/big.ts [megabytes], 150 when you do not say
import { createReadStream, mkdirSync, truncateSync, writeFileSync } from 'fs'
import { createHash, randomBytes } from 'crypto'
import { mac, newFolder, ok, shotsIn, sleep, test } from '../../test/kit'
import { adb, anyDevice, phone } from './phone'

shotsIn(import.meta.dir)
const megabytes = Number(process.argv[2] ?? 150)
const device = phone(anyDevice())
const folder = newFolder()
const home = newFolder()
const macbook = mac('MacBook', { SHLORP_TEST: home })
const there = '/sdcard/Android/data/app.shlorp.trial/files/Download'

async function hashOf(path: string) {
  const hash = createHash('sha256')
  for await (const part of createReadStream(path)) hash.update(part)
  return hash.digest('hex')
}
const hashThere = (path: string) => device.shell(`sha256sum "${path}"`).split(' ')[0]
function film(name: string, megabytes: number) {
  const path = `${folder}/${name}`
  const part = randomBytes(1 << 20)
  writeFileSync(path, Buffer.concat(Array(megabytes).fill(part)))
  return path
}
/** Seconds until it is there, and how fast that was. */
async function timed(what: string, bytes: number, done: () => Promise<unknown>) {
  const begin = Date.now()
  await done()
  const s = (Date.now() - begin) / 1000
  console.log(`     ${what}: ${s.toFixed(1)} s, ${Math.round(bytes / 1e6 / s)} MB/s`)
}

async function pair() {
  const { id, port } = await macbook.about()
  await macbook.say('connect')
  await device.say(`pair ${id} ${device.thisMac()} ${port}`)
  await device.until(/Code\(/, 'a code on the phone', 8000)
  await macbook.say('yes')
  await device.say('confirm')
  await device.until(/devices \[MacBook\]/, 'paired')
  for (const app of [device, macbook]) await app.say('skip')
}

test(
  async () => {
    await device.install()
    await device.say()
    await sleep(1500)
    await pair()
    const name = (await macbook.say()).match(/devices \["([^"]+)"/)![1]

    const big = film('Goa 2026.mov', megabytes)
    await macbook.say('copyfile ' + big)
    await device.until(new RegExp(`huge \\[null of ${megabytes << 20}`), 'the phone hears about it')
    await sleep(900)
    await device.shot('big-1-offer')
    await timed(`${megabytes} MB to the phone`, megabytes << 20, async () => {
      await device.say('get')
      await sleep(700)
      await device.shot('big-2-moving')
      await device.until(/there \[\/.*Goa 2026\.mov\]/, 'all of it is there', 200000)
    })
    ok('the same file', hashThere(`${there}/Goa 2026.mov`) === (await hashOf(big)))
    await sleep(600)
    await device.shot('big-3-here')

    const trip = folder + '/Trip'
    for (let day = 0; day < 20; day++) {
      mkdirSync(`${trip}/Day ${day}`, { recursive: true })
      for (let i = 0; i < 100; i++)
        writeFileSync(`${trip}/Day ${day}/${i}.jpg`, randomBytes(20_000))
    }
    await macbook.say('copyfile ' + trip)
    await device.until(/clips \[Trip,/, 'a folder too')
    await timed('2000 files to the phone', 40e6, async () => {
      await device.say('get')
      await device.until(/there \[\/.*Trip\]/, 'the folder is there', 60000)
    })
    const count = Number(device.shell(`find ${there}/Trip -type f | wc -l`))
    ok('every file', count === 2000, count)
    ok(
      'the same',
      hashThere(`${there}/Trip/Day 7/42.jpg`) === (await hashOf(`${trip}/Day 7/42.jpg`)),
    )

    // the other way, and it comes by itself
    adb(device.serial, 'push', big, '/data/local/tmp/Long.mp4')
    device.shell('chmod 644 /data/local/tmp/Long.mp4')
    await timed(`${megabytes} MB to the Mac`, megabytes << 20, async () => {
      await device.say('load /data/local/tmp/Long.mp4')
      await sleep(900)
      await device.shot('big-4-leaving')
      await macbook.until(/board .*Downloads\/Long\.mp4/, 'the Mac has it, ready to paste', 200000)
    })
    ok('the same file', (await hashOf(`${home}/Downloads/Long.mp4`)) === (await hashOf(big)))
    await device.until(/gone Long.mp4/, 'the phone knows')
    await sleep(500)
    await device.shot('big-5-sent')

    const empty = folder + '/Empty.mov'
    writeFileSync(empty, 'film')
    truncateSync(empty, 900 << 20)
    await macbook.say('copyfile ' + empty)
    await device.until(/clips \[Empty/, 'a long one')
    await device.say('get')
    await device.until(/huge \[[1-9]\d{6,} of/, 'on its way')
    await macbook.say('remove ' + name)
    await device.until(
      /Looking.*devices \[\].*huge \[null.*Not there/,
      'the phone is removed meanwhile',
    )
    await macbook.until(/progress \[\]/, 'nothing goes there any more')
    await sleep(500)
    ok('nothing is left of it', !/shlorp-/.test(device.shell(`ls -a ${there}`)))
    await pair()

    // a line that breaks in the middle. A real phone is driven over that same Wi-Fi
    if (!device.serial.startsWith('emulator')) return
    device.shell(`rm -rf ${there}/*`)
    const long = film('Long way.mov', 200)
    await macbook.say('copyfile ' + long)
    await device.until(/clips \[Long way/, 'one more')
    await device.say('get')
    await sleep(3000)
    device.shell('svc wifi disable')
    await sleep(1500)
    const cut = await device.say()
    console.log('     ' + cut.match(/huge \[([^,]*)/)?.[1])
    device.shell('svc wifi enable')
    await device.until(/there \[\/.*Long way\.mov\]/, 'it goes on after the Wi-Fi was away', 90000)
    ok('the same file', hashThere(`${there}/Long way.mov`) === (await hashOf(long)))

    await macbook.say('copyfile ' + film('Stop.mov', 200))
    await device.until(/clips \[Stop/, 'and one to stop')
    await device.say('get')
    await sleep(800)
    await device.say('stop')
    await sleep(800)
    ok('nothing is left of it', !/shlorp-/.test(device.shell(`ls -a ${there}`)))
    ok('the Mac knows', /progress \[\]/.test(await macbook.say()))
  },
  async () => {
    device.shell('rm -f /data/local/tmp/Long.mp4; svc wifi enable')
    macbook.kill()
  },
)
