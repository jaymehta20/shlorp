// Something big between two copies of the real Mac app: get it, stop it, and what each says. 30 s.
// Run: mac/build.sh debug && bun mac/test/big.ts. Pictures go to shots/.
import { existsSync, mkdirSync, readdirSync, rmSync, truncateSync, writeFileSync } from 'fs'
import { mac, newFolder, ok, run, shotsIn, sleep, test } from '../../test/kit'

const shots = shotsIn(import.meta.dir)
const folder = newFolder()
const home = newFolder()
const here = mac('MacBook', { SHLORP_TEST: home })
const studio = mac('Studio', { SHLORP_TEST: newFolder() })
const downloads = home + '/Downloads'

/** As big as it says, and no work for the disk. */
function film(name: string, gigabytes: number) {
  writeFileSync(`${folder}/${name}`, 'film')
  truncateSync(`${folder}/${name}`, gigabytes * 1e9)
  return `${folder}/${name}`
}

await test(
  async () => {
    await here.until(/found \[[^\]]*"Studio"/, 'they find each other')
    await here.say('tap Studio')
    await here.until(/code\("\d+/, 'a code')
    await studio.say('yes')
    await here.say('yes')
    await here.until(/devices \["Studio"\]/, 'paired')
    await sleep(1500)
    for (const app of [here, studio]) for (const word of ['skip', 'close']) await app.say(word)
    await sleep(500)

    const small = folder + '/Invoice.pdf'
    writeFileSync(small, 'an invoice')
    await studio.say('copyfile ' + small)
    const quiet = await here.until(/far 1/, 'a file only says that it is there')
    ok('without a word', /\| idle/.test(quiet) && /board -/.test(quiet), quiet)
    await here.say('open')
    await here.say('key 36')
    await here.until(/\| idle.*board .*Downloads\/Invoice.pdf/, 'Enter gets it, and it closes')
    rmSync(downloads + '/Invoice.pdf')
    await studio.say('open')
    await sleep(500)
    await studio.shot(shots + '/30-send.png')
    await studio.say('command 36')
    await here.until(/\| news.*board .*-files\/.*Invoice.pdf/, 'Send brings it by itself')
    await studio.say('close')

    await studio.say('copyfile ' + film('Goa 2026.mov', 6))
    await here.until(/rows \["Goa.*far 1/, 'something big')
    await sleep(400)
    await here.say('open')
    await sleep(500)
    ok('it can be fetched', /offer Get/.test(await here.say()), await here.say())
    await here.shot(shots + '/31-big-get.png')
    await here.say('key 36')
    await here.until(/progress \["/, 'Enter gets it')
    await sleep(900)
    await here.shot(shots + '/32-big-moving.png')
    ok('it can be stopped', /offer Stop/.test(await here.say()), await here.say())
    await here.say('close')
    await here.until(/\| carrying/, 'with the list closed it is next to the camera')
    await sleep(400)
    await here.shot(shots + '/33-big-closed.png', 1)
    await here.until(/board .*Downloads\/Goa 2026\.mov/, 'here, and ready to paste', 60000)
    await sleep(400)
    await here.shot(shots + '/34-big-here.png')
    const size = (await run('stat', '-f', '%z', downloads + '/Goa 2026.mov')).trim()
    ok('all of it', size === '6000000000', size)
    await here.say('open')
    await sleep(500)
    ok('and where it is', /offer Show/.test(await here.say()), await here.say())
    await here.shot(shots + '/35-big-show.png')
    await here.say('close')
    rmSync(downloads + '/Goa 2026.mov')
    await studio.say('open')
    await studio.say('command 36')
    await studio.until(/progress \["/, 'Send shows how far it is')
    await here.until(/progress \["/, 'and it comes by itself')
    await here.until(/progress \[\].*board .*Downloads\/Goa 2026\.mov/, 'all of it', 60000)
    await studio.say('close')
    rmSync(downloads + '/Goa 2026.mov')

    await studio.say('copyfile ' + film('Long.mov', 20))
    await here.until(/rows \["Long/, 'one more')
    await here.say('open')
    await here.say('key 36')
    await here.until(/progress \["/, 'on its way')
    await sleep(500)
    await here.say('command 36')
    await here.until(/progress \[\]/, 'stopped')
    await studio.until(/progress \[\]/, 'on the other one too', 5000)
    await sleep(500)
    ok('nothing is left of it', readdirSync(downloads).length === 0, readdirSync(downloads))

    rmSync(folder + '/Long.mov')
    await here.say('key 36')
    await here.until(/trouble \["Not there any more"\]/, 'deleted there meanwhile')
    await sleep(300)
    await here.shot(shots + '/36-big-gone.png')

    const trip = folder + '/Trip'
    mkdirSync(trip)
    for (let i = 0; i < 1000; i++) writeFileSync(`${trip}/${i}.txt`, `photo ${i}`)
    await studio.say('copyfile ' + trip)
    await here.until(/rows \["Trip"/, 'a folder')
    await here.say('key 126')
    await here.say('key 36')
    await here.until(/board .*Downloads\/Trip/, 'the folder is here')
    ok('every file', readdirSync(downloads + '/Trip').length === 1000)
    ok('nothing unfinished', !existsSync(downloads) || readdirSync(downloads).length === 1)
  },
  () => {
    here.kill()
    studio.kill()
  },
)
