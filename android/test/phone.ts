// The trial app on a phone or an emulator, driven over adb. It has its own pretend clipboard.
import { networkInterfaces } from 'os'
import { ok, poll, shotsIn, sleep } from '../../test/kit'

export const packageName = 'app.shlorp.trial'
export const apk = import.meta.dir + '/../app/build/outputs/apk/trial/app-trial.apk'
const shots = shotsIn(import.meta.dir)

/** Runs adb and gives everything it said, also when it failed: that is often what a test wants. */
export function adb(serial: string, ...command: string[]) {
  const { stdout, stderr } = Bun.spawnSync(['adb', '-s', serial, ...command])
  return stdout.toString() + stderr.toString()
}

/** SERIAL=emulator-5554, or else the first device that adb knows. */
export function anyDevice() {
  const list = Bun.spawnSync(['adb', 'devices']).stdout.toString()
  const serial = process.env.SERIAL ?? list.match(/^(\S+)\tdevice$/m)?.[1]
  if (serial) return serial
  console.log('no phone')
  process.exit(1)
}

export function phone(serial: string) {
  const isEmulator = serial.startsWith('emulator')
  const shell = (words: string) => adb(serial, 'shell', words)
  const frontApp = () => shell('dumpsys activity activities | grep -m1 topResumedActivity')
  const isInFront = () => frontApp().includes(packageName + '/')

  /** Never touches a phone that someone has picked up in the meantime. */
  function mustBeInFront() {
    if (!isInFront()) throw 'someone opened another app'
  }

  async function say(words = 'state') {
    const mark = 'mark-' + Math.random().toString(36).slice(2)
    shell(`log -t shlorp-trial ${mark}`)
    const quoted = `'${words.replaceAll("'", "'\\''")}'`
    shell(`am start -n ${packageName}/app.shlorp.Main --es do ${quoted}`)
    const answer = words.split(' ')[0] + ' |'
    for (let i = 0; i < 40; i++) {
      const log = shell('logcat -d -s shlorp-trial:I -v raw')
      const lines = log.slice(log.indexOf(mark)).split('\n').slice(1)
      const line = lines.find((line) => line.startsWith(answer))
      if (line) return line
      await sleep(50)
    }
    return `the phone did not answer to "${words}"`
  }

  /** The middle of what has this text on the screen. */
  function find(text: string) {
    const file = '/data/local/tmp/ui.xml'
    shell('uiautomator dump ' + file)
    const corners = String.raw`bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"`
    const node = new RegExp(`(?:text|content-desc)="[^"]*(?:${text})[^"]*"[^>]*${corners}`)
    const found = shell('cat ' + file).match(node)
    if (!found) return
    const [left, top, right, bottom] = found.slice(1).map(Number)
    return { x: (left + right) / 2, y: (top + bottom) / 2 }
  }
  function touch(text: string, gesture: (x: number, y: number) => string) {
    const place = find(text)
    if (!place) return ok(`"${text}" is on the screen`, false)
    mustBeInFront()
    shell(gesture(place.x, place.y))
  }

  return {
    serial,
    shell,
    frontApp,
    say,
    find,
    wait: (want: RegExp, ms = 6000) => poll(() => say(), want, ms),
    async until(want: RegExp, what: string, ms = 6000) {
      const state = await poll(() => say(), want, ms)
      ok(what, want.test(state), state)
      if (!want.test(state)) throw 'the rest needs this'
      return state
    },
    async about() {
      const state = await say()
      return { id: state.match(/id (\w+)/)![1], port: state.match(/port (\d+)/)![1] }
    },
    /** How this Mac is called from the phone. */
    thisMac() {
      if (isEmulator) return '10.0.2.2'
      const network = shell('ip -4 addr show wlan0').match(/inet (\d+\.\d+\.\d+\.)/)![1]
      const addresses = Object.values(networkInterfaces()).flat()
      return addresses.find((a) => a?.family === 'IPv4' && a.address.startsWith(network))!.address
    },
    isInUse: () =>
      !isEmulator &&
      shell('dumpsys power | grep mWakefulness=').includes('Awake') &&
      !/launcher|shlorp/i.test(frontApp()),
    async install() {
      ok('installs on ' + serial, adb(serial, 'install', '-r', apk).includes('Success'))
      shell('pm clear ' + packageName)
      shell('input keyevent KEYCODE_WAKEUP; wm dismiss-keyguard')
    },
    /** A picture of the screen, when it is ours or `anyApp` is fine. */
    async shot(name: string, anyApp = false) {
      if (!anyApp && !isInFront())
        return console.log(`     no picture of ${name}: another app is in front`)
      const screen = Bun.spawn(['adb', '-s', serial, 'exec-out', 'screencap', '-p'])
      await Bun.write(`${shots}/${name}.png`, await new Response(screen.stdout).arrayBuffer())
    },
    press: (text: string) => touch(text, (x, y) => `input tap ${x} ${y}`),
    hold: (text: string) => touch(text, (x, y) => `input swipe ${x} ${y} ${x} ${y} 700`),
    swipe(...numbers: number[]) {
      mustBeInFront()
      shell('input swipe ' + numbers.join(' '))
    },
    leave: () => shell('input keyevent KEYCODE_HOME; rm -f /data/local/tmp/ui.xml'),
  }
}
export type Phone = ReturnType<typeof phone>
