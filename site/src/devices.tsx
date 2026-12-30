import { Connector } from '../kit/motion/Connector'
import { Stage } from '../kit/stage'
import { Swap } from '../kit/motion/Swap'
import { Toggle } from '../kit/controls/Toggle'
import type { Act } from '../kit/act'
import { Icon, useTheme } from './parts'
import type { IconName } from './icons'

// One copy, every device. Switch one off and the next copy skips it.

const ALL: { id: string; name: string; icon: IconName }[] = [
  { id: 'book', name: 'MacBook Pro', icon: 'laptop' },
  { id: 'studio', name: 'Work PC', icon: 'laptop' },
  { id: 'pixel', name: 'Pixel 9', icon: 'device-mobile' },
]
type S = { text: string; off: string[]; lines: boolean; got: string[] }
const initial: S = { text: 'Moved to 4:30', off: [], lines: false, got: [] }
const poster: S = { ...initial, off: ['studio'], lines: true, got: ['book', 'pixel'] }

async function send(a: Act<S>, off: string[]) {
  await a.set({ lines: true, got: [] })
  await a.wait(620)
  await a.stagger(
    ALL.filter((d) => !off.includes(d.id)),
    (d) => a.set((s) => ({ got: [...s.got, d.id] })),
    90,
  )
}

async function script(a: Act<S>) {
  await a.wait(700)
  await send(a, [])
  await a.wait(1700)
  await a.set({ lines: false, got: [] })
  await a.click('studio')
  await a.set({ off: ['studio'] })
  await a.move('rest')
  await a.set({ text: 'Gate B14, 9:40' })
  await a.wait(500)
  await send(a, ['studio'])
  a.mark('one-off')
  await a.wait(2400)
  await a.set({ lines: false, got: [] })
  await a.click('studio')
  await a.set({ off: [] })
  await a.move('rest')
  await a.set({ text: 'Moved to 4:30' })
  await a.wait(300)
}

export function Devices() {
  return (
    <Stage
      width={560}
      height={440}
      compact={{ below: 520, width: 358, height: 500 }}
      initial={initial}
      poster={poster}
      script={script}
      cursor={{ at: { wide: { x: 218, y: 392 }, compact: { x: 218, y: 490 } } }}
      accent="#1fa45a"
      unframed
      theme={useTheme()}
      className="dev"
    >
      {(s, rect, layout) => {
        const from = rect('copy')
        const start =
          layout === 'wide'
            ? { x: from.x + from.width, y: from.y + from.height / 2 }
            : { x: from.x + from.width / 2, y: from.y + from.height }
        return (
          <>
            {ALL.map((d) => {
              const to = rect(d.id + '-row')
              return layout === 'wide' ? (
                <Connector
                  key={d.id}
                  from={start}
                  to={{ x: to.x, y: to.y + to.height / 2 }}
                  show={s.lines && !s.off.includes(d.id)}
                  route="curve"
                  dots="none"
                />
              ) : null
            })}
            <div className="dev__copy" data-target="copy">
              <small>You copied</small>
              <b>
                <Swap id={s.text}>{s.text}</Swap>
              </b>
            </div>
            <div className="dev__all">
              {ALL.map((d) => {
                const got = s.got.includes(d.id)
                const off = s.off.includes(d.id)
                return (
                  <div
                    className="dev__row"
                    key={d.id}
                    data-target={d.id + '-row'}
                    data-got={got || undefined}
                    data-off={off || undefined}
                  >
                    <span className="dev__icon">
                      <Icon name={d.icon} size={20} />
                    </span>
                    <span className="dev__name">
                      <b>{d.name}</b>
                      <span className="dev__state" data-got={got || undefined}>
                        <small>{off ? 'Switched off' : 'Connected'}</small>
                        <small>Ready to paste</small>
                      </span>
                    </span>
                    <span className="dev__switch" data-target={d.id}>
                      <Toggle on={!off} />
                    </span>
                  </div>
                )
              })}
            </div>
            <span className="dev__rest" data-target="rest" />
          </>
        )
      }}
    </Stage>
  )
}
