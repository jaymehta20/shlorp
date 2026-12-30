// The two apps, drawn the way they really look: the Mac's notch and the phone's camera hole.
import { useEffect, useRef, useSyncExternalStore, type CSSProperties, type ReactNode } from 'react'
import { Collapse } from '../kit/motion/Collapse'
import { ICONS, type IconName } from './icons'

/** Dark or light, as theme.js wrote it on the page. */
export const useTheme = () =>
  useSyncExternalStore(
    (changed) => {
      const watch = new MutationObserver(changed)
      watch.observe(document.documentElement, { attributeFilter: ['data-theme'] })
      return () => watch.disconnect()
    },
    () => (document.documentElement.dataset.theme === 'dark' ? 'dark' : 'light'),
  )

export function Icon({ name, size = 16 }: { name: IconName; size?: number }) {
  return (
    <svg className="i" viewBox="0 0 256 256" width={size} height={size} aria-hidden>
      <path d={ICONS[name]} />
    </svg>
  )
}

export const Dog = ({ size = 32, asleep }: { size?: number; asleep?: boolean }) => (
  <span
    className="dog"
    data-asleep={asleep || undefined}
    style={{ width: size, height: size }}
    aria-hidden
  />
)

export type Kind = 'text' | 'link' | 'code' | 'color' | 'photo'
export type Copy = { id: string; kind: Kind; text: string; age: string }

export function Glyph({ copy }: { copy: Copy }) {
  if (copy.kind === 'color') return <span className="glyph" style={{ background: copy.text }} />
  if (copy.kind === 'photo') return <span className="glyph" data-photo />
  return (
    <span className="glyph">
      <Icon
        name={
          copy.kind === 'link' ? 'link-simple' : copy.kind === 'code' ? 'code' : 'text-align-left'
        }
      />
    </span>
  )
}

/* ---- the notch ---- */

export type NotchFace =
  | { face: 'idle' }
  | { face: 'news'; title: string; detail: string }
  | { face: 'code'; code: string; agreed: boolean }
const SIZE = { idle: [170, 30], news: [330, 92], code: [340, 196] } as const

/** The black shape that is the whole Mac app. It grows with a spring; what is in it sharpens in a beat later. */
export function Notch({
  now,
  idle = SIZE.idle,
  className,
}: {
  now: NotchFace
  idle?: readonly [number, number]
  className?: string
}) {
  const [w, h] = now.face === 'idle' ? idle : SIZE[now.face]
  const news = useRef({ title: '', detail: '' })
  if (now.face === 'news') news.current = now
  const code = useRef({ code: '', agreed: false })
  if (now.face === 'code') code.current = now
  return (
    <div
      className={`notch ${className ?? ''}`}
      data-face={now.face}
      style={{ width: w, height: h }}
    >
      <div className="notch__clip">
        <div className="notch__news" data-on={now.face === 'news' || undefined}>
          <Dog />
          <span>
            <b>{news.current.title}</b>
            <small>{news.current.detail}</small>
          </span>
        </div>
        <div className="notch__code" data-on={now.face === 'code' || undefined}>
          <b>Same number on both?</b>
          <span className="number">
            <i>{code.current.code.slice(0, 3)}</i>
            <i>{code.current.code.slice(3)}</i>
          </span>
          <span className="notch__pair" data-agreed={code.current.agreed || undefined}>
            <span className="btn">No</span>
            <span className="btn btn--go" data-target="mac-connect">
              Connect
            </span>
            <em>Now press Connect there</em>
          </span>
        </div>
      </div>
    </div>
  )
}

/** The top of a Mac's screen, bezel and all. */
export function Mac({
  app,
  now,
  children,
  style,
}: {
  app: string
  now: NotchFace
  children?: ReactNode
  style?: CSSProperties
}) {
  return (
    <div className="mac" style={style}>
      <div className="mac__screen">
        <div className="mac__bar">
          <b>{app}</b>
          <span className="mac__menu">File</span>
          <span className="mac__menu">Edit</span>
          <span className="mac__menu">View</span>
          <span className="mac__right">
            <img src="/dog-menu.png" alt="" width={16} height={16} />
            <Icon name="wifi-high" />
            <span className="mac__time">Wed 18:42</span>
          </span>
        </div>
        {children}
        <Notch now={now} />
      </div>
    </div>
  )
}

/* ---- the phone ---- */

export type Card = { text: string; move: 'none' | 'fall' | 'appear' | 'rest' | 'rise' }

const W = 412 // a Pixel's screen, in its own points
const AT = { x: 16, y: 116, w: W - 32, h: 258 }
const HOLE = { x: W / 2, y: 26, mouth: 20 }
const PAD = 26
const DPR = 2
const smooth = (t: number) => t * t * (3 - 2 * t)

function paint(text: string, at: typeof AT, dark: boolean) {
  const b = document.createElement('canvas')
  b.width = (at.w + 2 * PAD) * DPR
  b.height = (at.h + 2 * PAD) * DPR
  const g = b.getContext('2d')!
  g.scale(DPR, DPR)
  g.shadowColor = dark ? 'transparent' : 'rgba(0,0,0,.14)'
  g.shadowBlur = 20
  g.shadowOffsetY = 10
  g.fillStyle = dark ? '#2a2a28' : '#fff'
  g.beginPath()
  g.roundRect(PAD, PAD, at.w, at.h, 28)
  g.fill()
  g.shadowColor = 'transparent'
  g.fillStyle = dark ? '#f2f1ee' : '#1c1b1a'
  const small = at.h < 200
  let size = small ? 34 : 58
  let lines: string[]
  do {
    g.font = `500 ${size}px "Google Sans Flex", sans-serif`
    g.letterSpacing = `${-0.025 * size}px`
    lines = []
    let l = ''
    for (const word of text.split(' ')) {
      const n = l ? `${l} ${word}` : word
      if (l && g.measureText(n).width > at.w - 52) {
        lines.push(l)
        l = word
      } else l = n
    }
    lines.push(l)
    size -= 2
  } while (
    size > 20 &&
    (lines.length * size * 1.25 > at.h - 44 ||
      lines.some((l) => g.measureText(l).width > at.w - 52))
  )
  lines.forEach((l, i) =>
    g.fillText(l, PAD + 25, PAD + at.h - 32 - (lines.length - 1 - i) * size * 1.24),
  )
  return b
}

/** Near the camera hole a card narrows and stretches: the same sum as Hole.kt in the Android app. */
export function CardFlight({ card, at = AT }: { card: Card; at?: typeof AT }) {
  const ref = useRef<HTMLCanvasElement>(null)
  const dark = useTheme() === 'dark'
  useEffect(() => {
    const canvas = ref.current!
    const g = canvas.getContext('2d')!
    const height = at.y + at.h + 2 * PAD
    canvas.width = W * DPR
    canvas.height = height * DPR
    const wipe = () => g.clearRect(0, 0, canvas.width, canvas.height)
    if (card.move === 'none') return wipe()
    let live = true
    let frame = 0
    const start = () => {
      if (!live) return
      const b = paint(card.text, at, dark)
      const draw = (y: number, show: number) => {
        g.setTransform(DPR, 0, 0, DPR, 0, 0)
        g.clearRect(0, 0, W, height)
        g.globalAlpha = show
        const top = at.y + y - PAD
        const reach = 280 * smooth(Math.min(1, Math.max(0, -y / 130)))
        const step = 1 / DPR
        for (let out = Math.max(HOLE.y, Math.min(top, HOLE.y + reach)); out < height; out += step) {
          const d = out - HOLE.y
          const t = reach > 1 ? Math.min(1, d / reach) : 1
          const src = t < 1 ? HOLE.y + reach * t ** 0.68 : out
          const v = (src - top) / (at.h + 2 * PAD)
          if (v < 0) continue
          if (v >= 1) break
          const half =
            HOLE.mouth / 2 + (at.w / 2 + PAD - HOLE.mouth / 2) * (reach > 1 ? smooth(t) : 1)
          g.drawImage(
            b,
            0,
            Math.min(b.height - 1, v * b.height),
            b.width,
            1,
            HOLE.x - half,
            out,
            half * 2,
            step * 1.7,
          )
        }
      }
      const out = HOLE.y - at.y - at.h - 2 * PAD
      let y = card.move === 'fall' ? HOLE.y - at.y - at.h - PAD : 0
      let v = card.move === 'fall' ? 900 : card.move === 'rise' ? -420 : 0
      const to = card.move === 'rise' ? out : 0
      let show = card.move === 'appear' ? 0 : 1
      if (card.move === 'rest' || matchMedia('(prefers-reduced-motion: reduce)').matches)
        return card.move === 'rise' ? wipe() : draw(0, 1)
      const [response, damping] = card.move === 'fall' ? [0.55, 0.74] : [0.55, 1]
      const k = ((2 * Math.PI) / response) ** 2
      const c = 2 * damping * Math.sqrt(k)
      let then = performance.now()
      const loop = (now: number) => {
        if (!live) return
        const dt = Math.min(0.034, (now - then) / 1000)
        then = now
        for (let t = dt; t > 0; t -= 0.004) {
          const s = Math.min(0.004, t)
          v += (-k * (y - to) - c * v) * s
          y += v * s
        }
        show = Math.min(1, show + dt / 0.2)
        draw(y, show)
        if (card.move === 'rise' && at.y + at.h + y + PAD < HOLE.y) return wipe()
        if (Math.abs(y - to) < 0.1 && Math.abs(v) < 1 && show === 1) return draw(to, 1)
        frame = requestAnimationFrame(loop)
      }
      frame = requestAnimationFrame(loop)
    }
    document.fonts.load('500 40px "Google Sans Flex"').then(start, start)
    return () => {
      live = false
      cancelAnimationFrame(frame)
    }
  }, [card.move, card.text, at, dark])
  return <canvas ref={ref} className="flight" style={{ width: W, height: at.y + at.h + 2 * PAD }} />
}

const Line = ({ copy }: { copy: Copy }) => (
  <div className="pa__row">
    <Glyph copy={copy} />
    <span>{copy.text}</span>
    <time>{copy.age}</time>
  </div>
)

/** Shlorp on the phone: what is on the clipboard, big, and everything before it. */
export function PhoneApp({
  head,
  sub,
  card,
  calm,
  asked,
  ready,
  send,
  fresh,
  rows,
}: {
  head: string
  sub: string
  card: Card
  calm: [string, string]
  asked: boolean
  ready: boolean
  send?: 'shown' | 'pressed'
  fresh?: Copy
  rows: Copy[]
}) {
  const last = useRef(fresh)
  if (fresh) last.current = fresh
  return (
    <div className="pa">
      <div className="pa__head">
        <span className="pa__face">
          <Dog size={34} />
        </span>
        <span>
          <b>{head}</b>
          <small>{sub}</small>
        </span>
      </div>
      <div className="pa__calm" data-on={asked || undefined}>
        <Dog size={96} />
        <b>{calm[0]}</b>
        <small>{calm[1]}</small>
      </div>
      <div className="pa__ready" data-on={ready || undefined}>
        <Icon name="check" size={20} />
        Ready to paste
      </div>
      <div
        className="pa__send"
        data-on={!!send || undefined}
        data-pressed={send === 'pressed' || undefined}
      >
        <Icon name="arrow-up" size={20} />
        Send to {head}
      </div>
      <div className="pa__list">
        <Collapse open={!!fresh}>
          {fresh ? <Line copy={fresh} /> : last.current && <Line copy={last.current} />}
        </Collapse>
        {rows.map((r) => (
          <Line copy={r} key={r.id} />
        ))}
      </div>
      <CardFlight card={card} />
    </div>
  )
}
