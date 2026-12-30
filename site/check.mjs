// Uses the page like a visitor: node check.mjs [url]. Keyboard only touches the page, never the clipboard: writes are caught.
import { chromium } from 'playwright-core'
import assert from 'node:assert/strict'
const url = process.argv[2] ?? 'http://127.0.0.1:5199/'
const b = await chromium.launch({ channel: 'chrome' })
const open = async (o) => {
  const p = await b.newPage(o)
  p.on('pageerror', (e) => {
    throw e
  })
  await p.addInitScript(() => {
    window.wrote = []
    Object.defineProperty(navigator, 'clipboard', {
      value: { writeText: async (t) => void window.wrote.push(t) },
    })
    document.addEventListener('copy', (e) => e.preventDefault(), true)
  })
  await p.goto(url)
  await p.waitForTimeout(500)
  return p
}
const top = (p) =>
  p.locator('.notch--page').evaluate((e) => Math.round(e.getBoundingClientRect().bottom))
const said = (p) => p.locator('.notch--page').innerText()

const p = await open({ viewport: { width: 1280, height: 860 } })
assert.equal(await top(p), 26, 'the notch is there at the top')
await p.locator('.ll input').scrollIntoViewIfNeeded()
await p.waitForTimeout(500)
assert((await top(p)) <= 0, 'and out of the way further down')
await p.locator('.ll input').fill('coriander')
assert.equal(await p.locator('.ll button').count(), 1, 'search finds one')
await p.keyboard.press('Enter')
await p.waitForTimeout(700)
assert.deepEqual(await p.evaluate(() => window.wrote), [
  'Oat milk, coriander, eggs, the good bread',
])
assert((await top(p)) > 60 && /Oat milk/.test(await said(p)), 'a copy brings the notch back')
await p.waitForTimeout(3600)
assert((await top(p)) <= 0, 'and it goes again')
await p.evaluate(() => {
  getSelection().selectAllChildren(document.querySelector('.say h2'))
  document.dispatchEvent(new ClipboardEvent('copy'))
})
await p.waitForTimeout(600)
assert(/Nobody in between/.test(await said(p)), 'copying words on the page too')
await p.locator('summary').first().click()
assert(
  await p
    .locator('details')
    .first()
    .evaluate((e) => e.open),
)
assert.equal(
  await p.evaluate(() => [...document.images].filter((i) => i.complete && !i.naturalWidth).length),
  0,
  'no broken pictures',
)

const q = await open({
  viewport: { width: 390, height: 800 },
  reducedMotion: 'reduce',
  hasTouch: true,
  isMobile: true,
})
assert.equal(
  await q.evaluate(() => document.documentElement.scrollWidth - innerWidth),
  0,
  'nothing sticks out on a phone',
)
await q.locator('.ll button').nth(2).tap()
assert.equal((await q.evaluate(() => window.wrote)).length, 1, 'a tap copies')
const w = await open({
  viewport: { width: 1280, height: 860 },
  userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64)',
})
assert.deepEqual(
  await w.locator('.buttons').first().locator('a').allInnerTexts(),
  ['Download for Windows', 'Mac', 'Android'],
  'your own system comes first',
)
for (const href of await w.locator('.buttons a').evaluateAll((all) => all.map((a) => a.href)))
  assert((await w.request.head(href)).headers()['content-length'] > 100_000, href + ' is there')
await b.close()
console.log('page ok')
