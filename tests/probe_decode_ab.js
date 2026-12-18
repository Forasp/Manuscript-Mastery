#!/usr/bin/env node
// PROBE: WHAT THE DECODE WORKER TAKES OFF THE MAIN THREAD, counted and attributed (bliss/tests/lib/frame_split.js).
//
// Fresh page loads, A and B interleaved (A B, B A, A B ...), each timed from the moment the graphics are chosen:
//   A  ?decodeworker=0   maps decoded on the page
//   B  (as shipped)      maps decoded in the worker
// Each load is timed over two stretches: the boot (until the play has run 6 s) and a cold room (the keeper sent to
// --room, then --secs standing there). For each: per frame, the main thread's busy ms split into its parts (decode
// calls on the page, the worker's replies, texture uploads, promise callbacks and the browser's other tasks from the
// trace, garbage), the counts (decodes, uploads and their KB, worker replies), and the page's own decode figures.
// Frame times are not the measure: the work is. The machine need not be quiet.
//   node tests/probe_decode_ab.js --web build/web/bliss [--no-publish] [--rounds 3] [--secs 12] [--room "Reading Room"] [--out dir]
// BLISS_HIGH_PERF_GPU=1 asks for the discrete GPU. Writes dir/ab-<n>-<A|B>.json (the records) and dir/ab.txt.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const FS = require('../bliss/tests/lib/frame_split.js');
const { game, OP } = L;
{
  const c = require('playwright').chromium, ch = c._channel, EXTRA = ['--enable-precise-memory-info'].concat(process.env.BLISS_HIGH_PERF_GPU === '1' ? ['--force_high_performance_gpu'] : []);
  c._channel = new Proxy(ch, { get(t, k) { const v = Reflect.get(t, k); return k === 'launch' ? (q, ...rest) => v.call(t, Object.assign({}, q, { args: [...((q && q.args) || []), ...EXTRA] }), ...rest) : v; } });
}
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const ROUNDS = +L.arg('rounds', '3'), SECS = +L.arg('secs', '12'), ROOM = L.arg('room', 'Reading Room');
const OUT = path.resolve(L.arg('out', path.join(L.ROOT, 'build', 'decode-ab')));
const r = L.reporter();

// the parts that are the decode's and the upload's on the main thread
const DECODE = n => /^decode: on the page|^worker replies/.test(n);
const UPLOAD = n => /^GPU: texture uploads|^upload: /.test(n);
const OTHER = n => /^the main thread's other tasks/.test(n);
const sumOf = (part, test) => Object.keys(part).filter(test).reduce((s, n) => s + part[n], 0);

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB), b = await L.launch(L.edge());
  const runs = [];
  try {
    for (let k = 0; k < ROUNDS * 2; k++) {
      const round = k >> 1, which = (round % 2 === 0) === (k % 2 === 0) ? 'A' : 'B';
      const ctx = await b.newContext({ viewport: { width: 1280, height: 720 } });
      await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
      await ctx.addInitScript(() => { Object.defineProperty(Document.prototype, 'pointerLockElement', { get() { return window.__lk ? document.querySelector('canvas') : null; }, configurable: true }); });
      await ctx.addInitScript(FS.install);
      const p = await ctx.newPage();
      p.on('pageerror', e => r.fail(`${which} ${round + 1}: page error: ` + e.message.slice(0, 200)));
      try {
        await FS.traceStart(b, p);
        await p.goto(srv.base + '/game.html?nolock=1&gfxbench=0' + (which === 'A' ? '&decodeworker=0' : ''));
        await FS.start(p, [], [['decoded in the worker', "(typeof BlissLighting !== 'undefined' && BlissLighting.streamStats && (BlissLighting.streamStats().imagePath || {}).worker || {}).done || 0"]]);
        await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 60, null, { timeout: 240000 });
        await p.waitForTimeout(6000);
        const bootEnd = await p.evaluate(() => __fs.n);
        const pl = (await game.ids(p, ['Librarian'])).Librarian, room = (await game.ids(p, ['Room: ' + ROOM]))['Room: ' + ROOM];
        if (!(room > 0)) { r.fail(`no room "${ROOM}"`); break; }
        const at = await game.where(p, room);
        await game.cmd(p, OP.GOTO, pl, Math.round(at[0] * 1000), Math.round((at[1] > 2 ? at[1] : 0) * 1000) + 50, Math.round(at[2] * 1000));
        await p.waitForTimeout(SECS * 1000);
        const img = await p.evaluate(() => { const s = typeof BlissLighting !== 'undefined' && BlissLighting.streamStats ? BlissLighting.streamStats() : {}; return s.imagePath || null; });
        const rec = await FS.stop(p); await FS.traceStop(b, rec);
        fs.writeFileSync(path.join(OUT, `ab-${round + 1}-${which}.json`), JSON.stringify(rec));
        const st = FS.attribute(rec, [[`${which}${round + 1} boot`, 1, bootEnd], [`${which}${round + 1} room`, bootEnd, rec.frames.length]]);
        const w = img && img.worker;
        if (!w) r.fail(`${which} ${round + 1}: this build has no decode worker figures (streamStats().imagePath.worker)`);
        else if (which === 'B' && !(w.on && w.up && w.done > 0)) r.fail(`B ${round + 1}: the worker was not used: ${JSON.stringify(w)}`);
        else if (which === 'A' && (w.on || w.done > 0)) r.fail(`A ${round + 1}: the worker was on: ${JSON.stringify(w)}`);
        else r.ok(`${which} ${round + 1}: worker ${w.on ? `on, ${w.done} decoded, ${w.ms} ms in it` : 'off'}; maps: ${img.pixels} pixels, ${img.yuv} yuv, ${img.bitmaps} bitmaps`);
        runs.push({ which, round, st, img });
        console.log(FS.attributeText(st, `${which}, round ${round + 1}`) + '\n');
      } finally { await ctx.close().catch(() => {}); }
    }
    // A against B: each stretch's figures, every run and the mean
    const L2 = [];
    for (const stretch of [0, 1]) {
      L2.push(stretch ? `THE COLD ROOM (${SECS} s there)` : 'THE BOOT (to 6 s of play)');
      const row = (name, get, d = 2) => {
        const v = { A: [], B: [] };
        for (const q of runs) v[q.which].push(get(q.st[stretch]));
        const m = a => a.reduce((s, x) => s + x, 0) / (a.length || 1);
        L2.push('  ' + name.padEnd(46) + ['A', 'B'].map(k => `${k} ${m(v[k]).toFixed(d).padStart(8)} [${v[k].map(x => x.toFixed(d)).join(' ')}]`).join('   '));
      };
      row('main thread busy, ms per frame', s => s.busy.mean);
      row('  95th percentile', s => s.busy.p95);
      row('decode on the page + worker replies, ms/frame', s => sumOf(s.part, DECODE), 3);
      row('texture uploads, ms/frame', s => sumOf(s.part, UPLOAD), 3);
      row("other tasks (promise callbacks...), ms/frame", s => sumOf(s.part, OTHER), 3);
      row('garbage collection, ms/frame', s => s.part['garbage collection'] || 0, 3);
      row('decode, upload, other, garbage: ms in all', s => (sumOf(s.part, DECODE) + sumOf(s.part, UPLOAD) + sumOf(s.part, OTHER) + (s.part['garbage collection'] || 0)) * s.frames, 0);
      row('decodes on the page (calls)', s => s.counts.decodes, 0);
      row('worker replies', s => s.counts.workerMsgs, 0);
      row('decoded in the worker', s => s.counts['decoded in the worker'] || 0, 0);
      row('texture uploads', s => s.counts.uploads, 0);
      row('upload KB', s => s.counts.bytes / 1024, 0);
      row('frames', s => s.frames, 0);
    }
    const sum = L2.join('\n');
    console.log('A (on the page) AGAINST B (the worker), per run in brackets\n' + sum);
    fs.writeFileSync(path.join(OUT, 'ab.txt'), sum + '\n');
    runs.length === ROUNDS * 2 ? r.ok(`${runs.length} loads timed, A and B interleaved`) : r.fail(`only ${runs.length} of ${ROUNDS * 2} loads timed`);
  } finally { await b.close().catch(() => {}); srv.stop(); }
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
