// The trial app on a bad network and among strangers, with the real Mac app. About a minute.
// Run: android/gradlew -p android assembleTrial && mac/build.sh debug &&
// SERIAL=emulator-5554 bun android/test/network.ts photo.jpg (a small one: the Mac makes a PNG of it, and it has to take about 8 s)
import { mac, ok, service, sleep, test } from '../../test/kit'
import { guesses, idlers, network, slowStranger } from '../../test/network'
import { adb, anyDevice, packageName, phone } from './phone'

const photo = process.argv[2]
const slow = 100_000 // bytes a second
const device = phone(anyDevice())
const macbook = mac('MacBook')
let between: Awaited<ReturnType<typeof network>>
const together = /devices \["[^"]+(?<! away)"\]/

async function strangers() {
  await device.install()
  await sleep(800)
  await device.until(/Looking.*port [1-9]/, 'ready for its first device')
  const { port } = await device.about()
  adb(device.serial, 'forward', 'tcp:' + port, 'tcp:' + port)
  const stop = idlers(port)
  await sleep(500)
  const tries = await guesses(port)
  ok('a stranger gets five tries at the number', tries === 5, tries)
  stop()
  await device.until(/Looking/, 'and you can still add a device')
  const sendCopy = device.shell(`am start -n ${packageName}/app.shlorp.SendCopy`)
  ok('other apps cannot send the clipboard', /not exported/.test(sendCopy), sendCopy)
}

async function pair(stranger?: () => Promise<boolean>) {
  const { id, port } = await macbook.about()
  await macbook.say('connect')
  await device.say(`pair ${id} ${device.thisMac()} ${port}`)
  const code = (await device.until(/Code\(/, 'a code')).match(/Code\([^)]*/)![0]
  if (stranger) {
    ok('a slow stranger is too late', !(await stranger()))
    ok('and the code stays', (await device.say()).includes(code))
  }
  await device.say('confirm')
  await macbook.say('yes')
}

/** The phone cannot reach the Mac, as with a firewall there, but the Mac can reach the phone. */
async function firewall() {
  await device.say('forget MacBook')
  await macbook.until(/devices \[\]/, 'the phone removes the Mac')
  await device.until(/Looking/, 'and looks for a new one')
  const { id } = await macbook.about()
  await device.say(`pair ${id} ${device.thisMac()} 1`)
  await device.until(/unanswered/, 'the phone says that nobody answered')
  const { id: phoneId, port } = await device.about() // the port is forwarded already
  between?.stop()
  between = await network(port) // adb only listens on 127.0.0.1, and Bonjour tells the other address
  const lanes = await network(port, Number(port)) // for something big the phone says its real port
  const txt = ['v=2', 'id=' + phoneId, 'k=3']
  const shown = Bun.spawn(['dns-sd', '-R', 'Phone', service, 'local', between.port, ...txt], {
    stdout: 'ignore',
  })
  try {
    await macbook.say('pair')
    await macbook.until(/found \["Phone"\]/, 'the Mac finds the phone')
    await macbook.say('tap Phone')
    await device.until(/Code\(/, 'and asks it')
    await device.say('confirm')
    await macbook.say('yes')
    // what the phone knows is this end of the cable, where nobody listens
    await macbook.until(together, 'then the Mac calls', 9000)
    await macbook.say('copy Out')
    await device.until(/clips \[Out/, 'a copy gets out')
    await device.say('copy In')
    await macbook.until(/board In/, 'and in')
    await macbook.quit()
    macbook.start()
    await macbook.until(together, 'and after a restart', 12000)
    await bigAndBroken(lanes)
  } finally {
    shown.kill()
    lanes.stop()
  }
}

/** Something big from the phone, when it is the Mac that makes the connections for it. */
async function bigAndBroken(lanes: Awaited<ReturnType<typeof network>>) {
  const film = '/data/local/tmp/Long.mp4'
  device.shell(`dd if=/dev/urandom of=${film} bs=1048576 count=100; chmod 644 ${film}`)
  const process = () => device.shell('pidof ' + packageName)
  const was = process()
  const some = /huge \[[1-9]\d{6,} of/
  lanes.slow(4_000_000)
  await device.say('load ' + film)
  await device.until(some, 'something big leaves the phone')
  await macbook.say('open')
  await macbook.say('command 36')
  await macbook.until(/progress \[\]/, 'the Mac stops it')
  await device.until(/huge \[null/, 'and the phone hears that')
  await sleep(1000)
  ok('the phone is still there', process() === was)

  await macbook.say('open') // a click somewhere else closes it
  await macbook.say('key 36')
  await device.until(some, 'the Mac gets it again')
  lanes.drop()
  await sleep(1000)
  ok('all the lines break, and the phone is still there', process() === was)
  await device.until(some, 'it goes on')
  device.shell(`echo more >>${film}`)
  await sleep(2000)
  ok('the file changes, and the phone is still there', process() === was)
  lanes.slow(Infinity)
  await macbook.until(/board \S*Long\.mp4/, 'the Mac gets the new one', 30000)
  await device.until(/huge \[null/, 'the phone knows')
}

async function slowAndDead() {
  await pair()
  await macbook.until(together, 'paired and connected')
  const { id, port } = await macbook.about()
  between = await network(port)
  await macbook.quit()
  await device.until(/MacBook away/, 'the Mac leaves')
  await device.say(`at ${id} ${device.thisMac()} ${between.port}`)
  macbook.start()
  await macbook.until(together, 'and is back, over a bad network')
  ok('the phone still knows where it is', between.connections() > 0)

  const before = between.connections()
  between.slow(slow)
  await macbook.say('copyimage ' + photo)
  await sleep(1000)
  await device.say('copy Meanwhile')
  await macbook.until(/board Meanwhile/, 'a copy arrives behind a slow photo', 25000)
  await device.until(/clips \[Meanwhile, Photo\].*waiting 0/, 'and the photo too', 25000)
  ok('without connecting again', between.connections() === before)

  between.slow(Infinity)
  between.cut()
  await macbook.kill(9)
  macbook.start()
  await macbook.until(together, 'the Mac is back, the phone noticed nothing', 9000)
}

async function bothRemoved() {
  const name = (await macbook.say()).match(/devices \["([^"]+)"/)![1]
  await macbook.quit()
  await device.until(/MacBook away/, 'the Mac leaves again')
  await device.say('forget MacBook')
  adb(device.serial, 'forward', '--remove-all') // or the Mac hears it right away
  await sleep(500)
  macbook.start()
  await macbook.about()
  await macbook.say('remove ' + name)
  const [old, oldMac] = [await device.about(), await macbook.about()]
  await pair()
  await sleep(1500)
  ok('they removed each other: the phone starts clean', (await device.about()).id !== old.id)
  ok('and the Mac too', (await macbook.about()).id !== oldMac.id)
  await macbook.say('close')
  const { port } = await device.about()
  adb(device.serial, 'forward', 'tcp:' + port, 'tcp:' + port)
  await pair(await slowStranger(port))
  await macbook.until(together, 'and then they can pair again')
}

async function oddCopies() {
  await device.say('copy #1fa45a' + ' '.repeat(400) + 'and more')
  await device.until(/clips \[#1fa45a/, 'a colour with something far behind it')
  await macbook.say('copyimage ' + photo)
  await device.until(/board Photo/, 'a photo on the clipboard')
  await device.say('clear')
  await device.until(/clips \[\].*files 1 /, 'other apps can still paste it after Clear')
  await macbook.say('copy A text')
  await device.until(/files 0 .*board A text/, 'until something else is copied')
}

await test(
  async () => {
    await strangers()
    await slowAndDead()
    await bothRemoved()
    await oddCopies()
    await firewall()
  },
  () => {
    between?.stop()
    macbook.kill()
    device.shell('rm -f /data/local/tmp/Long.mp4')
    device.leave()
    adb(device.serial, 'forward', '--remove-all')
  },
)
