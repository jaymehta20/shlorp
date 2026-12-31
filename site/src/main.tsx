import { StrictMode, useEffect, useState } from 'react'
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

for (const [id, view] of Object.entries({
  notch: <PageNotch />,
  hero: <Hero />,
  tap: <Tap />,
  list: <List copied={say} />,
  devices: <Devices />,
  code: <Code />,
  pair: <Pair />,
}))
  createRoot(document.getElementById(id)!).render(<StrictMode>{view}</StrictMode>)

// Computers warn about apps they don't know, and a Mac even offers to throw them away. So the page
// says what to do at the moment it matters.
const settings = 'x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Security'
const how: Record<string, string> = {
  Mac: `<ol>
    <li>Drag Shlorp to Applications.</li>
    <li>Open it. macOS doesn’t know us yet, so press <b>Done</b>.</li>
    <li>In <a href="${settings}">Privacy &amp; Security</a>, scroll down and press <b>Open Anyway</b>.</li>
    </ol><p>Only this once. Updates come by themselves.</p>`,
  Windows:
    '<p>If Windows doesn’t know us yet, choose <b>More info</b>, then <b>Run anyway</b>. Only this once.</p>',
  Linux:
    '<p>Open the file and press <b>Install</b>, then find Shlorp in your apps. This one is for Ubuntu, Mint and Debian, on Intel or AMD. On Fedora or openSUSE, <a href="/Shlorp.rpm" download>take this one</a>.</p>',
  Android: '<p>If your phone asks, let your browser install apps. Only this once.</p>',
}
for (const link of document.querySelectorAll<HTMLElement>('[data-for]'))
  link.addEventListener('click', () => {
    const note = link.closest('.buttons')!.nextElementSibling as HTMLElement
    note.firstElementChild!.innerHTML = how[link.dataset.for!]
    note.dataset.open = ''
  })
