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

export default defineConfig({
  plugins: [react(), theme],
  build: { rollupOptions: { input: ['index.html', 'new.html', 'privacy.html'] } },
})
