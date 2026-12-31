// One device restarts over and over, and every time both have to be connected again within a moment.
// Six pairs side by side, about 20 s. Run: bun win/test/again.ts
import { type App, newFolder, ok, sleep, start, test } from '../../test/kit'
import { buildPeer } from './peer'

const peer = await buildPeer()
const times: number[] = []

/** Quietly, because a line for each of the 48 restarts says nothing. */
async function needs(app: App, want: RegExp) {
  const state = await app.wait(want)
  if (!want.test(state)) throw `${app.name} never had ${want}: ${state}`
  return state
}

async function restarts(a: App, b: App) {
  const state = await needs(b, /port [1-9]/)
  const [id, port] = [/id (\w+)/, /port (\d+)/].map((part) => state.match(part)![1])
  await a.say(`meet ${id} 127.0.0.1 ${port} 2 B`)
  await a.say('pair')
  await b.say('pair')
  await a.say('tap B')
  await needs(a, /pairing 3/)
  await needs(b, /pairing 3/)
  await a.say('yes')
  await b.say('yes')
  await needs(a, /devices \["B"/)
  for (let i = 0; i < 8; i++) {
    const crashes = i % 2 === 1
    if (crashes) {
      await b.kill(9)
    } else {
      await b.quit()
      await needs(a, /B away/)
    }
    await a.say('copy number ' + i)
    await sleep([0, 300, 1200, 2500][i % 4])
    b.start()
    const started = Date.now()
    await needs(b, /devices \["A"/)
    await needs(b, new RegExp('board number ' + i))
    times.push(Date.now() - started)
  }
}

async function pairNumber(n: number) {
  const a = start('A', [peer, 'A', newFolder()])
  const b = start('B', [peer, 'B', newFolder()])
  try {
    await restarts(a, b)
    ok(`pair ${n}: 8 restarts`, true)
  } catch (e) {
    ok('pair ' + n, false, `${e}\n     the other side: ${await a.say()}`)
  } finally {
    a.kill()
    b.kill()
  }
}

await test(async () => {
  await Promise.all([1, 2, 3, 4, 5, 6].map(pairNumber))
  times.sort((x, y) => x - y)
  const middle = times[times.length >> 1]
  console.log(`     connected and delivered in ${middle} ms, at worst ${times.at(-1)} ms`)
})
