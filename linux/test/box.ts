// Runs the Linux app in the machine that box.sh makes.
import { newFolder, service, start } from '../../test/kit'
import { dirname } from 'path'
import { homedir } from 'os'

/** How this Mac is called from inside that machine. */
export const thisMac = '192.168.5.2'

const docker = {
  DOCKER_CONFIG: newFolder(),
  DOCKER_HOST: `unix://${homedir()}/.colima/default/docker.sock`,
}

/** Runs shell words in the machine and gives what they print. */
export function shell(words: string) {
  const env = { ...process.env, ...docker }
  const { stdout } = Bun.spawnSync(['docker', 'exec', 'linux', 'sh', '-c', words], { env })
  return stdout.toString().trim()
}

/** Puts a file in the machine, in the same place as here. */
export function bring(file: string) {
  shell(`mkdir -p '${dirname(file)}'`)
  Bun.spawnSync(['docker', 'cp', file, 'linux:' + file], { env: { ...process.env, ...docker } })
}

/** And gets one out of it. */
export function fetchFile(from: string, to: string) {
  Bun.spawnSync(['docker', 'cp', 'linux:' + from, to], { env: { ...process.env, ...docker } })
}

export const folderOf = (name: string) => `/tmp/${service}-${name}`

export type Desktop = 'x11' | 'plain x11' | 'wayland'
/** One screen for every computer, because each of them has a clipboard. */
const screens: string[] = []
const first = 100 + (process.pid % 900) * 10
const numberOf = (name: string) => first + screens.indexOf(name)

/** What the programs on the screen of `name` need to know. */
export function screenOf(name: string, desktop: Desktop): Record<string, string> {
  if (desktop !== 'wayland') return { DISPLAY: ':' + numberOf(name) }
  const XDG_RUNTIME_DIR = `/tmp/screen-${numberOf(name)}`
  return { XDG_RUNTIME_DIR, WAYLAND_DISPLAY: 'wayland-1', SWAYSOCK: XDG_RUNTIME_DIR + '/sway' }
}
/** Starts a screen when there is none yet, and waits until programs can use it. */
function screen(name: string, desktop: Desktop) {
  const number = numberOf(name)
  if (desktop === 'wayland') {
    const folder = `/tmp/screen-${number}`
    return `
      mkdir -p -m 700 ${folder}
      [ -S ${folder}/wayland-1 ] || env -u WAYLAND_DISPLAY WLR_BACKENDS=headless \
        WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman sway -c /w/linux/test/sway.conf >/dev/null 2>&1 &
      until [ -S ${folder}/wayland-1 ]; do sleep 0.05; done`
  }
  const ready = '/tmp/.X11-unix/X' + number
  const glass = 'hsetroot -solid "#90b8d8"; picom --backend xrender >/dev/null 2>&1 & sleep 0.5'
  return `
    if ! [ -S ${ready} ]; then
      Xvfb :${number} -screen 0 1440x900x24 -noreset >/dev/null 2>&1 &
      until [ -S ${ready} ]; do sleep 0.05; done
      ${desktop === 'x11' ? glass : ''}
    fi`
}

/** `name` is one computer, with a folder of its own. A new start ends the one before it.
 * `on` is the Bonjour name to look for others on. */
export function linuxApp(
  name: string,
  on = 'none',
  desktop: Desktop = 'plain x11',
  more = {},
  program = '/build/shlorp',
) {
  if (!screens.includes(name)) screens.push(name)
  const folder = folderOf(name)
  const command = `
    pkill -9 -f '^${program} ${folder}$'
    ${screen(name, desktop)}
    exec ${program} ${folder}`
  const settings = {
    ...screenOf(name, desktop),
    SHLORP_TEST: folder,
    SHLORP_NAME: name,
    SHLORP_SERVICE: on,
    LSAN_OPTIONS: 'suppressions=/w/linux/test/leaks.txt:print_suppressions=0',
    ...more,
  }
  const variables = Object.entries(settings).flatMap(([key, value]) => ['-e', `${key}=${value}`])
  return start(name, ['docker', 'exec', '-i', ...variables, 'linux', 'sh', '-c', command], {
    env: docker,
  })
}
/** Runs shell words like somebody who sits in front of the screen of `name`. */
export function at(name: string, desktop: Desktop, words: string) {
  const all = Object.entries(screenOf(name, desktop)).map(
    ([key, value]) => `export ${key}=${value}`,
  )
  return shell([...all, words].join('; '))
}
export const removeScreens = () =>
  shell(`pkill -f 'Xvfb :${first / 10}[0-9] '
    for s in /tmp/screen-${first / 10}[0-9]; do SWAYSOCK=$s/sway swaymsg exit; rm -rf $s; done`)
