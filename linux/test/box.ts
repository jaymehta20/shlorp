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

export const folderOf = (name: string) => `/tmp/${service}-${name}`

/** `name` is one computer, with a folder of its own. A new start ends the one before it.
 * `on` is the Bonjour name to look for others on. */
export function linuxApp(name: string, on = 'none') {
  const folder = folderOf(name)
  const command = `pkill -9 -f '^/build/shlorp ${folder}$'; exec /build/shlorp ${folder}`
  const settings = { SHLORP_TEST: folder, SHLORP_NAME: name, SHLORP_SERVICE: on }
  const variables = Object.entries(settings).flatMap(([key, value]) => ['-e', `${key}=${value}`])
  return start(name, ['docker', 'exec', '-i', ...variables, 'linux', 'sh', '-c', command], {
    env: docker,
  })
}
