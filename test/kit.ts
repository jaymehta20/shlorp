// What the tests share: start a real app in test mode, tell it things, and look at what it says.
// In test mode an app has its own folder and its own clipboard, never yours.
import { createHash, generateKeyPairSync, randomBytes, sign } from 'crypto'
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'fs'
import { tmpdir } from 'os'

export const root = import.meta.dir + '/..'
export const macApp = root + '/mac/build/debug/Shlorp.app'
export const sleep = (ms: number) => new Promise((done) => setTimeout(done, ms))

/** A Bonjour name of our own, so that the tests never meet the Shlorp you use. */
export const service = `_shlorpt${process.pid % 1000}._tcp`

let failed = 0
export function ok(what: string, yes: boolean, saw: unknown = '') {
  if (!yes) failed++
  if (yes) console.log('ok  ', what)
  else console.log('FAIL', what, saw)
}

const folders: string[] = []
/** An empty folder that is gone after the test. */
export function newFolder() {
  const folder = mkdtempSync(tmpdir() + '/shlorp-')
  folders.push(folder)
  return folder
}

/** Runs the test, always cleans up, and ends with the right exit code. */
export async function test(body: () => Promise<void>, cleanUp: () => unknown = () => {}) {
  try {
    await body()
  } catch (e) {
    ok('stopped', false, e)
  } finally {
    await cleanUp()
    for (const folder of folders) rmSync(folder, { recursive: true, force: true })
  }
  console.log(failed ? `${failed} failed` : 'all passed')
  process.exit(failed ? 1 : 0)
}

/** Asks until the answer is the one we want. Gives the last answer, also when time is up. */
export async function poll(ask: () => Promise<string>, want: RegExp, ms: number) {
  const end = Date.now() + ms
  while (true) {
    const answer = await ask()
    if (want.test(answer) || Date.now() > end) return answer
    await sleep(40)
  }
}

type Options = { env?: Record<string, string>; stderr?: 'inherit' | 'ignore' }

/** A program that reads a line and answers with one that starts with the same word. */
export function start(name: string, command: string[], { env, stderr = 'inherit' }: Options = {}) {
  let process_: Bun.Subprocess<'pipe', 'pipe', any>
  const lines: string[] = []

  async function read(output: ReadableStream<Uint8Array>) {
    const decoder = new TextDecoder()
    let rest = ''
    for await (const piece of output) {
      const parts = (rest + decoder.decode(piece, { stream: true })).split('\n')
      rest = parts.pop()!
      lines.push(...parts)
    }
  }

  const app = {
    name,
    lines,
    get pid() {
      return process_.pid
    },
    start() {
      process_ = Bun.spawn(command, {
        stdin: 'pipe',
        stdout: 'pipe',
        stderr,
        env: { ...process.env, ...env },
      })
      read(process_.stdout)
    },
    /** Says it without waiting for an answer. */
    tell(words: string) {
      process_.stdin.write(words + '\n')
      process_.stdin.flush()
    },
    async say(words = 'state', answer = new RegExp(`^${words.split(' ')[0]} \\|`), ms = 15000) {
      const from = lines.length
      app.tell(words)
      for (const end = Date.now() + ms; Date.now() < end; await sleep(5)) {
        const line = lines.slice(from).find((line) => answer.test(line))
        if (line) return line
      }
      return `${name} did not answer to "${words}"`
    },
    wait: (want: RegExp, ms = 8000) => poll(() => app.say(), want, ms),
    /** Like wait, and the test cannot go on without it. */
    async until(want: RegExp, what: string, ms?: number) {
      const state = await app.wait(want, ms)
      ok(what, want.test(state), state)
      if (!want.test(state)) throw 'the rest needs this'
      return state
    },
    /** What the app says about itself, such as its port and id. */
    async about() {
      const state = await app.until(/port [1-9]/, name + ' is running', 25000)
      return { id: state.match(/id (\w+)/)![1], port: state.match(/port (\d+)/)![1] }
    },
    /** A picture of the real screen; `least` is how much of it has to be ours, in percent. */
    async shot(file: string, least = 8) {
      await app.say(`shot ${file}`)
      const solid = lines.findLast((line) => line.startsWith('solid ')) ?? 'solid 0'
      const percent = Number(solid.slice('solid '.length))
      ok('is really on the screen: ' + file.split('/').at(-1), percent > least, percent + '%')
    },
    /** Quits like a person would. */
    async quit() {
      process_.stdin.end()
      await process_.exited
    },
    kill(signal?: number) {
      process_.kill(signal)
      return process_.exited
    },
    exited: () => process_.exited,
  }
  app.start()
  return app
}
export type App = ReturnType<typeof start>

/** The real Mac app, from mac/build.sh debug. */
export function mac(name: string, env: Record<string, string> = {}, app = macApp) {
  return start(name, [app + '/Contents/MacOS/Shlorp'], {
    stderr: 'ignore',
    env: { SHLORP_TEST: newFolder(), SHLORP_NAME: name, SHLORP_SERVICE: service, ...env },
  })
}

/** Where the pictures of a test go. Not in git. */
export function shotsIn(testFolder: string) {
  const folder = testFolder + '/shots'
  mkdirSync(folder, { recursive: true })
  return folder
}

/** Runs something to the end and gives what it said. */
export function run(...command: string[]) {
  const { exitCode, stdout, stderr } = Bun.spawnSync(command)
  if (exitCode) throw `${command.join(' ')}: ${stderr}`
  return stdout.toString().trim()
}

/** A key of our own, and lists of updates signed with it. release/release.py makes the real ones. */
export function updates(
  platform: 'mac' | 'windows' | 'android' | `linux-${string}`,
  extension: string,
) {
  const { publicKey, privateKey } = generateKeyPairSync('ec', { namedCurve: 'P-256' })
  const key = publicKey.export({ type: 'spki', format: 'der' }).subarray(-65).toString('hex')
  const list = (file: Buffer, build = 99, version = '9.9') => {
    const url = 'https://example.com/Shlorp.' + extension
    const text = `${platform} ${build} ${version} ${file.length} ${sha256(file)} ${url}\n`
    const signature = sign('sha256', Buffer.from(text), {
      key: privateKey,
      dsaEncoding: 'ieee-p1363',
    })
    return signature.toString('hex') + '\n' + text
  }
  return { key, list }
}
/** An empty page of 3 MB with a name that people really use, and its hash. */
export function someFile() {
  const path = newFolder() + '/Tax return 2026.pdf'
  let text = '%PDF-1.4\n'
  const places = [
    '<</Type/Catalog/Pages 2 0 R>>',
    '<</Type/Pages/Kids[3 0 R]/Count 1>>',
    '<</Type/Page/Parent 2 0 R/MediaBox[0 0 300 400]>>',
    `<</Length ${6 << 19}>>\nstream\n${randomBytes(3 << 19).toString('hex')}\nendstream`,
  ].map((object, i) => {
    const place = String(text.length).padStart(10, '0')
    text += `${i + 1} 0 obj\n${object}\nendobj\n`
    return place + ' 00000 n \n'
  })
  const list = `xref\n0 5\n0000000000 65535 f \n${places.join('')}`
  const end = `trailer\n<</Size 5/Root 1 0 R>>\nstartxref\n${text.length}\n%%EOF\n`
  const bytes = Buffer.from(text + list + end)
  writeFileSync(path, bytes)
  return { path, sum: sha256(bytes) }
}
export const sha256 = (file: Buffer) => createHash('sha256').update(file).digest('hex')

/** The same file with one bit changed. */
export function damaged(file: Buffer) {
  const copy = Buffer.from(file)
  copy[copy.length >> 1] ^= 1
  return copy
}

/** Serves an update the way the website does. */
export function serveUpdate(list: string, file: Buffer) {
  const served = { list, file }
  const server = Bun.serve({
    port: 0,
    hostname: '0.0.0.0',
    fetch: ({ url }) => new Response(url.endsWith('.txt') ? served.list : served.file),
  })
  return { served, port: server.port, stop: () => server.stop(true) }
}
