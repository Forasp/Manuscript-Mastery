// DIAGNOSIS: WHAT THE SCREEN SAYS AS A NEW GAME'S BOOKS ARE SHELVED (the playtest: "shelf marked" seen on every shelving,
// with no shelf ever marked and the ability never seen learned).
//
// Boots a new game (title skipped) in headless MICROSOFT EDGE with ?nolock=1 and shelves the Vestibule's loose volumes
// at their homes one by one, as a player would (taken, carried to the home, placed), up to 15. Before and after each,
// every line the HUD shows is read; each line new after a shelving is printed, the objective line too, and whether the
// keeper knows Mark Shelf by then. Nothing is cast and no key but the take and the place is sent.
//
//   node tests/probe_mark_on_shelve.js [--web build/web/bliss] [--no-publish]
// Exit code 0 when it ran (it reports, it does not judge); 1 when it could not.
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r);
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule', 'HUD Objective', 'HUD Objective Note']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const homeOf = () => H.evaluate(() => Module._mm_debug_home_slot());
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const text = e => e === undefined ? '' : H.evaluate(e => { const p = Module._bliss_ui_text(e); return p ? UTF8ToString(p) : ''; }, e);
    const objective = async () => `objective "${await text(ids['HUD Objective'])}", note "${await text(ids['HUD Objective Note'])}"`;
    const lines = async () => new Set((await game.hud(H)).map(s => s.trim()).filter(Boolean));
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    console.log(`  (before any shelving: ${await objective()})`);
    let shelved = 0, skip = 0;
    for (let attempt = 0; attempt < 40 && shelved < 15; attempt++) {
      const b = await H.evaluate(k => Module._mm_debug_plain_book_near(k), skip);
      if (b < 0) { console.log('  (no plain loose book with a home in this room left)'); break; }
      await game.standBy(H, pl, b, centre);
      await game.cmd(H, OP.GRAB, pl, b); await game.frames(H, 30);
      const h = await homeOf();
      if (h < 0) { skip++; await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); continue; }
      await game.standBy(H, pl, h, centre);
      const before = await lines();
      await game.cmd(H, OP.PLACE, pl, h);
      // every line that appears over the next ~2 s, sampled every 10 frames
      const seen = new Set();
      for (let k = 0; k < 12; k++) {
        await game.frames(H, 10);
        for (const s of await lines()) if (!before.has(s)) seen.add(s);
      }
      if (await held() >= 0) { skip++; console.log(`  (volume ${b} was not shelved at its home ${h})`); await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); continue; }
      shelved++;
      console.log(`  shelving ${shelved} (volume ${b} at slot ${h}): new lines ${JSON.stringify([...seen])}; ${await objective()}`);
      const marky = [...seen].filter(s => /mark/i.test(s));
      if (marky.length) console.log(`    MARK LINE after shelving ${shelved}: ${JSON.stringify(marky)}`);
    }
    r.ok(`shelved ${shelved} volumes and reported each`);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
