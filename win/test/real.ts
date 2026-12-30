// The Windows app on a real Windows: two of them pair, share a copy and show it. About 15 s.
// GitHub runs it. By hand, on a PC with Bun: bun win/test/real.ts
import { newFolder, ok, shotsIn, sleep, start, test } from '../../test/kit'

const exe = import.meta.dir + '/../build/debug/Shlorp.exe'
const shots = shotsIn(import.meta.dir)
const pcCalled = (name: string) =>
  start(name, [exe], {
    env: { SHLORP_TEST: newFolder(), SHLORP_NAME: name, SHLORP_SERVICE: 'none' },
  })
const pc = pcCalled('PC')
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
    await studio.say('copy नमस्ते, 14 Hill Road')
    await pc.until(/rows \["नमस्ते, 14 Hill Road"/, 'a copy arrives')
    await pc.shot(shots + '/real-news.png')
    await pc.until(/\| idle/, 'and the news goes away by itself')
    await pc.say('open')
    await sleep(700)
    const opened = await pc.say()
    await pc.shot(shots + '/real-list.png')
    ok('the list is open', /\| list/.test(opened), opened)
    await pc.quit()
    await studio.until(/devices \["PC away"/, 'the other one notices that it is gone')
  },
  () => {
    pc.kill()
    studio.kill()
  },
)
