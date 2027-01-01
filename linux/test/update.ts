// The Linux app updates itself, next to the one that a package installed. Its own key and its own
// little website. About half a minute. Run: linux/test/box.sh once, then: bun linux/test/update.ts
import { readFileSync } from 'fs'
import { damaged, newFolder, ok, serveUpdate, sha256, sleep, test, updates } from '../../test/kit'
import { fetchFile, folderOf, linuxApp, removeScreens, shell, thisMac } from './box'

const here = newFolder()
function build(version: string, folder: string) {
  shell(`SHLORP_VERSION='${version}' OUT=${folder} /w/linux/build.sh debug`)
  fetchFile(folder + '/shlorp', here + '/shlorp')
  return readFileSync(here + '/shlorp')
}
const newApp = build('9.9 99', '/build/new')
const packaged = '/build/old/shlorp'
build(readFileSync(import.meta.dir + '/../../VERSION', 'utf8').trim(), '/build/old')

const { key, list } = updates(`linux-${shell('uname -m')}`, 'linux')
const site = serveUpdate(list(newApp), damaged(newApp))
const data = folderOf('PC')
const newer = `${data}/app`
const app = linuxApp(
  'PC',
  'none',
  'plain x11',
  { SHLORP_UPDATES: `http://${thisMac}:${site.port}/latest.txt`, SHLORP_KEY: key },
  packaged,
)
const inPlace = () => shell(`sha256sum ${newer}/99/shlorp`).startsWith(sha256(newApp))
const running = () => shell(`readlink /proc/$(pgrep -f '^shlorp --updated')/exe`)

await test(
  async () => {
    await app.about()
    const login = shell(`cat ${data}/.config/autostart/shlorp.desktop`)
    ok('opens at login from the first time', login.includes(`"${packaged}" --quiet`), login)
    await sleep(2000)
    ok('a changed file is refused', /update - /.test(await app.say()))
    await app.quit()
    ok('and nothing is left of it', shell(`ls ${newer}`) === '')

    site.served.file = newApp
    site.served.list = list(newApp, 1)
    app.start()
    await app.about()
    await app.say('close')
    app.tell('updates')
    await app.until(/face news/, 'asked, it answers')
    await app.quit()

    site.served.list = list(newApp, 98, '9.8')
    app.start()
    await app.until(/update 9\.8/, 'a new version is ready')
    site.served.list = list(newApp)
    app.tell('updates')
    await app.until(/update 9\.9/, 'and an even newer one takes its place')
    await app.quit()
    ok('never clicked: quitting puts it in place', inPlace())
    shell(`mkdir ${newer}/100`) // an update that was interrupted
    app.start()
    await app.about()
    ok('the one of the package starts it', shell(`pgrep -f '^${packaged} '`) !== '')
    await app.until(/update - /, 'and it has nothing to update')
    const exe = shell(`readlink /proc/$(pgrep -f '^${packaged} ' | tail -1)/exe`)
    ok(
      'that is really the new one, not the one that is not whole',
      exe === `${newer}/99/shlorp`,
      exe,
    )
    await app.quit()

    shell(`rm -r ${newer}`)
    app.start()
    await app.until(/update 9\.9/, 'ready again')
    app.tell('install')
    await sleep(1500)
    ok('clicked, it starts at once', running() === `${newer}/99/shlorp`, running())
    await app.until(/update - /, 'and answers')
    const after = shell(`cat ${data}/.config/autostart/shlorp.desktop`)
    ok('login still starts the one of the package', after === login, after)
    await app.quit()

    // a package that is newer than what was fetched wins
    shell(`mv ${newer}/99 ${newer}/3`)
    app.start()
    await app.about()
    await app.quit()
    ok('older ones are thrown away', !shell(`ls ${newer}`).split('\n').includes('3'))
  },
  () => {
    site.stop()
    removeScreens()
    shell(`rm -rf ${data} /build/new /build/old`)
  },
)
