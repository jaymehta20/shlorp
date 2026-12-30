// How fast the list opens, and what the app costs when nothing happens. About 15 s.
// Run it with an app that has the remote control in it: bun mac/test/speed.ts [path/to/Shlorp.app]
import { mac, macApp, run, sleep, start, test } from '../../test/kit'

const app = mac('Mac', {}, process.argv[2] ?? macApp)
const memory = () =>
  run('footprint', '-p', String(app.pid)).match(/Footprint: ([\d.]+ \w+)/)?.[1] ?? 'unknown'
function processorSeconds() {
  const [minutes, seconds] = run('ps', '-o', 'time=', '-p', String(app.pid)).split(':')
  return Number(minutes) * 60 + Number(seconds)
}

await test(
  async () => {
    const { port } = await app.about()
    const phone = start('phone', [import.meta.dir + '/../.build/debug/fakephone', port])
    await phone.say('pair', /^code/)
    await app.say('yes')
    await sleep(300)
    await phone.say('connect', /^connected/)
    for (let i = 0; i < 60; i++) phone.tell(`text Copy number ${i}, with a few words`)
    await sleep(4200)
    console.log('memory at rest    ', memory())
    await app.say('speed')
    console.log(app.lines.findLast((line) => line.startsWith('speed open')))
    await app.say('close')
    await sleep(1500)
    console.log('memory after that ', memory())
    const before = processorSeconds()
    await sleep(6000)
    console.log('processor over 6 s', (processorSeconds() - before).toFixed(2), 's')
    phone.kill()
  },
  () => app.kill(),
)
