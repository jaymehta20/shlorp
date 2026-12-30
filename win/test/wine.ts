// Runs the Windows app in the Wine machine that wine.sh makes.
import { newFolder, start } from '../../test/kit'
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
  const { stdout } = Bun.spawnSync(['docker', 'exec', 'wine', 'sh', '-c', words], { env })
  return stdout.toString().trim()
}

type Where = { prefix: string; display?: number; env?: Record<string, string> }

/** One Wine folder (`prefix`) is one PC: its own disk, its own registry, its own clipboard. */
export function windowsApp(name: string, exe: string, { prefix, display = 9, env }: Where) {
  const settings = {
    WINEPREFIX: prefix,
    WINEDEBUG: '-all',
    DISPLAY: ':' + display,
    SHLORP_NAME: name,
    ...env,
  }
  const variables = Object.entries(settings).flatMap(([key, value]) => ['-e', `${key}=${value}`])
  return start(name, ['docker', 'exec', '-i', ...variables, 'wine', 'wine', exe], {
    env: docker,
    stderr: 'ignore',
  })
}
