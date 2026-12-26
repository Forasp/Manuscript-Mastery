#!/usr/bin/env node
// WHOLE PACKS, IN TURN (docs/shipping.md): static_fetch.js on a host that ignores Range, in Node, with no browser and no
// files. A made-up bundle; each pack "arrives" when the test says so, and the order they are asked for in is checked.
//   node tests/static_packs_test.js
'use strict';
const fs = require('fs'), path = require('path'), vm = require('vm');
const src = fs.readFileSync(path.join(__dirname, '..', 'shell', 'static_fetch.js'), 'utf8');
let failed = 0;
const check = (name, got, want) => {
  const a = JSON.stringify(got), b = JSON.stringify(want), ok = a === b;
  if (!ok) failed++;
  console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : ': ' + a + ', not ' + b}`);
};
const settle = async () => { for (let i = 0; i < 5; i++) await new Promise(r => setTimeout(r, 2)); };

// packs 0 (the boot) to 7 are the first load; 8, 9 room B's; 10, 11 room C's. File "f<p>" is in pack p.
function page({ range = false } = {}) {
  const N = 12, SIZE = 100, files = {}, asked = [], wait = new Map();
  for (let p = 0; p < N; p++) files['f' + p] = [p, 0, 10, 0, 'x/y'];
  const span = (a, b) => Array.from({ length: b - a + 1 }, (_, i) => [a + i, 0, 50]);
  const dir = { files, sizes: Array(N).fill(SIZE), first_packs: 8, rooms: { A: span(1, 7), B: span(8, 9), C: span(10, 11) } };
  const answer = (status, body, headers) => ({ status, ok: status < 300, headers: new Map(Object.entries(headers || {})),
                                              json: async () => body, arrayBuffer: async () => body });
  const win = { BLISS_STATIC: { dir: 'data/dir.json', packs: dir.sizes.map((_, p) => `data/${p}.pack`), boot_rooms: ['A'] },
                dispatchEvent() {}, addEventListener() {} };
  win.fetch = async (url, init) => {
    if (/dir\.json/.test(url)) return answer(200, dir);
    const p = +/(\d+)\.pack/.exec(url)[1], rg = init && init.headers && /bytes=(\d+)-(\d+)/.exec(init.headers.Range || '');
    asked.push(p);
    if (range && rg) return answer(206, new ArrayBuffer(+rg[2] - +rg[1] + 1), { 'Content-Range': `bytes ${rg[1]}-${rg[2]}/${SIZE}` });
    await new Promise(r => wait.set(p, r));
    return answer(200, new ArrayBuffer(SIZE));
  };
  const ctx = vm.createContext({ window: win, document: { baseURI: 'http://host/game/' }, URL, Response, Blob, setTimeout, clearTimeout,
                                 performance, console, CustomEvent: class {}, DecompressionStream: undefined });
  vm.runInContext(src, ctx);
  return { win, asked, stats: win.BLISS_STATIC_STATS, read: (p, init) => win.fetch('f' + p, init).then(r => r.arrayBuffer()),
           room: (name, prio) => win.BLISS_STATIC_API.prefetch(name, prio),
           land: async p => { if (!wait.has(p)) throw new Error('pack ' + p + ' was not asked for'); wait.get(p)(); wait.delete(p); await settle(); } };
}
const booted = async o => { const g = page(o); const boot = g.read(0); await settle(); if (!(o && o.range)) await g.land(0); await boot; await settle(); return g; };

(async () => {
  let g = await booted();
  check('the boot pack alone, then three of the start room', g.asked, [0, 1, 2, 3]);
  const clip = g.read(7), detail = g.read(6, { priority: 'low' });
  await settle();
  check('a clip in the first load\'s last pack jumps nothing', g.asked, [0, 1, 2, 3]);
  await g.land(2);
  check('one lands, the next in order goes', g.asked, [0, 1, 2, 3, 4]);
  const own = g.read(9); await settle();
  check('a file read outside the first load goes at once', g.asked, [0, 1, 2, 3, 4, 9]);
  for (const p of [1, 3, 4, 9, 5, 6, 7]) await g.land(p);
  const got = await Promise.all([clip, detail, own]);
  check('each read gets its bytes', got.map(b => b.byteLength), [10, 10, 10]);
  check('each pack asked for once', [...g.asked].sort((a, b) => a - b), [0, 1, 2, 3, 4, 5, 6, 7, 9]);
  check('never more than 3, and 2 for reads outside the first load', g.stats.packsAtOnce, 4);

  g = await booted();
  await g.room('C', 1); await g.room('B', 0); await settle();
  for (const p of [1, 2, 3]) await g.land(p);
  check('a save continued in room B: its packs, then the next room\'s, then what is left of the first load', g.asked, [0, 1, 2, 3, 8, 9, 10]);
  const low = g.read(11, { priority: 'low' }); await settle();
  for (const p of [8, 9, 10]) await g.land(p);
  check('...and the first load\'s last packs come at the end', g.asked, [0, 1, 2, 3, 8, 9, 10, 11, 4, 5]);
  await g.land(11); await low;

  g = await booted();
  const many = [8, 9, 10, 11].map(p => g.read(p)); await settle();
  check('reads outside the first load: five packs at most', g.asked, [0, 1, 2, 3, 8, 9]);
  for (const p of [1, 2, 3, 8, 9, 10, 11]) await g.land(p);
  await Promise.all(many);

  g = await booted({ range: true });
  await g.read(5); await settle();
  check('a host with Range: no whole pack', g.stats.wholePacks, 0);
  console.log(failed ? `STATIC PACKS: ${failed} FAILURE(S)` : 'STATIC PACKS: PASS');
  process.exit(failed ? 1 : 0);
})().catch(e => { console.error('STATIC PACKS: FAIL', e); process.exit(1); });
