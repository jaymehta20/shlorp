import { StrictMode, useEffect, useState } from 'react'
import { createRoot } from 'react-dom/client'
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

for (const [id, view] of Object.entries({
  notch: <PageNotch />,
  hero: <Hero />,
  tap: <Tap />,
  list: <List copied={say} />,
  devices: <Devices />,
  pair: <Pair />,
}))
  createRoot(document.getElementById(id)!).render(<StrictMode>{view}</StrictMode>)

// Computers warn about apps they don't know, and a Mac even offers to throw them away. So the page
// says what to press at the moment it matters.
const how: Record<string, string> = {
  Mac: 'Your Mac will say it can’t check Shlorp. Press Done, not Move to Bin. Then open System Settings, Privacy & Security, and press Open Anyway.',
  Windows: 'If Windows says it doesn’t know Shlorp, choose More info, then Run anyway.',
  Android: 'If your phone asks, let your browser install apps.',
}
for (const link of document.querySelectorAll<HTMLElement>('[data-for]'))
  link.addEventListener('click', () => {
    const note = link.closest('.buttons')!.nextElementSibling as HTMLElement
    note.firstElementChild!.textContent = how[link.dataset.for!]
    note.dataset.open = ''
  })
