// Makes public/share.png, the picture a chat shows next to the link: the end of the page with the
// words of the beginning. Run with the page open: node art/share.mjs [url]
import { chromium } from 'playwright-core'
const browser = await chromium.launch({ channel: 'chrome' })
const page = await browser.newPage({ viewport: { width: 1200, height: 630 } })
await page.goto(process.argv[2] ?? 'http://127.0.0.1:5199/')
await page.addStyleTag({
  content: `
    #notch, header, section:not(.end), .end .buttons, .end__sky p { display: none }
    .end { height: 630px; margin: 0 !important; background-position: 50% 100% }
    .end__sky { inset: 88px 0 auto }
    .end h2 { font-size: 104px; line-height: 0.96 }
    .dog::after { animation: none }
  `,
})
await page.locator('.end h2').evaluate((h) => (h.innerHTML = 'Copy here.<br>Paste there.'))
await page.evaluate(() => document.fonts.ready)
await page.screenshot({ path: 'public/share.png' })
await browser.close()
