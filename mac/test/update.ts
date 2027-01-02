// The whole update: an old app finds a signed list, fetches the new app, swaps itself and starts
// again. Its own key and its own little website. About 15 s.
// Run: mac/build.sh debug && bun mac/test/update.ts
// PLACE=/Applications/shlorp-test tries it where macOS guards the apps.
import {
  constants,
  existsSync,
  mkdirSync,
  openSync,
  readFileSync,
  rmSync,
  writeFileSync,
  writeSync,
} from 'fs'
import {
  damaged,
  mac,
  macApp,
  newFolder,
  ok,
  poll,
  run,
  serveUpdate,
  shotsIn,
  sleep,
  test,
  updates,
} from '../../test/kit'

const temp = newFolder()
const shots = shotsIn(import.meta.dir)
const data = temp + '/data'
const place = process.env.PLACE ?? temp + '/apps'
const installed = place + '/Shlorp.app'
mkdirSync(data)
mkdirSync(place)
run('ditto', macApp, installed)

const badApp = makeNewApp('9.9.1', '100', true)
const newApp = makeNewApp('9.9', '99')
const almostNew = makeNewApp('9.8', '98')
const { key, list } = updates('mac', 'zip')
const site = serveUpdate(list(newApp), damaged(newApp))
const app = mac(
  'Old Mac',
  {
    SHLORP_TEST: data,
    SHLORP_UPDATES: `http://127.0.0.1:${site.port}/latest.txt`,
    SHLORP_KEY: key,
    // How the test hears the new app, which the old one starts: it reads and writes these files.
    SHLORP_OPEN: [
      ...['-n', '--env', `SHLORP_TEST=${data}`, '--env', 'SHLORP_NAME=New Mac'],
      ...['--stdin', temp + '/in', '--stdout', temp + '/out'],
    ].join('|'),
  },
  installed,
)

function makeNewApp(version: string, build: string, exits = false) {
  const copy = temp + '/new/Shlorp.app'
  const plist = copy + '/Contents/Info.plist'
  rmSync(copy, { recursive: true, force: true })
  run('ditto', macApp, copy)
  run('plutil', '-replace', 'CFBundleVersion', '-string', build, plist)
  run('plutil', '-replace', 'CFBundleShortVersionString', '-string', version, plist)
  if (exits) run('plutil', '-insert', 'ShlorpTestExit', '-bool', 'true', plist)
  run('codesign', '--force', '-s', '-', copy)
  run('ditto', '-c', '-k', '--keepParent', copy, temp + '/Shlorp.zip')
  return readFileSync(temp + '/Shlorp.zip')
}
const kept = place + '/.Shlorp.app.kept'
/** The disk image it came in, mounted. */
async function diskImage() {
  const image = data + '/Shlorp-9.9.dmg'
  run('hdiutil', 'create', '-quiet', '-volname', 'Shlorp Test', '-srcfolder', shots, image)
  run('hdiutil', 'attach', '-quiet', '-nobrowse', image)
  ok('a disk image is open', existsSync('/Volumes/Shlorp Test'))
  app.start()
  await app.say('tidy ' + data)
  ok('it is ejected', !existsSync('/Volumes/Shlorp Test'))
  ok('and in the Bin', !existsSync(image))
  await app.quit()
}
const build = () =>
  run('plutil', '-extract', 'CFBundleVersion', 'raw', installed + '/Contents/Info.plist')
const output = () => readFileSync(temp + '/out', 'utf8')

await test(
  async () => {
    await sleep(1500)
    ok('a changed file is refused', /update -/.test(await app.say()))
    await app.quit()
    ok('and the app is the old one', build() !== '99')

    site.served.file = newApp
    site.served.list = list(newApp).replace(/^../, '00')
    app.start()
    await sleep(1000)
    ok('a wrong signature is refused', /update -/.test(await app.say()))
    await app.quit()

    site.served.list = list(newApp, 1)
    app.start()
    await sleep(500)
    ok('nothing new: it keeps quiet', !/news/.test(await app.say()))
    await app.say('close')
    app.tell('updates')
    await app.until(/news.*newest version/, 'unless you ask')
    site.served.list = 'nonsense'
    await app.quit()

    site.served.file = almostNew
    site.served.list = list(almostNew, 98, '9.8')
    run('mkfifo', temp + '/in')
    writeFileSync(temp + '/out', '')
    app.start()
    await app.until(/update 9\.8/, 'a new version is ready')
    site.served.file = newApp
    site.served.list = list(newApp)
    app.tell('updates')
    await app.until(/update 9\.9/, 'and an even newer one takes its place')
    await app.say('close')
    await app.say('open')
    await sleep(500)
    await app.shot(shots + '/40-update.png')
    app.tell('install')
    const clicked = Date.now()
    await app.exited()
    ok('the new app is in place', build() === '99', build())
    const input = openSync(temp + '/in', constants.O_RDWR)
    await sleep(300)
    writeSync(input, 'state\n')
    const state = await poll(async () => output(), /state \|/, 5000)
    ok('and runs again by itself', state.includes('state |'), state)
    console.log('     back after', Date.now() - clicked, 'ms')
    run('codesign', '-v', installed)
    // killed before that, it would count as a version that does not work
    const gone = await poll(async () => String(!existsSync(kept)), /true/, 15000)
    ok('it ran well, so the old one is gone', gone === 'true')
    Bun.spawnSync(['pkill', '-f', installed])
    await sleep(300)

    rmSync(installed, { recursive: true })
    run('ditto', macApp, installed)
    app.start()
    await app.until(/update 9\.9/, 'ready again')
    await app.quit()
    ok('never clicked: quitting puts it in place', build() === '99')
    await diskImage()

    rmSync(installed, { recursive: true })
    run('ditto', macApp, installed)
    const before = build()
    site.served.file = badApp
    site.served.list = list(badApp, 100, '9.9.1')
    writeFileSync(temp + '/out', '')
    app.start()
    await app.until(/update 9\.9\.1/, 'a version that ends at launch is ready')
    app.tell('install')
    await app.exited()
    const back = await poll(async () => build(), new RegExp(`^${before}\\s*$`), 15000)
    ok('it is put back', back.trim() === before.trim() && !existsSync(kept), back)
    const old = openSync(temp + '/in', constants.O_RDWR)
    await sleep(1000)
    writeSync(old, 'state\n')
    const again = await poll(async () => output(), /state \|/, 5000)
    ok('the old one runs and says so', /news.*did not work/.test(again), again)
    Bun.spawnSync(['pkill', '-f', installed])
    await sleep(300)
    app.start()
    await sleep(1500)
    ok('and does not try that one again', /update -/.test(await app.say()))
    await app.quit()
  },
  () => {
    app.kill()
    Bun.spawnSync(['pkill', '-f', installed])
    site.stop()
    rmSync(place, { recursive: true, force: true })
  },
)
