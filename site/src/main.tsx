import { StrictMode, useEffect, useState, type ReactNode } from 'react'
import { createRoot } from 'react-dom/client'
import { Code } from './code'
import { Devices } from './devices'
import { Hero } from './hero'
import { List } from './list'
import { Pair } from './pair'
import { Notch, type NotchFace } from './parts'
import { Tap } from './tap'
import './page.css' // last, so it wins over the kit's own styles

// The page itself is plain HTML in index.html; only these parts move.

const said = new EventTarget()
const say = (text: string) => said.dispatchEvent(new CustomEvent('copy', { detail: text }))

/** The page has a notch too. Copy anything here and it does what the Mac app does. */
function PageNotch() {
  const [now, setNow] = useState<NotchFace>({ face: 'idle' })
  const [away, setAway] = useState(false)
  useEffect(() => {
    let timer = 0
    const tell = (text: string) => {
      const title = text.trim().replace(/\s+/g, ' ').slice(0, 80)
      if (!title) return
      setNow({ face: 'news', title, detail: 'With Shlorp, it’s on your phone now' })
      clearTimeout(timer)
      timer = window.setTimeout(() => setNow({ face: 'idle' }), 3200)
    }
    const real = () => tell(document.getSelection()?.toString() ?? '')
    const ours = (e: Event) => tell((e as CustomEvent<string>).detail)
    // Further down it would only sit on top of the words, so it waits out of sight.
    const scrolled = () => setAway(scrollY > 40)
    scrolled()
    addEventListener('scroll', scrolled, { passive: true })
    document.addEventListener('copy', real)
    said.addEventListener('copy', ours)
    return () => {
      clearTimeout(timer)
      removeEventListener('scroll', scrolled)
      document.removeEventListener('copy', real)
      said.removeEventListener('copy', ours)
    }
  }, [])
  return (
    <div role="status">
      <Notch
        now={now}
        idle={[132, 26]}
        className={away && now.face === 'idle' ? 'notch--page notch--away' : 'notch--page'}
      />
    </div>
  )
}

const show = (at: Element, view: ReactNode) =>
  createRoot(at).render(<StrictMode>{view}</StrictMode>)

// what is seen first, and the list: it has no place kept for it, so it may not come late
for (const [id, view] of Object.entries({
  notch: <PageNotch />,
  hero: <Hero />,
  list: <List copied={say} />,
}))
  show(document.getElementById(id)!, view)

// the other films start when they are almost on the screen; page.css keeps their place until then
const films: Record<string, ReactNode> = {
  tap: <Tap />,
  devices: <Devices />,
  code: <Code />,
  pair: <Pair />,
}
const near = new IntersectionObserver(
  (seen) => {
    for (const { isIntersecting, target } of seen) {
      if (!isIntersecting) continue
      near.unobserve(target)
      show(target, films[target.id])
    }
  },
  { rootMargin: '600px' },
)
for (const id in films) near.observe(document.getElementById(id)!)
