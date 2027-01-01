// Run with node --test tests/taf-ui.mjs. Exercise the exact embedded UI bundle.
// No npm install, network, source transformation or Windows session is required.
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { createContext, runInContext } from 'node:vm';

const app = createContext({ Intl: undefined }); // Exercise QuickJS's fallback width path.
runInContext(readFileSync(new URL('../ui/relay.js', import.meta.url), 'utf8'), app,
             { filename: 'ui/relay.js', timeout: 3000 });
const rows = Array.from({ length: 48 }, (_, i) => [
  i === 0 ? 'Nightline' : 'Board ' + i, i ? 'Community' : 'TAF', i ? 'Telnet' : 'SSH', i === 1
]);
function model(w, H, more = {}) {
  return {
    w, H, page: 0, top: 0, index: 0, current: 0, items: rows, total: rows.length,
    address: 'nightlinebbs.com:22', title: 'Nightline', about: 'TAF graphics and radio',
    profile: 'TAF Auto', stats: '12 calls', filter: 0, sort: 0, query: '',
    lines: [], area: 'General', from: 'Alice', to: 'Bob', date: '12-30-26', ...more
  };
}

// Decode the native handoff in cell coordinates. Rectangles are half-open.
// Keep duplicate IDs since e.g. the detail button and address both dial.
function frame(m) {
  const { w, H, top } = m;
  const data = new Uint32Array(app.render(m));
  const end = 4 + 4 * w * H;
  const info = w + 'x' + H + ', top=' + top + ', page=' + m.page;
  assert.deepEqual([data[0], data[1], data[3]], [w, H, top], info);
  assert.equal(data[2] % 5, 0, info);
  assert.equal(data.length, end + data[2], info);
  const grid = [], hits = [], claimed = new Uint32Array(w * H);
  for (let y = 0; y < H; ++y) {
    const line = [];
    for (let x = 0; x < w; ++x) {
      const p = 4 + 4 * (w*y + x), cp = data[p], width = data[p+3];
      assert.ok(cp >= 32 && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff), info);
      assert.ok(data[p+1] <= 0xffffff && data[p+2] <= 0xffffff, info);
      assert.ok(width === 0 || width === 16 || width === 32, info);
      if (width === 16) assert.ok(x+1 < w && data[p+7] === 32, 'split wide glyph at ' + info);
      if (width === 32) assert.ok(x > 0 && data[p-1] === 16, 'detached continuation at ' + info);
      line.push(String.fromCodePoint(cp));
    }
    grid.push(line);
  }
  for (let i = end; i < data.length; i += 5) {
    const [id, x, y, right, bottom] = data.subarray(i, i+5);
    assert.ok(id && x < right && right <= w && y < bottom && bottom <= H,
              'out-of-bounds action ' + id + ' at ' + info);
    for (let j = y; j < bottom; ++j) for (let k = x; k < right; ++k) {
      const at = j*w+k;
      assert.equal(claimed[at], 0, 'overlapping action ' + id + ' at ' + info);
      claimed[at] = id;
    }
    const label = grid[y].slice(x, right).join('').trim();
    hits.push({ id, x, y, right, bottom, label, bg: data[6 + 4*(y*w+x)] });
  }
  const text = grid.map(line => line.join('')).join('\n');
  assert.doesNotMatch(text, /[\x00-\x09\x0b-\x1f\x7f-\x9f\u202a-\u202e\u2066-\u2069]/u);
  const get = (id, pattern = /./) => {
    const hit = hits.find(h => h.id === id && pattern.test(h.label));
    assert.ok(hit, 'no ' + id + ' ' + pattern + ' at ' + info);
    return hit;
  };
  return { data, hits, text, get, list: hits.filter(h => h.id >= 100) };
}

test('TAF navigation has seven distinct, adjacent targets with the active page highlighted', () => {
  for (const [w,H,top] of [[34,10,0], [40,14,0], [64,18,0], [80,25,0], [83,19,0], [90,32,4], [132,43,6]]) {
    for (const page of [0,1,2]) {
      const scene = frame(model(w,H,{ top, page }));
      const labels = [/Boards|BBS/i, /Mail/i, /Script|Run/i, /Art|Gallery/i, /Play|Replay/i, /Files|Log/i, /Setup|Set/i];
      const nav = scene.hits.filter(h => h.y === (top || 1));
      assert.equal(nav.length, 7);
      assert.equal(nav[0].x, 0);
      assert.equal(nav.at(-1).right, w);
      for (const [i,h] of nav.entries()) {
        assert.equal(h.id, i+1);
        assert.match(h.label, labels[i]);
        if (i) assert.equal(nav[i-1].right, h.x);
        if (i !== page) assert.notEqual(nav[page].bg, h.bg);
      }
    }
  }
});

test('board rows fit the viewport, expose visible IDs only and retain their column boundaries', () => {
  for (const [w,H,top] of [[34,10,0], [40,14,0], [48,16,0], [67,19,0], [80,25,0],
                          [82,25,0], [83,19,0], [96,24,4], [120,40,6], [132,43,8]]) {
    const scene = frame(model(w,H,{top}));
    const header = scene.get(16,/BOARD/i), address = scene.get(17,/nightlinebbs/i);
    const visible = address.y - header.bottom;
    assert.ok(visible > 0);
    assert.equal(scene.list.length, visible);
    for (const [i,h] of scene.list.entries()) {
      assert.equal(h.id, 100+i);
      assert.equal(h.x, header.x);
      assert.equal(h.right, header.right);
      assert.equal(h.y, header.bottom+i);
      assert.equal(h.bottom, h.y+1);
      assert.ok(h.label.includes(rows[i][0]) && h.label.includes(rows[i][2]), h.label);
    }
    assert.notEqual(scene.list[0].bg, scene.list[1].bg);
    assert.match(scene.list[1].label, /★/u);
    scene.get(15,/Search/i);
    if (w < 48) scene.get(14,/All/);
    else [/All/, /Saved/, /Stars|Favorites/, /List|Discover/].forEach((s,i) => scene.get(10+i,s));
    if (w >= 83) {
      assert.ok(scene.get(17,/Connect/).x > header.right);
      scene.get(18,/Favorite/i);
    }
  }
});

test('short lists, scrolled results and empty search never leave stale dial actions', () => {
  for (const [w,H] of [[40,14],[80,25],[120,35]]) {
    const one = frame(model(w,H,{items: rows.slice(0,1), total: 1}));
    assert.deepEqual(one.list.map(h=>h.id), [100]);
    const tail = frame(model(w,H,{items: rows.slice(-2), current: 1, index: rows.length-1,
      title: 'Board 47', address: 'board47.example:23', saved: true, star: true }));
    assert.deepEqual(tail.list.map(h=>h.id), [100,101]);
    assert.match(tail.list[1].label, /▸ Board 47/u);
    assert.equal(tail.list[1].bg, one.list[0].bg);
    tail.get(17,/board47/);
    if (w >= 83) tail.get(18,/Unstar/i);
    const none = frame(model(w,H,{items: [], total: 0, query: 'zzzero', searching: true}));
    assert.equal(none.list.length, 0);
    assert.ok(!none.hits.some(h => h.id === 17 || h.id === 18));
    assert.match(none.text, /No matches/i);
    none.get(15,/zzzero/);
  }
});

test('TAF detail view, filtering and sorting are deterministic and input data is inert', () => {
  const orig = model(120,36,{top:5,filter:3});
  const a = frame(orig);
  assert.match(a.text,/TAF graphics and radio/);
  assert.match(a.text,/TAF Auto/);
  assert.match(a.text,/12 calls/);
  assert.notEqual(a.get(13).bg,a.get(10).bg);
  const input = '界🙂\x1b[2J\x07\x9b\u202e\u2067\r\n<row id="999">λ'.repeat(5);
  for (let sort = 0; sort < 4; ++sort) {
    const b = frame({...orig,sort,items:[[input,input,input,false]],total:1,query:input,title:input,
      about:input,address:input,stats:input,profile:input});
    assert.equal(b.list.length,1);
    b.get(16,/PROTOCOL/);
    if (sort) b.get(16,/↑/u);
    assert.doesNotMatch(b.text,/……/u);
    assert.equal(b.list[0].id,100);
    assert.ok(b.text.includes('界'));
    assert.ok(!b.hits.some(h => h.id === 999));
    assert.equal(a.get(15).x, b.get(15).x);
  }
  assert.deepEqual(a.data, frame(orig).data);
});

test('compact fallback, offline mail and scripted call controls are reachable', () => {
  const tiny = frame(model(30,9));
  tiny.get(39,/Expand/);
  assert.equal(tiny.list.length,0);
  for (const [w,H] of [[40,14],[80,25],[120,36]]) {
    const msg = model(w,H,{page:1,loaded:true,title:'Packets',items:[['Subject one','Alice','12-30-26']],total:1});
    const inbox = frame(msg);
    inbox.get(20,/Open/);
    inbox.get(21,/General/);
    inbox.get(100,/Subject one/);
    assert.equal(inbox.list.length,1);
    const reader = frame({...msg,reading:true,lines:['Hello','\x1b[31mPlain text','Goodbye']});
    reader.get(22,/Inbox|Back/);
    reader.get(23,/Parent|P/);
    reader.get(24,/Thread|T/);
    assert.match(reader.text,/Plain text/);
    const script = frame(model(w,H,{page:2,overlay:true,loaded:true,live:true,lines:['# Sample', 'wait 100']}));
    script.get(1,/Return to session/);
    assert.ok(!script.hits.some(h => h.id >= 2 && h.id <= 6));
    script.get(25,/Open/);
    script.get(26,/Clear/);
    if (w >= 43) script.get(27,/Run/);
    assert.match(script.text,/wait 100/);
  }
});

test('empty QWK state cannot leave an invisible button under the footer', () => {
  for (const H of [10,12,13,14,18,30]) {
    const empty = frame(model(40,H,{ page:1, items:[], total:0, loaded:false }));
    empty.get(20,/Open QWK/);
    for (const target of empty.hits.filter(h => h.id === 20)) {
      assert.match(target.label,/Open QWK|Choose packet/);
      assert.ok(target.bottom <= H-1);
    }
  }
});

test('horizon raster matches the native pixel dimensions and is opaque and repeatable', () => {
  const sky = new Uint32Array(app.horizon(96,5));
  assert.equal(sky.length,96*4*5*8);
  assert.ok(sky.every(pixel=>pixel>>>24===255));
  assert.ok(new Set(sky).size>100);
  assert.deepEqual(new Uint32Array(app.horizon(96,5)),sky);
});

test('TAF fills margins, inspector and reading pane with the actual night palette', () => {
  for (let page=0;page<3;page++) {
    const view = frame(model(116,34,{page,loaded:true,reading:page===1,lines:['Hello']}));
    const bg = (x,y)=> view.data[4+4*(y*116+x)+2];
    assert.equal(bg(0,2),0x0b1021);
    assert.equal(bg(108,14),0x141c34);
    for(let i=6; i<4+116*34*4; i+=4)assert.notEqual(view.data[i],0xffffff);
  }
});
test('QWK reading pane keeps targets within the selected view and search follows typing',()=>{
  const view = frame(model(116,34,{page:1,loaded:true,total:1,items:[['A','B','C']],
    route:'Alice to Bob',excerpt:'The last ferry',query:'1234'.repeat(30)+'middle',searching:true}));
  view.get(28,/Alice/);
  assert.match(view.text,/last ferry/);
  view.get(15,/middle▌/u);
});
test('TAF motion masks reach the destination, including odd and very wide grids',()=>{
  for (const w of [34,67,83,116,512]) {
    const steps = k=>Array.from({length:21}, (_,i)=>Array.from(new Uint32Array(app.transitionStep(w,k,i/20))));
    const fade=steps(1), wipe=steps(2);
    assert.deepEqual(fade[0],[0,255]);assert.deepEqual(fade[10],[w,0]);assert.deepEqual(fade[20],[w,255]);
    assert.deepEqual(wipe[0],[0,255]);assert.deepEqual(wipe[20],[w,255]);
    for(let i=1;i<=20;i++)assert.ok(wipe[i][0]>=wipe[i-1][0]&&wipe[i][1]===255);
  }
});
test('appearance, editor and outbox stay clickable at small and wide sizes',()=>{
  for(const w of [34,36,40,58,65,66,67,80,91,116,132]) for(const H of [10,13,14,20,25,34,44]){
    for(let theme=0;theme<6;theme++){
      const page = frame(model(w,H,{page:4,theme,accent:theme,motion:theme%3,duration:260,skyline:1,setting:2}));
      page.get(7,/Set/);
    }
    const reply = frame(model(w,H,{page:1,post:1,isSubject:0,recipient:'Mara',sender:'Guest',cx:2,cy:0,subject:'Hello',lines:['Hi'],used:2}));
    reply.get(41,/Queue/);reply.get(42,/Cancel/);
    const out = frame(model(w,H,{page:1,post:2,picked:0,queued:1,mailItems:[['Subject','Mara',12,0]]}));
    out.get(600,/Subject/);out.get(44,/Export/);
  }
});
