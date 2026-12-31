// The whole update on a phone or an emulator: the trial app fetches a newer trial app, and Android
// puts it in place. About a minute. Run: mac/build.sh debug &&
// SERIAL=emulator-5554 bun android/test/update.ts
import { readFileSync, writeFileSync } from 'fs'
import { damaged, mac, newFolder, ok, sleep, test, updates } from '../../test/kit'
import { adb, anyDevice, apk, packageName, phone } from './phone'

const android = import.meta.dir + '/..'
const temp = newFolder()
const there = '/data/local/tmp/shlorp-update'

function build(version?: string) {
  const env = { ...process.env, ...(version && { SHLORP_VERSION: version }) }
  const command = [android + '/gradlew', '-q', '-p', android, 'assembleTrial']
  const { exitCode, stderr } = Bun.spawnSync(command, { env })
  if (exitCode) throw stderr.toString()
  return readFileSync(apk)
}
const newApp = build('9.9 99')
build()
const { key, list } = updates('android', 'apk')

const device = phone(anyDevice())
const macbook = mac('MacBook')

/** Puts an update on the phone itself, as if it were a website. */
function publish(folder: string, app: Buffer, text = list(newApp)) {
  device.shell(`mkdir -p ${there}/${folder}; chmod 755 ${there} ${there}/${folder}`)
  writeFileSync(temp + '/latest.txt', text)
  writeFileSync(temp + '/Shlorp.apk', app)
  for (const file of ['latest.txt', 'Shlorp.apk'])
    adb(device.serial, 'push', `${temp}/${file}`, `${there}/${folder}/${file}`)
}
const version = () => device.shell(`dumpsys package ${packageName} | grep versionName`).trim()

/** Paired and with a few copies, because the everyday screen is the one with the news. */
async function setUp() {
  device.shell('pm uninstall ' + packageName)
  await device.install()
  device.shell('cmd wifi set-wifi-enabled enabled')
  for (let i = 0; i < 60; i++) {
    if (device.shell('ip -4 addr show wlan0').includes('inet ')) break
    await sleep(200)
  }
  const { id, port } = await macbook.about()
  await device.say()
  await device.say(`pair ${id} ${device.thisMac()} ${port}`)
  await device.until(/Code\(/, 'a code')
  await macbook.say('yes')
  await device.say('confirm')
  await device.until(/devices \[MacBook\]/, 'paired')
  await device.say('skip')
  for (const text of ['Order 40-2291', 'npm run build', '14 Hill Road']) {
    await macbook.say('copy ' + text)
    await sleep(150)
  }
}

/** Google Play Protect may ask about an app it has never seen. */
function answerPlayProtect() {
  const install = device.find('Install without scanning')
  if (install) {
    console.log('     Play Protect asked')
    // the link is the last of three lines of text
    device.shell(`input tap ${install.x} ${install.y + 80}`)
    return
  }
  const more = device.find('More details')
  if (more) device.shell(`input tap ${more.x} ${more.y}`)
}

await test(
  async () => {
    await setUp()
    const old = version()
    publish('broken', damaged(newApp))
    publish('early', newApp, list(newApp, 98, '9.8'))
    publish('good', newApp)
    await device.say(`update file://${there}/broken/latest.txt ${key}`)
    await sleep(1200)
    const state = await device.say()
    ok('a changed file is refused', /update null/.test(state), state)
    await device.say(`update file://${there}/early/latest.txt ${key}`)
    await device.until(/update 9\.8/, 'a new version is ready')
    await device.say(`update file://${there}/good/latest.txt ${key}`)
    await device.until(/update 9\.9/, 'and an even newer one takes its place')
    await sleep(400)
    await device.shot('50-update')

    device.press('Update')
    await sleep(1500)
    await device.shot('53-allow', true)
    ok('the first time, Android wants to hear it once', /settings/i.test(device.frontApp()))
    ok('nothing has changed yet', version() === old)
    device.shell(`appops set ${packageName} REQUEST_INSTALL_PACKAGES allow`)
    device.shell('input keyevent KEYCODE_BACK')
    const allowed = Date.now()
    for (let i = 0; i < 100 && !version().includes('9.9'); i++) {
      answerPlayProtect()
      await sleep(300)
    }
    ok('and then goes on by itself', version().includes('9.9'), `${old} > ${version()}`)
    console.log('     after', Date.now() - allowed, 'ms')
    await sleep(1500)
    await device.shot('51-after')
    await device.until(/devices \[MacBook.*version 9\.9/, 'it runs, and still knows the Mac')
  },
  () => {
    macbook.kill()
    device.shell(`rm -rf ${there}; pm uninstall ${packageName}`)
    device.leave()
  },
)
