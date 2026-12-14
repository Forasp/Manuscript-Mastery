// ART'S CLOSE-UPS (art, 2026-12-02): a Reading Room shelf of merged volumes from about 1.3 m, unidentified (bands rubbed,
// numerals on their plates), then the same shelf with the room's books identified (each band at 2 + stratum, each cover
// book on its own layer: src/mm_library.cpp, the library's tick). Headless Edge only, no pointer lock (stub, ?nolock=1).
//   node tests/e2e_art_closeups.js [--base http://127.0.0.1:8315 --no-publish] [--shots <dir>]
// The shots default to build/review-shots/art-closeups/.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const SHOTS = L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'art-closeups'));

(async () => {
  const t0 = Date.now();
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  fs.mkdirSync(SHOTS, { recursive: true });
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(page, /teja/, 60);
    const ids = await game.ids(page, ['Librarian', 'Room: Reading Room']);
    const pl = ids.Librarian, rr = await game.where(page, ids['Room: Reading Room']);
    const look = (yaw, pitch) => page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);

    // into the Reading Room, and about 60 % of its books home (the debug door: shelves the room it stands in)
    await game.cmd(page, OP.GOTO, pl, Math.round(rr[0] * 1000), 0, Math.round(rr[2] * 1000));
    await game.frames(page, 30);
    await game.cmd(page, 121, pl, 0, 60);
    await game.frames(page, 30);
    // a shelved book at eye height (1.1-1.7 m up), its shelf facing the room's middle
    const books = await page.evaluate(([cx]) => {
      const t = COMPID.MMItem[0], out = [];
      const H = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32;
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        const b = Module._bliss_entity_view() / 4 + e * 10;
        const x = H[b], y = H[b + 1], z = H[b + 2];
        if (Math.abs(x - cx) < 40 && y > 1.1 && y < 1.7) out.push([e, x, y, z]);
      }
      return out;
    }, [rr[0]]);
    if (!books.length) { r.fail('no shelved book at eye height in the Reading Room'); return; }
    // the one nearest a wall's middle reads as a shelf front; take the median by distance from the room's middle
    books.sort((a, b) => Math.hypot(a[1] - rr[0], a[3] - rr[2]) - Math.hypot(b[1] - rr[0], b[3] - rr[2]));
    const [be, bx, by, bz] = books[Math.floor(books.length / 2)];
    let dx = rr[0] - bx, dz = rr[2] - bz;
    const dl = Math.hypot(dx, dz) || 1; dx /= dl; dz /= dl;
    const sx = bx + dx * 1.3, sz = bz + dz * 1.3;
    await game.cmd(page, OP.GOTO, pl, Math.round(sx * 1000), 0, Math.round(sz * 1000));
    await game.frames(page, 30);
    const e = await game.where(page, pl);
    const ex = bx - e[0], ey = by - (e[1] + 1.6), ez = bz - e[2];
    await look(Math.atan2(ex, ez), Math.atan2(-ey, Math.hypot(ex, ez)));
    await game.frames(page, 40);
    await page.screenshot({ path: path.join(SHOTS, 'shelf_1_unidentified.png') });
    r.ok(`shelf_1_unidentified.png: ${books.length} books at eye height; book ${be} from ${Math.hypot(bx - e[0], bz - e[2]).toFixed(2)} m`);

    const n = await page.evaluate(() => Module._mm_debug_identify_room());
    await game.frames(page, 40);
    await page.screenshot({ path: path.join(SHOTS, 'shelf_2_identified.png') });
    r.ok(`shelf_2_identified.png: ${n} items identified in the room`);
  } catch (err) {
    r.fail('error: ' + (err && err.stack || err));
  } finally {
    await browser.close().catch(() => {});
    srv.stop();
  }
  console.log(`e2e_art_closeups: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s, shots in ${SHOTS}`);
  process.exit(r.failures.length ? 1 : 0);
})();
