import react from '@vitejs/plugin-react'
import { readFileSync } from 'fs'
import { defineConfig } from 'vite'

process.env.VITE_VERSION = readFileSync('../VERSION', 'utf8').split(' ')[0] // for index.html

const theme = {
  name: 'theme',
  transformIndexHtml: () => [
    { tag: 'script', children: readFileSync('src/theme.js', 'utf8'), injectTo: 'head' as const },
  ],
}

const pages = [
  ...['index', 'new', 'privacy'],
  ...['android-mac', 'android-windows', 'android-linux', 'mac-windows', 'clipboard-sync-apps'],
]

export default defineConfig({
  plugins: [react(), theme],
  build: { rollupOptions: { input: pages.map((name) => name + '.html') } },
})
