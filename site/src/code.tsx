import { Phone } from '../kit/phone'
import { Stage } from '../kit/stage'
import type { Act } from '../kit/act'
import { CardFlight, Icon, Notch, useTheme, type Card, type NotchFace } from './parts'

// A text message with a login code comes in on the phone. Two taps, and the code is on the Mac.

const CODE = '482915'
const OVER = { x: 76, y: 256, w: 260, h: 132 }
type S = { message: boolean; offer: boolean; ask: boolean; card: Card; notch: NotchFace }
const initial: S = {
  message: false,
  offer: false,
  ask: false,
  card: { text: '', move: 'none' },
  notch: { face: 'idle' },
}
const poster: S = {
  ...initial,
  message: true,
  offer: true,
  notch: { face: 'news', title: CODE, detail: 'Ready to paste' },
}

async function script(a: Act<S>) {
  await a.wait(900)
  await a.set({ message: true })
  await a.wait(1100)
  await a.set({ offer: true })
  a.mark('offer')
  await a.wait(1100)
  await a.click('offer')
  await a.set({ message: false, offer: false, ask: true })
  a.mark('ask')
  await a.wait(1000)
  await a.click('allow')
  await a.set({ ask: false })
  await a.wait(200)
  await a.set({ card: { text: CODE, move: 'appear' } })
  await a.wait(520)
  await a.set({ card: { text: CODE, move: 'rise' } })
  a.mark('rise')
  await a.wait(330)
  await a.set({ notch: { face: 'news', title: CODE, detail: 'Ready to paste' } })
  await a.wait(2300)
  await a.set({ ...initial })
  await a.move('rest')
}

export function Code() {
  return (
    <Stage
      width={520}
      height={600}
      compact={{ below: 480, width: 358, height: 520 }}
      initial={initial}
      poster={poster}
      script={script}
      cursor={{ at: 'rest', style: 'touch' }}
      theme={useTheme()}
      className="tap"
    >
      {(s, _, layout) => (
        <>
          <Notch now={s.notch} idle={[150, 28]} />
          <Phone
            frame="android"
            width={layout === 'wide' ? 372 : 330}
            time="18:46"
            className="tap__phone"
          >
            <div className="home">
              <span className="home__time">18:46</span>
              <span className="home__day">Thursday, 31 December</span>
              <span className="home__rest" data-target="rest" />
            </div>
            <div className="push" data-on={s.message || undefined}>
              <span className="push__who">C</span>
              <span>
                <b>Cedar Bank</b>
                <small>Your login code is {CODE}.</small>
              </span>
            </div>
            <div className="push push--ours" data-on={s.offer || undefined} data-target="offer">
              <span className="push__who">
                <Icon name="laptop" size={22} />
              </span>
              <span>
                <b>Send the login code to MacBook Pro</b>
                <small>Tap, then Allow</small>
              </span>
            </div>
            <div className="shade__dim" data-on={s.ask || undefined} />
            <div className="consent" data-on={s.ask || undefined}>
              <b>Allow Shlorp to read the message below?</b>
              <p>Your login code is {CODE}.</p>
              <span>
                <i>Deny</i>
                <i data-target="allow">Allow</i>
              </span>
            </div>
            <CardFlight card={s.card} at={OVER} />
          </Phone>
        </>
      )}
    </Stage>
  )
}
