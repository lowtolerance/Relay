// Run node tests/rbi-view.mjs [build/rbi-view.exe] from the Relay root.
// A loopback host that changes its picture and sends text only when asked.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { mkdtemp, rm } from 'node:fs/promises';
import { createServer } from 'node:net';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { frame, probe, setup } from '../rbi/transport.mjs';

const taf = resolve(process.env.RELAY_TAF_ROOT || '../TAF');
const { Encoder, quantize } = await import(pathToFileURL(join(taf, 'packages/taf-scene-draft/encoder.mjs')));
const size = [1600, 960], encoder = new Encoder();
const draw = color => encoder.frame({ list: quantize([['rect', 0, 0, ...size, color]], 1, ...size) });
const words = ['Before', 'After ', 'Later '];
const put = word => '\x1b[1;1H' + word;
const dir = await mkdtemp(join(tmpdir(), 'relay-view-'));
const command = process.argv.slice(2);
if (!command.length) command.push(resolve('build/rbi-view.exe'));
let asked = 0, current = 1, sequence = 1, buffer = '', error, done = false, peer, child;
const server = createServer(socket => {
  peer = socket;
  socket.on('error', e => { if (!done) error ??= e; });
  socket.on('data', data => {
    buffer += data.toString('latin1');
    const take = text => buffer.includes(text) && (buffer = buffer.replace(text, ''), true);
    if (/ VIEW1\x1b/.test(buffer)) {
      buffer = '';
      socket.write(put(words[0]) + setup({ size }, [], 7) + '\x1b_RBI1;V;7\x1b\\');
    }
    if (take('\x1b_RBI1;A;7;0\x1b\\')) socket.write(frame(draw(0x203040), 7, sequence));
    if (take('\x1b_RBI1;T;7\x1b\\')) {
      asked++;
      // A slow line must not copy old text or hide the picture early.
      // An animated host draws again in the same write, before the window can look.
      setTimeout(() => socket.write(put(words[current]) + '\x1b_RBI1;T;7\x1b\\' + frame(draw(0x203041 + asked), 7, ++sequence)), 150);
    }
    if (take('NEXT!')) { current = 2; socket.write(frame(draw(0x405060), 7, ++sequence)); }
    if (take('END!')) { done = true; socket.end(); }
  });
  socket.write(Buffer.of(255, 251, 1));
  socket.write(probe);
});
try {
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  child = spawn(command[0], [...command.slice(1), String(server.address().port)], { cwd: dir, stdio: 'inherit', windowsHide: true, timeout: 45000 });
  const [status, signal] = await once(child, 'close');
  if (error) throw error;
  assert.equal(status, 0, signal || 'Win32 test failed');
  assert(done);
  assert.equal(asked, 2, 'text is sent only on request');
  console.log('PASS text was sent twice, once per request');
} finally {
  peer?.destroy();
  server.close();
  await rm(dir, { recursive: true, force: true });
}
