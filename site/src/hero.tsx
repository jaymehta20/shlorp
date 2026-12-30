import { Phone } from '../kit/phone'
import { Stage } from '../kit/stage'
import { Window } from '../kit/window'
import type { Act } from '../kit/act'
import { Mac, PhoneApp, useTheme, type Card, type Copy, type NotchFace } from './parts'

// Copied on the Mac, it falls out of the phone's camera hole. Copied on the phone, it is ready to paste on the Mac.

const ADDRESS = '14 Hill Road, second floor'
const BOOKING = 'GA 40-2291'
const OLD: Copy[] = [
  { id: 'a', kind: 'link', text: 'maps.google.com/anjuna', age: '12m' },
  { id: 'b', kind: 'color', text: '#2F6FED', age: '1h' },
  { id: 'c', kind: 'text', text: 'Bring the charger please', age: '3h' },
  { id: 'd', kind: 'code', text: 'npm run build', age: '5h' },
]
const ROW: Copy = { id: 'address', kind: 'text', text: ADDRESS, age: 'now' }

type S = {
  sel: number
  card: Card
  calm: [string, string]
  asked: boolean
  ready: boolean
  send?: 'shown' | 'pressed'
  fresh?: Copy
  notch: NotchFace
  typing: boolean
  pasted: boolean
}
const initial: S = {
  sel: 0,
  card: { text: '', move: 'none' },
  calm: ['Copy something', 'Then open Shlorp to send it to MacBook Pro'],
  asked: true,
  ready: false,
  send: undefined,
  fresh: undefined,
  notch: { face: 'idle' },
  typing: false,
  pasted: false,
}
const poster: S = {
  ...initial,
  sel: ADDRESS.length,
  card: { text: ADDRESS, move: 'rest' },
  asked: false,
  ready: true,
}

async function script(a: Act<S>) {
  await a.wait(900)
  // on the Mac: select, copy
  const r = a.rect('address')
  const y = r.y + r.height / 2
  await a.move({ x: r.x, y })
  await a.drag({ x: r.x + r.width + 2, y }, (at) => a.put({ sel: a.caret('address', at) }))
  await a.wait(250)
  await a.key('cmd+c')
  await a.set({ card: { text: ADDRESS, move: 'fall' }, asked: false })
  a.mark('fall')
  await a.wait(420)
  await a.set({ ready: true })
  await a.move('rest')
  await a.wait(1700)
  // on the phone: another copy, Shlorp is opened, and Send
  await a.set({ card: { text: '', move: 'none' }, ready: false, fresh: ROW, sel: 0 })
  await a.set({ card: { text: BOOKING, move: 'appear' }, send: 'shown' })
  await a.wait(1100)
  await a.set({ send: 'pressed' })
  await a.wait(200)
  await a.set({ card: { text: BOOKING, move: 'rise' }, send: undefined })
  a.mark('rise')
  await a.wait(330)
  await a.set({
    notch: { face: 'news', title: BOOKING, detail: 'Ready to paste' },
    calm: ['On MacBook Pro', 'Paste it anywhere'],
    asked: true,
  })
  await a.wait(900)
  await a.click('booking')
  await a.set({ typing: true })
  await a.wait(250)
  await a.key('cmd+v')
  await a.set({ pasted: true })
  await a.wait(700)
  await a.set({ notch: { face: 'idle' } })
  await a.move('rest')
  await a.wait(2000)
  // undo, so the next round starts clean
  await a.key('cmd+z')
  await a.set({ pasted: false, fresh: undefined, asked: false })
  await a.wait(160)
  await a.set(initial)
  await a.wait(500)
}

export function Hero() {
  return (
    <Stage
      width={1120}
      height={600}
      compact={{ below: 760, width: 358, height: 560 }}
      initial={initial}
      poster={poster}
      script={script}
      keys={{ wide: 'bottom', compact: 'top' }}
      cursor={{ at: 'rest' }}
      greys="cool"
      theme={useTheme()}
      className="hero"
    >
      {(s) => (
        <>
          <Mac app="Notes" now={s.notch}>
            <Window title="Goa, Friday" className="note">
              <div className="note__page">
                <div className="note__title">Goa, Friday</div>
                <p>Flight lands 18:20, terminal 2</p>
                <p>
                  Stay:{' '}
                  <span data-target="address" data-cursor="ibeam">
                    <span className="sel">{ADDRESS.slice(0, s.sel)}</span>
                    {ADDRESS.slice(s.sel)}
                  </span>
                </p>
                <p>Maya brings the charger</p>
                <p data-target="booking" data-cursor="ibeam">
                  Booking number: <span className="note__paste">{s.pasted ? BOOKING : ''}</span>
                  <i className="caret" data-on={s.typing || undefined} />
                </p>
              </div>
            </Window>
            <span className="rest" data-target="rest" />
          </Mac>
          <Phone frame="android" width={300} time="18:42" className="hero__phone">
            <PhoneApp
              head="MacBook Pro"
              sub="Connected"
              card={s.card}
              calm={s.calm}
              asked={s.asked}
              ready={s.ready}
              send={s.send}
              fresh={s.fresh}
              rows={OLD}
            />
          </Phone>
        </>
      )}
    </Stage>
  )
}
