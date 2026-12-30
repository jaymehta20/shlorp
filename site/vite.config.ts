import react from '@vitejs/plugin-react'
import { readFileSync } from 'fs'
import { defineConfig } from 'vite'

process.env.VITE_VERSION = readFileSync('../VERSION', 'utf8').split(' ')[0] // for index.html

export default defineConfig({
  plugins: [react()],
  build: { rollupOptions: { input: ['index.html', 'privacy.html'] } },
})
