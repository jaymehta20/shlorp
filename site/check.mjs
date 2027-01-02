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

// what a search engine reads
const pages = [
  ...(await (await fetch(new URL('/sitemap.xml', url))).text()).matchAll(/<loc>(.*?)<\/loc>/g),
].map(([, page]) => page)
assert(pages.length > 6, 'the sitemap')
const titles = new Set()
for (const page of pages) {
  await p.goto(new URL(new URL(page).pathname, url).href)
  const canonical = await p.locator('link[rel=canonical]').getAttribute('href')
  assert.equal(canonical, page, 'every page says its own address')
  assert.equal(await p.locator('h1').count(), 1, page)
  titles.add(await p.title())
  const about = await p.locator('meta[name=description]').getAttribute('content')
  assert(about.length <= 170, 'a result shows all of it: ' + page)
}
assert.equal(titles.size, pages.length, 'every page has its own title')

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
assert.equal(
  await q.locator('.ll').evaluate((e) => {
    const { left, right } = e.getBoundingClientRect()
    return Math.round(left - (innerWidth - right))
  }),
  0,
  'the list is in the middle on a phone',
)
await q.locator('.ll button').nth(2).tap()
assert.equal((await q.evaluate(() => window.wrote)).length, 1, 'a tap copies')

const d = await open({ viewport: { width: 1440, height: 860 } })
await d.locator('#devices').scrollIntoViewIfNeeded()
await d.locator('.dev').first().waitFor() // it starts when it is near
const tooWide = () =>
  d.locator('.dev').evaluateAll((cards) =>
    cards.flatMap((card) => {
      const words = document.createRange()
      words.selectNodeContents(card)
      const over = words.getBoundingClientRect().right - card.getBoundingClientRect().right
      return over > 0 ? [card.innerText] : []
    }),
  )
assert((await d.locator('.dev').count()) > 0)
for (let i = 0; i < 60; i++) {
  assert.deepEqual(await tooWide(), [], 'words stay in their card while they change')
  await d.waitForTimeout(120)
}

const w = await open({
  viewport: { width: 1280, height: 860 },
  userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64)',
})
assert.deepEqual(
  await w.locator('.buttons').first().locator('a').allInnerTexts(),
  ['Download for Windows', 'Mac', 'Linux', 'Android'],
  'your own system comes first',
)
w.on('download', (file) => file.cancel())
await w.locator('.buttons a', { hasText: 'Mac' }).first().click()
await w.waitForTimeout(400)
assert(
  /press Done\.[^]*Open Anyway/.test(await w.locator('.how').first().innerText()),
  'a download says what to press when the computer warns',
)
for (const href of await w.locator('.buttons a').evaluateAll((all) => all.map((a) => a.href)))
  assert((await w.request.head(href)).headers()['content-length'] > 100_000, href + ' is there')

const l = await open({
  viewport: { width: 1280, height: 860 },
  userAgent: 'Mozilla/5.0 (X11; Linux x86_64; rv:140.0) Gecko/20100101 Firefox/140.0',
})
l.on('download', (file) => file.cancel())
await l.locator('.buttons a', { hasText: 'Download for Linux' }).first().click()
const rpm = await l
  .locator('.how a')
  .first()
  .evaluate((a) => a.href)
assert((await l.request.head(rpm)).headers()['content-length'] > 100_000, 'the other package')

const t = await open({ viewport: { width: 768, height: 1024 } })
assert.deepEqual(
  await t.locator('h1, h2').evaluateAll((all) =>
    all.flatMap((h) => {
      const words = document.createRange()
      words.selectNodeContents(h)
      return words.getBoundingClientRect().right > h.getBoundingClientRect().right + 1
        ? [h.innerText]
        : []
    }),
  ),
  [],
  'headings fit on a tablet',
)
const looks = (page) =>
  page.evaluate(() => [
    document.documentElement.dataset.theme,
    getComputedStyle(document.body).backgroundColor === 'rgb(255, 255, 255)' ? 'light' : 'dark',
    localStorage.theme ?? 'auto',
  ])
assert.deepEqual(await looks(t), ['light', 'light', 'auto'])
await t.emulateMedia({ colorScheme: 'dark' })
await t.waitForTimeout(100)
assert.deepEqual(await looks(t), ['dark', 'dark', 'auto'], 'dark when the system turns dark')
await t.locator('.theme').click()
await t.waitForTimeout(400)
assert.deepEqual(await looks(t), ['light', 'light', 'light'], 'the button chooses the other one')
await t.goto(new URL('/privacy', url).href)
assert.deepEqual(await looks(t), ['light', 'light', 'light'], 'on every page')
await t.locator('.theme').click()
await t.waitForTimeout(400)
assert.deepEqual(await looks(t), ['dark', 'dark', 'auto'], 'and back is following again')
assert.match(await t.locator('h1').innerText(), /We get nothing/, 'the stores link to this page')
await t.goto(new URL('/', url).href)
await t.locator('.more a').click()
await t.waitForURL('**/new')
assert.match(await t.locator('h1').innerText(), /What’s new/)
await b.close()
console.log('page ok')
