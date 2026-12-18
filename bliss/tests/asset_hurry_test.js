#!/usr/bin/env node
// A ROOM AHEAD, WALKED INTO WHILE ITS FILES STILL WAIT (shell/game.html > streamRequest, shell/rhi_lighting.js > the asset queue;
// Node only, no GPU): they move up in the queue, with a mesh's levels of detail and a material's regions; those under way go on.
//   node bliss/tests/asset_hurry_test.js [--shell <a folder with another game.html and rhi_lighting.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const k = process.argv.indexOf('--shell');
const read = f => fs.readFileSync(path.join(k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell'), f), 'utf8').replace(/\r\n/g, '\n');
const cut = (src, from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a + from.length); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };
const rl = read('rhi_lighting.js'), page = read('game.html');

const make = new Function('fetch', `
  const BOOT = { stage: 2 }, DQ = { max: 6, waiting: [] }, gateShut = () => false, bootHolds = () => false;
  const decode = (kind, r) => r.value, decSlot = () => {}, imageType = () => '', decodeImageBytes = () => {};
  ${cut(rl, '  const makeQueue =', '  // DECODES APART FROM')}
  ${cut(rl, '  function tqPump(Q) {', '  function assetStats() {')}
  const BlissLighting = { fetchAsset, hurryAsset: typeof hurryAsset === 'function' ? hurryAsset : undefined, loadMaterial: () => {}, invalidate: () => {} };
  const window = {}, PUB_BASE = '', MESHTEX = { key: new Map(), url: new Map(), used: new Map(), nameOf: [] }, meshIds = {};
  let tableMeshCache = {}, made = 0; const loadBmesh = () => made++;
  const STREAM = { idx: {}, owned: new Set(), mats: new Set(), lods: new Map(), known: new Set(), state: new Map(), defs: new Map(), ahead: new Set(),
                   now: new Set(), bootDone: 1, retryMs: 30000, stats: { requested: 0, loaded: 0, failed: 0, late: 0 } };
  const fetchQ = (url, prio, label, kind, d) => BlissLighting.fetchAsset(url, prio, label, kind, d);
  ${cut(page, 'function streamRequest(name, kind, prio', '\n}\n')}\n}
  return { STREAM, streamRequest };`);
const tick = () => new Promise(r => setImmediate(r));
let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };

(async () => {
  const line = [];                                                    // the fetches begun, in order; each lands when told
  const P = make((url, o) => new Promise(r => line.push({ url: url.split('/').pop(), low: !!(o && o.priority === 'low'), land: v => r({ ok: true, value: v || {} }) })));
  const S = P.STREAM, mesh = n => { S.known.add(n); S.owned.add(n); };
  for (let i = 0; i < 12; i++) mesh('first' + i);
  for (const n of ['desk', 'desk_LOD1', 'lamp']) mesh(n);
  S.lods.set('desk', ['desk_LOD1']);
  for (const m of ['spine', 'band']) S.mats.add(m);

  for (let i = 0; i < 12; i++) P.streamRequest('first' + i, 1, 2);    // the room named first; then the second
  P.streamRequest('desk', 1, 3); P.streamRequest('lamp', 1, 3); P.streamRequest('spine', 0, 3);
  await tick();
  check(line.length === 8 && line.every(x => /^first/.test(x.url)), 'two rooms ahead, the queue full of the first one');

  P.streamRequest('desk', 1, 0); P.streamRequest('spine', 0, 0);      // through the second door
  line.slice(0, 4).forEach(x => x.land()); await tick();
  const next = line.slice(8, 12).map(x => x.url);
  check(['desk.bmesh', 'desk_LOD1.bmesh', 'spine.bmat'].every(u => next.slice(0, 3).includes(u)), 'the room walked into comes next, its levels of detail with it');
  check(line.slice(8, 11).every(x => !x.low), '...no longer at low priority on the network');
  check(next.length === 3, '...and nothing of a room ahead beside them while they come (rhi_lighting.js > holdExtras)');
  check(line.filter(x => x.url === 'desk.bmesh').length === 1, 'nothing is asked for twice');

  line.find(x => x.url === 'spine.bmat').land({ regions: ['band'] }); await tick();
  check(line[line.length - 1].url === 'band.bmat' && !line[line.length - 1].low, "a region its material names comes at the material's new priority");
  for (const u of ['desk.bmesh', 'desk_LOD1.bmesh', 'band.bmat']) line.find(x => x.url === u).land();
  await tick(); await new Promise(r => setTimeout(r, 400)); await tick();
  const begun = line.length;
  check(/^first/.test(line[begun - 1].url), 'once they are in, the first room goes on');
  P.streamRequest('lamp', 1, 5); line[4].land(); await tick();
  check(line[line.length - 1].url === 'lamp.bmesh' && line.filter(x => /^first/.test(x.url)).length === 12,
        'a worse priority changes nothing: the lamp still comes after the whole first room');
  console.log(bad ? `ASSET HURRY: ${bad} FAILED` : 'ASSET HURRY: PASS');
  process.exit(bad ? 1 : 0);
})().catch(e => { console.error('FAIL', e); process.exit(1); });
