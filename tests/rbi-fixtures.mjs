// Synthetic instruction streams only. The TAF-Retro translator runs here on
// the producer side. Relay receives setup data and packets, never server code.
import assert from 'node:assert/strict';
import { resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = fileURLToPath(new URL('.', import.meta.url));
const sequence = (length, fn) => Array.from({ length }, (_, i) => fn(i));
const tile = fn => Uint8Array.from(sequence(64, i => fn(i % 8, i >> 3)));

function tiles({ Encoder, quantize }) {
  const size = [96, 64];
  const setup = {
    size, page: [16, 8], pages: 1, block: 1, depth: 2, banks: 4, sprites: 1, palette: 8,
    colors: [0x071830, 0x165075, 0x33bcb8, 0xffffff, 0xff9f3e, 0xff4e77],
    sound: {
      rate: 48000, clock: 48000, stereo: true, waves: [[1, 1, 0, 0]],
      voices: [{ bus: 0 }], buses: [[0, 1500, 3000]], filters: [0.005, 0],
    },
  };
  const encoder = new Encoder(setup);
  const ripple = t => tile((x, y) => (y === ((x + t) & 7) ? 2 : 1));
  const first = [
    { k: 'tiles', at: 0, data: [
      tile((x, y) => +(x === 0 || y === 0)), ripple(0),
      tile((x, y) => Math.abs(2 * x - 7) + Math.abs(2 * y - 7) <= 8 ? 1 + (x < 4) : 0),
    ] },
    { k: 'bank', at: 0, slot: 0, n: 3 },
    { k: 'palette', at: 0, data: [0, 1, 2, 3, 0, 4, 5, 3] },
    { k: 'cells', page: 0, x: 0, y: 0, w: 16, h: 8, data: sequence(128, i => +(i % 5 === 0)) },
    { k: 'sprites', data: [[0, [5, 20 - 9999, 2, 0]]] },
  ];
  const packets = sequence(16, t => {
    // Change one tile by XOR against the preceding frame. The two bands
    // scroll independently while the sprite crosses the boundary.
    const edits = t ? [
      { k: 'redraw', n: [1], at: [1], off: 0, data: [ripple(t)], was: [ripple(t - 1)] },
      { k: 'sprites', data: [[0, [5, 1, 0, 0]]] },
    ] : first;
    const list = quantize([
      ['tiles', 0, 0, 0, 32, t, 0, 0, 0],
      ['tiles', 0, 0, 32, 64, 3 * t, 32, 0, 0],
      ['sprites', 0, 4, 0, 64, 1, 1, 0],
    ], 1, ...size);
    // One test pulse, panned across the two channels and then gated off.
    const events = t === 0 ? [[0, 0, 0, 30], [0, 0, 1, 2]]
      : t === 8 ? [[200, 0, 1, 2048]] : t === 15 ? [[400, 0, 1, 0]] : [];
    return encoder.frame({ groups: [edits], list, sound: { total: 800, events } });
  });
  return { name: 'taf-tiles', setup, images: [], packets };
}

function shapes({ Encoder, quantize, ShapeCoder, KIND, LOOK, Out }) {
  const size = [64, 64];
  const colors = sequence(32768, c => ((c & 31) << 19) | ((c & 992) << 6) | ((c >> 10) << 3));
  const setup = { size, surfaces: [size], colors };
  const encoder = new Encoder(), coder = new ShapeCoder();
  function flat(kind, xy, rest) {
    const l = Array(LOOK).fill(0);
    l[0] = kind;
    return { l, xy, rest };
  }
  const packets = sequence(16, t => {
    // Paint a new row and shift the previous rows down using an overlapping
    // copy. Repetitions across packets exercise the DEFLATE dictionary.
    const paint = {
      k: 'paint', at: 0, copies: t ? [[0, 0, 49, 64, 15, 0, 48]] : [],
      boxes: [[0, 0, 64, 48, 0x1441]], spans: [[48 * 64, 64]],
      colors: Uint16Array.from(sequence(64, x => 0x2800 | (((x + t) % 64) * 13))),
    };
    const x = 6 + t * 3, encoded = new Out();
    coder.write(encoded, [
      flat(KIND.tri, [x, 17, x + 10, 36, x - 5, 36], [248, 104, 32]),
      flat(KIND.line, [x, 17, x + 10, 36], [248, 232, 144]),
    ]);
    const list = quantize([
      ['sheet', 0, -1, 0, 64, 0, 0, 256, 0, 0, 256, 0, -1, 0, 0, 0],
      ['disc', 55 - t * 2, 9, 4, 0xffc577],
    ], 1, ...size);
    return encoder.frame({ groups: [[paint, { k: 'shapes', at: 0, bytes: encoded.b }]], list });
  });
  return { name: 'taf-shapes', setup, images: [], packets };
}

function retro({ GameBoyTranslator, Engine, Encoder, quantize }) {
  const gb = new GameBoyTranslator({ Engine, Encoder, quantize, link: 0 });
  const [width, height] = gb.setup.size;
  const palette = [0x0863, 0x236c, 0x5717, 0xffb5];
  const rgb565 = Buffer.alloc(8);
  palette.forEach((color, i) => rgb565.writeUInt16LE(color, i * 2));
  // A repeated 8x8 two-plane test tile, with a horizontal highlight
  // sweeping through it. Each scanline has a known background scroll.
  const packets = sequence(16, t => {
    const pattern = Buffer.alloc(16);
    for (let y = 0; y < 8; ++y) {
      pattern[2 * y] = 0xf0;
      pattern[2 * y + 1] = y === (t & 7) ? 0xff : 0;
    }
    const events = [['M', Buffer.concat([Buffer.alloc(4), pattern])]];
    if (!t) events.push(['M', Buffer.concat([Buffer.of(2, 0, 0, 0), rgb565])]);
    const expected = new Uint16Array(width * height);
    for (let y = 0; y < height; ++y) {
      const scroll = y < 72 ? t : (3 * t) >> 1;
      events.push(['L', Buffer.of(y, 0x91, scroll, 0, 0, 255, 0)]);
      for (let x = 0; x < width; ++x) {
        const stripe = ((x + scroll) & 7) < 4 ? 1 : 0;
        expected[y * width + x] = palette[stripe + ((y & 7) === (t & 7) ? 2 : 0)];
      }
    }
    const ev = t === 0 ? [['V', 0, 0, 600, 9, 6, 3, 2, 0]]
      : t === 15 ? [['V', 0, 16000, 600, 0, 6, 3, 2, 0]] : [];
    return gb.frame(events, { total: 35112, ev }, expected);
  });
  // A fallback to full-frame pixel repairs would mask a bad translator input.
  assert.equal(gb.stats.patched, 0, 'the synthetic Game Boy frames must require no patches');
  return { name: 'retro-gb', setup: gb.setup, images: [], packets };
}

export async function fixtures() {
  const taf = resolve(process.env.RELAY_TAF_ROOT || resolve(here, '../../TAF'), 'packages/taf-scene-draft');
  const retroRoot = resolve(process.env.RELAY_RETRO_ROOT || resolve(here, '../../TAF-Retro'), 'experiments/general-stream');
  const load = (root, file) => import(pathToFileURL(resolve(root, file)).href);
  const encoder = await load(taf, 'encoder.mjs');
  return [
    tiles(encoder),
    shapes({ ...encoder, ...await load(taf, 'shapes.mjs'), ...await load(taf, 'wire.mjs') }),
    retro({ ...encoder, ...await load(taf, 'engine.mjs'), ...await load(retroRoot, 'gb.mjs') }),
  ];
}
