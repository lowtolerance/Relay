// Run node tests/rbi-window.mjs [build/rbi-window.exe] from the Relay root.
// The only peer is a hidden test client in a new temporary directory.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { mkdtemp, rm } from 'node:fs/promises';
import { createServer } from 'node:net';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { crc32 } from 'node:zlib';
import { advertised, end, frame, probe, reply, setup } from '../rbi/transport.mjs';
import { fixtures } from './rbi-fixtures.mjs';

const taf = resolve(process.env.RELAY_TAF_ROOT || '../TAF');
const { Engine } = await import(pathToFileURL(join(taf, 'packages/taf-scene-draft/engine.mjs')));
const scene = (await fixtures()).find(x => x.name === 'taf-tiles');
assert.equal(scene.packets.length, 16);
scene.setup.sound.gain = 0;
scene.setup.sound.buses = [[0, 0, 0]];
const reference = new Engine(scene.setup, scene.images);
const init = setup(scene.setup, scene.images, 1);
const frames = scene.packets.map((packet, i) => {
  const { picture, samples } = reference.frame(packet);
  assert.equal(samples.length, 1600);
  assert(samples.every(x => x === 0), 'window tests must be silent');
  const bgra = Buffer.alloc(picture.length * 4);
  picture.forEach((p, j) => bgra.writeUInt32LE((p | 0xff000000) >>> 0, 4 * j));
  const state = { kind: i ? 'delta' : 'snapshot', bytes: Buffer.of(i + 1) };
  return { wire: frame(packet, 1, i + 1, state), receipt: 'SEEN;' + (i + 1) + ';' + crc32(bgra) + '!' };
});

const dir = await mkdtemp(join(tmpdir(), 'relay-rbi-'));
const exe = resolve(process.argv[2] || 'build/rbi-window.exe');
let child, peer, error, done = false;
function fail(e) {
  if (done || error) return;
  error = e;
  child?.kill();
}
const server = createServer(socket => {
  if (peer) return socket.destroy();
  peer = socket;
  let buffer = '', step = -2;
  socket.on('error', fail).setNoDelay(true);
  socket.on('data', data => {
    try {
      buffer += data.toString('latin1');
      assert(buffer.length <= 512);
      if (step < 0) {
        if (!buffer.endsWith('\x1b\\')) return;
        if (step === -2) assert(advertised(buffer.slice(buffer.indexOf('\x1bP'))), 'RBI1 not advertised');
        else assert.deepEqual(reply(buffer), { type: 'ready', session: 1, sequence: 0 });
      } else {
        const expected = frames[step]?.receipt ?? 'END!';
        assert(expected.startsWith(buffer), 'unexpected frame receipt at ' + (step + 1) + ': ' + JSON.stringify(buffer));
        if (buffer !== expected) return;
        if (step === frames.length) {
          done = true;
          return socket.end();
        }
      }
      ++step;
      buffer = '';
      socket.write(step < 0 ? init : frames[step]?.wire ?? end(1) + '\x1b[HRBI-END');
    } catch (e) { fail(e); }
  });
  socket.write(Buffer.of(255, 251, 1)); // Telnet WILL ECHO.
  socket.write(probe);
});
try {
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  child = spawn(exe, [String(server.address().port)], { cwd: dir, stdio: 'inherit', windowsHide: true, timeout: 45000 });
  const [status, signal] = await once(child, 'close');
  if (error) throw error;
  assert.equal(status, 0, signal || 'Win32 test failed');
  assert(done, 'client closed before all frames matched the TAF reference');
  console.log('PASS all 16 Win32 frame checksums match the TAF reference');
} finally {
  peer?.destroy();
  server.close();
  await rm(dir, { recursive: true, force: true });
}
