import { Phone } from '../kit/phone'
import { Stage } from '../kit/stage'
import type { Act } from '../kit/act'
import { CardFlight, Icon, Notch, useTheme, type Card, type NotchFace } from './parts'

// In any app: copy, pull down, tap Shlorp. The card goes up through the camera hole and is on the Mac.

const PLACE = 'Olive Street 9, table for four'
const OVER = { x: 76, y: 116, w: 260, h: 132 }
type S = { picked: boolean; bar: boolean; shade: boolean; card: Card; notch: NotchFace }
const initial: S = {
  picked: false,
  bar: false,
  shade: false,
  card: { text: '', move: 'none' },
  notch: { face: 'idle' },
}
const poster: S = { ...initial, notch: { face: 'news', title: PLACE, detail: 'Ready to paste' } }

async function script(a: Act<S>) {
  await a.wait(900)
  await a.click('place')
  await a.set({ picked: true, bar: true })
  await a.wait(500)
  await a.click('copy')
  await a.set({ bar: false })
  await a.wait(450)
  await a.set({ shade: true })
  a.mark('shade')
  await a.wait(700)
  await a.click('tile')
  await a.set({ shade: false, picked: false })
  await a.wait(320)
  await a.set({ card: { text: PLACE, move: 'appear' } })
  await a.wait(520)
  await a.set({ card: { text: PLACE, move: 'rise' } })
  a.mark('rise')
  await a.wait(330)
  await a.set({ notch: { face: 'news', title: PLACE, detail: 'Ready to paste' } })
  await a.wait(2300)
  await a.set({ ...initial })
  await a.move('place')
}

export function Tap() {
  return (
    <Stage
      width={520}
      height={600}
      compact={{ below: 480, width: 358, height: 520 }}
      initial={initial}
      poster={poster}
      script={script}
      cursor={{ at: 'place', style: 'touch' }}
      theme={useTheme()}
      className="tap"
    >
      {(s, _, layout) => (
        <>
          <Notch now={s.notch} idle={[150, 28]} />
          <Phone
            frame="android"
            width={layout === 'wide' ? 372 : 330}
            time="18:44"
            className="tap__phone"
          >
            <div className="chat">
              <div className="chat__head">
                <span className="chat__who">M</span>
                <b>Maya</b>
              </div>
              <div className="chat__in">Did you find a place for tonight?</div>
              <div className="chat__out">Still looking. Somewhere quiet?</div>
              <div className="chat__in">
                Got one!
                <br />
                <span className="mark" data-target="place" data-on={s.picked || undefined}>
                  {PLACE}
                </span>
              </div>
              <div className="chat__out">Perfect, see you at 7:45</div>
              <div className="chat__tools" data-on={s.bar || undefined}>
                <span data-target="copy">Copy</span>
                <span>Share</span>
                <span>Select all</span>
              </div>
            </div>
            <div className="shade__dim" data-on={s.shade || undefined} />
            <div className="shade" data-on={s.shade || undefined}>
              <div className="shade__grid">
                <span className="tile" data-lit>
                  <Icon name="wifi-high" size={22} />
                  <span>
                    <b>Internet</b>
                    <small>Home</small>
                  </span>
                </span>
                <span className="tile" data-target="tile">
                  <Icon name="arrow-up" size={22} />
                  <span>
                    <b>Shlorp</b>
                    <small>Send my copy</small>
                  </span>
                </span>
                <span className="tile">
                  <Icon name="moon" size={22} />
                  <span>
                    <b>Bedtime</b>
                    <small>Off</small>
                  </span>
                </span>
                <span className="tile" data-lit>
                  <Icon name="battery-full" size={22} />
                  <span>
                    <b>Battery</b>
                    <small>82%</small>
                  </span>
                </span>
              </div>
              <i className="shade__grip" />
            </div>
            <CardFlight card={s.card} at={OVER} />
          </Phone>
        </>
      )}
    </Stage>
  )
}
