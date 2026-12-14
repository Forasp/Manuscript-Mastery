// STAIR PROBE (fp-art-ui, 2026-12-13; FP-4: a candlestick dropped on a stair stood sunk in a step, its feet out of the
// riser). Read-only: the game booted as e2e_boot does (headless Edge, the pointer-lock stub, ?nolock=1, title skipped),
// then on the Vestibule's first grand stair (Stair_Grand_3m: 18 treads of 0.30 m, 3 m rise, climbing along the ramp's
// side of the stair):
//   1. DROPS: the first Short Key volume picked up, the keeper set on a step facing up the flight, the book set down where
//      it floats (OP_PLACE -1), at three steps. After it settles: the step under it, that tread's top, and the book's
//      lowest corner (its collider box, turned as it lies). PASS when every drop's lowest corner is no more than 1.5 cm
//      under its tread (the old wedge left a thing up to half a riser, ~8 cm, under the front of a tread) and none ended
//      off the flight above the floor.
//   2. THE CLIMB: the keeper at the foot, turned up the flight, W held through the real input path; the body's height
//      every frame. PASS when it reaches the top (within 0.3 m of 3 m) and no frame steps it up more than 6 cm: the
//      ramp's toe (author_slice.ramp_toe) carries its slope down to the floor, so there is no lip at the foot, and a
//      tread is 16.7 cm (the keeper's queries walk the ramp, never the treads). Each lift over 6 cm is logged with where
//      it happened along the flight: one at the foot is the lip, one a step is the treads.
// Edge only, as every test here.   node tools/diag/stair_probe.js [--no-publish] [--query ...] [--out DIR] [--stair NAME]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const XQ = String(L.arg('query', '') || '').replace(/^[?&]+/, '');
const OUT = path.resolve(L.arg('out', path.join(L.ROOT, 'build', 'test-results', 'stair-probe')));
const STAIR = L.arg('stair', 'Vestibule Stair_Grand_3m 1');
const N = 18, RISE = 3.0, GO = 0.30, W = 2.4, R_ = RISE / N;          // art/kit_spec.json big_rooms.grand_stair
const sleep = ms => new Promise(res => setTimeout(res, ms));

(async () => {
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await L.launch(EDGE);
  const out = { stair: STAIR, drops: [], climb: null };
  try {
    const page = await L.watchedPage(browser, srv.base, XQ ? '?' + XQ : '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(page, /teja/, 60);
    const ids = await game.ids(page, ['Librarian', 'Room: Vestibule', STAIR]);
    const pl = ids.Librarian, st = ids[STAIR];
    if (st === undefined) throw new Error(`no "${STAIR}" in the scene`);
    // the stair's frame: its origin (the foot, the middle) and its climb, read off its ramp child (authored at local
    // (0, 1.5, 2.7): straight up the flight from the origin), so no quaternion convention is assumed
    const frame = await page.evaluate(st => {
      let ramp = -1;
      for (let c = Module._bliss_object_first_child(st); c >= 0 && c !== 0xFFFFFFFF; c = Module._bliss_object_next_sibling(c))
        if (/^COL_Stair_.*_Ramp$/.test(UTF8ToString(Module._bliss_object_name(c)))) ramp = c;
      const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
      const p = e => [F[V + e * 10], F[V + e * 10 + 1], F[V + e * 10 + 2]];
      return { o: p(st), ramp: ramp >= 0 ? p(ramp) : null };
    }, st);
    if (!frame.ramp) throw new Error('the stair has no COL_Stair_*_Ramp child');
    const o = frame.o;
    let fx = frame.ramp[0] - o[0], fz = frame.ramp[2] - o[2];
    const fl = Math.hypot(fx, fz); fx /= fl; fz /= fl;                // the climb, level
    const sx = -fz, sz = fx;                                          // across the flight
    const local = p => ({ along: (p[0] - o[0]) * fx + (p[2] - o[2]) * fz, across: (p[0] - o[0]) * sx + (p[2] - o[2]) * sz, up: p[1] - o[1] });
    const at = (along, up) => [o[0] + fx * along, o[1] + up, o[2] + fz * along];
    console.log(`stair_probe: ${STAIR} (#${st}) at ${o.map(v => v.toFixed(2)).join(', ')}, climbing (${fx.toFixed(3)}, ${fz.toFixed(3)})`);

    // the look's yaw that faces the climb: calibrated by a short walk with the look at 0 (the convention is the game's)
    const goto = async (p) => { await game.cmd(page, OP.GOTO, pl, Math.round(p[0] * 1000), Math.round(p[1] * 1000), Math.round(p[2] * 1000)); await game.frames(page, 12); };
    const look = (yaw, pitch) => page.evaluate(([y, p]) => Module._mm_debug_look(Math.round(y * 1000), Math.round(p * 1000)), [yaw, pitch]);
    const room = await game.where(page, ids['Room: Vestibule']);
    await goto([room[0], o[1], room[2]]);
    await look(0, 0); await game.frames(page, 5);
    const a0 = await game.where(page, pl);
    await page.keyboard.down('KeyW'); await sleep(500); await page.keyboard.up('KeyW'); await sleep(300);
    const a1 = await game.where(page, pl);
    const wx = a1[0] - a0[0], wz = a1[2] - a0[2];
    if (Math.hypot(wx, wz) < 0.2) throw new Error(`the calibration walk moved ${Math.hypot(wx, wz).toFixed(2)} m`);
    // the yaw that turns the walk at 0 onto the climb: try the turn either way, keep the one that walks up
    const turn = Math.atan2(wx * fz - wz * fx, wx * fx + wz * fz);
    let climbYaw = null;
    for (const y of [turn, -turn]) {
      await goto(at(-0.8, 0)); await look(y, 0); await game.frames(page, 5);
      const b0 = await game.where(page, pl);
      await page.keyboard.down('KeyW'); await sleep(300); await page.keyboard.up('KeyW'); await sleep(200);
      const b1 = await game.where(page, pl);
      if ((b1[0] - b0[0]) * fx + (b1[2] - b0[2]) * fz > 0.15) { climbYaw = y; break; }
    }
    if (climbYaw === null) throw new Error('found no look that walks up the flight');

    // ---- 1. DROPS ----
    const home = L.keyHome(writing);
    const book = await game.byField0(page, 'MMItem', home.ids[0]);
    const box = await page.evaluate(book => {                        // its collider box (the "body" child)
      const t = COMPID.Collider[0];
      for (let c = Module._bliss_object_first_child(book); c >= 0 && c !== 0xFFFFFFFF; c = Module._bliss_object_next_sibling(c))
        if (Module._bliss_comp_has(t, c) === 1)
          return { half: [3, 4, 5].map(k => Module._bliss_comp_get(t, c, k) / 1000), at: [0, 1, 2].map(k => Module._bliss_object_get_pos_milli(c, k) / 1000) };
      return null;
    }, book);
    for (const step of [4, 9, 13]) {
      await game.standBy(page, pl, book, room);
      await game.cmd(page, OP.GRAB, pl, book);
      await game.frames(page, 20);
      await goto(at((step + 0.5) * GO, (step + 1) * R_));
      await look(climbYaw, -0.35); await game.frames(page, 30);
      await game.cmd(page, OP.PLACE, pl, -1);
      await sleep(4000);
      const s = await page.evaluate(([book, box]) => {
        const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
        const p = [F[V + book * 10], F[V + book * 10 + 1], F[V + book * 10 + 2]];
        const q = [0, 1, 2, 3].map(k => Module._bliss_object_get_rot_milli(book, k) / 1000);
        const rot = v => {                                           // q * v (x, y, z, w)
          const [x, y, z, w] = q, tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
          return [v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz), v[2] + w * tz + (x * ty - y * tx)];
        };
        let low = Infinity, lowPt = null;
        if (box) for (const a of [-1, 1]) for (const b of [-1, 1]) for (const c of [-1, 1]) {
          const d = rot([box.at[0] + a * box.half[0], box.at[1] + b * box.half[1], box.at[2] + c * box.half[2]]);
          if (p[1] + d[1] < low) { low = p[1] + d[1]; lowPt = [p[0] + d[0], p[1] + d[1], p[2] + d[2]]; }
        }
        return { p, q, low: box ? low : p[1], lowPt: lowPt || p };
      }, [book, box]);
      const lp = local(s.lowPt), k = Math.floor(lp.along / GO);
      const onFlight = Math.abs(lp.across) < W / 2 && k >= 0 && k < N;
      const tread = onFlight ? (k + 1) * R_ : 0;
      const under = tread - lp.up;
      const d = { asked: step, restsOnStep: onFlight ? k : null, treadTop: +tread.toFixed(3), lowest: +lp.up.toFixed(3),
                  under: +under.toFixed(3), across: +lp.across.toFixed(2), along: +lp.along.toFixed(2) };
      out.drops.push(d);
      console.log(`  drop at step ${step}: ${onFlight ? `rests on step ${k}: its lowest corner ${(under * 100).toFixed(1)} cm under the tread's top (${tread.toFixed(3)} m)`
                                                     : `off the flight (along ${lp.along.toFixed(2)}, across ${lp.across.toFixed(2)}, up ${lp.up.toFixed(2)})`}`);
      if (onFlight && under > 0.015) r.fail(`drop at step ${step}: the book sits ${(under * 100).toFixed(1)} cm into step ${k}`);
      else if (!onFlight && lp.up > 0.1) r.fail(`drop at step ${step}: the book came to rest off the flight ${lp.up.toFixed(2)} m up`);
      else r.ok(`drop at step ${step}: ${onFlight ? `on step ${k}'s tread` : 'off the flight, on the floor'}`);
    }
    await page.screenshot({ path: path.join(OUT, 'drops.png') });

    // ---- 2. THE CLIMB ----
    await goto(at(-0.8, 0)); await look(climbYaw, 0); await game.frames(page, 10);
    await page.evaluate(pl => {
      window.__sp = { rows: [], on: true };
      const tick = () => {
        if (!window.__sp.on) return;
        const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
        window.__sp.rows.push([F[V + pl * 10], F[V + pl * 10 + 1], F[V + pl * 10 + 2]]);
        requestAnimationFrame(tick);
      };
      requestAnimationFrame(tick);
    }, pl);
    await page.keyboard.down('KeyW'); await sleep(5000); await page.keyboard.up('KeyW'); await sleep(300);
    const rows = await page.evaluate(() => { window.__sp.on = false; return window.__sp.rows; });
    // every frame that lifts the keeper more than 6 cm, with where it happened along the flight. Before the ramp's toe
    // (FP-4, 2026-12-14) its foot was a riser-high lip at the first nose: one 16.7 cm pop at along 0.
    const jumps = [];
    let maxUp = 0, at_ = -1;
    for (let i = 1; i < rows.length; i++) {
      const dy = rows[i][1] - rows[i - 1][1];
      if (dy > maxUp) { maxUp = dy; at_ = i; }
      if (dy > 0.06) { const lp = local(rows[i - 1]); jumps.push({ frame: i, up: +dy.toFixed(3), along: +lp.along.toFixed(2), from: +lp.up.toFixed(3) }); }
    }
    const foot = j => j.from < 0.03 && j.along > -0.4 && j.along < 0.15 && j.up <= R_ + 0.03;
    const top = local(rows[rows.length - 1]);
    out.climb = { frames: rows.length, maxStepUp: +maxUp.toFixed(3), atFrame: at_, endUp: +top.up.toFixed(2), endAlong: +top.along.toFixed(2), jumps };
    console.log(`  climb: ${rows.length} frames, ends ${top.up.toFixed(2)} m up (${top.along.toFixed(2)} m along); the largest step up in a frame ${(maxUp * 100).toFixed(1)} cm`);
    for (const j of jumps) console.log(`    up ${(j.up * 100).toFixed(1)} cm at frame ${j.frame}, ${j.along} m along, from ${j.from} m${foot(j) ? ' (at the foot: the ramp\'s lip)' : ' (on the flight: the treads?)'}`);
    if (Math.abs(top.up - RISE) > 0.3) r.fail(`the climb ends ${top.up.toFixed(2)} m up, not at the top (${RISE} m)`);
    else r.ok('the keeper climbs to the top');
    if (jumps.length) r.fail(`the climb steps up more than 6 cm ${jumps.length} time(s) (first ${(jumps[0].up * 100).toFixed(1)} cm, ${jumps[0].along} m along, frame ${jumps[0].frame}): ${jumps.every(foot) ? 'a lip at the ramp\'s foot' : 'the keeper meets the treads'}`);
    else r.ok('the climb is smooth (no frame steps up more than 6 cm, the foot included)');
    await page.screenshot({ path: path.join(OUT, 'climb.png') });
    fs.writeFileSync(path.join(OUT, 'stair.json'), JSON.stringify(out, null, 1));
  } catch (err) {
    r.fail('error: ' + (err && err.stack || err));
  } finally {
    await browser.close().catch(() => {});
    srv.stop();
  }
  process.exit(r.failures.length ? 1 : 0);
})();
