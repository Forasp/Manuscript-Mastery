#!/usr/bin/env node
// ONLY WHAT THE WAIT IS FOR (shell/rhi_lighting.js > holdExtras, shell/static_fetch.js > nextPacks, shell/bliss_audio.js;
// Node only, no GPU, no browser): while the drawn rooms' own files are coming (what the title and a door's black wait for),
// the line carries only those; the rest goes once they are in. Counts the bytes on the line before the wait ends.
//   node bliss/tests/wait_only_test.js [--shell <a folder with another rhi_lighting.js, static_fetch.js and bliss_audio.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const k = process.argv.indexOf('--shell');
const shell = k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell');
const read = f => fs.readFileSync(path.join(shell, f), 'utf8').replace(/\r\n/g, '\n');
const cut = (src, from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a + from.length); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };
const rl = read('rhi_lighting.js'), sf = read('static_fetch.js'), au = read('bliss_audio.js');

let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
const tick = () => new Promise(r => setImmediate(r));
const sleep = ms => new Promise(r => setTimeout(r, ms));

(async () => {
  // 1. THE QUEUES: a room ahead's meshes and the drawn room's detail maps wait for the drawn room's meshes and base maps
  const win = { events: [] };
  globalThis.dispatchEvent = e => win.events.push(e.type);           // (the page's window, which rhi_lighting.js tells)
  const make = new Function('fetch', 'window', `
    const BOOT = { stage: 2 }, DQ = { max: 6, waiting: [] }, gateShut = () => false, bootHolds = () => false;
    const decode = (kind, r) => r.value, imageType = () => '', decodeImageBytes = () => ({});
    const decSlot = (it, fn) => Promise.resolve(fn());
    ${cut(rl, '  const makeQueue =', '  // DECODES APART FROM')}
    ${cut(rl, '  function tqPump(Q) {', '  function assetStats() {')}
    return { fetchAsset, map: (url, prio) => tqRequest(url, prio, url, 'bitmap', TQ).promise, holdExtras };`);
  const line = [];
  const land = url => { const x = line.find(l => l.url === url); x.land(); };
  const Q = make(url => new Promise(r => line.push({ url, land: () => r({ ok: true, headers: { get: () => null }, value: new ArrayBuffer(10),
                                                                         arrayBuffer: () => Promise.resolve(new ArrayBuffer(10)) }) })), win);
  Q.fetchAsset('wall.bmesh', 0, 'wall', 'buffer');
  Q.fetchAsset('desk.bmesh', 0, 'desk', 'buffer');
  Q.fetchAsset('ahead.bmesh', 2, 'ahead', 'buffer');                  // a room ahead
  Q.map('wall_base.png', 0); Q.map('wall_normal.png', 0.5);           // the drawn room's base and detail maps
  await tick();
  check(line.map(l => l.url).sort().join() === 'desk.bmesh,wall.bmesh,wall_base.png', `while the wait is on, only its files go out (${line.map(l => l.url).join(', ')})`);
  check(Q.holdExtras() === true, '...and the rest is held');
  land('wall.bmesh'); land('desk.bmesh'); await tick(); await tick();
  check(!line.some(l => l.url === 'ahead.bmesh'), 'a base map still on its way: still held');
  land('wall_base.png'); await tick(); await tick();
  check(!line.some(l => l.url === 'ahead.bmesh'), 'just landed: held a moment more (the next look may ask for more)');
  await sleep(400); await tick();
  check(line.some(l => l.url === 'ahead.bmesh') && line.some(l => l.url === 'wall_normal.png'), 'then the rest goes on by itself');
  check(win.events.includes('bliss:extras-free'), "...and the packs and sounds are told ('bliss:extras-free')");

  // ...in ordinary play nothing is held (the rooms ahead keep coming while the player walks); a wait the game asks for is
  await sleep(400);
  const n0 = line.length;
  Q.fetchAsset('shelf.bmesh', 0, 'shelf', 'buffer'); Q.fetchAsset('ahead2.bmesh', 2, 'ahead2', 'buffer');
  await tick();
  check(line.length === n0 + 2, 'in play, with no wait asked: a room ahead goes beside the room\'s own files');
  globalThis.Module = { _bliss_regions_asked: () => 1 };             // the title's hold, or a door's black, asks
  Q.fetchAsset('lamp.bmesh', 0, 'lamp', 'buffer'); Q.fetchAsset('ahead3.bmesh', 2, 'ahead3', 'buffer');
  await tick();
  check(line.some(l => l.url === 'lamp.bmesh') && !line.some(l => l.url === 'ahead3.bmesh'), 'a wait asked: the room ahead waits again');
  globalThis.Module = { _bliss_regions_asked: () => 0 };             // the wait is over
  await sleep(400); await tick();
  check(line.some(l => l.url === 'ahead3.bmesh'), '...and goes once the wait is over, whatever is still on its way');
  delete globalThis.Module;

  // 2. THE LINE (static_fetch, a host without Range): only the packs a waited-for file is read from
  const MB = 1048576, sizes = [2 * MB, 3 * MB, 14 * MB, 9 * MB];          // 0, 1: the room's first sight; 2, 3: its detail maps
  const files = { 'assets/wall.bmesh': [0, 0, 1000, 0, ''], 'assets/wall_base.png': [1, 0, 2000, 0, ''],
                  'assets/wall_normal.png': [2, 0, 3000, 0, ''], 'assets/wall_orm.png': [3, 0, 3000, 0, ''] };
  const dirJson = { version: 3, packs: ['data/a.pack', 'data/b.pack', 'data/c.pack', 'data/d.pack'], sizes, files,
                    rooms: { Hall: [[0, 0, 1000], [1, 0, 2000], [2, 0, 3000], [3, 0, 3000]] } };
  const wire = [];
  const listeners = {};
  let hold = true;
  const g = { console, performance, setTimeout, clearTimeout, URL, Response, Blob, Promise, Map, Set, Math, JSON, Array, Object, Error,
              Uint8Array, ArrayBuffer, Number, String, decodeURIComponent,
              CustomEvent: class { constructor(t, o) { this.type = t; this.detail = o && o.detail; } },
              document: { baseURI: 'https://game.test/' },
              addEventListener: (t, f) => { (listeners[t] = listeners[t] || []).push(f); },
              dispatchEvent: e => { for (const f of listeners[e.type] || []) f(e); },
              BLISS_STATIC: { dir: 'data/dir.json', packs: dirJson.packs, range: false },
              BLISS_HOLD_EXTRAS: () => hold,
              fetch: async (url) => {
                const u = String(url);
                if (u.endsWith('dir.json')) return new Response(JSON.stringify(dirJson), { status: 200 });
                const p = dirJson.packs.findIndex(n => u.endsWith(n));
                wire.push(p);
                return new Response(new Uint8Array(sizes[p]), { status: 200 });
              } };
  g.window = g; g.globalThis = g;
  vm.createContext(g);
  vm.runInContext(sf, g);
  const api = g.BLISS_STATIC_API;
  await api.prefetch('Hall', 0);                                       // the drawn room's whole block, as boot asks
  await sleep(20);
  check(wire.length === 0, 'the room block is asked for, and held');
  const r1 = await g.fetch('https://game.test/assets/wall.bmesh');     // what the title waits for, read
  const r2 = await g.fetch('https://game.test/assets/wall_base.png');
  await sleep(20);
  const before = wire.reduce((s, p) => s + sizes[p], 0);
  check(r1.ok && r2.ok && wire.slice().sort().join() === '0,1', `before the wait ends the line carried only the packs read from: ${wire.join(', ')} (${before / MB} MB of ${sizes.reduce((a, b) => a + b) / MB})`);
  check(api.stats.packsHeld === 4, `every pack of the block waited until a read asked for it or the wait ended (${api.stats.packsHeld})`);
  const lineLog = api.lineLog();
  check(lineLog.length === 2 && lineLog.every(x => x[4] === 'whole'), 'the line log says so too');
  hold = false; g.dispatchEvent({ type: 'bliss:extras-free' });         // the wait is over
  await sleep(50);
  check(wire.slice().sort().join() === '0,1,2,3', `then the rest of the block comes (${wire.join(', ')})`);

  // 3. SOUNDS: a clip not wanted now waits
  const au0 = new Function('window', 'fetch', `${cut(au, 'const AUDIO_FETCHES', 'function audioFetchStats()')}
    return { AQ_AUDIO, audioFetchQueued, audioFetchPump };`);
  const asked = [];
  let ahold = true;
  const A = au0({ BLISS_HOLD_EXTRAS: () => ahold, addEventListener() {} }, url => { asked.push(url); return new Promise(() => {}); });
  A.audioFetchQueued('title_music', ['title.ogg'], 0); A.audioFetchQueued('next_room_bed', ['bed.ogg'], 2);
  await tick(); await tick();
  check(asked.join() === 'title.ogg', `a clip wanted now goes, the others wait (${asked.join(', ')})`);
  ahold = false; A.audioFetchPump(); await tick();
  check(asked.includes('bed.ogg'), '...until the wait is over');

  console.log(bad ? `WAIT ONLY: ${bad} FAILED` : 'WAIT ONLY: PASS');
  process.exit(bad ? 1 : 0);
})().catch(e => { console.error('FAIL', e); process.exit(1); });
