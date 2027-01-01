// Two Linux computers that find each other with Avahi, a phone, and what the app leaves on the disk.
// About 20 s. Run: linux/test/box.sh && [SERIAL=emulator-5554] bun linux/test/find.ts
// The phone is only there with a SERIAL, and needs android/gradlew -p android assembleTrial.
import { ok, service, sleep, test } from '../../test/kit'
import { phone } from '../../android/test/phone'
import { folderOf, linuxApp, removeScreens, shell } from './box'

const desk = linuxApp('Desk', service)
const laptop = linuxApp('Laptop', service)

async function eachOther() {
  await desk.about()
  await laptop.about()
  await desk.until(/found \["Laptop" \]/, 'Desk finds Laptop')
  await laptop.until(/found \["Desk" \]/, 'and Laptop finds Desk')
  await laptop.say('pair')
  await desk.say('pair')
  await desk.say('tap Laptop')
  const code = (await desk.until(/pairing 3 \d{6}/, 'a code')).match(/pairing 3 (\d{6})/)![1]
  ok('the same one', (await laptop.say()).includes(code))
  await desk.say('yes')
  await laptop.say('yes')
  await desk.until(/devices \["Laptop" \]/, 'connected')
  await desk.say('copy Grüße aus Linux')
  await laptop.until(/board Grüße aus Linux/, 'a copy')
}

async function leaves() {
  await laptop.quit()
  await desk.until(/Laptop away/, 'Laptop leaves')
  laptop.start()
  await desk.until(/devices \["Laptop" \]/, 'and comes back')
}

/** Their names are gone from the network, and they have to look for others again. */
async function avahiRestarts() {
  shell('avahi-daemon -k; sleep 1; avahi-daemon -D')
  const tablet = linuxApp('Tablet', service)
  await tablet.until(/found \["Desk" "Laptop" \]/, 'after a restart of Avahi both are back', 15000)
  await desk.until(/found \["Tablet" \]/, 'and they find a new one')
  await tablet.quit()
}

async function onDisk() {
  const folder = folderOf('Desk')
  const [mine, file] = shell(`stat -c %a ${folder} ${folder}/devices.dat`).split('\n')
  ok('only you can read the keys', mine === '700' && file === '600', [mine, file])
  const big = '/tmp/big.bin'
  shell(`head -c 5000000 /dev/urandom > ${big}`)
  await desk.say('copyfile ' + big)
  await laptop.until(/rows \["big.bin"/, 'the name of a file')
  await desk.say('take')
  await laptop.until(/board big.bin/, 'and all 5 MB of it')
  await sleep(500)
  const told = shell(
    `cd ${folderOf('Laptop')}; ls history; ls -A; grep -r big.bin . || echo sealed`,
  )
  ok(
    'the history tells nobody what is in it',
    /^([0-9a-f]{32}\n)+(\.config\n)?devices.dat\nhistory\nsealed$/.test(told),
    told,
  )
}

async function atRest() {
  await sleep(3000)
  const ticks = () => shell("cat /proc/$(pgrep -f 'shlorp.*Desk$' | tail -1)/stat").split(' ')
  const before = Number(ticks()[13])
  await sleep(4000)
  ok('no work when nothing happens', Number(ticks()[13]) - before <= 1, before)
}

async function withPhone(serial: string) {
  const device = phone(serial)
  await device.install()
  await sleep(900)
  const { id, port } = await desk.about()
  await device.say()
  await desk.say('pair')
  await device.say(`pair ${id} ${device.thisMac()} ${port}`)
  const state = await device.until(/Code\(/, 'a code on the phone', 8000)
  const code = state.match(/code=(\d+)/)![1]
  await desk.until(new RegExp('pairing 3 ' + code), 'the same code on Linux')
  await device.say('confirm')
  await desk.say('yes')
  await device.until(/devices \[(?=[^\]]*Desk)/, 'the phone knows Linux')
  await desk.say('copy From Linux to Android')
  await device.until(/shown From Linux to Android/, 'a copy from Linux on the phone')
  await device.say('copy And back')
  await desk.until(/board And back/, 'and back')
}

await test(
  async () => {
    await eachOther()
    await leaves()
    await onDisk()
    await avahiRestarts()
    await atRest()
    if (process.env.SERIAL) await withPhone(process.env.SERIAL)
  },
  async () => {
    await desk.quit()
    await laptop.quit()
    removeScreens()
    shell(`rm -rf ${folderOf('')}* /tmp/big.bin`)
  },
)
