import { useEffect, useMemo, useRef, useState, type KeyboardEvent } from 'react'
import { Glyph, Icon, type Copy } from './parts'

// Not a film: the Mac's list, to type in and copy from.

const COPIES: Copy[] = [
  { id: '1', kind: 'text', text: '14 Hill Road, second floor', age: 'now' },
  { id: '2', kind: 'photo', text: 'Photo', age: '2m' },
  { id: '3', kind: 'link', text: 'github.com/emilkowalski/skills', age: '18m' },
  { id: '4', kind: 'color', text: '#2F6FED', age: '21m' },
  { id: '5', kind: 'code', text: 'npm run build && npm run preview', age: '1h' },
  { id: '6', kind: 'text', text: 'Oat milk, coriander, eggs, the good bread', age: '3h' },
  { id: '7', kind: 'color', text: '#F2C14E', age: '5h' },
  { id: '8', kind: 'link', text: 'developer.android.com/develop/ui', age: '6h' },
  { id: '9', kind: 'text', text: 'Moved to 4:30, same room', age: '1d' },
]

export function List({ copied }: { copied: (text: string) => void }) {
  const [query, setQuery] = useState('')
  const [at, setAt] = useState(0)
  const [done, setDone] = useState<string>()
  const box = useRef<HTMLUListElement>(null)
  const rows = useMemo(
    () => COPIES.filter((c) => c.text.toLowerCase().includes(query.trim().toLowerCase())),
    [query],
  )
  useEffect(() => {
    if (!done) return
    const t = setTimeout(() => setDone(undefined), 1200)
    return () => clearTimeout(t)
  }, [done])

  const copy = async (c: Copy) => {
    // the example photo has nothing to copy, and a browser may say no
    if (c.kind === 'photo' || !navigator.clipboard) return
    try {
      await navigator.clipboard.writeText(c.text)
    } catch {
      return
    }
    setDone(c.id)
    copied(c.text)
  }
  const go = (to: number) => {
    const next = Math.min(rows.length - 1, Math.max(0, to))
    setAt(next)
    const row = box.current?.children[next] as HTMLElement | undefined
    const list = box.current
    if (!row || !list) return
    // only the list may scroll, never the page
    if (row.offsetTop < list.scrollTop) list.scrollTop = row.offsetTop - 4
    else if (row.offsetTop + 44 > list.scrollTop + list.clientHeight - 40)
      list.scrollTop = row.offsetTop + 84 - list.clientHeight
  }
  const key = (e: KeyboardEvent) => {
    if (e.key === 'ArrowDown') go(at + 1)
    else if (e.key === 'ArrowUp') go(at - 1)
    else if (e.key === 'Enter' && rows[at]) copy(rows[at])
    else if (e.key === 'Escape' && query) {
      setQuery('')
      setAt(0)
    } else return
    e.preventDefault()
  }

  return (
    <div className="ll">
      <div className="ll__wings">
        <span>3 devices</span>
        <Icon name="gear-six" />
      </div>
      <label className="ll__find">
        <Icon name="magnifying-glass" />
        <input
          value={query}
          onChange={(e) => {
            setQuery(e.target.value)
            setAt(0)
          }}
          onKeyDown={key}
          placeholder="Search"
          aria-label="Search the example copies"
          autoComplete="off"
          spellCheck={false}
        />
      </label>
      {rows.length ? (
        <ul ref={box} data-scrolls={rows.length > 7 || undefined}>
          {rows.map((c, i) => (
            <li key={c.id}>
              <button
                tabIndex={-1}
                data-at={i === at || undefined}
                onPointerMove={() => setAt(i)}
                onClick={() => copy(c)}
              >
                <Glyph copy={c} />
                <span>{c.text}</span>
                <time>
                  {done === c.id ? (
                    <>
                      <Icon name="check" size={14} /> Copied
                    </>
                  ) : i === at && c.kind !== 'photo' ? (
                    '↵ Copy'
                  ) : (
                    c.age
                  )}
                </time>
              </button>
            </li>
          ))}
        </ul>
      ) : (
        <p>Nothing found</p>
      )}
    </div>
  )
}
