#!/usr/bin/env node
// ROOMS AHEAD (docs/lighting.md > Rooms ahead; Node only, no GPU): with lighting.near_rooms "first_sight" a material for a room
// near but not drawn loads its base maps alone, and the rest BY ITSELF when that room is drawn; near the texture budget nothing
// is started for such a room, and over it those go first. Without the setting a room near is loaded whole, as before.
//   node bliss/tests/near_rooms_test.js [--lighting <another rhi_lighting.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const k = process.argv.indexOf('--lighting');
const src = fs.readFileSync(k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell', 'rhi_lighting.js'), 'utf8').replace(/\r\n/g, '\n');
const cut = (from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };

// the loader itself (stream, msLoad, msRelease, the tiers, the budget), on a queue whose files come when the test says
const make = new Function('performance', 'G', `
  const MS = new Map(); const BOOT = { stage: 2 };
  const TQ = { stats: { requested: 0 }, active: 0, queue: [], sorted: true };
  ${cut('  const ST = {', '  // MIP RESIDENCY (2026-12-06')}
  ${cut('  const TIER_DIM', '  function loadMaterial(')}
  ${cut('  const mapPrio', '\n')}
  ${cut('  function tqSetPrio', '\n  }\n')}\n  }
  const popIn = () => {}, popWarm = () => {}, popPart = () => {}, bootScan = () => {}, tqPump = () => {}, meshTexBytes = () => 0;
  const tqRequest = (url, prio, label, kind, Q, d) => { const it = { url, prio, d, started: false, cancelled: false }; it.promise = new Promise(r => { it.land = () => r({}); });
    it.cancel = () => { if (!it.started) it.cancelled = true; }; G.asked.push(it); return it; };
  const BlissWebGPU = { texBytes: () => G.bytes, materialBytes: () => 10, materialReady: () => true, materialBaseIn: n => G.base.has(n),
    setMaterial: (name, def, images, opts) => { G.set.push({ name, maps: images ? Object.keys(images).filter(s => images[s]) : null, keep: !!(opts && opts.keep) });
      if (images && images.base) images.base.then(() => G.base.add(name)); if (!images) G.base.delete(name); } };
  ${cut('  function msLoad(', '  // Called by the shells once a frame')}
  ${cut('  function stream(Module, tableStr) {', "  // the streamed meshes' own textures")}
  const add = (name, extra) => MS.set(name, { name, def: { base_map: name + '_base', normal_map: name + '_n', orm_map: name + '_o', emissive_map: name + '_e', ...extra },
    urlFor: f => f, state: 'cold', items: [], prio: Infinity, lastWanted: -1e12, lastDrawn: -1e12, firstSight: false, now: Infinity, pinned: false });
  return { ST, MS, stream, add };`);
const world = firstSight => {
  let now = 1000; const G = { asked: [], set: [], base: new Set(), bytes: 0 };
  const L = make({ now: () => now }, G);
  L.ST.firstSight = firstSight; L.ST.budget = 1000; L.ST.bootDone = 1;
  const names = []; let wants = [];
  const M = { HEAP32: new Int32Array(64), HEAPF32: new Float32Array(64), _bliss_render_material_wants: () => { M.HEAP32[0] = wants.length;
      wants.forEach(([n, p, d], i) => { let x = names.indexOf(n); if (x < 0) x = names.push(n) - 1; M.HEAP32[1 + 2 * i] = x; M.HEAP32[2 + 2 * i] = p; M.HEAPF32[32 + i] = d; }); return 0; },
    _bliss_render_material_dist: () => 32 * 4 };
  const look = async (w, ms = 200) => { wants = w; now += ms; for (let i = 0; i < 8; i++) L.stream(M, i => names[i]); await new Promise(r => setImmediate(r)); };
  const land = async () => { for (const it of G.asked) if (!it.cancelled && !it.landed) { it.started = it.landed = true; it.land(); } await new Promise(r => setImmediate(r)); };
  return { G, L, look, land, set: () => G.set.splice(0) };
};
let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
const is = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const WHOLE = ['base', 'normal', 'orm', 'emissive'];

(async () => {
  {
    const w = world(true); w.L.add('wall');
    await w.look([['wall', 1, 250]]);
    let s = w.set();
    check(s.length === 1 && is(s[0].maps, ['base']), 'a room ahead: the base map alone');
    check(w.G.asked.length === 1 && w.G.asked[0].prio >= 1, '...behind everything the drawn rooms want');
    await w.land(); await w.look([['wall', 1, 250]]);
    check(w.set().length === 0, '...and nothing more while it is only ahead');
    await w.look([['wall', 0, 3]]);
    s = w.set();
    check(s.length === 1 && is(s[0].maps, WHOLE) && s[0].keep, 'drawn: all its maps start by themselves, the base map kept meanwhile');
    await w.land(); await w.look([['wall', 0, 3]]);
    check(w.set().length === 0, '...once');
    await w.look([['wall', 1, 250]], 1000);
    check(w.set().length === 0, 'left: whole for a while');
    await w.look([['wall', 1, 250]], 40000); await w.look([['wall', 1, 250]]);
    s = w.set();
    check(s.length === 2 && s[0].maps === null && is(s[1].maps, ['base']), '...then its base map alone again');
  }
  {
    const w = world(true); w.L.add('wall');
    await w.look([['wall', 2, 250]]); await w.look([['wall', 1, 250]]);
    check(w.G.asked[0].prio === 1, 'the likelier a room becomes, the sooner its maps');
    await w.look([['wall', 0, 3]]);
    check(is(w.set().pop().maps, WHOLE), 'walked into before its base map came: all of it is asked for');
  }
  {
    const w = world(true); w.L.add('wall'); w.L.add('roof'); w.L.add('floor');
    w.G.bytes = 900;
    await w.look([['floor', 0, 2], ['wall', 1, 250]]);
    check(is(w.set().map(x => x.name), ['floor']), 'the textures near the budget: nothing started for a room ahead');
    w.G.bytes = 100; await w.look([['floor', 0, 2], ['wall', 1, 250], ['roof', 2, 250]]); await w.land(); w.set();
    w.G.bytes = 1005; await w.look([['floor', 0, 2], ['wall', 1, 250], ['roof', 2, 250]]);
    const s = w.set();
    check(s.length && s[0].name === 'roof' && s[0].maps === null && !s.some(x => x.name === 'floor'), 'over it: the room named last goes first, and nothing drawn');
  }
  {
    const w = world(true); w.L.add('spine', { regions: ['band'] }); w.L.add('cover', { regions: ['band'] }); w.L.add('band');
    await w.look([['spine', 1, 250], ['cover', 0, 2]]);
    const s = w.set().filter(x => x.name === 'band').pop();
    check(s && is(s.maps, WHOLE), 'a region shared by a room ahead and a drawn one: whole');
  }
  {
    const w = world(false); w.L.add('wall');
    await w.look([['wall', 1, 250]]);
    check(is(w.set()[0].maps, WHOLE), 'without the setting: a room near loads whole, as before');
  }
  console.log(bad ? `NEAR ROOMS: ${bad} FAILED` : 'NEAR ROOMS: PASS');
  process.exit(bad ? 1 : 0);
})().catch(e => { console.error('FAIL', e); process.exit(1); });
