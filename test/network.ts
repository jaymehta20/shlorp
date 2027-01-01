// A bad network and a rude stranger, for the tests of all three apps.
import { createECDH, randomBytes } from 'crypto'
import { connect, createServer, type AddressInfo, type Socket } from 'net'
import { sleep } from './kit'

const piece = 16 << 10

/** Goes between two apps: give one of them `port` instead of the real one. 0: any that is free. */
export async function network(realPort: string, own = 0) {
  const lines: { cut: boolean; ends: Socket[] }[] = []
  let bytesPerSecond = Infinity

  const server = createServer((from) => {
    const line = { cut: false, ends: [from, connect(Number(realPort), '127.0.0.1')] }
    lines.push(line)
    line.ends.forEach((end, i) => {
      const other = line.ends[1 - i]
      end.on('data', async (part) => {
        if (line.cut) return
        end.pause()
        for (let at = 0; at < part.length && !line.cut; at += piece) {
          if (bytesPerSecond < Infinity) await sleep((piece / bytesPerSecond) * 1000)
          other.write(part.subarray(at, at + piece))
        }
        end.resume()
      })
      end.on('close', () => line.cut || other.destroy())
      end.on('error', () => {})
    })
  })
  /** Both sides notice this at once. */
  const drop = () => lines.forEach(({ ends }) => ends.forEach((end) => end.destroy()))
  await new Promise<void>((done) => server.listen(own, '0.0.0.0', done))
  return {
    port: String((server.address() as AddressInfo).port),
    connections: () => lines.length,
    slow: (rate: number) => (bytesPerSecond = rate),
    /** What is connected now goes dead, and neither side is told. A new connection works. */
    cut: () => lines.forEach((line) => (line.cut = true)),
    drop,
    stop() {
      server.close()
      drop()
    },
  }
}

/** One message with its length in front, or nothing when the other side hangs up. */
function answer(socket: Socket) {
  return new Promise<Buffer | undefined>((done) => {
    let all = Buffer.alloc(0)
    socket.on('close', () => done(undefined))
    socket.on('data', (part) => {
      all = Buffer.concat([all, part])
      if (all.length < 4 || all.length < 4 + all.readUInt32BE()) return
      socket.removeAllListeners('data')
      done(all.subarray(4, 4 + all.readUInt32BE()))
    })
  })
}
function say(socket: Socket, ...body: Uint8Array[]) {
  const all = Buffer.concat(body)
  const length = Buffer.alloc(4)
  length.writeUInt32BE(all.length)
  socket.write(Buffer.concat([length, all]))
}

/** Asks to pair, looks at the number and hangs up, until the app has had enough. */
export async function guesses(port: string) {
  for (let i = 0; i < 9; i++) {
    const socket = connect(Number(port), '127.0.0.1')
    socket.on('error', () => {})
    say(socket, Buffer.of(0x11), randomBytes(16))
    const commit = await answer(socket)
    if (commit?.length !== 32) return i
    say(socket, createECDH('prime256v1').generateKeys(), randomBytes(16))
    await answer(socket)
    socket.destroy()
    await sleep(200)
  }
  return Infinity
}

/** Asks to pair and waits. What it returns goes on, and says whether the app still wants it. */
export async function slowStranger(port: string) {
  const socket = connect(Number(port), '127.0.0.1')
  socket.on('error', () => {})
  say(socket, Buffer.of(0x11), randomBytes(16))
  const commit = await answer(socket)
  if (commit?.length !== 32) throw 'it did not even start'
  return async () => {
    if (socket.destroyed) return false
    say(socket, createECDH('prime256v1').generateKeys(), randomBytes(16))
    return (await answer(socket)) !== undefined
  }
}

/** Holds many connections open and says nothing. */
export function idlers(port: string) {
  const all = Array.from({ length: 40 }, () => connect(Number(port), '127.0.0.1'))
  for (const socket of all) socket.on('error', () => {})
  return () => all.forEach((socket) => socket.destroy())
}
