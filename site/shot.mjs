// Pictures of the page, one per section: node shot.mjs [width] [light|dark] [url]
import { chromium } from 'playwright-core'
import { mkdirSync } from 'fs'
const w = +(process.argv[2] ?? 1280),
  colorScheme = process.argv[3] ?? 'light',
  url = process.argv[4] ?? 'http://127.0.0.1:5199/',
  b = await chromium.launch({ channel: 'chrome' }),
  p = await b.newPage({
    colorScheme,
    viewport: { width: w, height: w < 600 ? 800 : 860 },
    deviceScaleFactor: w < 600 ? 2 : 1,
  })
mkdirSync('shots', { recursive: true })
p.on(
  'console',
  (m) => /error|warning/.test(m.type()) && console.log(m.type(), m.text().slice(0, 300)),
)
p.on('pageerror', (e) => console.log('page error', e.message))
await p.goto(url)
await p.waitForTimeout(900)
const n = await p.locator('section').count()
for (let i = 0; i < n; i++) {
  const s = p.locator('section').nth(i)
  await s.evaluate((e) =>
    scrollTo({
      top:
        e.getBoundingClientRect().top +
        scrollY -
        (innerHeight - Math.min(innerHeight, e.offsetHeight)) / 2,
      behavior: 'instant',
    }),
  )
  await p.waitForTimeout(700)
  await s.screenshot({ path: `shots/${w}-${colorScheme}-${i}.png` })
}
console.log(
  'sections',
  n,
  'overflow',
  await p.evaluate(() => document.documentElement.scrollWidth - innerWidth),
)
await b.close()
