// SAVE EXPORT AND IMPORT, END TO END (First Playable; game core 2026-12-10: the code was done on 2026-12-08 -- V / I in the
// pause card and on the title, src/mm_player.cpp save_export / save_import / import_take -- and no test had ever exported a
// save or brought one back). In headless Edge, through the player's own keys and the browser's own download and file
// picker (Playwright's download and filechooser events: no test hook stands in for either):
//   1. a game with a book in hand at a known place; Esc, V: the save downloads as manuscript-mastery[-day-N].bsave and the
//      HUD says so;
//   2. the book set down and the keeper walked off; Esc, I, the file chosen: "Imported. Loading it..." and the house comes
//      back as exported -- the keeper where they stood, the book in hand;
//   3. a file that is no save: refused with the engine's sentence, nothing changed;
//   4. a NEW browser (its own storage: no save to Continue) on the title: I, the file chosen: the game opens on it, the
//      keeper where they stood, the book in hand.
// (An older or newer version inside a good file is refused by save_version_refusal, the quick save's own check; mm_slice
// and mm_tests gate that. The engine checksums the file, so one cannot be hand-made here.)
//   node tests/e2e_save_transfer.js [--base ... --no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const OUT = L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'save-transfer'));
const BOOT = { timeout: 240000 };

(async () => {
  const t0 = Date.now();
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const home = L.keyHome(writing);
  const srv = await L.serve(WEB);
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await L.launch(EDGE);
  const room = 'mmsave' + Math.floor(Math.random() * 1e8);
  try {
    const H = await L.watchedPage(browser, srv.base, '?host=' + room, 'host', r);
    // THE BROWSER'S FILE PICKER, INTERCEPTED FROM THE START (the r21-line gates: the shell now opens it INSIDE the I press --
    // engine world_save_import_offer -- and Playwright intercepts pickers only once a 'filechooser' listener has reached the
    // browser; waitForEvent's, made just before the press, could arrive after the picker, which then opened unseen and was
    // dismissed: "inputs 0". A first press on G0 worked only because the game opened the picker a frame later). A listener
    // that does nothing, from the page's start, keeps interception on; each import still waits for its own event
    H.on('filechooser', () => {});
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, BOOT);
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const heldOf = async (p) => p.evaluate(() => {
      const t = Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '';
      const m = /held (-?\d+)/.exec(t);
      return m ? +m[1] : -9;
    });
    const near = (a, b) => Math.hypot(a[0] - b[0], a[2] - b[2]);

    // ---- 1. THE STATE TO KEEP: the Short Key's first volume in hand, the keeper beside where it lay ----
    if (await heldOf(H) >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }   // (the letter, set down)
    const book = await game.byField0(H, 'MMItem', home.ids[0]);
    await game.standBy(H, pl, book, centre);
    await game.cmd(H, OP.GRAB, pl, book);
    await game.frames(H, 60);
    const keptAt = await game.where(H, pl);
    if (await heldOf(H) === book) r.ok(`a book in hand to keep (${home.ids[0]}), the keeper at ${keptAt.map(x => x.toFixed(2)).join(' ')}`);
    else r.fail(`the book was not taken (held ${await heldOf(H)}, want ${book})`);

    const note = (p, write) => p.evaluate(w => UTF8ToString(Module._mm_debug_journal_note(w)), write);
    const words = await note(H, 1);                              // (the keeper's own words in the journal go with the save)

    // ---- EXPORT: Esc, V; the browser's download ----
    await H.keyboard.press('Escape'); await game.frames(H, 10);
    const dl = H.waitForEvent('download', { timeout: 60000 });
    await H.keyboard.press('KeyV');
    const saidP = game.waitHud(H, /Exported: .*\.bsave/, 20);      // (watched from the press: a toast's seconds are few)
    let file = null;
    try {
      const d = await dl;
      const name = d.suggestedFilename();
      file = path.join(OUT, name);
      await d.saveAs(file);
      const size = fs.statSync(file).size;
      if (/^manuscript-mastery(-day-\d+)?\.bsave$/.test(name) && size > 1024) r.ok(`V in the pause card downloads the save: ${name}, ${(size / 1024).toFixed(0)} KB`);
      else r.fail(`the export's file is ${name}, ${size} bytes (want manuscript-mastery[-day-N].bsave, over 1 KB)`);
    } catch (e) { r.fail('V in the pause card downloaded nothing: ' + e.message.split('\n')[0]); }
    const said = await saidP;
    if (said) r.ok(`the HUD says so: "${said.trim()}"`); else r.fail('no "Exported: ….bsave" line on the HUD');
    await H.keyboard.press('Escape'); await game.frames(H, 10);           // back to the game
    await H.screenshot({ path: path.join(OUT, 'save_1_exported.png') });
    if (!file) throw new Error('no exported file: the rest cannot run');

    // ---- 2. THE HOUSE CHANGED, THEN THE FILE BROUGHT BACK ----
    await note(H, 2);
    await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30);
    await game.cmd(H, OP.GOTO, pl, Math.round((keptAt[0] + 4) * 1000), Math.round(keptAt[1] * 1000), Math.round((keptAt[2] + 3) * 1000));
    await game.frames(H, 120);
    const movedTo = await game.where(H, pl);
    if (await heldOf(H) === -1 && near(movedTo, keptAt) > 2) r.ok(`the house changed: the book set down, the keeper ${near(movedTo, keptAt).toFixed(1)} m off`);
    else r.fail(`the house did not change before the import (held ${await heldOf(H)}, ${near(movedTo, keptAt).toFixed(1)} m off)`);
    const importFile = async (p, f, label) => {
      const fc = p.waitForEvent('filechooser', { timeout: 30000 });
      await p.keyboard.press('KeyI');
      try { const c = await fc; await c.setFiles(f); return true; }
      catch (e) {
        // WHY NOT (the title's import, short set 737ea0c8): did the game take the key (its "Choose a saved game" line, shown
        // over a menu), did the shell make a file input, and does a second try after a click into the page (focus) open it
        const why = async () => p.evaluate(() => ({
          inputs: document.querySelectorAll('input[type=file]').length,
          focus: document.activeElement ? document.activeElement.tagName : '-',
          uiFocus: Module._bliss_ui_focus ? Module._bliss_ui_focus() : '?',          // a focused UI field takes every key
          reqs: Module._bliss_shell_req_count ? Module._bliss_shell_req_count() : -1,
          now: Math.round(performance.now()),
          gameReady: window.BLISS_BOOT && BLISS_BOOT.game_ready !== undefined ? Math.round(BLISS_BOOT.game_ready) : 'not yet',
          coverFrames: window.BLISS_BOOT && BLISS_BOOT.cover_frames !== undefined ? Math.round(BLISS_BOOT.cover_frames) : '-',
        })).catch(() => ({}));
        const hud = (await game.hud(p)).filter(l => /Choose a saved game|librarian keeps|NEW GAME|import/i.test(l)).map(l => l.replace(/\s+/g, ' ').slice(0, 100));
        console.log(`  (${label}: no picker; the HUD: ${hud.join(' | ') || '-'}; the page: ${JSON.stringify(await why())})`);
        // first a wait with no click (the project's bindings come with the shell's gameReady), then a click
        await game.frames(p, 300);
        const fcw = p.waitForEvent('filechooser', { timeout: 15000 });
        await p.keyboard.press('KeyI');
        const waited = await fcw.then(async c => { await c.setFiles(f); return true; }).catch(() => false);
        console.log(`  (${label}: I again after a wait, no click: ${waited ? 'the picker opened' : 'no picker'}; the page: ${JSON.stringify(await why())})`);
        if (waited) { r.fail(`${label}: I opened no file picker at first, only after a wait (no click)`); return true; }
        await p.mouse.click(5, 5); await game.frames(p, 6);
        const fc2 = p.waitForEvent('filechooser', { timeout: 15000 });
        await p.keyboard.press('KeyI');
        const second = await fc2.then(async c => { await c.setFiles(f); return true; }).catch(() => false);
        console.log(`  (${label}: a second I after a click into the page: ${second ? 'the picker opened' : 'no picker'}; the page: ${JSON.stringify(await why())})`);
        r.fail(`${label}: I opened no file picker${second ? ' until the page had been clicked' : ''}: ${e.message.split('\n')[0]}`);
        return second;
      }
    };
    // (back where the exported keeper stood, within 0.5 m, with the book in hand: polled, the load is frames later)
    // (the keeper and the book by name in the page asked: a new browser's ids are its own)
    const cameBack = async (p, label) => {
      let at = null, held = -9, me = pl, bk = book;
      for (let k = 0; k < 120; k++) {
        await game.frames(p, 15);
        if (p !== H) { me = (await game.ids(p, ['Librarian'])).Librarian; bk = await game.byField0(p, 'MMItem', home.ids[0]).catch(() => -1); }
        at = await game.where(p, me); held = await heldOf(p);
        if (near(at, keptAt) < 0.5 && held === bk) break;
      }
      if (near(at, keptAt) < 0.5 && held === bk) r.ok(`${label}: the house as exported -- the keeper ${near(at, keptAt).toFixed(2)} m from where they stood, the book in hand`);
      else r.fail(`${label}: not the exported house (the keeper ${near(at, keptAt).toFixed(1)} m off, held ${held}, want ${bk})`);
      const got = await note(p, 0);
      if (got === words && words.includes('\n')) r.ok(`${label}: the keeper's own words in the journal came with it`);
      else r.fail(`${label}: the journal's words are ${JSON.stringify(got)}, want ${JSON.stringify(words)}`);
    };
    await H.keyboard.press('Escape'); await game.frames(H, 10);
    if (await importFile(H, file, 'the pause card')) {
      const line = await game.waitHud(H, /Imported\. Loading it/, 20);
      if (line) r.ok('I in the pause card takes the file: "Imported. Loading it…"'); else r.fail('no "Imported. Loading it…" after the file was chosen');
      await cameBack(H, 'the import');
      await H.screenshot({ path: path.join(OUT, 'save_2_imported.png') });
    }

    // ---- 3. A FILE THAT IS NO SAVE: refused, nothing changed ----
    const junk = path.join(OUT, 'not-a-save.bsave');
    fs.writeFileSync(junk, Buffer.from('this is not a Manuscript Mastery save\n'.repeat(40)));
    const before = await game.where(H, pl);
    await H.keyboard.press('Escape'); await game.frames(H, 10);
    if (await importFile(H, junk, 'a junk file')) {
      const no = await game.waitHud(H, /can't be imported|is not a Manuscript Mastery save|holds no save|could not be read/, 15);
      if (no) r.ok(`a file that is no save is refused: "${no.trim()}"`); else r.fail('a junk file was not refused with a sentence');
      await game.frames(H, 60);
      const after = await game.where(H, pl);
      if (near(after, before) < 0.2 && await heldOf(H) === book) r.ok('nothing changed: the keeper and the book where they were');
      else r.fail(`the refused import changed the house (the keeper ${near(after, before).toFixed(2)} m off, held ${await heldOf(H)})`);
    }
    await H.keyboard.press('Escape'); await game.frames(H, 10);

    // ---- 4. A NEW BROWSER, FROM THE TITLE: its own storage, no save; I brings the file in and the game opens on it ----
    const T = await L.watchedPage(browser, srv.base, '', 'title', r, { title: true });
    T.on('filechooser', () => {});                               // (interception on from the start: above)
    await T.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, BOOT);
    {   // (as e2e_boot: the game's own Title object shown, not only its text -- an early title's text can come first)
      const t = await game.ids(T, ['Title']);
      let up = false;
      for (let k = 0; k < 120 && !up; k++) { await game.frames(T, 5); up = t.Title !== undefined && await game.shown(T, t.Title); }
      if (up && await game.waitHud(T, /NEW GAME/, 10)) r.ok('a new browser boots to the title');
      else r.fail('no title in the new browser');
      await game.frames(T, 30);
    }
    if (await importFile(T, file, 'the title')) {
      const line = await game.waitHud(T, /Imported\. Loading it/, 20);
      if (line) r.ok('I on the title takes the file'); else r.fail('no "Imported. Loading it…" on the title');
      await cameBack(T, 'the title import, a new browser');
      await T.screenshot({ path: path.join(OUT, 'save_3_title_import.png') });
    }
  } catch (e) {
    r.fail('error: ' + (e && e.stack || e));
  } finally {
    await browser.close().catch(() => {});
    srv.stop();
  }
  const secs = Math.round((Date.now() - t0) / 1000);
  console.log(r.failures.length ? `e2e_save_transfer: ${r.failures.length} failure(s) in ${secs} s` : `e2e_save_transfer: clean in ${secs} s, shots in ${OUT}`);
  process.exit(r.failures.length ? 1 : 0);
})();
