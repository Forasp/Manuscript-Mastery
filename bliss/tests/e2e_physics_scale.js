// E2E: A THOUSAND BOOKS ON SHELVES, in the browser (Edge), the ADVANCED physics model at 30 Hz.
// (2026-11-26, design ruling: 200–1000 dynamic books a room; docs/physics.md ▸ Resting is free.)
//
// The engine alone, as the browser runs it (bliss.js + the op protocol, no shell, no renderer):
// four bookcases, twenty shelves, fifty books a shelf packed face to face, every one a rigid body
// placed asleep. It times the sim tick
//   1. at rest — every book asleep: what a library costs when nobody touches it;
//   2. while one book is pulled from between two others with the hold — and checks that only the
//      books it presses wake and that the shelf is asleep again once it is clear.
// Prints the step times (and the profiler's split of one tick); fails on a waking shelf.
//
//   BLISS_PORT=8311 node tests/e2e_physics_scale.js        (server: any web build, fixtures or not)
// A build without the hold exports (before 2026-11-26) gets part 1 only: the "before" number.
'use strict';
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');

const CASES = 4, SHELVES = 5, PER = 50, HZ = 30;

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });
  const fail = async msg => {
    console.error('FAIL: ' + msg + (errors.length ? '\n  page errors: ' + errors.slice(0, 5).join(' | ') : ''));
    try { await browser.close(); } catch (e) { /**/ }
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);

  // a blank page on the server's origin, then the engine and the op protocol it serves
  await page.route(BASE + '/__physics_scale.html', r => r.fulfill({ contentType: 'text/html', body: '<!doctype html><title>scale</title><body></body>' }));
  await page.goto(BASE + '/__physics_scale.html');
  await page.evaluate(() => new Promise((res, rej) => {
    window.Module = { print: () => {}, printErr: () => {}, onRuntimeInitialized: res };
    const a = document.createElement('script');
    a.src = '/scene_ops.js';
    a.onload = () => { const b = document.createElement('script'); b.src = '/bliss.js'; b.onerror = rej; document.head.appendChild(b); };
    a.onerror = rej;
    document.head.appendChild(a);
  }));
  ok(`${navigator_ua(await page.evaluate(() => navigator.userAgent))}: the engine is up`);

  const r = await page.evaluate(({ CASES, SHELVES, PER, HZ }) => {
    const M = Module;
    const cap = (n, v) => M.ccall('bliss_set_cap', 'number', ['string', 'number'], [n, v]);
    cap('entities', 16384); cap('colliders', 4096); cap('collider_pairs', 16384);
    if (!M._bliss_init_config(16, 256, 16, 4, 1) || !M._bliss_init()) return { err: 'engine init failed' };
    M._bliss_set_physics_model(1);
    M._bliss_set_sim_hz(HZ);
    const s = BlissOps.createSession(M, {});
    s.apply([{ op: 'scene.new', name: 'Library at scale' },
             { op: 'object.create', name: 'Floor', pos: [0, -0.05, 0], components: { Collider: { shape: 1, half_x: 10, half_y: 0.05, half_z: 10 } } }]);
    for (let c = 0; c < CASES; c++) {
      const cz = c * 1.2 - 1.8;
      const [{ id: kase }] = s.apply([{ op: 'object.create', name: 'Case ' + c }]);
      const ops = [];
      for (let sh = 0; sh < SHELVES; sh++) {
        const sy = 0.3 + sh * 0.4;
        ops.push({ op: 'object.create', parent: kase, name: `Board ${c}.${sh}`, pos: [0, sy, cz],
                   components: { Collider: { shape: 1, half_x: 1, half_y: 0.01, half_z: 0.15 } } });
        for (let k = 0; k < PER; k++)
          ops.push({ op: 'object.create', parent: kase, name: `Book ${c}.${sh}.${k}`,
                     pos: [(k - (PER - 1) / 2) * 0.03, sy + 0.12, cz],
                     components: { Collider: { shape: 1, half_x: 0.015, half_y: 0.11, half_z: 0.08 },
                                   RigidBody: { mass: 0.45, start_asleep: 1 } } });
      }
      s.apply(ops);
    }
    s.apply([{ op: 'scene.finish' }]);
    M._bliss_sim_reset();
    const books = [];
    for (let e = 0; e < M._bliss_high_index(); e++)
      if (M._bliss_object_alive(e) && UTF8ToString(M._bliss_object_name(e)).startsWith('Book ')) books.push(e);
    const dt = 1000 / HZ;
    const tick = () => {                            // exactly one sim tick, timed
      const t0 = M._bliss_current_tick(), a = performance.now();
      for (let i = 0; i < 8 && M._bliss_current_tick() === t0; i++) M._bliss_frame(dt);
      return (performance.now() - a) / Math.max(1, M._bliss_current_tick() - t0);
    };
    const stats = xs => { const v = xs.slice().sort((p, q) => p - q);
      return { avg: xs.reduce((p, q) => p + q, 0) / xs.length, p95: v[Math.floor(v.length * 0.95)], max: v[v.length - 1] }; };
    const awake = () => books.reduce((n, e) => n + (M._bliss_rb_asleep(e) ? 0 : 1), 0);
    for (let i = 0; i < 10; i++) tick();
    // 1. at rest
    const rest = [];
    for (let i = 0; i < 90; i++) rest.push(tick());
    M._bliss_set_profiling(1);
    tick();
    const prof = JSON.parse(UTF8ToString(M._bliss_stats_json())).prof || [];
    M._bliss_set_profiling(0);
    const zone = n => { const z = prof.find(p => p.name === n); return z ? z.ms : null; };
    const out = { books: books.length, rest: stats(rest), pairs: M._bliss_physics_stat(2),
                  split: { tick: zone('sim.tick'), physics: zone('sim.physics'), hash: zone('sim.hash') },
                  hold: typeof M._bliss_rb_hold_milli === 'function' };
    if (!out.hold) return out;
    // 2. the pull: the middle book of the first shelf, drawn straight out at 0.5 m/s
    const book = s.find('Book 0.0.25')[0];
    const p = [0, 1, 2].map(a => M._bliss_object_get_pos_milli(book, a));
    const g = [p[0], p[1], p[2] + 80];
    if (!M._bliss_rb_hold_milli(book, g[0], g[1], g[2], g[0], g[1], g[2])) return { err: 'the hold was refused' };
    const pull = [];
    let awake_max = 0;
    for (let t = 0; t < 45; t++) {
      if (t < 24) M._bliss_rb_hold_move_milli(book, g[0], g[1] + 5, g[2] + Math.round(500 * (t + 1) / HZ));
      pull.push(tick());
      awake_max = Math.max(awake_max, awake());
    }
    out.pull = stats(pull);
    out.awake_max = awake_max;
    out.awake_end = awake();
    return out;
  }, { CASES, SHELVES, PER, HZ });
  if (r.err) await fail(r.err);
  const f = x => x == null ? '-' : x.toFixed(3);
  console.log(`  ${r.books} books asleep at ${HZ} Hz: ${f(r.rest.avg)} ms/tick avg, ${f(r.rest.p95)} p95, ${f(r.rest.max)} max ` +
              `(one tick: sim ${f(r.split.tick)}, physics ${f(r.split.physics)}, hash ${f(r.split.hash)}); ${r.pairs} pairs made`);
  if (!r.hold) {
    ok('measured at rest only (this build has no hold exports)');
    await browser.close();
    process.exit(errors.length ? 1 : 0);
  }
  console.log(`  pulling one book from between two others: ${f(r.pull.avg)} ms/tick avg, ${f(r.pull.p95)} p95, ` +
              `${f(r.pull.max)} max; ${r.awake_max} awake at most, ${r.awake_end} at the end (the held one)`);
  if (r.books !== CASES * SHELVES * PER) await fail(`${r.books} books built`);
  if (r.pairs !== 0) await fail(`a sleeping library made ${r.pairs} pairs`);
  ok('a sleeping library makes no pairs');
  if (r.awake_max > 3) await fail(`pulling one book woke ${r.awake_max}`);
  ok(`pulling one book woke ${r.awake_max} (it and the two it pressed)`);
  if (r.awake_end !== 1) await fail(`${r.awake_end} awake once the book was clear (want only the held one)`);

  // 3. A WOKEN SHELF AND A WOKEN ROOM (2026-11-27): a scripted event wakes them, or a
  //    tremor pushes each book a little (a small, deterministic impulse); timed every tick until
  //    every book sleeps again.
  //    THE HARD CHECKS ARE THE WORK, which is deterministic: every case settles, inside its tick
  //    count; no tick solves more bodies than the settle budget; a second run does exactly the same
  //    work. THE CLOCK is checked on the 95th percentile tick against 1000/30 ms, not on the single
  //    worst one: a loaded machine (a sweep running beside this) slows every phase alike, and one
  //    tick over the line is the machine, not the physics. A case over it is measured once more
  //    before it fails; every tick's raw time is printed either way (2026-11-28).
  // BLISS_TICK_BUDGET_MS overrides the budget, to exercise the measure-again path (e.g. 5)
  const BUDGET_MS = Number(process.env.BLISS_TICK_BUDGET_MS) || 1000 / HZ;
  const SETTLE_MAX = { 'a shelf (100) woken': 12, 'a shelf (100) pushed': 90, 'a room (1000) woken': 12, 'a room (1000) pushed': 120 };
  const ready = await page.evaluate(({ CASES, SHELVES, PER, HZ }) => {
    const M = Module;
    if (typeof M._bliss_rb_impulse_milli !== 'function') return false;
    const s = BlissOps.createSession(M, {});
    const build = () => {
      s.apply([{ op: 'scene.new', name: 'Library at scale' },
               { op: 'object.create', name: 'Floor', pos: [0, -0.05, 0], components: { Collider: { shape: 1, half_x: 10, half_y: 0.05, half_z: 10 } } }]);
      for (let c = 0; c < CASES; c++) {
        const cz = c * 1.2 - 1.8;
        const [{ id: kase }] = s.apply([{ op: 'object.create', name: 'Case ' + c }]);
        const ops = [];
        for (let sh = 0; sh < SHELVES; sh++) {
          const sy = 0.3 + sh * 0.4;
          ops.push({ op: 'object.create', parent: kase, name: `Board ${c}.${sh}`, pos: [0, sy, cz],
                     components: { Collider: { shape: 1, half_x: 1, half_y: 0.01, half_z: 0.15 } } });
          for (let k = 0; k < PER; k++)
            ops.push({ op: 'object.create', parent: kase, name: `Book ${c}.${sh}.${k}`,
                       pos: [(k - (PER - 1) / 2) * 0.03, sy + 0.12, cz],
                       components: { Collider: { shape: 1, half_x: 0.015, half_y: 0.11, half_z: 0.08 },
                                     RigidBody: { mass: 0.45, start_asleep: 1 } } });
        }
        s.apply(ops);
      }
      s.apply([{ op: 'scene.finish' }]);
      M._bliss_sim_reset();
      const books = [];
      for (let e = 0; e < M._bliss_high_index(); e++)
        if (M._bliss_object_alive(e) && UTF8ToString(M._bliss_object_name(e)).startsWith('Book ')) books.push(e);
      return books;
    };
    const dt = 1000 / HZ;
    const tick = () => {
      const t0 = M._bliss_current_tick(), a = performance.now();
      for (let i = 0; i < 8 && M._bliss_current_tick() === t0; i++) M._bliss_frame(dt);
      return (performance.now() - a) / Math.max(1, M._bliss_current_tick() - t0);
    };
    window.__wakeCase = (name, count, push) => {
      const books = build();
      for (let i = 0; i < 5; i++) tick();
      let seed = 12345;
      const rnd = n => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) % n; };
      for (let i = 0; i < count; i++) {
        if (!push) { M._bliss_rb_wake(books[i]); continue; }
        const jx = rnd(61) - 30, jy = rnd(31), jz = rnd(61) - 30;
        M._bliss_rb_impulse_milli(books[i], jx, jy, jz);
      }
      const ms = [], work = [];
      let settle = -1, awake_max = 0;
      for (let t = 0; t < 600; t++) {
        ms.push(tick());
        work.push({ solved: M._bliss_physics_stat(1), contacts: M._bliss_physics_stat(4) });
        let awake = 0;
        for (const e of books) awake += M._bliss_rb_asleep(e) ? 0 : 1;
        awake_max = Math.max(awake_max, awake);
        if (awake === 0) { settle = t + 1; break; }
      }
      const v = ms.slice().sort((p, q) => p - q);
      // the slowest ticks, with the work each did (deterministic): a slow tick with ordinary work
      // was the machine, not the physics
      const slow = ms.map((m, i) => ({ m, ...work[i] })).sort((p, q) => q.m - p.m).slice(0, 3);
      const solved_max = Math.max(...work.map(x => x.solved)), contacts_max = Math.max(...work.map(x => x.contacts));
      return { name, avg: ms.reduce((p, q) => p + q, 0) / ms.length, p95: v[Math.min(v.length - 1, Math.floor(v.length * 0.95))],
               max: v[v.length - 1], ticks: ms.length, settle, awake_max, budget: M._bliss_physics_awake_budget(),
               slow, solved_max, contacts_max, ms, work: work.map(x => x.solved + ':' + x.contacts).join(',') };
    };
    return true;
  }, { CASES, SHELVES, PER, HZ });
  if (ready) {
    const show = (c, tag) => {
      console.log(`  ${c.name}${tag}: ${f(c.avg)} ms/tick avg, ${f(c.p95)} p95, ${f(c.max)} max over ${c.ticks} ticks; ` +
                  `${c.awake_max} awake at most, ${c.solved_max} solved in a tick at most; all asleep after ${c.settle} ticks ` +
                  `(settle budget ${c.budget}); slowest: ${c.slow.map(x => `${f(x.m)} ms (${x.solved} solved, ${x.contacts} contacts)`).join(', ')}`);
      console.log(`    raw ms: ${c.ms.map(x => x.toFixed(1)).join(' ')}`);
    };
    const run = (name, count, push) => page.evaluate(a => window.__wakeCase(...a), [name, count, push]);
    let slow_runs = 0;
    for (const [name, count, push] of [['a shelf (100) woken', 100, false], ['a shelf (100) pushed', 100, true],
                                       ['a room (1000) woken', 1000, false], ['a room (1000) pushed', 1000, true]]) {
      const c = await run(name, count, push);
      show(c, '');
      // the work: deterministic, so these never depend on the machine
      if (c.settle < 0) await fail(`${name}: did not settle in ${c.ticks} ticks`);
      if (c.settle > SETTLE_MAX[name]) await fail(`${name}: took ${c.settle} ticks to settle (at most ${SETTLE_MAX[name]})`);
      if (c.budget > 0 && c.solved_max > c.budget) await fail(`${name}: a tick solved ${c.solved_max} bodies (settle budget ${c.budget})`);
      // the clock: the 95th percentile tick, measured again once before it fails
      if (c.p95 > BUDGET_MS) {
        ++slow_runs;
        console.log(`    p95 ${f(c.p95)} ms is over ${f(BUDGET_MS)}: measuring "${name}" once more`);
        const again = await run(name, count, push);
        show(again, ' (again)');
        if (again.work !== c.work || again.settle !== c.settle) await fail(`${name}: the second run did different work`);
        if (again.p95 > BUDGET_MS) await fail(`${name}: the 95th percentile tick took ${f(again.p95)} ms twice (budget ${f(BUDGET_MS)})`);
      }
      if (c.max > BUDGET_MS) console.log(`    note: the single worst tick took ${f(c.max)} ms (over ${f(BUDGET_MS)}; not a failure on its own)`);
    }
    ok(`a woken shelf and a woken room settled inside their tick counts, never solving more than the settle budget; ` +
       `the 95th percentile tick is under ${f(BUDGET_MS)} ms${slow_runs ? ` (${slow_runs} case(s) measured twice)` : ''}`);
  }
  ok('once it was clear the shelf slept again; only the held book is awake');
  if (r.rest.avg > 5) await fail(`a sleeping library costs ${f(r.rest.avg)} ms a tick`);
  ok(`a sleeping library of ${r.books} books costs ${f(r.rest.avg)} ms a tick`);
  if (errors.length) await fail('page errors');
  console.log('  E2E physics at scale: ALL PASS');
  await browser.close();
})().catch(e => { console.error(e); process.exit(1); });

function navigator_ua(ua) { const m = / Edg\/([\d.]+)/.exec(ua); return m ? 'Edge ' + m[1] : 'browser'; }
