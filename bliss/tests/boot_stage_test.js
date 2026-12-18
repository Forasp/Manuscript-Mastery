#!/usr/bin/env node
// THE BOOT'S STAGES ARE OF THE WHOLE START ROOM (shell/rhi_lighting.js > bootScan; Node only, no GPU): frames run while the first
// meshes and materials still come, and the things that came first are not "the view": its stage ends when all of it is in.
//   node bliss/tests/boot_stage_test.js [--lighting <another rhi_lighting.js>]
'use strict';
const fs = require('fs');
const path = require('path');
const k = process.argv.indexOf('--lighting');
const src = fs.readFileSync(k > 0 ? process.argv[k + 1] : path.join(__dirname, '..', 'shell', 'rhi_lighting.js'), 'utf8').replace(/\r\n/g, '\n');
const cut = (from, to) => { const a = src.indexOf(from), b = src.indexOf(to, a); if (a < 0 || b < 0) throw new Error('not found: ' + from); return src.slice(a, b); };
const make = new Function('window', 'STREAM', 'MS', `
  const ST = { frame: 0 }, STAGE_MS = [10000, 20000], BOOT = { stage: 0, t0: 0, view: null, room: null, viewAt: 0, roomAt: 0 };
  const BlissWebGPU = { materialBaseIn: n => MS.get(n).state === 'resident', setBootFocus: () => {} };
  const bootStage = s => { BOOT.stage = s; };
  ${cut('  function bootScan(', "  // the page's long tasks while booting")}
  return { BOOT, scan(now, seen) { ST.frame += 8; bootScan(now, new Set(seen), new Set([...MS.keys()])); } };`);
let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };
{
  const STREAM = { bootDone: 0 }, MS = new Map([['door', { state: 'resident' }]]), b = make({}, STREAM, MS);
  b.scan(1000, ['door']); b.scan(1150, ['door']);
  check(b.BOOT.stage === 0, 'one thing in, the rest still coming: the first stage goes on');
  MS.set('wall', { state: 'loading' }); MS.set('desk', { state: 'loading' });
  STREAM.bootDone = 1200;
  b.scan(1300, ['door']);                                          // (the frame before may have been drawn without the rest)
  check(b.BOOT.stage === 0, "the boot's files just in: not judged on the frame before them");
  b.scan(1450, ['door', 'wall']);
  check(b.BOOT.stage === 0 && b.BOOT.view.length === 2 && b.BOOT.room.length === 3, 'then the view and the room are all that is there');
  MS.get('wall').state = 'resident'; b.scan(1600, ['door', 'wall']);
  check(b.BOOT.stage === 1, 'the view in: the second stage');
  MS.get('desk').state = 'resident'; b.scan(1750, ['door', 'wall']);
  check(b.BOOT.stage === 2, 'the room in: the last');
}
{
  const b = make({}, { bootDone: 0 }, new Map());
  b.scan(1000, []); b.scan(11100, []);
  check(b.BOOT.stage === 1, 'files that never come: the first stage ends by itself');
  b.scan(21100, []);
  check(b.BOOT.stage === 2, '...and the second');
}
{
  const b = make({ BLISS_EMBEDDED_ASSETS: {} }, { bootDone: 0 }, new Map([['door', { state: 'resident' }]]));
  b.scan(1000, ['door']); b.scan(1150, ['door']);
  check(b.BOOT.stage >= 1, 'a page that holds its files itself: at once');
}
console.log(bad ? `BOOT STAGES: ${bad} FAILED` : 'BOOT STAGES: PASS');
process.exit(bad ? 1 : 0);
