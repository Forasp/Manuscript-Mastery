// WHAT THE CROSSHAIR IS ON IS WHAT THE HANDS TAKE, AND THICK BOOKS STACK AT THEIR OWN SIZE (the v0.1.2 playtest).
//
// Boots a new game (title skipped) in headless MICROSOFT EDGE with ?nolock=1 and lays out a pile as the playtest's shot had
// it: a case box on its side, a book lying on it. Then:
//   * the crosshair on the box's face takes the box, all along it; on the book, the book; empty-handed and while holding;
//   * just past the book's edge, on no item, the forgiving pick still takes it;
//   * two, three and four case boxes, then books of mixed sizes, are carried as a stack: a shot of each, level and looking
//     a little down, for the labels, the gaps, and whether the stack covers the crosshair or the prompt.
// A screenshot at each step goes to --shots (default build/review-shots/pick_stack). Fails on any console or page error,
// failed request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_pick_stack.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'pick_stack')));
const EDGE = L.edge();
const r = L.reporter();
const BOX = 0, OCTAVO = 1, THIN = 2, QUARTO = 3, FOLIO = 4;   // (mm_debug_loose_of_mesh's kinds)

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r);
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const target = () => H.evaluate(() => Module._mm_debug_target());
    const loose = (kind, k) => H.evaluate(([kind, k]) => Module._mm_debug_loose_of_mesh(kind, k), [kind, k]);
    const name = e => e < 0 ? 'nothing' : H.evaluate(e => UTF8ToString(Module._bliss_object_name(e)) + ' #' + e, e);
    const lay = (e, x, y, z) => H.evaluate(a => Module._mm_debug_lay(...a), [e, x, y, z].map((v, i) => (i ? Math.round(v * 1000) : v)));
    const look = (yaw, pitch) => H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    const lookAt = async q => {
      const e = await game.where(H, pl);
      const dx = q[0] - e[0], dy = q[1] - (e[1] + 1.6), dz = q[2] - e[2];
      await look(Math.atan2(dx, dz), Math.atan2(-dy, Math.hypot(dx, dz)));
      await game.frames(H, 6);
    };
    const empty = async () => { for (let k = 0; k < 10 && await held() >= 0; k++) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); } };
    const stand = async () => { await game.cmd(H, OP.GOTO, pl, Math.round(centre[0] * 1000), 0, Math.round(centre[2] * 1000)); await game.frames(H, 10); };
    await empty();
    await stand();

    // ---- 1. the pile: the box's face, the book on it, and just off the book ----
    const box = await loose(BOX, 0), red = await loose(OCTAVO, 0);
    if (box < 0 || red < 0) throw new Error(`no loose case box (${box}) or octavo (${red}) in the Vestibule`);
    const me = await game.where(H, pl), x = me[0], z = me[2] - 1.1;
    const pile = async () => { await lay(box, x - 0.16, 0.055, z); await lay(red, x + 0.02, 0.125, z); await game.frames(H, 30); };
    await pile();
    const b = await game.where(H, box), rd = await game.where(H, red);
    const face = k => [b[0] + 0.16 + 0.022 * k, b[1], b[2] + 0.115], top = [rd[0] + 0.115, rd[1] + 0.018, rd[2]];
    const along = async (when, shotName) => {
      let right = 0, bad = '';
      for (let k = -6; k <= 6; k += 2) {
        await lookAt(face(k));
        const t = await target();
        if (t === box) right++; else bad += ` ${k}: ${await name(t)};`;
        if (k === 4) await shot(shotName);
      }
      if (right === 7) r.ok(`${when}: the crosshair on the case box takes the case box, all along its face`);
      else r.fail(`${when}: the crosshair on the case box took it ${right} times of 7 (${bad})`);
      await lookAt(top);
      const t = await target();
      if (t === red) r.ok(`${when}: the crosshair on the book lying on it takes the book`);
      else r.fail(`${when}: the crosshair on the book took ${await name(t)}`);
      await shot(shotName.replace('box', 'book'));
      await lookAt([rd[0] + 0.23 + 0.035, rd[1], rd[2]]);      // (past the book's end, over the floor: nothing there)
      const off = await target();
      if (off >= 0) r.ok(`${when}: just past the book's end, the forgiving pick takes ${off === red ? 'the book' : await name(off)}`);
      else r.fail(`${when}: just past the book's end, nothing is offered`);
    };
    await along('empty-handed', '01_pile_box_empty');
    const other = await loose(THIN, 0);
    if (other < 0) r.fail('no thin octavo to hold');
    else {
      await game.standBy(H, pl, other, centre);
      await game.cmd(H, OP.GRAB, pl, other); await game.frames(H, 60);
      await stand();
      await pile();
      await along('holding a book', '02_pile_box_holding');
      await empty();
    }

    // ---- 2. the stacks: case boxes, then mixed sizes ----
    const take = async e => {
      const before = await held();
      await game.standBy(H, pl, e, centre);
      await game.cmd(H, OP.GRAB, pl, e); await game.frames(H, 70);
      return (await held()) === e || (await held()) !== before;
    };
    // a stack taller than one case box (0.1 m) is held lower by what it is taller, so its top stays below the crosshair:
    // level, down at the floor and up at a top shelf, on both screens
    const drop = () => H.evaluate(() => Module._mm_debug_hands_drop());
    const stackShots = async (name, least, most) => {
      await stand();
      for (const [w, h] of [[1280, 720], [1920, 1080]]) {
        await H.setViewportSize({ width: w, height: h }); await game.frames(H, 20);
        for (const [tag, pitch] of [['level', 0], ['down', 0.6], ['up', -0.5]]) { await look(Math.PI, pitch); await game.frames(H, 40); await shot(`${name}_${tag}_${h}`); }
      }
      await H.setViewportSize({ width: 1280, height: 720 }); await look(Math.PI, 0); await game.frames(H, 30);
      const d = await drop();
      if (d >= least && d <= most) r.ok(`${name}: the hands hold it ${d} mm lower`); else r.fail(`${name}: the hands hold it ${d} mm lower, not ${least} to ${most}`);
    };
    let n = 0;
    for (let k = 0; k < 12 && n < 4; k++) {
      const e = await loose(BOX, 0);
      if (e < 0) break;
      if (!(await take(e))) { await lay(e, centre[0] + 6, 0.06, centre[2]); continue; }
      n++;
      await stackShots(`03_boxes_${n}`, 100 * (n - 1) - 8, 100 * (n - 1) + 8);
    }
    if (n === 4) r.ok('four case boxes are carried');
    else r.fail(`only ${n} case boxes could be carried`);
    {   // one set down: eased up to the new height, never in one step
      await game.cmd(H, OP.PLACE, pl, -1);
      const seen = [];
      for (let k = 0; k < 60; k++) { await game.frames(H, 1); seen.push(await drop()); }
      const jump = Math.max(...seen.slice(1).map((v, k) => Math.abs(v - seen[k])));
      if (seen[59] < seen[0] - 80 && jump < 60) r.ok(`a box set down: the hands ease up (${seen[0]} to ${seen[59]} mm, at most ${jump} mm a step)`);
      else r.fail(`a box set down: ${seen.join(' ')}`);
    }
    await empty();
    const mixed = [];
    for (const kind of [FOLIO, BOX, QUARTO, THIN]) {
      const e = await loose(kind, 0);
      if (e >= 0 && await take(e)) mixed.push(kind);
    }
    console.log(`  (the mixed stack, from the bottom: ${mixed.map(k => ['a case box', 'an octavo', 'a thin octavo', 'a quarto', 'a folio'][k]).join(', ')})`);
    if (mixed.length >= 3) r.ok('a stack of mixed sizes is carried'); else r.fail('the mixed stack could not be made');
    await stackShots('04_mixed', 60, 400);
    await empty();
    let big = 0;                                               // (and the big ones on top)
    for (const kind of [THIN, QUARTO, BOX, FOLIO]) { const e = await loose(kind, 0); if (e >= 0 && await take(e)) big++; }
    if (big >= 3) r.ok('a stack with the big books on top is carried'); else r.fail('the stack with the big books on top could not be made');
    await stackShots('05_big_on_top', 60, 400);
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
