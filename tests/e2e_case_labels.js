// THE LABELS ON BOOKS KEPT IN CASES, SHOWN (project/data/case_labels.json): a plain case box, and the Register of Keepers in its
// box (the First) and its round case (the Third), each in the hands, on the floor (both ways up) and on its own shelf; two
// plain boxes and the round case carried as a stack; and the First's label before and after it is identified, which must not
// change it. The pictures are for a person to look at: is the title the right way up, sharp, and whole? What is checked here:
// each book is drawn on a case, wears its own row, and went where the shot says it is. Microsoft Edge, no pointer lock
// (tests/lib/e2e_game.js).
//   node tests/e2e_case_labels.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
// BLISS_E2E_QUERY=gpu=webgl2: the simple lighting model, which draws no labels: every case is plain wood or leather there.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'case_labels')));
const ROWS = JSON.parse(fs.readFileSync(path.join(L.ROOT, 'project', 'data', 'case_labels.json'), 'utf8')).labels;
const FIRST = 'register-of-keepers-first', THIRD = 'register-of-keepers-third';
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r);
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const shot = async (name, what) => { await H.screenshot({ path: path.join(SHOTS, name + '.png') }); console.log(`  shot ${name}.png: ${what}`); };
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const look = (yaw, pitch) => H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    const goTo = async (x, y, z) => { await game.cmd(H, OP.GOTO, pl, Math.round(x * 1000), Math.round(y * 1000), Math.round(z * 1000)); await game.frames(H, 20); };
    const lookAt = async q => {
      const e = await game.where(H, pl);
      const dx = q[0] - e[0], dy = q[1] - (e[1] + 1.6), dz = q[2] - e[2];
      await look(Math.atan2(dx, dz), Math.atan2(-dy, Math.hypot(dx, dz)));
      await game.frames(H, 30);
      await H.waitForTimeout(800);                              // (its picture streams in)
    };
    const empty = async () => { for (let k = 0; k < 10 && await held() >= 0; k++) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); } };
    const take = async e => {
      await game.standBy(H, pl, e, centre);
      await game.cmd(H, OP.GRAB, pl, e);
      await game.frames(H, 110);                                // (past the pickup into the hold)
      return (await held()) === e;
    };
    const floor = [centre[0], 0, centre[2]];
    // the mesh a book is drawn with and the label it wears: [mesh, variant2, variant3]
    const wears = e => H.evaluate(e => {
      const n = Object.keys(COMPID).find(k => COMPID[k][1].vis_scale !== undefined && COMPID[k][1].variant2 !== undefined);
      if (!n) return null;
      const [t, f] = COMPID[n];
      const m = Module._bliss_comp_has(t, e) ? e : Module._bliss_object_first_child(e);
      if (m < 0 || !Module._bliss_comp_has(t, m)) return null;
      return [UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(t, m, 0))), Module._bliss_comp_get(t, m, f.variant2) / 1000, Module._bliss_comp_get(t, m, f.variant3) / 1000];
    }, e);
    // how far a book's local x (a box's thin side) points up: 1 or -1 lying flat, 0 standing
    const up = e => H.evaluate(e => { const q = [0, 1, 2, 3].map(k => Module._bliss_object_get_rot_milli(e, k) / 1000); return 2 * (q[0] * q[1] + q[3] * q[2]); }, e);
    const check = async (id, e, when) => {
      const w = await wears(e), row = ROWS[id];
      if (w && /^SM_Book_Case/.test(w[0]) && row && w[1] === row[0] && w[2] === row[1]) r.ok(`${id}, ${when}: on ${w[0]}, its own label (${row.join(', ')})`);
      else r.fail(`${id}, ${when}: wears ${JSON.stringify(w)}, its row is ${JSON.stringify(row)}`);
    };

    await empty();
    // the two plain boxes nearest the Vestibule's middle that the hands can take, on the ground floor
    const near = [];
    for (const id of Object.keys(ROWS)) {
      if (id === FIRST || id === THIRD || id.startsWith('register-')) continue;
      const e = await game.byField0(H, 'MMItem', id);
      if (e < 0) continue;
      const p = await game.where(H, e);
      if (p[1] > -0.5 && p[1] < 2) near.push([Math.hypot(p[0] - centre[0], p[2] - centre[2]), id, e]);
    }
    near.sort((a, b) => a[0] - b[0]);
    const plain = [];
    for (const [, id, e] of near.slice(0, 12)) {
      if (plain.length === 2) break;
      if (await take(e)) plain.push([id, e]);
      await goTo(...floor); await empty();
    }
    if (plain.length < 2) throw new Error(`only ${plain.length} plain case boxes could be taken near the Vestibule's middle`);
    const books = [['box', ...plain[0]]];
    for (const [tag, id] of [['register1', FIRST], ['register3', THIRD]]) {
      const e = await game.byField0(H, 'MMItem', id);
      if (e < 0) r.fail(`no ${id} in the scene`); else books.push([tag, id, e]);
    }

    for (const [tag, id, e] of books) {
      // ---- in the hands: level, and looking down at it ----
      if (!await take(e)) { r.fail(`${id}: the hands did not take it`); continue; }
      await goTo(...floor);
      await check(id, e, 'in the hands');
      for (const [name, pitch] of [['level', 0], ['down', 0.6]]) {
        await look(Math.PI, pitch); await game.frames(H, 40); await H.waitForTimeout(1500);
        await shot(`${tag}_hand_${name}`, `${id} in the hands`);
      }
      const home = await H.evaluate(() => Module._mm_debug_home_slot ? Module._mm_debug_home_slot() : -1);
      // ---- on the floor, as it lands and turned over, from four sides each ----
      await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 90);
      if (tag !== 'register3' && Math.abs(await up(e)) < 0.5) {  // (it can land standing on an edge: laid flat)
        await H.evaluate(e => {
          const M = Module, p = [0, 1, 2].map(k => M._bliss_object_get_pos_milli(e, k));
          M._bliss_object_set_pos_milli(e, p[0], 160, p[2]); M._bliss_object_set_rot_milli(e, 0, 0, 707, 707); M._bliss_rb_wake(e);
        }, e);
        await game.frames(H, 120);
      }
      await check(id, e, 'on the floor');
      for (const way of ['landed', 'turned']) {
        if (way === 'turned') {                                 // (half a turn about its own height: the other cover up)
          const was = await up(e);
          await H.evaluate(e => {
            const M = Module, q = [0, 1, 2, 3].map(k => M._bliss_object_get_rot_milli(e, k)), p = [0, 1, 2].map(k => M._bliss_object_get_pos_milli(e, k));
            M._bliss_object_set_pos_milli(e, p[0], p[1] + 60, p[2]);
            M._bliss_object_set_rot_milli(e, -q[2], q[3], q[0], -q[1]);
            M._bliss_rb_wake(e);
          }, e);
          await game.frames(H, 120);
          const now = await up(e);
          if (tag !== 'register3') { if (was * now < -0.5) r.ok(`${id}: turned over on the floor`); else r.fail(`${id}: did not stay turned over (${was.toFixed(2)} -> ${now.toFixed(2)})`); }
        }
        const p = await game.where(H, e);
        for (const [name, dx, dz] of [['a', 0, 0.9], ['b', 0, -0.9], ['c', 0.9, 0], ['d', -0.9, 0]]) {
          await goTo(p[0] + dx, 0, p[2] + dz); await lookAt(p);
          await shot(`${tag}_floor_${way}_${name}`, `${id} on the floor, ${way}`);
        }
      }
      // ---- on its own shelf: seen from in front of the slot (a slot faces its local -z) ----
      if (home < 0) { r.fail(`${id}: no home slot to shelve it in`); continue; }
      if (!await take(e)) { r.fail(`${id}: the hands did not take it from the floor`); continue; }
      await game.standBy(H, pl, home, centre); await game.frames(H, 20);
      await game.cmd(H, OP.PLACE, pl, home); await game.frames(H, 90);
      const s = await game.where(H, home), b = await game.where(H, e);
      if (Math.hypot(b[0] - s[0], b[2] - s[2]) > 0.5 || await held() === e) { r.fail(`${id}: not on its shelf (it is at ${b.map(v => v.toFixed(2))}, the slot at ${s.map(v => v.toFixed(2))})`); await empty(); continue; }
      const f = await H.evaluate(e => { const V = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32, o = Module._bliss_entity_view() / 4 + e * 10; return [V[o + 3], V[o + 5]]; }, home);
      const fl = Math.hypot(f[0], f[1]) || 1, fx = f[0] / fl, fz = f[1] / fl;   // (an entity's row: its place, then the way it faces)
      const fy = s[1] > 2.6 ? 3 * Math.floor((s[1] + 0.4) / 3) : 0;
      await check(id, e, 'on its shelf');
      for (const [name, d] of [['near', 0.7], ['far', 1.6]]) {
        await goTo(s[0] + fx * d, fy, s[2] + fz * d); await lookAt(b);
        await shot(`${tag}_shelf_${name}`, `${id} on its shelf, from ${d} m`);
      }
    }

    // ---- the First Register's label before and after it is identified ----
    await empty();
    const first = books.find(b => b[1] === FIRST), third = books.find(b => b[1] === THIRD);
    if (first && await take(first[2])) {
      await goTo(...floor); await look(Math.PI, 0.6); await game.frames(H, 40); await H.waitForTimeout(1500);
      await shot('identified_0_before', 'the First Register, not yet identified');
      const n = await H.evaluate(() => Module._mm_debug_identify_room());
      await game.frames(H, 60); await H.waitForTimeout(2500);
      if (n > 0) r.ok(`${n} books of the room identified`); else r.fail('no book was identified');
      await check(FIRST, first[2], 'identified');
      await shot('identified_1_after', 'the same, identified');
    } else r.fail('the First Register could not be taken to identify it');

    // ---- a stack ----
    await empty();
    let n = 0;
    for (const e of [third && third[2], plain[1][1], plain[0][1]]) if (e !== undefined && await take(e)) n++;
    if (n === 3) r.ok('three cases are carried as a stack'); else r.fail(`only ${n} of three cases were taken for the stack`);
    await goTo(...floor);
    for (const [name, pitch] of [['level', 0], ['down', 0.6]]) {
      await look(Math.PI, pitch); await game.frames(H, 40); await H.waitForTimeout(1500);
      await shot(`stack_${name}`, 'two plain boxes over the round case, carried');
    }
    await empty();
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
