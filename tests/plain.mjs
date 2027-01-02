// The made-up SCENE1 and SCENE2 scenes of mesh-scene.mjs and mesh-scene2.mjs again, and as SCENE3 through TAF-Retro's plain.mjs.
// plain.cpp draws both and compares. RELAY_SCENE_ROOT points at a checkout holding experiments/gamecube-scene.
import { writeFileSync, mkdirSync } from 'node:fs'; import { resolve } from 'node:path'; import { pathToFileURL } from 'node:url';
const from = pathToFileURL(resolve(process.env.RELAY_SCENE_ROOT || '../TAF-Retro', 'experiments/gamecube-scene') + '/').href, { Encoder } = await import(from + 'encoder.mjs'), { Scene } = await import(from + 'scene.mjs'), { Plain } = await import(from + 'plain.mjs');
mkdirSync('build', { recursive: true });
// Fog as games make it: more with distance, in the table's own steps. Random tables, as in the tests these come from, fit no curve.
const table = (density, rate, power) => { const at = i => { const z = 2 ** (i >> 4) * ((i & 15) + 16) / 16, w = density / z; return Math.round(255 * (1 - Math.exp(-((w * rate) ** power)))); }; return Uint8Array.from({ length: 256 }, (_, i) => at((i & 127) + (i < 128 ? 1 : 0))); };
for (const [name, file] of [['plain1', './mesh-scene.mjs'], ['plain2', './mesh-scene2.mjs']]) {
  const P = new Plain(), E = new Encoder(), S = new Scene(), mine = []; let n = 0;
  globalThis.onScene = f => {
    if (f.fog) { f.fog.density = 300; f.fog.at = table(300, 0.006, n++ % 2 + 1); }
    for (const d of f.draws) if (d.s) d.s = { ...d.s, smooth: true }; // how the nearest texel is chosen was put right since
    const p = E.frame(P.frame(f)); S.next(p); mine.push(Buffer.from(p)); if (S.draws.length !== E.draws.length || S.nodes.some((m, i) => m && m.some((v, k) => v !== E.nodes[i][k]))) throw Error('The client has a different scene');
  };
  const { packets } = await import(file), out = []; packets.forEach((p, i) => { for (const b of [p, mine[i]]) { const h = Buffer.alloc(4); h.writeUInt32LE(b.length); out.push(h, b); } });
  writeFileSync(`build/${name}.bin`, Buffer.concat(out)); console.log(name, packets.length, 'scenes', [...P.skipped].map(v => v.join(' ')).join(', '));
}
