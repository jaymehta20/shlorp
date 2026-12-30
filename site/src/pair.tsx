import { Phone } from '../kit/phone'
import { Stage } from '../kit/stage'
import type { Act } from '../kit/act'
import { Dog, Mac, useTheme, type NotchFace } from './parts'

// The same number on both screens, a yes on both, and that was the setup.

const CODE = '978400'
type S = { mac: boolean; phone: boolean; done: boolean }
const initial: S = { mac: false, phone: false, done: false }

async function script(a: Act<S>) {
  await a.wait(1500)
  await a.click('mac-connect')
  await a.set({ mac: true })
  await a.move('rest')
  await a.wait(300)
  await a.set({ phone: true })
  await a.wait(260)
  await a.set({ done: true })
  a.mark('done')
  await a.wait(3400)
  await a.set({ ...initial })
}

export function Pair() {
  return (
    <Stage
      width={1120}
      height={500}
      compact={{ below: 760, width: 358, height: 600 }}
      initial={initial}
      poster={initial}
      script={script}
      cursor={{ at: 'rest' }}
      theme={useTheme()}
      className="pair"
    >
      {(s) => {
        const now: NotchFace = s.done
          ? { face: 'news', title: 'Pixel 9 is connected', detail: 'Copy here, paste there' }
          : { face: 'code', code: CODE, agreed: s.mac }
        return (
          <>
            <Mac app="Finder" now={now}>
              <span className="rest" data-target="rest" />
            </Mac>
            <Phone frame="android" width={300} time="18:42" className="hero__phone">
              <div className="ask" data-done={s.done || undefined}>
                <div className="ask__q">
                  <b>Same number on MacBook Pro?</b>
                  <span className="number">
                    <i>{CODE.slice(0, 3)}</i>
                    <i>{CODE.slice(3)}</i>
                  </span>
                  <span className="ask__go" data-pressed={s.phone || undefined}>
                    Connect
                  </span>
                  <span className="ask__no">No</span>
                </div>
                <div className="ask__ok">
                  <Dog size={96} />
                  <b>Copy something</b>
                  <small>Then open Shlorp to send it to MacBook Pro</small>
                </div>
              </div>
            </Phone>
          </>
        )
      }}
    </Stage>
  )
}
