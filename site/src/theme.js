// Dark or light, before anything is painted: vite.config.ts puts this in the head of every page.
// It follows the system. The button in the header chooses the other one, and choosing what the
// system has goes back to following it.
{
  const system = matchMedia('(prefers-color-scheme: dark)')
  const root = document.documentElement
  let chosen
  try {
    chosen = localStorage.theme
  } catch {} // no storage allowed: the choice lasts as long as the page
  const show = () => {
    const theme = chosen ?? (system.matches ? 'dark' : 'light')
    root.dataset.theme = theme
    document.querySelector('[name=theme-color]').content = theme === 'dark' ? '#131312' : '#ffffff'
    document.querySelector('.theme')?.setAttribute('aria-pressed', theme === 'dark')
  }
  const choose = () => {
    const dark = root.dataset.theme !== 'dark'
    chosen = dark === system.matches ? undefined : dark ? 'dark' : 'light'
    try {
      if (chosen) localStorage.theme = chosen
      else delete localStorage.theme
    } catch {}
    const still = matchMedia('(prefers-reduced-motion: reduce)').matches
    if (still || !document.startViewTransition) show()
    else document.startViewTransition(show)
  }
  show()
  system.addEventListener('change', show)
  addEventListener('storage', (e) => {
    if (e.key !== 'theme') return
    chosen = e.newValue ?? undefined
    show()
  })
  addEventListener('DOMContentLoaded', () => {
    show()
    document.querySelector('.theme').addEventListener('click', choose)
  })
}
