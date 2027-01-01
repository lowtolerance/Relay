// Run from Relay with Node 24+ and build/rbi-network[.exe].
// node tests/rbi-network.mjs [ssh telnet ws]
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createRequire } from 'node:module';
import { createServer } from 'node:net';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { crc32 } from 'node:zlib';
import { advertised, frame, probe, setup } from '../rbi/transport.mjs';
import { fixtureKey } from './fixture-key.mjs';
import { fixtures } from './rbi-fixtures.mjs';

const host = '127.0.0.1';
const require = createRequire(import.meta.url);
const taf = resolve(process.env.RELAY_TAF_ROOT || '../TAF');
const { Engine } = await import(pathToFileURL(resolve(taf, 'packages/taf-scene-draft/engine.mjs')).href);
const modes = process.argv.length > 2 ? process.argv.slice(2) : ['ssh', 'telnet', 'ws'];
assert(modes.every(m => ['ssh', 'telnet', 'ws'].includes(m)));

// Prepare all bytes and reference results before measuring any round trips.
// Canonical byte order matches Relay's opaque BGRA pixels and signed PCM16.
let total = 0;
const scenes = (await fixtures()).map(({ name, setup: config, images, packets }, index) => {
  const engine = new Engine(config, images);
  const id = index + 1;
  const init = Buffer.from(setup(config, images, id), 'ascii');
  const frames = packets.map((packet, i) => {
    const { picture, samples } = engine.frame(packet);
    const bgra = Buffer.alloc(picture.length * 4);
    picture.forEach((rgb, j) => bgra.writeUInt32LE((rgb | 0xff000000) >>> 0, j * 4));
    const pcm = Buffer.alloc((samples?.length ?? 0) * 2);
    samples?.forEach((x, j) => pcm.writeInt16LE(x, j * 2));
    const rate = samples?.length ? config.sound.rate : 0;
    const channels = samples?.length ? (config.sound.stereo ? 2 : 1) : 0;
    const expected = ['SEEN', ++total, ...config.size, crc32(bgra), pcm.length / 2, rate, channels, crc32(pcm)];
    return { wire: Buffer.from(frame(packet, id, i + 1), 'ascii'), expected: expected.join(';') + '!' };
  });
  return { name, init, frames, ack: '\x1b_RBI1;A;' + id + ';0\x1b\\' };
});

async function listen(mode, connect) {
  let server, pin = '-';
  if (mode === 'ssh') {
    const ssh = require('ssh2');
    const { key, fp } = fixtureKey(ssh.utils);
    pin = fp;
    server = new ssh.Server({ hostKeys: [key] }, client => {
      client.setNoDelay(true);
      client.on('error', () => client.end());
      client.on('authentication', request => {
        if (request.method === 'none' && request.username === 'fixture') request.accept();
        else request.reject();
      });
      client.on('ready', () => client.on('session', accept => {
        const session = accept();
        session.on('pty', ok => ok());
        session.on('env', ok => ok?.());
        session.on('shell', ok => connect(ok()));
      }));
    }).listen(0, host);
  } else if (mode === 'ws') {
    const { WebSocketServer } = require('ws');
    server = new WebSocketServer({ host, port: 0, path: '/rbi', maxPayload: 4096 });
    server.on('connection', connect);
  } else {
    server = createServer(socket => connect(socket.setNoDelay(true))).listen(0, host);
  }
  await once(server, 'listening');
  return { server, pin };
}

const ms = n => Number(n.toFixed(3));
async function run(mode) {
  let child, failure, complete = false, phase = 'probe';
  const { server, pin } = await listen(mode, socket => {
    let incoming = '', scene = 0, seq = 0, sent, setupMs;
    const times = [];
    const web = mode === 'ws';
    const send = bytes => {
      sent = performance.now();
      if (web && bytes.length > 13) {
        // Interleave a control frame with a split binary message.
        socket.send(bytes.subarray(0, 13), { fin: false });
        socket.ping('rbi');
        socket.send(bytes.subarray(13), { fin: true });
      } else if (web) socket.send(bytes);
      else socket.write(bytes);
    };
    function receive(bytes) {
      const elapsed = performance.now() - sent;
      incoming += bytes.toString('latin1');
      assert(incoming.length <= 4096, 'unexpected client response size');
      const current = scenes[scene];
      if (phase === 'probe') {
        // Telnet option replies can precede the terminal identification.
        const start = incoming.indexOf('\x1bP');
        if (start < 0 || !incoming.includes('\x1b\\', start)) return;
        assert(advertised(incoming.slice(start)), 'client did not advertise RBI');
        incoming = '';
        phase = 'setup';
        return send(current.init);
      }
      if (phase === 'setup') {
        assert(current.ack.startsWith(incoming), 'unexpected setup response for ' + current.name);
        if (incoming !== current.ack) return;
        setupMs = ms(elapsed);
        phase = 'frame';
      } else {
        if (!incoming.includes('!') && !incoming.includes('\x1b\\')) return;
        assert.equal(incoming, current.frames[seq].expected, mode + ' ' + current.name + ' frame ' + (seq + 1));
        times.push(elapsed);
        ++seq;
      }
      incoming = '';
      if (seq < current.frames.length) return send(current.frames[seq].wire);
      times.sort((a, b) => a - b);
      // Measured through the test receipt, including CRC, not presentation.
      console.log(JSON.stringify({
        mode, scene: current.name, frames: seq, setupBytes: current.init.length, setupMs,
        frameBytes: current.frames.reduce((n, x) => n + x.wire.length, 0),
        medianRoundTripMs: ms((times[(seq - 1) >> 1] + times[seq >> 1]) / 2),
        maxRoundTripMs: ms(times.at(-1)),
      }));
      if (++scene === scenes.length) {
        complete = true;
        return send(Buffer.of(4));
      }
      times.length = seq = 0;
      phase = 'setup';
      send(scenes[scene].init);
    }
    function fail(error) {
      if (!complete && !failure) {
        failure = error;
        child.kill();
      }
    }
    socket.on('error', fail);
    socket.on(web ? 'message' : 'data', bytes => {
      try { receive(bytes); } catch (error) { fail(error); }
    });
    if (mode === 'telnet') socket.write(Buffer.of(255, 251, 1)); // IAC WILL ECHO
    send(Buffer.from(probe, 'ascii'));
  });
  try {
    const binary = resolve('build/rbi-network' + (process.platform === 'win32' ? '.exe' : ''));
    child = spawn(binary, [mode, String(server.address().port), pin, String(total)],
                  { stdio: 'inherit', timeout: 60000 });
    const [status, signal] = await once(child, 'close');
    if (failure) throw failure;
    assert.equal(status, 0, mode + ' failed during ' + phase + ' (' + (signal || status) + ')');
    assert(complete, mode + ' closed before all receipts arrived');
    console.log('PASS', mode, total, 'frames checked against TAF pixel and PCM checksums');
  } finally {
    server.close();
  }
}

for (const mode of modes) await run(mode);
