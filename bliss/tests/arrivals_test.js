#!/usr/bin/env node
// WHAT ARRIVED, IN ORDER (shell/rhi_lighting.js > arrivals, shell/static_fetch.js > lineLog; Node only, no GPU): each file
// as it lands, with its bytes and priority, and every pack or span the line carried.
//   node bliss/tests/arrivals_test.js [--shell <a folder with another rhi_lighting.js and static_fetch.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const k = process.argv.indexOf('--shell');
const shell = k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell');
const read = f => fs.readFileSync(path.join(shell, f), 'utf8').replace(/\r\n/g, '\n');
const cut = (src, from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a + from.length); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };
const rl = read('rhi_lighting.js'), sf = read('static_fetch.js');

let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
const tick = () => new Promise(r => setImmediate(r));

const make = new Function('fetch', `
  const BOOT = { stage: 2 }, DQ = { max: 6, waiting: [] }, gateShut = () => false, bootHolds = () => false;
  const decode = (kind, r) => r.value, decSlot = () => {}, imageType = () => '', decodeImageBytes = () => {};
  ${cut(rl, '  const makeQueue =', '  // DECODES APART FROM')}
  ${cut(rl, '  function tqPump(Q) {', '  function assetStats() {')}
  return { fetchAsset, arrivals: () => ARRIVALS.slice() };`);

(async () => {
  const line = [];
  const Q = make(url => new Promise(r => line.push({ url, land: v => r({ ok: true, headers: { get: () => null }, value: v }) })));
  const a = Q.fetchAsset('assets/wall.bmesh', 0, 'wall.bmesh', 'buffer');
  const b = Q.fetchAsset('assets/book.bmesh', 0, 'book.bmesh', 'buffer');
  await tick();
  line[1].land(new ArrayBuffer(300)); await tick();
  line[0].land(new ArrayBuffer(9000)); await tick(); await a; await b;
  const got = Q.arrivals();
  check(got.length === 2 && got[0][2] === 'book.bmesh' && got[1][2] === 'wall.bmesh', 'in the order they landed');
  check(got[0][1] === 'asset' && got[0][3] === 300 && got[0][4] === 0 && got[1][3] === 9000 && got[1][4] === 0,
        `queue, bytes and priority (${JSON.stringify(got.map(x => x.slice(1, 5)))})`);
  check(got.every(x => typeof x[0] === 'number' && typeof x[5] === 'number' && x[5] <= x[0]), 'the time it landed, and the time it was asked for');

  check(/lineLog: \(\) => LINE\.slice\(\)/.test(sf) && (sf.match(/line\(t0, /g) || []).length === 3,
        "static_fetch logs every whole pack, span and healed pack it fetched (BLISS_STATIC_API.lineLog)");
  console.log(bad ? `ARRIVALS: ${bad} FAILED` : 'ARRIVALS: PASS');
  process.exit(bad ? 1 : 0);
})().catch(e => { console.error('FAIL', e); process.exit(1); });
