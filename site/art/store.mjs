// Makes the pictures for Google Play in ../release/store. Run with the page open and a folder with
// three screenshots of a phone, home.png, code.png and devices.png: node art/store.mjs folder [url]
import { chromium } from 'playwright-core'
import { readFileSync } from 'fs'
const [folder, url = 'http://127.0.0.1:5199/'] = process.argv.slice(2)
const out = '../release/store/'
const browser = await chromium.launch({ channel: 'chrome' })

const wide = await browser.newPage({ viewport: { width: 1024, height: 500 } })
await wide.goto(url)
await wide.addStyleTag({
  content: `
    #notch, header, section:not(.end), .end .buttons, .end__sky p { display: none }
    .end { --px: 3.42px; height: 500px; margin: 0 !important; background-position: 50% 100% }
    .end__sky { inset: 48px 0 auto }
    .end h2 { font-size: 84px; line-height: 0.96 }
    .dog::after { animation: none }
  `,
})
await wide.locator('.end h2').evaluate((h) => (h.innerHTML = 'Copy here.<br>Paste there.'))
await wide.evaluate(() => document.fonts.ready)
await wide.screenshot({ path: out + 'feature.png' })

const tall = await browser.newPage({ viewport: { width: 1080, height: 1920 } })
await tall.goto(url)
for (const [name, words] of [
  ['home', 'Copied on your Mac.<br>Ready on your phone.'],
  ['code', 'Same number?<br>You’re connected.'],
  ['devices', 'No account.<br>No server.'],
]) {
  const picture = readFileSync(`${folder}/${name}.png`).toString('base64')
  await tall.evaluate(
    async ([words, picture]) => {
      document.body.innerHTML = `
        <div style="position:fixed;inset:0;background:url(/day.png) 50% 100%/auto 100%;image-rendering:pixelated"></div>
        <h1 style="position:fixed;inset:130px 40px auto;text-align:center;font-size:96px;line-height:1">${words}</h1>
        <div style="position:fixed;left:140px;top:440px;width:800px;border-radius:92px;border:16px solid #141312;overflow:hidden">
          <img src="data:image/png;base64,${picture}" style="display:block;width:100%">
        </div>`
      await Promise.all([document.fonts.ready, document.querySelector('img').decode()])
    },
    [words, picture],
  )
  await tall.screenshot({ path: `${out}phone-${name}.png` })
}
await browser.close()
