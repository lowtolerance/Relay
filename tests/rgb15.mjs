// Run with Node 24+, a C++20 compiler and RELAY_RBI_ROOT pointing to RBI.
import { execFileSync } from 'node:child_process';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import assert from 'node:assert/strict';
const root = process.env.RELAY_RBI_ROOT ?? join(import.meta.dirname, '../../RBI');
const { encode, decode } = await import(pathToFileURL(resolve(root, 'rgb15.mjs')));
const records = [], modes = new Set();
let valid = 0, invalid = 0, seed = 0xf15a7;
function random() {
  seed ^= seed << 13;
  seed ^= seed >>> 17;
  seed ^= seed << 5;
  return seed & 32767;
}
function bytes(pixels) {
  const b = Buffer.alloc(pixels.length * 2);
  for (let i = 0; i < pixels.length; ++i) b.writeUInt16LE(pixels[i], 2*i);
  return b;
}
function u32(n) {
  const b = Buffer.alloc(4);
  b.writeUInt32LE(n);
  return b;
}
function check(w, h, base, packet, expected) {
  records.push(u32(w), u32(h));
  for (const b of [base, packet, expected ?? Buffer.alloc(0)]) records.push(u32(b.length), b);
  if (expected) valid++;
  else invalid++;
}
function compare(w, h, prev, next) {
  const p = encode(prev, next, w, h), base = bytes(prev);
  modes.add(p[0]);
  assert.deepEqual(decode(prev, p, w, h), next);
  check(w, h, base, p, bytes(next));
  if (prev.length > 7000) return;
  check(w, h, base.subarray(1), p);
  const bad = [p.slice(0, -1), Uint8Array.of(...p, 0), new Uint8Array()];
  for (const i of new Set([0, 1, 5, 9, 10, 11, p.length - 1])) {
    if (i >= p.length) continue;
    const q = p.slice();
    q[i] ^= 128;
    bad.push(q);
  }
  for (const q of bad) {
    assert.throws(() => decode(prev, q, w, h), RangeError);
    check(w, h, base, q);
  }
}
for (const [w, h] of [[1,1], [1,71], [71,1], [32,16], [80,85], [320,240], [512,512]]) {
  const prev = Uint16Array.from({length:w*h}, random);
  compare(w,h,prev,prev);
  compare(w,h,prev,Uint16Array.from(prev, random));
  compare(w,h,prev,Uint16Array.from(prev, (v,i) => i % 4 ? v : random()));
  compare(w,h,prev,Uint16Array.from(prev, (_,i) => (i*31) & 32767));
  if (w !== 80) continue;
  for (const [dx,dy] of [[16,-16], [-16,16], [0,1], [-2,3]]) {
    const next = prev.slice();
    for (let y = 0; y < h; ++y) for (let x = 0; x < w; ++x)
      if (x+dx >= 0 && y+dy >= 0 && x+dx < w && y+dy < h)
        next[y*w+x] = prev[(y+dy)*w+x+dx];
    compare(w,h,prev,next);
    next[33] ^= 42;
    compare(w,h,prev,next);
  }
}
for (const [w,h] of [[0,0], [0xffffffff,0xffffffff], [513,512]])
  check(w,h,Buffer.alloc(2),Buffer.alloc(9));
assert.deepEqual(modes, new Set([0,1,2,3,4]));
const tmp = mkdtempSync(join(tmpdir(), 'relay-rgb15-'));
try {
  const bin = join(tmp, 'verify.exe'), data = join(tmp, 'vectors.bin');
  writeFileSync(data, Buffer.concat(records));
  execFileSync(process.env.CXX ?? 'c++', ['-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror',
    join(import.meta.dirname, 'rgb15.cpp'), '-o', bin], {stdio:'inherit'});
  execFileSync(bin, [data], {stdio:'inherit'});
  console.log('RGB15 native differential passed', {valid, invalid, modes: modes.size});
} finally {
  rmSync(tmp, {recursive:true, force:true});
}
