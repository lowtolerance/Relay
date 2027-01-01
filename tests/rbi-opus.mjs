// A 20 ms mono Opus silence packet for both independent decoder histories.
// Expect a solid 8x8 RGB 0x123456 picture and 960 stereo frames of silence.
import { mkdirSync, writeFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { setup, frame } from '../rbi/transport.mjs';

const root = resolve(process.env.RELAY_TAF_ROOT || '../TAF');
const { Encoder, quantize } = await import(pathToFileURL(resolve(root, 'packages/taf-scene-draft/encoder.mjs')));
const config = {
  size: [8, 8], colors: [0x123456],
  player: { rate: 48000, samples: 1 },
  stream: { sides: 1, rate: 48000, wait: 0, gain: 1 },
};
const data = Uint8Array.of(0xf8, 0xff, 0xfe);
const packet = new Encoder().frame({
  groups: [[
    { k: 'clip', at: 0, from: 0, size: 960, skip: 0, data },
    { k: 'stream', data },
  ]],
  list: quantize([['fill', 0, 8, 0]], 1, ...config.size),
  notes: {
    total: 960,
    events: [[0, 0, 1], [0, 1, 4096], [0, 2, 256], [0, 4, 128], [0, 5, 128]],
  },
});
mkdirSync('build', { recursive: true });
writeFileSync('build/rbi-opus.txt', [setup(config, [], 42), frame(packet, 42, 1), ''].join('\n'));
