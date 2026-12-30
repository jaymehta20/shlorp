// Text without Wi-Fi, and login codes from text messages, with the real Mac app. About a minute.
// An emulator has no Bluetooth, so its slow line runs over the mobile network instead. It needs Google Play.
// Run: android/gradlew -p android assembleTrial && mac/build.sh debug &&
// SERIAL=emulator-5554 bun android/test/air.ts photo.jpg (more than 64 KB)
import { mac, ok, sleep, test } from '../../test/kit'
import { adb, anyDevice, packageName, phone } from './phone'

const photo = process.argv[2]
const device = phone(anyDevice())
const macbook = mac('MacBook')
const text = (words: string) => adb(device.serial, 'emu', 'sms', 'send', '5551234', words)

/** In whichever app it is, as soon as it is there. */
async function tap(words: string) {
  let place = device.find(words)
  for (let i = 0; i < 20 && !place; i++, place = device.find(words)) await sleep(500)
  ok('shows ' + words, !!place)
  if (place) device.shell(`input tap ${place.x} ${place.y}`)
}

async function pair() {
  await device.install()
  await sleep(800)
  await device.until(/Looking.*port [1-9]/, 'ready for its first device')
  const { id, port } = await macbook.about()
  await macbook.say('connect')
  await device.say(`pair ${id} ${device.thisMac()} ${port}`)
  await device.until(/Code\(/, 'a code')
  await device.say('confirm')
  await macbook.say('yes')
  await device.until(/devices \[MacBook\]/, 'paired and connected')
  return { id, port }
}

async function withoutWifi({ id, port }: { id: string; port: string }) {
  device.shell('svc wifi disable')
  await device.until(/MacBook away/, 'the Wi-Fi is gone', 10000)
  await sleep(2000)
  await device.say(`air ${id} ${device.thisMac()} ${port}`)
  await device.until(/MacBook air/, 'connected without it', 10000)
  adb(device.serial, 'push', photo, '/data/local/tmp/photo.jpg')
  await device.say('image /data/local/tmp/photo.jpg')
  await device.until(/waiting 1/, 'a photo waits')
  await device.say('copy From the train')
  await macbook.until(/board From the train/, 'and text goes past it')
  await macbook.say('copy And back')
  await device.until(/board And back.*/, 'also the other way')
  await device.until(/waiting 1/, 'the photo still waits')
  device.shell('svc wifi enable')
  await device.until(/devices \[MacBook\].*waiting 0/, 'back on Wi-Fi the photo goes too', 30000)
}

/** Offered over whatever you are doing, and only the code goes on. */
async function codes() {
  device.shell(`pm grant ${packageName} android.permission.POST_NOTIFICATIONS`)
  await device.say('codes on')
  await sleep(1500)
  device.shell('am start -a android.settings.SETTINGS')
  await sleep(1500)
  text('Rs 24500 debited from a/c XX4321. OTP is 908172 for card ending 7788')
  await sleep(3000)
  device.shell('cmd statusbar expand-notifications') // its banner is not in the list that find() reads
  await tap('Send the login code to MacBook')
  await tap('(?<=")Allow(?=")') // the button, not the question above it
  await macbook.until(/board 908172/, 'and the code is on the Mac')
}

await test(
  async () => {
    const at = await pair()
    await withoutWifi(at)
    await codes()
  },
  () => {
    macbook.kill()
    device.shell('svc wifi enable')
    device.leave()
  },
)
