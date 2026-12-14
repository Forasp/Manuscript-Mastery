// SHELVING THAT HOLDS STILL (design ruling, playtest 2026-12-10: "Shelving placement is really finnicky and often as I mouse around
// rapidly switches between slots, sometimes the designated slot can't actually be used because it's too hard to slot the
// book there"). Headless Edge, no pointer lock (the stub and ?nolock=1); the aim set through mm_debug_look as a mouse
// would move it, the hands' target read back each frame (mm_debug_aim_slot: the slot LMB would place into):
//   1. THE SWEEP: the Short Key loose, its first volume in hand; the aim swept along eight empty places of its run at a
//      mouse's pace (~2 cm a frame). The target may change about once a place crossed, never back to one it left (no
//      A -> B -> A) and never more than once a frame;
//   2. THE PACKED ROW: the Short Key's other volumes shelved at their homes, one left in hand: its home a gap one book wide.
//      From 10 random stances in front of it, aimed near it (a few cm off, as a hand would), the home must be the target;
//      from the last, the place goes to the aimed slot and the book stands at its home.
//   node tests/e2e_shelving.js [--base ... --no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const OUT = L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'shelving'));
const BOOT = { timeout: 240000 };

(async () => {
  const t0 = Date.now();
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const home = L.keyHome(writing);
  const srv = await L.serve(WEB);
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await L.launch(EDGE);
  const room = 'mmshelf' + Math.floor(Math.random() * 1e8);
  try {
    const H = await L.watchedPage(browser, srv.base, '?host=' + room, 'host', r);
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, BOOT);
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const has = await H.evaluate(() => !!(Module._mm_debug_aim_slot && Module._mm_debug_home_slot && Module._mm_debug_look));
    if (!has) throw new Error('this build has no mm_debug_aim_slot / mm_debug_home_slot / mm_debug_look');
    const aim = () => H.evaluate(() => Module._mm_debug_aim_slot());
    const homeOf = () => H.evaluate(() => Module._mm_debug_home_slot());
    const heldOf = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : ''); return m ? +m[1] : -9; });
    // the look at a world point from the keeper's eye (yaw: +Z at 0; pitch: down positive), as e2e_hands' lookAt
    const lookAtPoint = async (q) => {
      const e = await game.where(H, pl);
      const dx = q[0] - e[0], dy = q[1] - (e[1] + 1.6), dz = q[2] - e[2];
      await H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(-dy, Math.hypot(dx, dz)) * 1000)]);
    };
    if (await heldOf() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }   // (the letter, set down)
    const vols = [];
    for (const id of home.ids) vols.push(await game.byField0(H, 'MMItem', id));

    // ---- 1. THE SWEEP over empty places ----
    await game.standBy(H, pl, vols[0], centre);
    await game.cmd(H, OP.GRAB, pl, vols[0]);
    await game.frames(H, 60);
    const h0 = await homeOf();
    if (h0 < 0) throw new Error('the Short Key I has no home slot');
    await game.standBy(H, pl, h0, centre);
    await game.frames(H, 30);
    {
      // the run's places along the row: the home and its neighbours, from the slot table (positions), the 8 nearest the home
      // at its height, left to right along the row
      const row = await H.evaluate((h) => {
        const F = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32;
        const at = (e) => { const b = Module._bliss_entity_view() / 4 + e * 10; return [F[b], F[b + 1], F[b + 2]]; };
        const c = Object.keys(COMPID).find(k => COMPID[k][1].run !== undefined && COMPID[k][1].order !== undefined);
        if (!c) return null;
        const t = COMPID[c][0], hp = at(h), out = [];
        for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
          const e = Module._bliss_comp_instance_entity(t, i), p = at(e);
          if (Math.abs(p[1] - hp[1]) < 0.05 && Math.hypot(p[0] - hp[0], p[2] - hp[2]) < 0.6) out.push({ e, p });
        }
        return { home: hp, places: out };
      }, h0);
      if (!row || row.places.length < 4) r.fail(`the sweep found ${row ? row.places.length : 0} places beside the home (want 4 or more)`);
      else {
        // along the row: the line through the two places furthest apart
        let a = row.places[0], b = row.places[0], far = -1;
        for (const x of row.places) for (const y of row.places) { const d = Math.hypot(x.p[0] - y.p[0], x.p[2] - y.p[2]); if (d > far) { far = d; a = x; b = y; } }
        const ux = (b.p[0] - a.p[0]) / far, uz = (b.p[2] - a.p[2]) / far;
        const along = (q) => (q[0] - a.p[0]) * ux + (q[2] - a.p[2]) * uz;
        const sorted = row.places.slice().sort((x, y) => along(x.p) - along(y.p));
        const span = Math.min(far, 0.30);                                     // ~8 octavo places (2.8-3.6 cm each)
        const s0 = Math.max(0, along(row.home) - span / 2);
        const steps = Math.round(span / 0.02);                               // ~2 cm a frame: a brisk mouse
        const seq = [];
        for (let k = 0; k <= steps; k++) {
          const s = s0 + (span * k) / steps;
          await lookAtPoint([a.p[0] + ux * s, row.home[1], a.p[2] + uz * s]);
          await game.frames(H, 1);
          seq.push(await aim());
        }
        const crossed = new Set(sorted.filter(x => along(x.p) >= s0 - 0.02 && along(x.p) <= s0 + span + 0.02).map(x => x.e)).size;
        let switches = 0, back = 0;
        const seen = [];
        for (let k = 1; k < seq.length; k++) {
          if (seq[k] !== seq[k - 1]) {
            ++switches;
            if (seen.includes(seq[k])) ++back;                               // a return to a place it had left
            seen.push(seq[k - 1]);
          }
        }
        console.log(`  (the sweep: ${steps + 1} frames over ${(span * 100).toFixed(0)} cm, ${crossed} places crossed; the target: ${seq.join(' ')})`);
        if (back === 0 && switches <= crossed + 1) r.ok(`the sweep: ${switches} target changes over ${crossed} places crossed, none back to a place left`);
        else r.fail(`the sweep flickers: ${switches} target changes over ${crossed} places crossed, ${back} back to a place left`);
      }
    }
    await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30);       // the Short Key I down again

    // ---- 2. THE PACKED ROW: every other volume at its home, one in hand ----
    const gap = Math.min(4, vols.length - 1);                              // the one left out (a middle volume)
    for (let k = 0; k < vols.length; k++) {
      if (k === gap) continue;
      await game.standBy(H, pl, vols[k], centre);
      await game.cmd(H, OP.GRAB, pl, vols[k]); await game.frames(H, 20);
      const hk = await homeOf();
      if (hk < 0) { r.fail(`${home.ids[k]} has no home`); continue; }
      await game.standBy(H, pl, hk, centre);
      await game.cmd(H, OP.PLACE, pl, hk); await game.frames(H, 40);
      if (await heldOf() >= 0) { r.fail(`${home.ids[k]} was not shelved at its home`); await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); }
    }
    await game.standBy(H, pl, vols[gap], centre);
    await game.cmd(H, OP.GRAB, pl, vols[gap]); await game.frames(H, 60);
    const hg = await homeOf();
    if (hg < 0) throw new Error(`${home.ids[gap]} has no home`);
    await game.standBy(H, pl, hg, centre);
    await game.frames(H, 20);
    const base = await game.where(H, pl), hp = await game.where(H, hg);
    // a seeded random (the same 10 stances each run)
    let seed = 0x5eed1234;
    const rnd = () => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) / 16777216; };
    let ok = 0;
    for (let k = 0; k < 10; k++) {
      // a stance within 30 cm of where standBy put the keeper, and an aim up to 4 cm off the home's place
      const sx = base[0] + (rnd() - 0.5) * 0.6, sz = base[2] + (rnd() - 0.5) * 0.6;
      await game.cmd(H, OP.GOTO, pl, Math.round(sx * 1000), Math.round(base[1] * 1000), Math.round(sz * 1000));
      await game.frames(H, 30);
      const off = [(rnd() - 0.5) * 0.08, (rnd() - 0.5) * 0.08, (rnd() - 0.5) * 0.08];
      await lookAtPoint([hp[0] + off[0], hp[1] + 0.1 + off[1], hp[2] + off[2]]);   // (the book's middle: ~10 cm above its slot's base)
      await game.frames(H, 8);
      const a = await aim();
      if (a === hg) ++ok;
      else console.log(`  (stance ${k + 1}: the target is ${a}, the home ${hg}; aimed ${off.map(v => (v * 100).toFixed(1)).join(' ')} cm off)`);
    }
    if (ok === 10) r.ok('the packed row: from 10 stances, aimed near it, the home is the target every time');
    else r.fail(`the packed row: the home was the target from ${ok} of 10 stances`);
    await H.screenshot({ path: path.join(OUT, 'shelving_home_targeted.png') });
    // NO PULL ON HARD (the lead, 2026-12-10: a reach toward where the book goes is a hint, and Hard has none): from where
    // standBy put the keeper, aimed 18 cm below the home's place -- inside the home's 22 cm on Easy, outside any slot's 12
    // cm -- the home is the target on Easy and not on Hard (OP_DIFFICULTY 107: 0 Easy, 2 Hard; back to Normal after)
    {
      await game.cmd(H, OP.GOTO, pl, Math.round(base[0] * 1000), Math.round(base[1] * 1000), Math.round(base[2] * 1000));
      await game.frames(H, 30);
      const at18 = [hp[0], hp[1] - 0.18, hp[2]];
      const tryAt = async (diff) => {
        await game.cmd(H, 107, pl, diff); await game.frames(H, 6);
        await lookAtPoint([hp[0], hp[1] + 0.3, hp[2]]); await game.frames(H, 8);    // (away first: the dwell starts fresh)
        await lookAtPoint(at18); await game.frames(H, 10);
        return aim();
      };
      const easy = await tryAt(0), hard = await tryAt(2);
      await game.cmd(H, 107, pl, 1); await game.frames(H, 6);
      console.log(`  (18 cm below the home: the target on Easy ${easy}, on Hard ${hard}; the home ${hg})`);
      if (easy === hg) r.ok('Easy: aimed 18 cm from the home, the home is the target (its pull)');
      else r.fail(`Easy: aimed 18 cm from the home, the target is ${easy}, not the home ${hg}`);
      if (hard !== hg) r.ok('Hard: aimed 18 cm from the home, the home is not the target (no pull: no hint)');
      else r.fail('Hard: aimed 18 cm from the home, the home is still the target (its pull gives the place away)');
      await lookAtPoint([hp[0], hp[1] + 0.1, hp[2]]); await game.frames(H, 10);    // back on the home for the place below
    }
    // and LMB's place: OP_PLACE into the slot the hands aim at (what a press of LMB sends)
    const target = await aim();
    await game.cmd(H, OP.PLACE, pl, target >= 0 ? target : hg); await game.frames(H, 40);
    const bp = await game.where(H, vols[gap]);
    const d = Math.hypot(bp[0] - hp[0], bp[1] - hp[1], bp[2] - hp[2]);
    if (target === hg && await heldOf() === -1 && d < 0.15) r.ok(`the place goes home: ${home.ids[gap]} stands in its slot (${(d * 100).toFixed(1)} cm)`);
    else r.fail(`the place did not go home (aimed ${target}, the home ${hg}; held ${await heldOf()}; the book ${(d * 100).toFixed(1)} cm from the home)`);
  } catch (e) {
    r.fail('error: ' + (e && e.stack || e));
  } finally {
    await browser.close().catch(() => {});
    srv.stop();
  }
  const secs = Math.round((Date.now() - t0) / 1000);
  console.log(r.failures.length ? `e2e_shelving: ${r.failures.length} failure(s) in ${secs} s` : `e2e_shelving: clean in ${secs} s, shots in ${OUT}`);
  process.exit(r.failures.length ? 1 : 0);
})();
