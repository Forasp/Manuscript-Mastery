// MARK SHELF, LEARNED AND USED AS A PLAYER WOULD (the playtest: learned without a word, and no one found how to use it).
//
// Boots a new game (title skipped) in headless MICROSOFT EDGE with ?nolock=1 and, through the game's own paths:
//   * shelves the Vestibule's loose volumes at their homes until Mark Shelf is learned (the tutorial's ten);
//   * the "learned" card shows ("You remember: Mark Shelf"), and Enter dismisses it;
//   * N: the HUD's spell line names Mark Shelf;
//   * looking at a shelf: the hover line offers "[RMB] mark this shelf";
//   * a right click: "The shelf is marked." -- and the hover line then offers "[RMB] unmark this shelf".
// A screenshot at each step goes to --shots (default build/review-shots/mark_shelf). Fails on any console or page error,
// failed request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_mark_shelf.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'mark_shelf')));
const EDGE = L.edge();
const r = L.reporter();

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
    const homeOf = () => H.evaluate(() => Module._mm_debug_home_slot());
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const hudHas = async re => (await game.hud(H)).some(s => re.test(s));
    const waitHud = async (re, frames) => { for (let k = 0; k < frames; k += 5) { if (await hudHas(re)) return true; await game.frames(H, 5); } return false; };
    const lookAtPoint = async q => {
      const e = await game.where(H, pl);
      const dx = q[0] - e[0], dy = q[1] - (e[1] + 1.6), dz = q[2] - e[2];
      await H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(-dy, Math.hypot(dx, dz)) * 1000)]);
    };
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }

    // ---- 1. shelve until Mark Shelf is learned: the card shows ----
    let shelved = 0, lastSlot = -1, card = false, skip = 0;
    for (let attempt = 0; attempt < 40 && !card; attempt++) {
      const b = await H.evaluate(k => Module._mm_debug_plain_book_near(k), skip);
      if (b < 0) break;
      await game.standBy(H, pl, b, centre);
      await game.cmd(H, OP.GRAB, pl, b); await game.frames(H, 30);
      const h = await homeOf();
      if (h < 0) { skip++; await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); continue; }
      await game.standBy(H, pl, h, centre);
      await game.cmd(H, OP.PLACE, pl, h); await game.frames(H, 40);
      if (await held() >= 0) { skip++; await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); continue; }
      shelved++; lastSlot = h;
      card = await waitHud(/You remember: Mark Shelf/, 60);
    }
    if (card) r.ok(`after ${shelved} books shelved, the learned card shows: "You remember: Mark Shelf"`);
    else r.fail(`no learned card after ${shelved} books shelved`);
    await shot('01_learned_card');
    if (card) {
      await H.keyboard.press('Enter');
      let gone = false;                                       // (up to 60 frames: a wait counted in game frames, not paint)
      // (the card's text stays set when it is hidden: is the node SHOWN, every parent with it -- game.shown)
      const cardText = await H.evaluate(() => {
        for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0 && i < 100000; i++) {
          const p = Module._bliss_ui_text(e);
          if (p && /^You remember: Mark Shelf/.test(UTF8ToString(p))) return e;
        }
        return -1;
      });
      for (let k = 0; k < 12 && !gone; k++) { await game.frames(H, 5); gone = cardText < 0 || !(await game.shown(H, cardText)); }
      if (gone) r.ok('Enter dismisses the card');
      else r.fail('Enter did not dismiss the learned card');
    }

    // ---- 2. N: the spell line names it ----
    await H.keyboard.press('KeyN'); await game.frames(H, 10);
    if (await waitHud(/Spell: Mark Shelf/, 30)) r.ok('N: the spell line names Mark Shelf');
    else r.fail(`N: no "Spell: Mark Shelf" on the HUD (${(await game.hud(H)).join(' | ').slice(0, 300)})`);
    await shot('02_spell_line');

    // ---- 3. look at a shelf: the offer; right click: marked ----
    if (lastSlot < 0) r.fail('no shelf to look at');
    else {
      await game.standBy(H, pl, lastSlot, centre);
      await lookAtPoint(await game.where(H, lastSlot)); await game.frames(H, 10);
      if (await waitHud(/\[RMB\] mark this shelf/, 30)) r.ok('looking at a shelf, the hover line offers "[RMB] mark this shelf"');
      else r.fail(`looking at a shelf: no "[RMB] mark this shelf" (${(await game.hud(H)).join(' | ').slice(0, 300)})`);
      await shot('03_offer');
      await H.mouse.move(640, 360); await game.frames(H, 2);
      await H.mouse.click(640, 360, { button: 'right' }); await game.frames(H, 10);
      if (await waitHud(/The shelf is marked/, 30)) r.ok('a right click: "The shelf is marked."');
      else r.fail(`a right click: no "The shelf is marked" (${(await game.hud(H)).join(' | ').slice(0, 300)})`);
      if (await waitHud(/\[RMB\] unmark this shelf/, 30)) r.ok('...and the hover line now offers "[RMB] unmark this shelf"');
      else r.fail('...the hover line does not offer the unmark');
      await shot('04_marked');
    }
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
