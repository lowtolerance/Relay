// Made-up drawings through RBI's real encoder and reference player. Writes build/vector.bin for tests/vector.cpp.
// Put RBI's experimental/vector1 branch beside Relay, or set RELAY_RBI_ROOT.
import { mkdirSync, writeFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
const from = pathToFileURL(resolve(process.env.RELAY_RBI_ROOT || '../rbi') + '/').href,
  { Player } = await import(from + 'vector.mjs'), { VectorEncoder } = await import(from + 'vector-encoder.mjs'), { MODE_NAMES } = await import(from + 'vector-raster.mjs');
let seed = 5;
const rnd = () => (seed = (seed * 48271) % 2147483647) / 2147483647, ri = (a, b) => a + Math.floor(rnd() * (b - a + 1)), pick = a => a[ri(0, a.length - 1)], n4 = (a, b) => ri(a * 4, b * 4) / 4, often = p => rnd() < p;
const SIZES = { 1: [90, 60], 2: [40, 40], 3: [90, 60] }, I = [1, 0, 0, 1, 0, 0], color = () => [ri(0, 255), ri(0, 255), ri(0, 255)], stops = () => [[0, [...color(), 1]], [rnd() * 0.5 + 0.2, [...color(), rnd()]], [1, [...color(), pick([0, 1])]]];
const noise = (w, h, colors) => { const t = Array.from({ length: colors }, () => [...color(), pick([255, 255, 255, 0, 120])]), d = new Uint8ClampedArray(w * h * 4); for (let i = 0; i < d.length; i += 4) d.set(pick(t), i); return d; };
const pictures = [[16, 12, 6], [30, 9, 400], [8, 8, 2]].map(([w, h, c], i) => ({ key: 'p' + i, w, h, data: noise(w, h, c) }));
const path = () => pick([
  () => [['a', n4(0, 90), n4(0, 60), n4(1, 25), n4(1, 25), rnd(), rnd() * 6, rnd() * 9 - 2, ri(0, 1)]],
  () => [['r', n4(-9, 80), n4(-9, 50), n4(-20, 40), n4(-20, 40)]],
  () => [['m', n4(0, 90), n4(0, 60)], ['l', n4(0, 90), n4(0, 60)], ['q', n4(0, 90), n4(0, 60), n4(0, 90), n4(0, 60)], ['c', ...Array.from({ length: 6 }, () => n4(-10, 80))], ...(often(0.5) ? [['z']] : []), ['l', n4(0, 90), n4(0, 60)]],
  () => [['m', n4(0, 90), n4(0, 60)], ['t', n4(0, 90), n4(0, 60), n4(0, 90), n4(0, 60), n4(1, 12)], ['l', n4(0, 90), n4(0, 60)]],
  () => [['m', n4(0, 40), n4(0, 40)], ['M', 0.8, 0.3, -0.3, 0.8, n4(0, 20), 3], ['l', n4(0, 60), n4(0, 40)], ['l', n4(0, 60), n4(0, 40)], ['z']],
  () => Array.from({ length: 5 }, (_, i) => [i ? 'l' : 'm', 45 + 30 * Math.cos(i * 2.513), 30 + 28 * Math.sin(i * 2.513)]),
])();
const matrix = () => pick([I, I, I, [1, 0, 0, 1, n4(-9, 30), n4(-9, 30)], [0.7, 0.4, -0.4, 0.7, 20, 2], [1.5, 0, 0, 0.5, 3, 4], [-1, 0, 0, 1, 80, 0], [0.5, 0, 0.6, 1, 0, 0]]);
const paint = surface => pick([() => ({ color: color() }), () => ({ color: color() }), () => ({ color: color() }), () => ({ paint: { kind: 'linear', v: [n4(0, 40), n4(0, 40), n4(41, 90), n4(0, 60)], stops: stops() } }), () => ({ paint: { kind: 'radial', v: [n4(20, 50), n4(20, 40), n4(0, 9), n4(20, 50), n4(20, 40), n4(10, 50)], stops: stops() } }), () => ({ paint: { kind: 'conic', v: [n4(20, 50), n4(20, 40), rnd() * 6], stops: stops() } }), () => ({ paint: { kind: 'pattern', from: often(0.7) ? pick(pictures) : { surface: pick([1, 2, 3].filter(s => s !== surface)) }, repeat: ri(0, 3), m: often(0.5) ? [0.8, 0.2, -0.2, 0.8, 3, 1] : undefined } })])();
const mode = () => (often(0.65) ? 'source-over' : pick(MODE_NAMES)), alpha = () => pick([1, 1, 1, rnd()]);
let clips = [undefined];
function call() {
  const surface = ri(1, 3), [w, h] = SIZES[surface], m = matrix(), clip = often(0.3) ? pick(clips) : undefined, all = { surface, m, clip, alpha: alpha() };
  return pick([
    () => ({ ...all, kind: 'rect', at: [n4(-5, w), n4(-5, h)], n: [n4(-9, 50), n4(1, 50)], ...paint(surface), style: { mode: mode() } }),
    () => ({ ...all, kind: 'rect', m: I, at: [ri(0, w), ri(0, h)], n: [ri(1, 30), ri(1, 30)], color: color(), style: {} }),
    () => ({ ...all, kind: 'rect', m: I, clip: undefined, at: [0, 0], n: [w, h], alpha: 1, color: color(), style: {} }),
    () => ({ ...all, kind: 'clear', at: [n4(-5, w), n4(-5, h)], n: [n4(1, 30), n4(1, 30)] }),
    () => ({ ...all, kind: 'fill', shape: path(), ...paint(surface), style: { mode: mode(), even: often(0.3) } }), () => ({ ...all, kind: 'fill', shape: path(), ...paint(surface), style: { mode: mode(), even: often(0.3) } }),
    () => ({ ...all, kind: 'stroke', shape: path(), ...paint(surface), style: { mode: mode(), width: n4(0.25, 9), cap: pick(['butt', 'round', 'square']), join: pick(['miter', 'round', 'bevel']), dash: often(0.3) ? [n4(1, 9), n4(1, 5)] : [], dashAt: n4(0, 9) } }),
    () => ({ ...all, kind: 'image', at: [n4(-5, w), n4(-5, h)], n: [n4(-2, 4), 0, n4(3, 9), n4(3, 8), n4(3, 50), n4(3, 50)], from: pick(pictures), style: { mode: mode(), smooth: often(0.5) } }),
    () => { const s = ri(1, 3); return { ...all, kind: 'copy', at: [n4(-5, 30), n4(-5, 30)], n: [0, 0, ...SIZES[s], n4(10, 90), n4(10, 60)], from: { surface: s }, style: { mode: mode(), smooth: often(0.5) } }; },
    () => ({ ...all, kind: 'text', at: [n4(0, w), n4(0, h)], text: pick(['Score 10', 'héllo ☺', 'x', '100 000']), n: [n4(4, 30)], ...paint(surface), style: { align: pick(['left', 'right', 'center', 'start', 'end']), base: pick(['alphabetic', 'top', 'hanging', 'middle', 'ideographic', 'bottom']) } }),
    () => { const pw = pick([20, 30]), ph = 16; return { ...all, kind: 'put', m: [1, 0, 0, 1, ri(-9, w), ri(-9, h)], n: [ri(0, 4), ri(0, 4), ri(3, pw), ri(3, ph)], from: { slot: 1, w: pw, h: ph, data: noise(pw, ph, pick([2, 9, 300, 3000])) } }; },
  ])();
}
const word = v => { const b = Buffer.alloc(4); b.writeUInt32LE(v >>> 0); return b; }, real = v => { const b = Buffer.alloc(8); b.writeDoubleLE(v); return b; }, out = [];
let frames = 0, calls = 0;
for (let run = 0; run < 60; run++) {
  const E = new VectorEncoder(), P = new Player();
  let scene = [];
  out.push(word(1));
  for (let f = 0; f < 25; f++) {
    // Most calls stay from picture to picture, and some move.
    if (often(0.15)) { clips = [undefined]; for (let i = 0; i < 3; i++) clips.push({ parent: pick(clips), shape: path(), even: often(0.3), m: matrix() }); scene = []; }
    scene = scene.filter(() => often(0.9)).map(c => (c.m !== I && often(0.5) ? { ...c, m: [...c.m.slice(0, 4), c.m[4] + 1.5, c.m[5] - 0.5] } : c));
    while (scene.length < 14) scene.splice(ri(0, scene.length), 0, call());
    const list = [...(f === 0 || often(0.3) ? [1, 2, 3].map(s => ({ kind: 'size', surface: s, n: SIZES[s] })) : []), ...scene], packet = E.frame(list, { shown: [1] });
    P.frame(packet);
    out.push(word(packet.length), packet, word(P.rows.length));
    for (const r of P.rows) out.push(Buffer.from(r.buffer));
    for (const s of [1, 2, 3]) { const p = P.surfaces.get(s); out.push(Buffer.from(p.data.slice().buffer), word(p.words.length)); for (const w of p.words) { const b = Buffer.from(w.text); out.push(word(b.length), b, real(w.x), real(w.y), real(w.size), word({ left: 0, right: 1, center: 2 }[w.align]), Buffer.from(w.color)); } }
    frames++; calls += list.length;
  }
}
out.push(word(0));
mkdirSync('build', { recursive: true });
writeFileSync('build/vector.bin', Buffer.concat(out));
console.log(frames, 'pictures,', calls, 'calls');
