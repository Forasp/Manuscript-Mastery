#!/usr/bin/env node
// THE BIGGEST ON SCREEN FIRST (shell/game.html > meshOrder and streamRequest, shell/rhi_lighting.js > the asset queue,
// tools/publish_project.js > mesh_info, tools/export_static.js > a room's big things first; Node only, no GPU):
// within a priority the meshes nearest in their own radii are fetched first, a wall before the books on its shelves.
//   node bliss/tests/mesh_order_test.js [--shell <a folder with another game.html and rhi_lighting.js>]
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const k = process.argv.indexOf('--shell');
const shell = k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell');
const read = f => fs.readFileSync(f, 'utf8').replace(/\r\n/g, '\n');
const cut = (src, from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a + from.length); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };
const rl = read(path.join(shell, 'rhi_lighting.js')), page = read(path.join(shell, 'game.html'));
const publishSrc = read(path.join(__dirname, '..', 'tools', 'publish_project.js'));
const exportSrc = read(path.join(__dirname, '..', 'tools', 'export_static.js'));

let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
const tick = () => new Promise(r => setImmediate(r));

const make = new Function('fetch', 'meshInfo', `
  const BOOT = { stage: 2 }, DQ = { max: 6, waiting: [] }, gateShut = () => false, bootHolds = () => false;
  const decode = (kind, r) => r.value, decSlot = () => {}, imageType = () => '', decodeImageBytes = () => {};
  ${cut(rl, '  const makeQueue =', '  // DECODES APART FROM')}
  ${cut(rl, '  function tqPump(Q) {', '  function assetStats() {')}
  const BlissLighting = { fetchAsset, hurryAsset, loadMaterial: () => {}, invalidate: () => {} };
  const window = {}, PUB_BASE = '', MESHTEX = { key: new Map(), url: new Map(), used: new Map(), nameOf: [] }, meshIds = {};
  let tableMeshCache = {}, made = 0; const loadBmesh = () => made++;
  const STREAM = { idx: { mesh_info: meshInfo }, owned: new Set(), mats: new Set(), lods: new Map(), known: new Set(), state: new Map(), defs: new Map(), ahead: new Set(),
                   now: new Set(), bootDone: 1, retryMs: 30000, stats: { requested: 0, loaded: 0, failed: 0, late: 0 } };
  const fetchQ = (url, prio, label, kind, d) => BlissLighting.fetchAsset(url, prio, label, kind, d);
  ${cut(page, 'function meshOrder(name, units) {', '\n}\n')}\n}
  ${cut(page, 'function streamRequest(name, kind, prio', '\n}\n')}\n}
  return { STREAM, streamRequest, meshOrder };`);

(async () => {
  // 1. the page: radii from the index, the queue's order
  const info = { wall: [900, 4], shelf: [300, 1.5], book: [20, 0.12], cup: [10, 0.04] };
  const line = [];
  const P = make((url, o) => new Promise(r => line.push({ url: url.split('/').pop(), land: v => r({ ok: true, value: v || {} }) })), info);
  const S = P.STREAM, mesh = n => { S.known.add(n); S.owned.add(n); };
  check(P.meshOrder('wall', 8) === 2 && P.meshOrder('book', 1.2) === 10, 'how many of its own radii away: a wall 8 m off before a book 1.2 m off');
  check(P.meshOrder('cup', 2) === 40, 'a reach under 5 cm counts as 5 cm (a 1 cm band is not 5 times further back)');
  check(P.meshOrder('unsized', 3) === 3, 'a mesh the index does not size counts as 1 m');

  for (let i = 0; i < 8; i++) mesh('busy' + i);
  for (const n of ['wall', 'shelf', 'book', 'unsized']) mesh(n);
  for (let i = 0; i < 8; i++) P.streamRequest('busy' + i, 1, 0, 0);          // the queue full
  P.streamRequest('book', 1, 0, P.meshOrder('book', 1.2));                  // asked for first...
  P.streamRequest('unsized', 1, 0, P.meshOrder('unsized', 6));
  P.streamRequest('shelf', 1, 0, P.meshOrder('shelf', 3));
  P.streamRequest('wall', 1, 0, P.meshOrder('wall', 6));            // 1.5 radii; the shelf 2, the book 10
  await tick();
  line.slice(0, 8).forEach(x => x.land()); await tick();
  const order = line.slice(8).map(x => x.url.replace('.bmesh', ''));
  check(order.join() === 'wall,shelf,unsized,book', `within a priority, the biggest on screen first (${order.join(', ')})`);

  // 2. a waiting mesh the player comes much nearer to moves up; a small change does not stir the queue
  const line2 = [];
  const Q = make((url, o) => new Promise(r => line2.push({ url: url.split('/').pop(), land: v => r({ ok: true, value: v || {} }) })), info);
  for (const n of ['b0', 'b1', 'b2', 'b3', 'b4', 'b5', 'b6', 'b7', 'near', 'far']) { Q.STREAM.known.add(n); Q.STREAM.owned.add(n); }
  for (let i = 0; i < 8; i++) Q.streamRequest('b' + i, 1, 0, 0);
  Q.streamRequest('far', 1, 0, 20); Q.streamRequest('near', 1, 0, 30);
  Q.streamRequest('near', 1, 0, 2);                                          // walked up to it
  Q.streamRequest('far', 1, 0, 21);                                          // (a step: no change)
  await tick();
  line2.slice(0, 8).forEach(x => x.land()); await tick();
  check(line2.slice(8).map(x => x.url).join() === 'near.bmesh,far.bmesh', 'a waiting mesh walked up to moves ahead');
  check(Q.STREAM.state.get('1:far').d === 20, '...and a small change leaves its place alone');

  // 3. publish: mesh_info from the file, a pointer left out
  const reach = new Function('fs', cut(publishSrc, '  const meshReach = file => {', '\n  const meshInfo = {};') + '\nreturn meshReach;')(fs);
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'mesh-order-'));
  const vc = 3, buf = Buffer.alloc(20 + vc * 32 + 6 * 2);
  buf.writeUInt32LE(0x48534D42, 0); buf.writeUInt32LE(1, 4); buf.writeUInt32LE(vc, 8); buf.writeUInt32LE(6, 12); buf.writeUInt32LE(0, 16);
  [[0, 0, 0], [3, 0, 4], [-1, 2, 2]].forEach((v, i) => v.forEach((x, j) => buf.writeFloatLE(x, 20 + i * 32 + j * 4)));
  fs.writeFileSync(path.join(dir, 'm.bmesh'), buf);
  fs.writeFileSync(path.join(dir, 'p.bmesh'), 'version https://git-lfs.github.com/spec/v1\noid sha256:00\nsize 1\n');
  const m = reach(path.join(dir, 'm.bmesh'));
  check(m && m[1] === 5 && m[0] === 1, `a mesh's reach from its origin, and its KB (${JSON.stringify(m)})`);
  check(reach(path.join(dir, 'p.bmesh')) === null && reach(path.join(dir, 'gone.bmesh')) === null, 'a pointer or a missing file: left out');
  fs.rmSync(dir, { recursive: true, force: true });

  // 4. export: within a room, after its scenes and materials, the meshes by reach, the largest first
  const within = new Function('idx', cut(exportSrc, '    const meshInfo = idx.mesh_info || {};', '\n    const key = r =>') + '\nreturn within;')(
    { mesh_info: { wall: [900, 4], book: [20, 0.12], shelf: [300, 1.5] } });
  const files = ['published/assets/book.bmesh', 'published/assets/a.bmat', 'published/assets/wall.bmesh', 'published/assets/odd.bmesh', 'published/assets/shelf.bmesh'];
  const sorted = [...files].sort((a, c) => within(a) < within(c) ? -1 : 1).map(f => path.basename(f));
  check(sorted.join() === 'a.bmat,odd.bmesh,wall.bmesh,shelf.bmesh,book.bmesh', `a room's pack order (${sorted.join(', ')})`);

  console.log(bad ? `MESH ORDER: ${bad} FAILED` : 'MESH ORDER: PASS');
  process.exit(bad ? 1 : 0);
})().catch(e => { console.error('FAIL', e); process.exit(1); });
