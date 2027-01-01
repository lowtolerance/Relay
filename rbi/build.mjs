// Run with Node 24+ after reviewing a new RBI revision. No package download,
// execution of upstream code, or online checkout is required for a Relay build.
import { createHash } from 'node:crypto';
import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const dir = fileURLToPath(new URL('.', import.meta.url));
// MESH1 and RGB15 source is pinned in MESH1.md.
const kit = process.env.RELAY_RBI_ROOT || join(dir, '../../RBI');
const hashes = {};
function read(path, key) {
  const data = readFileSync(path, 'utf8').replaceAll('\r\n', '\n');
  hashes[key] = createHash('sha256').update(data).digest('hex');
  return data;
}

// These transformations are tied to the pinned draft. Refuse a changed
// boundary rather than silently omitting a check or including a writer.
function client(module, file) {
  let src = read(join(kit, file), 'RBI/' + file);
  function replace(from, to) {
    if (!src.includes(from) || src.indexOf(from) !== src.lastIndexOf(from)) throw Error(file + ': review ' + from);
    src = src.replace(from, () => to);
  }
  function omit(start, end) {
    const i = src.indexOf(start), j = end ? src.indexOf(end, i) : src.length;
    if (i < 0 || j <= i) throw Error(file + ': review ' + start);
    src = src.slice(0, i) + src.slice(j);
  }
  if (module === 'wire') {
    omit('export class Out', 'export class In');
    replace('c = this.b[this.i++];', `if (m > 2 ** 35) throw Error('RBI integer too large');
      c = this.b[this.i++];`);
  }
  if (module === 'paint') {
    omit('// Numbers of one kind', 'export function readPaint');
    omit('const B = 8;');
    replace('new Map(copies.map(c => [c[0], surfaces[c[0]].b.slice()]));', `new Map();
  for (const [n] of copies) if (!from.has(n)) from.set(n, surfaces[n].b.slice());`);
    replace('const list = Array.from({ length: many }', 'const list = Array.from({ length: limit(many, 16384) }');
    replace('const skips = Array.from({ length: many }', 'const skips = Array.from({ length: limit(many, 524288) }');
  }
  if (module === 'shapes') {
    omit('import { Out }', '// Shapes drawn');
    omit('/** Server side: numbers', '/**\n * Every shape');
    omit('  /**\n   * Server side. shapes:', '  #readMoves(');
    omit('  #table(', '  /** Client side.');
    replace('if (n > most)', 'if (n > Math.min(most, 131072))');
    replace('const many = io(0, shapes?.length);', 'const many = limit(io(0, shapes?.length), 16384);');
    replace('t = new Uint16Array(W * H)', 't = new Uint16Array(limit(W, w) * limit(H, h))');
    replace('if (k === 6) this.place = l;', `if (k === 6) {
      if (l[1] < 0 || l[2] < 0 || l[3] >= w || l[4] >= h) throw Error('RBI shape bounds');
      this.place = l;
    }`);
  }
  if (module === 'player') {
    omit('export function writeHall', 'export function readHall');
    replace('const total = r.u(),\n      n = r.u(),', 'const total = limit(r.u(), 32768),\n      n = limit(r.u(), 65536),');
    replace('const n = Math.max(1, delay);', `limit(noise, 262144);
    const n = Math.max(1, limit(delay, 192000));`);
    replace('codes.push(r.u());', 'codes.push(limit(r.u(), this.voices.length * 32 - 1));');
  }
  if (module === 'geo') omit('export function geoMatrix(');
  if (module === 'rgb15') {
    omit('function findMotion(', 'export function decode(');
    omit('export function writeRgb15(');
    // Use the bounded native decoder on Windows. The portable path stays
    // executable in the JS comparison harness without a native binding.
    replace('export function decode(prev, packet, width = 320, height = 240) {',
      `export function decode(prev, packet, width = 320, height = 240) {
  if (typeof globalThis.repairSurface === 'function')
    return new Uint16Array(globalThis.repairSurface(bufferOf(prev), bufferOf(packet), width, height));`);
  }
  if (module === 'engine') {
    replace("import { inflateRawSync } from 'node:zlib';", '');
    // Bound pending Opus samples before resampling or inserting the initial silence.
    replace('step = t.rate && this.setup.player ? t.rate / this.setup.player.rate : 1;', `step = t.rate / (this.player?.rate ?? this.sound.rate);
    limit(queue.length + Math.ceil(samples.length / step) + 2 * sides, 262144);`);
    replace('if (this.stream.idle) queue.unshift(...new Array(wait * sides).fill(0));', `if (this.stream.idle && wait) {
      const length = queue.length, padding = wait * sides;
      queue.length = limit(length + padding, 262144);
      queue.copyWithin(padding, 0, length);
      queue.fill(0, 0, padding);
    }`);
    replace('if (!this.raw) this.player.addClip(e, this.decodeClip(e.data).subarray(e.skip));', `if (!this.raw) {
        const pcm = this.decodeClip(e.data);
        this.player.addClip(e, pcm.subarray(limit(e.skip, pcm.length)));
      }`);
    replace('const total = r.u(),\n      n = r.u(),', 'const total = limit(r.u(), Math.floor(65536 / this.sides * this.clock / this.rate)),\n      n = limit(r.u(), 65536),');
    replace('if (f === 0) v.step = x;', 'if (f === 0) v.step = limit(x, 0xffffffff);');
    replace('run = (k, f) => Array.from({ length: k }, f)', 'run = (k, f) => Array.from({ length: limit(k, Math.min(b.length - r.i, 524288)) }, f)');
    replace('const px = new Uint8Array(64);', `limit(depth, 8, 1);
      if (r.i + depth * 8 > b.length) throw Error('Incomplete tile');
      const px = new Uint8Array(64);`);
    replace('for (let i = 0; i < many; i++) data.push(v);', 'limit(data.length + many, E.h); for (let i = 0; i < many; i++) data.push(v);');
    replace('const patches = readRuns(r);', 'const patches = readRuns(r, this.w * this.h);');
    replace('function readRuns(r) {', 'function readRuns(r, area) {');
    replace('out.push([at, Array.from({ length: k }', 'limit(at + k, area); out.push([at, Array.from({ length: k }');
    replace("if (c === undefined) throw Error('Packet ended early');", `if (c === undefined) throw Error('Packet ended early');
    limit(cur.length + (c < 128 ? c + 1 : 1), 32768);`);
    replace('const { setup: s } = this;', 'const { setup: s } = this;\n    guardEdit(this, e);');
    replace("if (name === 'mark') apply();", "guardDraw(this, name, a);\n      if (name === 'mark') apply();");
  }

  const names = [];
  src = src.replace(/^import (\{ [\w, ]+ \}) from '\.\/(\w+)\.mjs';$/gm, 'const $1 = $2Module;');
  src = src.replace(/^export (class|function|const) (\w+)/gm, (_, kind, name) => {
    names.push(name);
    return kind + ' ' + name;
  }).replace(/^export \{ ([\w, ]+) \};$/gm, (_, list) => { names.push(list); return ''; });
  if (/^\s*(import|export)\b/m.test(src)) throw Error('Unsupported declaration in ' + file);
  return `// ${file}\nconst ${module}Module = (() => {\n${src.trim()}\nreturn { ${names.join(', ')} };\n})();\n`;
}

const parts = ['wire', 'canvas', 'layers', 'player', 'paint', 'shapes', 'mesh', 'rgb15', 'geo', 'engine'].map(name => client(name, name + '.mjs'));
const bridge = read(join(dir, 'bridge.js'), 'Relay/rbi/bridge.js');
const output = `// Generated by rbi/build.mjs from the RBI source tree. See modules.json and TAF-LICENSE.txt.
(() => {
'use strict';
${parts.join('\n')}
${bridge.trim()}
})();
`;
writeFileSync(join(dir, 'engine.js'), output.replace(/[ \t]+$/gm, ''));
writeFileSync(join(dir, 'modules.json'), JSON.stringify(hashes, null, 2) + '\n');
