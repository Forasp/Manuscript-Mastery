// A LETTER READS AS A SHEET OF PAPER, NOT A BOUND BOOK; A TITLE NEVER TAKES A DROP CAP (issue #61).
//
// Boots a new game (title skipped) in headless MICROSOFT EDGE with ?nolock=1 -- the Letter of Appointment is in the hands
// from the start -- and reads as a player does (F):
//   * the letter opens on the sheet's art (reading_sheet), with no drop cap anywhere on its first page;
//   * when the letter runs to a second page, turning to it shows the sheet's back (reading_sheet_back), turning back its
//     front, the page count the same throughout;
//   * while it is read the small letter in the hands is not drawn (the page is the letter), and it is back when it closes;
//   * a book (the Short Key) still opens on a book's art, its title without a drop cap, its text with one.
// A screenshot at each step goes to --shots (default build/review-shots/reading_sheet). Fails on any console or page
// error, failed request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_reading_sheet.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'reading_sheet')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r);
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(H, /teja/, 60);
    await H.waitForTimeout(6000);                             // (the reading art is fetched a few seconds after the boot)
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    // the open reading view: its art, its page and count, and each drop cap on the page(s) showing, with the letter it is
    // and where in the text it starts (0 is the title's first letter)
    const view = () => H.evaluate(() => {
      const M = Module;
      if (!M._bliss_reading_is_open()) return { open: false, caps: [] };
      const caps = [];
      const stride = M._bliss_ui_rich_frag_stride();
      for (const k of [4, 5]) {
        const n = M._bliss_reading_node(k);
        if (n < 0 || M._bliss_ui_get(n, 0) < 0.5) continue;
        const count = M._bliss_ui_rich_frag_count(n), at = M._bliss_ui_rich_frags(n) >> 2;
        for (let i = 0; i < count; i++) if (M.HEAPF32[at + i * stride + 6] & 1) caps.push(M.HEAPF32[at + i * stride + 4]);
      }
      return { open: true, art: UTF8ToString(M._bliss_ui_image(M._bliss_reading_node(2))), page: M._bliss_reading_page(),
               pages: M._bliss_reading_page_count(), caps };
    });
    const waitView = async (ok, frames) => { let v = await view(); for (let k = 0; k < frames && !ok(v); k += 5) { await game.frames(H, 5); v = await view(); } return v; };
    const say = v => JSON.stringify(v);
    // the held thing, drawn or not: its drawn parts' own flag is the hands' (mm_player.cpp hands_behind_menus says so)
    const pageIsHeld = () => H.evaluate(() => /the page is the held/.test(UTF8ToString(Module._mm_debug_hands_text())));
    const once = async (what, open) => {
      if (await pageIsHeld() === open) r.ok(open ? `${what} read: the one in the hands is not drawn` : `${what} closed: it is in the hands again`);
      else r.fail(open ? `${what} read, and still drawn in the hands beside its page` : `${what} closed, and not back in the hands`);
    };

    // ---- 1. the letter: a sheet, no drop cap ----
    await H.keyboard.press('KeyF');
    let v = await waitView(x => x.open, 120);
    await game.frames(H, 40);
    v = await view();
    await shot('01_letter_front');
    if (v.open && v.art === 'reading_sheet') r.ok(`the letter opens on a sheet of paper (${v.pages} page${v.pages === 1 ? '' : 's'})`);
    else r.fail(`the letter did not open on reading_sheet (${say(v)})`);
    if (v.open && !v.caps.length) r.ok('no drop cap on the letter: not its title, not its text');
    else r.fail(`a drop cap on the letter (${say(v)})`);
    await once('the letter', true);

    // ---- 2. its back, when it has one ----
    if (v.open && v.pages > 1) {
      const pages = v.pages;
      await H.keyboard.press('KeyX');
      v = await waitView(x => x.page === 1, 120);
      await game.frames(H, 40);
      await shot('02_letter_back');
      if (v.page === 1 && v.art === 'reading_sheet_back' && v.pages === pages) r.ok('the page turned: the sheet\'s back, the text going on');
      else r.fail(`the page turned: want page 1 on reading_sheet_back of ${pages} (${say(v)})`);
      await H.keyboard.press('KeyZ');
      v = await waitView(x => x.page === 0, 120);
      if (v.page === 0 && v.art === 'reading_sheet' && v.pages === pages) r.ok('turned back: the front again');
      else r.fail(`turned back: want page 0 on reading_sheet (${say(v)})`);
    } else console.log('  (the letter fits one side at this size: its back is not shown)');
    await H.keyboard.press('KeyF');
    v = await waitView(x => !x.open, 120);
    if (!v.open) r.ok('F closes it');
    else r.fail('F did not close the letter');
    await game.frames(H, 20);
    await once('the letter', false);
    await shot('02b_letter_closed');

    // ---- 3. a book is still a book, its title without a drop cap ----
    await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 40);
    const book = await game.byField0(H, 'MMItem', L.keyHome(writing).ids[0]);
    await game.standBy(H, pl, book, centre);
    await game.cmd(H, OP.GRAB, pl, book); await game.frames(H, 90);
    await H.keyboard.press('KeyF');
    await waitView(x => x.open, 120);
    await game.frames(H, 40);
    v = await view();
    await shot('03_book');
    if (v.open && /^reading_/.test(v.art) && !/sheet/.test(v.art)) r.ok(`a book still opens on a book (${v.art})`);
    else r.fail(`the Short Key did not open on a book's art (${say(v)})`);
    await once('the book', true);
    if (v.open && !v.caps.includes(0)) r.ok('its title has no drop cap');
    else r.fail(`the book's title has a drop cap (${say(v)})`);
    if (v.caps.some(at => at > 0)) r.ok('its text still opens with one');
    else r.fail(`the book's text has lost its drop cap (${say(v)})`);
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
