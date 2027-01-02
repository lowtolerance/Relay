// Version 2 scenes that use every field, made without any game, through TAF-Retro's real encoder with a tiny budget.
// RELAY_SCENE_ROOT points at a checkout holding experiments/n64-scene.
import { writeFileSync, mkdirSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
const from = pathToFileURL(resolve(process.env.RELAY_SCENE_ROOT || '../TAF-Retro', 'experiments/n64-scene') + '/').href;
const { Encoder } = await import(from + 'encoder.mjs'), { Scene } = await import(from + 'scene.js');
export const packets = [];
let seed = 11; const rnd = () => (seed = (Math.imul(seed, 1103515245) + 12345) >>> 0) / 2 ** 32, ri = (a, b) => a + Math.floor(rnd() * (b - a + 1)), pick = a => a[ri(0, a.length - 1)], word = () => ((ri(0, 2 ** 24 - 1) << 8) | ri(0, 255)) >>> 0;
const tex = Array.from({ length: 12 }, (_, id) => {
  const w = pick([8, 16, 32, 64]), h = pick([8, 16, 32, 64]), px = new Uint8Array(w * h * 4);
  // Every other one is made of a few squares, so that the packed form is used too.
  const squares = Array.from({ length: 20 }, () => Array.from({ length: 16 }, () => ri(0, 255)));
  for (let y = 0; y < h; y += 2) for (let x = 0; x < w; x += 2) { const q = pick(squares); for (let k = 0; k < 4; k++) for (let c = 0; c < 4; c++) px[((y + (k >> 1)) * w + x + (k & 1)) * 4 + c] = id % 2 ? ri(0, 255) : q[k * 4 + c]; }
  return { id, w, h, wx: pick(['edge', 'repeat', 'mirror']), wy: pick(['edge', 'repeat', 'mirror']), px };
});
const mesh = Array.from({ length: 10 }, (_, id) => { const n = ri(4, 30), v = new Int32Array(n * 7); for (let i = 0; i < n; i++) v.set([ri(-2e6, 2e6), ri(-2e6, 2e6), ri(-2e6, 2e6), ri(-4000, 4000), ri(-4000, 4000), word(), 0], i * 7); return { id, v, n, spec: id % 3 ? Uint32Array.from({ length: n }, word) : null, rev: 0, tris: Array.from({ length: ri(4, 20) * 3 }, () => ri(0, n - 1)) }; });
const A = ['tex0', 'flat', 'shade', 'one', 'zero'], C = ['tex0', 'shade', 'zero', 'one', 'tex0.a', 'shade.a'], a = ['tex0', 'shade', 'zero', 'one'];
const styles = Array.from({ length: 40 }, () => ({ stages: [[pick(A), pick(A), pick(C), pick(A), pick(a), pick(a), pick(a), pick(a)]], fog: pick([null, null, 'table', 'vertex']), cut: pick([null, null, 'level']), level: ri(0, 255), src: ri(0, 7), dst: ri(0, 7), cmp: pick([6, 6, 6, 0, 1, 2, 3, 4, 5, 7]), write: rnd() < 0.6, smooth: rnd() < 0.7, flat: rnd() < 0.2, cull: ri(0, 2), sort: rnd() < 0.4, second: rnd() < 0.5 }));
const P = [1.6, 0, 0, 0, 0, -512 / 240, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0], view = [320, 240, 320, 240, 0.5, 0], fogs = Array.from({ length: 3 }, () => ({ table: [ri(0, 255), ri(0, 255), ri(0, 255), 255], vertex: [ri(0, 255), ri(0, 255), ri(0, 255), 255], density: rnd() * 400, at: Uint8Array.from({ length: 256 }, () => ri(0, 255)) }));
const E = new Encoder({ version: 2, budget: { textures: 6, meshes: 6, styles: 14, eyes: 1, texels: 9000, corners: 160 } }), S = new Scene(2), out = [];
const objs = Array.from({ length: 50 }, () => { const s = { ...pick(styles) }, t = pick(tex); s.tex = [0]; return { s, art: [t], mesh: pick(mesh), at: [ri(-60, 60), ri(-40, 40), ri(20, 300)], spin: rnd() * 0.05, angle: rnd() * 6, rect: null }; });
const back = { rect: [0, 0, 640, 480], uv: null, s: { stages: [['zero', 'zero', 'zero', 'flat', 'zero', 'zero', 'zero', 'flat']], tex: [], fog: null, cut: null, level: 0, src: 1, dst: 0, cmp: 7, write: false, smooth: false, flat: false, cull: 0, sort: false, second: false }, place: [], art: [], prim: 0x203040ff, env: 0xffffffff, primf: 0, fog: 0, blend: 0, scissor: [0, 0, 640, 480] };
let edits = 0, hides = 0;
for (let f = 0; f < 120; f++) {
  // Corners wander, and colors change.
  for (const m of mesh) if (rnd() < 0.3) { m.v = m.v.slice(); const what = ri(1, 3); if (what & 1) for (let i = 0; i < m.v.length; i++) if (i % 7 < 3) m.v[i] += ri(-3000, 3000); if (what & 2) for (let i = 5; i < m.v.length; i += 7) m.v[i] = word(); if (m.spec && rnd() < 0.3) m.spec = Uint32Array.from(m.spec, word); m.bounds = null; m.rev++; edits++; }
  const draws = [back]; for (const o of objs) { if (rnd() < 0.15) { o.mesh = pick(mesh); o.art = [pick(tex)]; } if (rnd() < 0.3) continue; o.angle += o.spin; const q = 2 ** -16, c = Math.cos(o.angle) * q, n = Math.sin(o.angle) * q, hide = []; if (rnd() < 0.3) { const k = o.mesh.tris.length / 3, i = ri(0, k - 1); hide.push(i, ri(1, k - i)); hides++; } draws.push({ mesh: o.mesh, s: o.s, mats: [[c, 0, n, 0, 0, q, 0, 0, -n, 0, c, 0, ...o.at, 1]], P, view, place: [[1, 1, 0, 0]], art: o.art, scale: [1 / 32, 1 / 32], fogz: null, prim: 0xffffffff, env: 0xffffffff, primf: 0, fog: 0, blend: 0, scissor: [0, 0, 640, 480], hide }); }
  const scene = { gamma: 0, near: 1, draws, fog: pick(fogs) }; globalThis.onScene?.(scene); const packet = E.frame(scene); packets.push(Buffer.from(packet)); S.next(packet, { texture() {}, mesh() {} });
  const head = Buffer.alloc(16); head.writeUInt32LE(packet.length); head.writeUInt32LE(S.nodes.length, 4); head.writeUInt32LE(S.draws.length, 8); head.writeUInt32LE(S.held.size, 12); out.push(head, packet);
  for (const m of S.nodes) out.push(Buffer.from([m ? 1 : 0]), ...(m ? [Buffer.from(m.buffer, m.byteOffset, 64)] : []));
  // What the client should hold for every mesh: places, then both colors.
  for (const [id, m] of S.held) { const n = m.v.length / 7, b = Buffer.alloc(8 + n * 20); b.writeUInt32LE(id); b.writeUInt32LE(n, 4); for (let i = 0; i < n; i++) { for (let c = 0; c < 3; c++) b.writeInt32LE(m.v[i * 7 + c], 8 + i * 20 + c * 4); b.writeUInt32BE(m.v[i * 7 + 5] >>> 0, 20 + i * 20); b.writeUInt32BE((m.spec?.[i] ?? 0) >>> 0, 24 + i * 20); } out.push(b); }
}
if (!edits || !hides) throw Error('The scenes miss something'); mkdirSync('build', { recursive: true }); writeFileSync('build/mesh-scene2.bin', Buffer.concat(out));
