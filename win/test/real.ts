// The Windows app on a real Windows: two of them pair, share a copy and show it. About 15 s.
// GitHub runs it. By hand, on a PC with Bun: bun win/test/real.ts
import { dlopen } from 'bun:ffi'
import { rmSync, writeFileSync } from 'fs'
import { newFolder, ok, shotsIn, sleep, start, test } from '../../test/kit'

const exe = import.meta.dir + '/../build/debug/Shlorp.exe'
// It first runs from Downloads, where a website can put a library next to it. That must not count.
const planted = ['dwmapi', 'winhttp', 'dnsapi'].map((name) => `${exe}/../${name}.dll`)
for (const file of planted) writeFileSync(file, 'not a library')
const { symbols: user32 } = dlopen('user32.dll', {
  keybd_event: { args: ['u8', 'u8', 'u32', 'usize'], returns: 'void' },
})
const [winKey, altKey] = [0x5b, 0x12]
/** Real keys, pressed together. */
function press(...keys: number[]) {
  for (const key of keys) user32.keybd_event(key, 0, 0, 0)
  for (const key of keys.reverse()) user32.keybd_event(key, 0, 2, 0)
}
const shots = shotsIn(import.meta.dir)
const pcCalled = (name: string, env = {}) =>
  start(name, [exe], {
    env: { SHLORP_TEST: newFolder(), SHLORP_NAME: name, SHLORP_SERVICE: 'none', ...env },
  })
const pc = pcCalled('PC', { SHLORP_KEYS: 'yes' })
const studio = pcCalled('Studio')

await test(
  async () => {
    const [, { id, port }] = await Promise.all([pc.about(), studio.about()])
    await pc.say(`meet ${id} 127.0.0.1 ${port} 2 Studio`)
    await pc.until(/found \["Studio"/, 'the other one is found')
    await pc.say('tap Studio')
    const state = await pc.until(/code \d+/, 'a number')
    ok('the same on both', (await studio.say()).includes(state.match(/code (\d+)/)![1]))
    await studio.say('yes')
    await pc.say('yes')
    await pc.until(/devices \["Studio" \]/, 'paired')
    await pc.until(/\| first/, 'it asks for a first copy')
    await sleep(700)
    await pc.shot(shots + '/real-first.png')
    await pc.say('copy Good dog')
    await studio.until(/rows \["Good dog"/, 'which goes to the other one')
    await sleep(1500) // the two share one clipboard here, and answer each other for a moment
    await studio.say('copy नमस्ते, 14 Hill Road')
    await pc.until(/rows \["नमस्ते, 14 Hill Road"/, 'a copy arrives')
    await pc.shot(shots + '/real-news.png')
    await pc.until(/\| idle/, 'and the news goes away by itself', 15000)
    press(winKey, altKey, 'V'.charCodeAt(0))
    await sleep(700)
    const opened = await pc.say()
    await pc.shot(shots + '/real-list.png')
    ok('Win Alt V opens the list', /\| list.*key 1/.test(opened), opened)
    for (const row of ['Oat milk', 'npm run build', '#2F6FED', 'J', 'K', 'L', 'M', 'N']) {
      await pc.say('copy ' + row)
      await sleep(150)
    }
    await pc.until(/rows \["N" "M"/, 'more than fit')
    await sleep(500)
    await pc.shot(shots + '/real-long-list.png')
    ok('Windows accepts every picture', !pc.lines.some((line) => line.startsWith('draw failed')))
    await pc.quit()
    await studio.until(/devices \["PC away"/, 'the other one notices that it is gone')
  },
  () => {
    pc.kill()
    studio.kill()
    for (const file of planted) rmSync(file, { force: true })
  },
)
