// Host boundary for the fixed TAF client. The board supplies JSON and
// compressed packet bytes only. No source code or modules cross the wire.
const MAX_BYTES = 4 << 20;
const bufferOf = a => a.buffer.slice(a.byteOffset, a.byteOffset + a.byteLength);
const Buffer = {
  alloc: n => new Uint8Array(n),
  // Engine only retains the last 32 KiB of the combined dictionary.
  concat([prev, raw]) {
    const tail = raw.subarray(-32768);
    const keep = Math.min(32768 - tail.length, prev.length);
    const dict = new Uint8Array(keep + tail.length);
    if (keep) dict.set(prev.subarray(-keep));
    dict.set(tail, keep);
    return dict;
  }
};
function inflateRawSync(bytes, { dictionary }) {
  const result = new Uint8Array(globalThis.inflateRaw(bufferOf(bytes), dictionary ? bufferOf(dictionary) : new ArrayBuffer(0)));
  limit(result.length, MAX_BYTES, 1);
  return result;
}

// TAF-Retro keeps two independent Opus histories. The stream follows its
// setup, while uploaded recordings always use 48 kHz mono.
function opusDecoder(stream) {
  function decode(bytes, sides, rate, clip) {
    limit(bytes.byteLength, 65536, 1);
    const pcm = new Int16Array(globalThis.decodeOpus(bufferOf(bytes), sides, rate, clip));
    limit(pcm.length / sides, rate * 120 / 1000, 1);
    return pcm;
  }
  const receive = bytes => decode(bytes, stream.sides, stream.rate, false);
  receive.clip = bytes => decode(bytes, 1, 48000, true);
  return receive;
}

function check(ok) {
  if (!ok) throw Error('Invalid or unsupported RBI data');
}
function limit(n, max, min = 0) {
  check(Number.isSafeInteger(n) && n >= min && n <= max);
  return n;
}
function array(a, max, min = 0) {
  check(Array.isArray(a));
  limit(a.length, max, min);
  return a;
}
function object(o) {
  check(o && typeof o === 'object' && !Array.isArray(o));
}
function size(pair, max) {
  const [w, h] = array(pair, 2, 2);
  return limit(limit(w, 2048, 1) * limit(h, 2048, 1), max);
}
function bounded(n, low, high) {
  check(Number.isFinite(n) && low <= n && n <= high);
  return n;
}
function guardSound(s, p) {
  if (p) {
    object(p);
    limit(p.fm ?? 0, 32);
    limit(p.samples ?? 0, 64);
    bounded(p.rate, 8000, 192000);
    bounded(p.gain ?? 1, -1e6, 1e6);
    if (p.tremolo) array(p.tremolo, 4, 4).forEach(x => bounded(x, -1e6, 1e6));
    if (p.vibrato) array(p.vibrato, 2, 2).forEach(x => bounded(x, -1e6, 1e6));
  }
  if (!s) return;
  object(s);
  const rate = bounded(s.rate ?? 48000, 8000, 192000);
  if (p) check(p.rate === rate);
  bounded(s.clock, 1, 1e9);
  bounded(s.tick ?? 1, 1, 1e8);
  bounded(s.gain ?? 1, -1e6, 1e6);
  if (s.filters) array(s.filters, 2, 2).forEach(x => bounded(x, -1e6, 1e6));
  for (const bus of array(s.buses, 64, 1))
    array(bus, 65536, 1).forEach(x => bounded(x, -1e9, 1e9));
  for (const wave of array(s.waves, 4096))
    array(wave, 65536, 1).forEach(x => bounded(x, -1e9, 1e9));
  for (const v of array(s.voices, 64)) {
    object(v);
    limit(v.bus, s.buses.length - 1);
    limit(v.wave ?? 0, 4095);
    limit(v.step ?? 0, 0xffffffff);
    limit(v.left ?? 0, 0xffffffff);
  }
}
function guardSetup(s, images) {
  object(s);
  if (s.stream != null) {
    object(s.stream);
    check((s.sound || s.player) && typeof globalThis.decodeOpus === 'function');
    const { sides, rate = 48000, gain, wait } = s.stream;
    limit(sides, 2, 1);
    check([8000, 12000, 16000, 24000, 48000].includes(rate));
    bounded(gain, -1e6, 1e6);
    limit(wait, 65536);
    s.stream = { sides, rate, gain, wait };
  }
  // VIEW1 pictures can fill a large window. Stored surfaces keep their own limits.
  const [width, height] = array(s.size, 2, 2);
  limit(limit(width, 4096, 1) * limit(height, 4096, 1), 2359296);
  const cells = size(s.page ?? [32, 30], 1048576);
  limit(cells * limit(s.pages ?? 4, 1024), 1048576);
  limit(s.block ?? 2, 2048, 1);
  limit(s.depth ?? 2, 8, 1);
  limit(s.banks ?? 512, 262144);
  limit(s.palette ?? 32, 262144);
  limit(s.sprites ?? 64, 2048);
  limit(s.matrices ?? 0, 2048);
  limit(s.tables ?? 0, 1024);
  bounded(s.precision ?? 1, 1, 65536);
  size(s.pad ?? [1, 1], 524288);
  let total = 0;
  for (const pair of array(s.surfaces ?? [], 64))
    limit(total += size(pair, 1 << 21), 1 << 22);
  for (const c of array(s.colors ?? [], 524288)) limit(c, 0xffffffff, -2147483648);
  guardSound(s.sound, s.player);
  return array(images, 1024).map(image => {
    object(image);
    const { w, h, b, glass = [] } = image;
    const n = size([w, h], 1048576);
    limit(total += n, 1 << 22);
    for (const pair of array(glass, 65536)) {
      array(pair, 2, 2);
      limit(pair[0], 0xffffff);
      bounded(pair[1], 0, 1);
    }
    for (const c of array(b, n, n)) limit(c, 0xffffff, -1 - glass.length);
    return { w, h, b: Int32Array.from(b), glass };
  });
}
function guardEdit(e, op) {
  const bank = (at, slot, count) => {
    limit(at, e.bank.length);
    limit(slot, 8192);
    limit(count, Math.min(8192 - slot, e.bank.length - at));
  };
  switch (op.k) {
    case 'banks': for (const run of op.runs) bank(...run); break;
    case 'bank': bank(op.at, op.slot, op.n); break;
    case 'wave': limit(op.at, 4095); limit(op.data.length, 65536, 1); break;
    case 'sample':
    case 'clip': {
      check(e.player);
      limit(op.at, 65535);
      const clip = op.k === 'clip';
      limit(op.size, clip ? 1 << 21 : 1 << 20, 1);
      if (op.from) {
        const old = e.player.sounds[op.at];
        check(old && (clip ? !old.bytes && old.pcm.length === op.size : old.bytes?.length === op.size));
      }
      if (clip) limit(op.from, op.size);
      break;
    }
    case 'stream': check(e.stream); break;
    case 'cells':
    case 'attrs': {
      const unit = op.k === 'cells' ? 1 : e.setup.block;
      limit(op.page, e.setup.pages - 1);
      limit(op.x + op.w, Math.ceil(e.setup.page[0] / unit));
      limit(op.y + op.h, Math.ceil(e.setup.page[1] / unit));
      break;
    }
  }
}
const ranges = { fill: 0, mix: 0, shut: 0, light: 0, blend: 0, fade: 0, turn: 1,
  tiles: 2, sprites: 2, objects: 2, sheet: 2, plane: 3, columns: 3 };
function guardDraw(e, name, args) {
  const offset = ranges[name];
  if (offset !== undefined) {
    const y = limit(args[offset], e.h);
    limit(args[offset + 1], e.h, y);
  }
  if (name === 'beam') limit(args[1], 8192);
  if (name === 'tiles') limit(args[6], e.w);
  if (name === 'line' || name === 'p_line') {
    check(Math.abs(args[0] - args[2]) <= 8192 && Math.abs(args[1] - args[3]) <= 8192);
  }
}

let current;
globalThis.rbiInit = json => {
  current = undefined;
  check(typeof json === 'string' && json.length <= MAX_BYTES);
  const { setup, images = [], colorDeltas } = JSON.parse(json);
  if (colorDeltas !== undefined) {
    object(setup);
    check(setup.colors === undefined);
    let value = 0;
    setup.colors = array(colorDeltas, 524288).map(d =>
      limit(value += limit(d, 0x17fffffff, -0x17fffffff), 0xffffffff, -2147483648));
  }
  const pictures = guardSetup(setup, images);
  const engine = new engineModule.Engine(setup, pictures, opusDecoder(setup.stream));
  const rate = Math.round(engine.player?.rate ?? engine.sound?.rate ?? 0);
  const channels = engine.player ? 2 : engine.sound?.sides ?? 0;
  current = engine;
  return new Uint32Array([engine.w, engine.h, rate, channels]).buffer;
};
globalThis.rbiFrame = packet => {
  // A failed edit invalidates all later deltas, including the dictionary.
  const engine = current;
  current = undefined;
  check(engine && packet instanceof ArrayBuffer);
  limit(packet.byteLength, MAX_BYTES, 2);
  const bytes = new Uint8Array(packet);
  limit(bytes[0], 1);
  const { picture, samples } = engine.frame(bytes);
  const count = limit(samples?.length ?? 0, 65536);
  limit(engine.left?.length ?? 0, 65536);
  const out = new ArrayBuffer(picture.byteLength + count * 2);
  new Int32Array(out, 0, picture.length).set(picture);
  if (count) new Int16Array(out, picture.byteLength).set(samples);
  current = engine;
  return out;
};
