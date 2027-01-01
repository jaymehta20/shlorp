// The connection code of the Windows app, built on this Mac without the app around it: peer.cpp.
import { $ } from 'bun'
import { newFolder } from '../../test/kit'

/** Needs `brew install openssl@3`. Gives the path of the program. */
export async function buildPeer() {
  const here = import.meta.dir
  const ssl = '/opt/homebrew/opt/openssl@3'
  const core = ['core', 'smart', 'big', 'carry'].map((name) => `${here}/../../pc/${name}.cpp`)
  const linux = ['crypto', 'disk'].map((name) => `${here}/../../linux/${name}.cpp`)
  const peer = newFolder() + '/peer'
  await $`clang++ -std=c++20 -g -fsanitize=address,undefined -Wall -Wextra ${here}/peer.cpp -I${here}/../../pc ${core} ${linux} -I${ssl}/include -L${ssl}/lib -lcrypto -o ${peer}`
  return peer
}
