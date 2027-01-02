// The Windows app moves in and updates itself, in Wine. Its own key and its own little website.
// About a minute. Run: win/test/wine.sh once, then: win/build.sh && bun win/test/update.ts
import { readFileSync, rmSync, writeFileSync } from 'fs'
import {
  damaged,
  ok,
  poll,
  serveUpdate,
  sha256,
  shotsIn,
  sleep,
  test,
  updates,
} from '../../test/kit'
import { shell, thisMac, windowsApp } from './wine'

const win = import.meta.dir + '/..'
const shots = shotsIn(import.meta.dir)
const prefix = '/tmp/wine-update'
const data = '/tmp/shl-update'
const installed = `${prefix}/drive_c/users/root/AppData/Local/Programs/Shlorp/Shlorp.exe`

function build(version: string) {
  const env = { ...process.env, SHLORP_VERSION: version }
  const { exitCode, stderr } = Bun.spawnSync([win + '/build.sh', 'debug'], { env })
  if (exitCode) throw stderr.toString()
  return readFileSync(win + '/build/debug/Shlorp.exe')
}
const newApp = build('9.9 99')
const oldApp = build(readFileSync(win + '/../VERSION', 'utf8').trim())
const released = readFileSync(win + '/build/Shlorp.exe')
writeFileSync(shots + '/setup.exe', released)
writeFileSync(shots + '/old.exe', oldApp)

const { key, list } = updates('windows', 'exe')
const site = serveUpdate(list(newApp), damaged(newApp))

const installedIs = (exe: Buffer) => shell(`sha256sum ${installed}`).startsWith(sha256(exe))
const stopAll = () => shell(`WINEPREFIX=${prefix} wineserver -k`)
const becomes = async (what: string, isTrue: () => boolean) =>
  ok(what, (await poll(async () => String(isTrue()), /true/, 15000)) === 'true')

async function movesIn() {
  const setup = windowsApp('setup', '/w/test/shots/setup.exe', { prefix })
  await becomes('moves into its own folder', () => installedIs(released))
  await becomes('and runs from there', () => shell("pgrep -f 'Programs.*[S]hlorp.exe'") !== '')
  await sleep(500)
  const registry = (path: string) => {
    const full = `HKCU\\\\Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\${path}`
    return shell(`WINEPREFIX=${prefix} WINEDEBUG=-all wine reg query "${full}" 2>&1`)
  }
  const [atLogin, settings] = [registry('Run'), registry('Uninstall\\\\Shlorp')]
  ok('opens at login', /Shlorp.*--quiet/.test(atLogin), atLogin)
  ok('can be removed in Settings', /UninstallString/.test(settings), settings)
  ok('is in the Start menu', shell(`find ${prefix} -name Shlorp.lnk`) !== '')
  // Wine starts what opens at login whenever it starts itself: a second app would then read what is
  // meant for the one under test
  const run = 'HKCU\\\\Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Run'
  shell(`WINEPREFIX=${prefix} WINEDEBUG=-all wine reg delete "${run}" /v Shlorp /f`)
  stopAll()
  setup.kill()
  await sleep(500)
}

async function updatesItself() {
  const putOldBack = () => shell(`cp /w/test/shots/old.exe ${installed}`)
  putOldBack()
  shell('mkdir -p ' + data)
  const app = windowsApp('PC', 'C:/users/root/AppData/Local/Programs/Shlorp/Shlorp.exe', {
    prefix,
    env: {
      SHLORP_SERVICE: 'none',
      SHLORP_TEST: 'Z:' + data,
      SHLORP_UPDATES: `http://${thisMac}:${site.port}/latest.txt`,
      SHLORP_KEY: key,
    },
  })
  await app.about()
  await sleep(2000)
  const state = await app.say()
  ok('a changed file is refused', /update -/.test(state), state)
  await app.quit()
  ok('and the app is the old one', installedIs(oldApp))

  site.served.file = newApp
  site.served.list = list(newApp, 1)
  app.start()
  await app.about()
  await app.say('close')
  app.tell('updates')
  await app.until(/\| news/, 'asked, it answers')
  await app.quit()

  site.served.list = list(newApp, 98, '9.8')
  app.start()
  await app.until(/update 9\.8/, 'a new version is ready', 15000)
  site.served.list = list(newApp)
  app.tell('updates')
  await app.until(/update 9\.9/, 'and an even newer one takes its place', 15000)
  const clicked = Date.now()
  app.tell('install')
  await app.exited()
  ok('the new one is in place', installedIs(newApp))
  await becomes('and is started', () => shell(`cat ${data}/started`) === '9.9')
  console.log('     after', Date.now() - clicked, 'ms in Wine')

  stopAll()
  putOldBack()
  app.start()
  await app.until(/update 9\.9/, 'ready again', 15000)
  await app.quit()
  ok('never clicked: quitting puts it in place', installedIs(newApp))
}

await test(
  async () => {
    shell(`rm -rf ${prefix} ${data}; cp -r /root/.wine ${prefix}`)
    await movesIn()
    await updatesItself()
  },
  () => {
    site.stop()
    stopAll()
    shell(`rm -rf ${prefix} ${data}`)
    for (const file of ['setup.exe', 'old.exe']) rmSync(`${shots}/${file}`, { force: true })
  },
)
