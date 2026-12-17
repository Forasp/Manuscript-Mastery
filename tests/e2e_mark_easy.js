// MARK SHELF ON EASY SHOWS ITS BOOKS THROUGH EVERYTHING (the director's ruling); on Normal and Hard only what is in view.
//
// One new game in headless MICROSOFT EDGE with ?nolock=1. The Seventh's register lies in the drop room's shut hopper, so
// nothing of it can be seen: with its shelf (the Register Case) marked and the keeper beside the hopper,
//   * on Normal and on Hard no gold is drawn where it lies; on Easy its outline is, and back on Normal it goes;
//   * the same books are marked on each (the reach and the room rule do not change);
//   * then a floor book's shelf, the whole room's reach, from the middle of the Vestibule: shots, and the frame times, on
//     Normal beside Easy (a pile of lines is for the eye to judge).
// Shots go to --shots (default build/review-shots/mark_easy). Fails on any console or page error.
//
//   node tests/e2e_mark_easy.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'mark_easy')));
const EDGE = L.edge();
const r = L.reporter();
const OP_DIFFICULTY = 107;                                    // (src/mm_world.h)
const NAMES = ['Easy', 'Normal', 'Hard'];

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r);
    const shot = name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Hopper', 'Room: Vestibule']);
    const pl = ids.Librarian, hop = await game.where(H, ids.Hopper), room = await game.where(H, ids['Room: Vestibule']);
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    const look = async q => {
      const e = await game.where(H, pl), dx = q[0] - e[0], dz = q[2] - e[2];
      await H.evaluate(([a, b]) => Module._mm_debug_look(a, b), [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(e[1] + 1.6 - q[1], Math.hypot(dx, dz)) * 1000)]);
      await game.frames(H, 10);
    };
    const set = async d => { await game.cmd(H, OP_DIFFICULTY, pl, d); await game.frames(H, 30); };
    // the gold the outline is drawn in (1, 0.8, 0.2), counted over the picture's middle, clear of the HUD's own gold
    const gold = async () => {
      const png = (await H.screenshot()).toString('base64');
      return H.evaluate(async b64 => {
        const im = await createImageBitmap(await (await fetch('data:image/png;base64,' + b64)).blob());
        const c = new OffscreenCanvas(im.width, im.height), g = c.getContext('2d'); g.drawImage(im, 0, 0);
        const x = Math.round(im.width * 0.25), y = Math.round(im.height * 0.36), w = Math.round(im.width * 0.5), h = Math.round(im.height * 0.5);
        const d = g.getImageData(x, y, w, h).data; let n = 0;
        for (let k = 0; k < d.length; k += 4) n += d[k] > 235 && Math.abs(d[k + 1] - 204) < 22 && Math.abs(d[k + 2] - 51) < 30;
        return n;
      }, png);
    };
    const marked = () => H.evaluate(() => Module._mm_debug_mark_glow());

    // ---- 1. the Seventh's register, in the shut hopper ----
    const seventh = await game.byField0(H, 'MMItem', 'register-of-keepers-seventh');
    await game.cmd(H, OP.GOTO, pl, Math.round((hop[0] - 0.2) * 1000), 0, Math.round((hop[2] + 1.0) * 1000));
    await game.frames(H, 30);
    await H.mouse.move(640, 360); await game.frames(H, 10);
    await look([hop[0], 0.4, hop[2]]);
    const homeSlot = await H.evaluate(e => Module._mm_debug_mark_home(e, 0), seventh);
    if (homeSlot >= 0) r.ok("the register's shelf is marked"); else r.fail('the register has no shelf to mark');
    const seen = {}, count = {};
    for (const [tag, d] of [['normal', 1], ['hard', 2], ['easy', 0], ['normal_again', 1]]) {
      await set(d);
      seen[tag] = await gold(); count[tag] = await marked();
      await shot(`1_hopper_${tag}`);
      console.log(`  (the shut hopper, ${NAMES[d]}: ${count[tag]} books marked, ${seen[tag]} gold pixels)`);
    }
    if (count.easy > 0 && new Set(Object.values(count)).size === 1) r.ok(`the same books are marked on each difficulty (${count.easy})`);
    else r.fail(`books marked: ${JSON.stringify(count)}`);
    if (seen.easy > seen.normal + 150) r.ok(`on Easy the register's outline shows through the hopper (${seen.easy} gold pixels, ${seen.normal} on Normal)`);
    else r.fail(`on Easy no outline through the hopper: ${JSON.stringify(seen)}`);
    if (Math.abs(seen.hard - seen.normal) < 100 && Math.abs(seen.normal_again - seen.normal) < 100) r.ok('on Normal and Hard it does not, and going back from Easy takes it away');
    else r.fail(`the gold on Normal and Hard: ${JSON.stringify(seen)}`);

    // ---- 2. the whole room: how the lines read, and what they cost ----
    await game.cmd(H, OP.GOTO, pl, Math.round(room[0] * 1000), 0, Math.round(room[2] * 1000)); await game.frames(H, 40);
    const times = () => H.evaluate(() => new Promise(done => {
      const t = []; let was = performance.now();
      const f = now => { t.push(now - was); was = now; if (t.length < 181) requestAnimationFrame(f); else { t.shift(); t.sort((a, b) => a - b); done([t[90], t[171]]); } };
      requestAnimationFrame(f);
    }));
    let most = -1, best = -1;                                  // (the shelf with the most of its books about the floor)
    for (let k = 0; k < 24; k++) {
      const b = await H.evaluate(n => Module._mm_debug_plain_book_near(n), k);
      if (b < 0) break;
      await H.evaluate(e => Module._mm_debug_mark_home(e, 1), b); await game.frames(H, 8);
      const n = await marked();
      if (n > most) { most = n; best = b; }
    }
    if (best < 0) r.fail('no loose book to mark the shelf of');
    else {
      await H.evaluate(e => Module._mm_debug_mark_home(e, 1), best); await game.frames(H, 20);
      const at = await game.where(H, best);
      const bare = await H.evaluate(() => Module._mm_debug_mark_home(-1, 0)).then(() => game.frames(H, 20)).then(times);
      console.log(`  (frame times, no shelf marked: median ${bare[0].toFixed(1)} ms, 95th ${bare[1].toFixed(1)} ms)`);
      await H.evaluate(e => Module._mm_debug_mark_home(e, 1), best); await game.frames(H, 20);
      for (const d of [1, 0]) {
        await set(d);
        for (const [tag, q] of [['at_it', at], ['west', [room[0] - 8, 0.4, room[2]]], ['east', [room[0] + 8, 0.4, room[2]]]]) { await look(q); await shot(`2_room_${NAMES[d]}_${tag}`); }
        const t = await times();
        console.log(`  (frame times, ${await marked()} books marked over the whole room, ${NAMES[d]}: median ${t[0].toFixed(1)} ms, 95th ${t[1].toFixed(1)} ms)`);
      }
      r.ok(`the whole room marked, ${most} books: shots and times taken`);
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
