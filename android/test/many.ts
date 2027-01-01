// Two emulated phones and two Macs. Each device is paired only once, and then everybody has
// everybody. About a minute. Run, with Wi-Fi on in both emulators:
// android/gradlew -p android assembleTrial && mac/build.sh debug &&
// bun android/test/many.ts emulator-5554 emulator-5556
import { mac, ok, sleep, test } from '../../test/kit'
import { adb, packageName, phone } from './phone'

const [a, b] = process.argv.slice(2, 4).map(phone)
const macbook = mac('MacBook')
const studio = mac('Studio')
/** How an emulator calls this Mac. Each emulator sits behind its own little router. */
const thisMac = '10.0.2.2'
const portOf = { a: '47110', b: '47111' }

const nobodyAway = /devices \[(?!.*away)/
const board = (words: string) => new RegExp('board ' + words)

async function pairing() {
  await Promise.all([a.install(), b.install()])
  await sleep(800)
  await Promise.all([a.say(), b.say()])
  const [aboutMacbook, aboutStudio] = [await macbook.about(), await studio.about()]
  await macbook.until(/found \["Studio"\]/, 'the Macs find each other')
  await macbook.say('tap Studio')
  await macbook.until(/code\("/, 'a code')
  await studio.say('yes')
  await macbook.say('yes')
  await macbook.until(/devices \["Studio"\]/, 'Mac and Mac')

  await macbook.say('connect')
  await a.say(`pair ${aboutMacbook.id} ${thisMac} ${aboutMacbook.port}`)
  await a.until(/Code\(/, 'a code on the phone')
  await macbook.say('yes')
  await a.say('confirm')
  await a.until(/devices \[(?=.*MacBook).*Studio/, 'the phone learns about Studio')
  await a.say(`at ${aboutStudio.id} ${thisMac} ${aboutStudio.port}`)
  await a.until(nobodyAway, 'and is connected to both')

  const [aboutA, aboutB] = [await a.about(), await b.about()]
  adb(a.serial, 'forward', 'tcp:' + portOf.a, 'tcp:' + aboutA.port)
  adb(b.serial, 'forward', 'tcp:' + portOf.b, 'tcp:' + aboutB.port)
  await a.say('add')
  await b.say(`pair ${aboutA.id} ${thisMac} ${portOf.a}`)
  const state = await a.until(/Code\(/, 'phone and phone')
  const code = state.match(/code=(\d+)/)![1]
  ok('the same code on both', (await b.say()).includes('code=' + code))
  await a.shot('30-phone-code')
  await a.say('confirm')
  await b.say('confirm')
  await b.until(
    /^state \| Off.*devices \[(?=.*MacBook).*Studio/,
    'the second phone gets everybody, and goes home',
  )
  await b.say(`at ${aboutMacbook.id} ${thisMac} ${aboutMacbook.port}`)
  await b.say(`at ${aboutStudio.id} ${thisMac} ${aboutStudio.port}`)
  await a.say(`at ${aboutB.id} ${thisMac} ${portOf.b}`)
  await b.say(`at ${aboutA.id} ${thisMac} ${portOf.a}`)
  await a.until(nobodyAway, 'four devices, all connected to the first phone', 12000)
  await b.until(nobodyAway, 'and to the second', 12000)
  const devices = (await macbook.say()).match(/devices \[(.*?)\]/)![1]
  ok('the Macs agree', !devices.includes('away') && devices.split(',').length === 3, devices)
  await sleep(500)
  await a.shot('31-home')
}

async function toEveryone() {
  await a.say('copy One for all')
  await macbook.until(board('One'), 'a copy on the phone is on the Mac')
  await studio.until(board('One'), 'on the other Mac')
  await b.until(board('One'), 'and on the other phone')
  await sleep(1100)
  await a.shot('32-on-all')
  await b.shot('33-from-phone')
  await studio.say('copy From a Mac')
  await a.until(board('From'), 'a copy on a Mac is on the phone')
  await b.until(board('From'), 'and on the other one')
}

async function toOne() {
  await a.say('look Only for one')
  await sleep(500)
  await a.shot('34-choose-button')
  a.press('Choose devices')
  await sleep(700)
  await a.shot('35-chooser')
  a.press('Studio')
  await studio.until(board('Only'), 'only to the one you choose')
  await sleep(1800) // the sheet stays a moment, for one more
  ok('nobody else has it', !/Only/.test((await macbook.say()) + (await b.say())))
  await a.say()
  a.hold('One for all')
  await sleep(700)
  await a.shot('36-long-press')
  a.press('MacBook')
  await macbook.until(board('One'), 'a long press on an old copy sends it')
  await sleep(1800)
}

/** The share sheet of another app: tap who gets it, one or more. */
async function shared() {
  a.shell('input keyevent KEYCODE_HOME')
  const share = (words: string) =>
    a.shell(
      `am start -a android.intent.action.SEND -n ${packageName}/app.shlorp.Send -t text/plain ` +
        `--es android.intent.extra.TEXT '${words}'`,
    )
  share('Shared with two')
  await sleep(1200)
  await a.shot('41-share', true)
  const both = ['Studio', 'MacBook'].map((name) => a.find(name)!) // looking takes a second or two
  for (const { x, y } of both) a.shell(`input tap ${x} ${y}`)
  await sleep(300)
  await a.shot('42-share-two', true)
  await studio.until(board('Shared'), 'who you tap has it')
  await macbook.until(board('Shared'), 'and so has the next one')
  await sleep(2500)
  ok('then you are back where you were', !a.frontApp().includes(packageName), a.frontApp())
  ok('the other phone has nothing', !/Shared/.test(await b.say()))
  share('Changed my mind')
  await sleep(1200)
  a.shell('input keyevent KEYCODE_BACK')
  await sleep(1000)
  ok('Back sends nothing', !a.frontApp().includes(packageName), a.frontApp())
  ok('to nobody', !/Changed/.test((await studio.say()) + (await a.say())))
}

async function switchedOff() {
  await a.say()
  a.press('3 devices')
  await sleep(700)
  await a.shot('37-devices')
  a.press('MacBook')
  await sleep(400)
  await a.shot('40-remove')
  a.press('MacBook')
  await sleep(300)
  a.press('Send my copies to Studio')
  await sleep(400)
  await a.shot('38-switched-off')
  await a.until(/Studio muted/, 'the switch works')
  a.shell('input keyevent KEYCODE_BACK')
  await sleep(400)
  await a.say('copy Not for Studio')
  await macbook.until(board('Not'), 'the others get it')
  await sleep(500)
  ok('Studio does not', !/Not for/.test(await studio.say()))
}

async function awayAndRemoved() {
  await studio.quit()
  await a.until(/Studio muted away/, 'Studio leaves')
  await a.say('mute Studio')
  await a.say('copy While Studio is off')
  await sleep(900)
  await a.shot('39-waiting')
  await a.until(/sent 3 left 1/, 'waits only for Studio')
  await a.say('forget MacBook')
  await macbook.until(/devices \[\]/, 'a removed Mac starts clean')
  await b.until(/devices \[(?![^\]]*MacBook)/, 'the other phone knows')
}

await test(
  async () => {
    await pairing()
    await toEveryone()
    await toOne()
    await shared()
    await switchedOff()
    await awayAndRemoved()
  },
  () => {
    for (const x of [a, b]) {
      x.leave()
      adb(x.serial, 'forward', '--remove-all')
    }
    macbook.kill()
    studio.kill()
  },
)
