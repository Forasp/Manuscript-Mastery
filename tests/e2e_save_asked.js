// THE GAME SAVES WHEN THE PLAYER ASKS, AND ONLY THEN; A LOST GRAPHICS DEVICE SAYS THE TRUTH (issue #97).
//
// A new game in headless MICROSOFT EDGE with ?nolock=1, saved once by Save and quit and continued, then:
//   * the tab reloaded: the save is the one the player made, byte for byte;
//   * the graphics device lost (simulated): the save is still untouched, and the message says that anything since is not saved;
//   * "Save and reload" pressed while the store refuses to write: it says so, and the page stays;
//   * pressed again: the game is saved, the page reloads, and Continue goes back to that moment (the run's timer).
// A screenshot at each step goes to --shots (default build/review-shots/save_asked). The device's loss is an error in the
// console by design; any other console or page error, failed request or HTTP error fails (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_save_asked.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'save_asked')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  // (the lost device and the refused write are this test's own doing: their console errors are let off, no others)
  const own = { on: false }, rr = { ...r, fail: m => (own.on && /console error: .*(device|storage|store|IndexedDB|quota|save)/i.test(m) ? console.log('  (expected: ' + m.slice(0, 150) + ')') : r.fail(m)) };
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', rr, { title: true });
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    const until = async (f, frames) => { for (let k = 0; k < frames; k += 2) { if (await f()) return true; await game.frames(H, 2); } return false; };
    let ids = {};
    const shown = async n => ids[n] !== undefined && game.shown(H, ids[n]);
    const booted = async () => {
      await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
      ids = await game.ids(H, ['Title', 'Title Row 0', 'Title Row 1', 'Title Card', 'HUD Pause Card', 'HUD Pause Button 3', 'HUD Run Line']);
      if (!(await until(() => shown('Title'), 3600))) throw new Error('the title never showed');
      await game.frames(H, 20);
    };
    const clickOn = async n => {
      if (ids[n] === undefined) throw new Error('no node named ' + n);
      const [x, y, w, h] = await H.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
        return [c.left + Module._bliss_ui_rect(e, 0), c.top + Module._bliss_ui_rect(e, 1), Module._bliss_ui_rect(e, 2), Module._bliss_ui_rect(e, 3)]; }, ids[n]);
      await H.mouse.move(x + w / 2, y + h / 2); await game.frames(H, 4);
      await H.mouse.down(); await game.frames(H, 2); await H.mouse.up(); await game.frames(H, 8);
    };
    const played = async () => { if (!(await until(async () => !(await shown('Title')), 900))) throw new Error('the game did not start'); await H.waitForTimeout(3000); await game.frames(H, 30); };
    // the save as it is on storage: its size and a sum of its bytes (the file store, read from IndexedDB by the shell at boot)
    const saved = () => H.evaluate(() => {
      for (let i = 0; i < Module._bliss_files_total(); i++) {
        if (UTF8ToString(Module._bliss_file_name_at(i)) !== 'mm/quick.sav') continue;
        const at = Module._bliss_file_data_at ? Module._bliss_file_data_at(i) : 0, n = Module._bliss_file_size_at ? Module._bliss_file_size_at(i) : -1;
        let h = 2166136261;
        if (at) for (let k = 0; k < n; k++) { h ^= Module.HEAPU8[at + k]; h = Math.imul(h, 16777619) >>> 0; }
        return `${n} bytes, ${h.toString(16)}`;
      }
      return 'none';
    });
    const run = () => H.evaluate(e => { const p = Module._bliss_ui_text(e); return p ? UTF8ToString(p) : ''; }, ids['HUD Run Line']);
    const seconds = s => { const m = /(\d+):(\d\d)(?:\.(\d))?/.exec(s); return m ? +m[1] * 60 + +m[2] : -1; };
    const diag = () => H.evaluate(() => (document.getElementById('bliss-diag') || {}).textContent || '');

    // ---- a game, saved by the player ----
    await booted();
    await clickOn('Title Row 1');
    await until(() => shown('Title Card'), 60);
    await H.keyboard.press('Enter');
    await played();
    await H.keyboard.press('Escape'); await until(() => shown('HUD Pause Card'), 60);
    await clickOn('HUD Pause Button 3');
    if (!(await until(() => shown('Title'), 300))) throw new Error('Save and quit did not come back to the title');
    await H.waitForTimeout(2000);
    const first = await saved();
    if (first === 'none') throw new Error('Save and quit saved nothing');
    console.log(`  (the player's save: ${first})`);
    await clickOn('Title Row 0');
    await played();
    await H.waitForTimeout(3000);

    // ---- 1. the tab reloaded, mid-game ----
    await H.reload(); await booted();
    const second = await saved();
    if (second === first) r.ok('the tab reloaded in the middle of a game: the player\'s save is as they made it');
    else r.fail(`a reload changed the save: ${first} -> ${second}`);
    await clickOn('Title Row 0');
    await played();
    await H.waitForTimeout(4000);

    // ---- 2. the graphics device lost ----
    own.on = true;
    await H.evaluate(() => { window.__here = 1; BlissWebGPU.simulateDeviceLoss(); });
    await H.waitForFunction(() => BlissDiag.shown === 'device-lost', null, { timeout: 20000 });
    await H.waitForTimeout(1500);
    await shot('01_device_lost');
    const said = await diag();
    if (/since your last save is not saved/i.test(said) && !/was saved/i.test(said)) r.ok('a lost device: the message says that what came since the last save is not saved');
    else r.fail(`a lost device says: ${said.slice(0, 300)}`);
    const third = await saved();
    if (third === first) r.ok('...and nothing was saved unasked'); else r.fail(`a lost device changed the save by itself: ${first} -> ${third}`);
    const press = async () => { await H.waitForTimeout(700); await H.click('#bliss-diag button[data-action=save]'); };

    // ---- 3. a save that cannot be written ----
    await H.evaluate(() => { window.__filesFail = 'QuotaExceededError'; });
    await press();
    await H.waitForFunction(() => /could not be saved/i.test((document.getElementById('bliss-diag') || {}).textContent || ''), null, { timeout: 30000 });
    await shot('02_save_failed');
    if (await H.evaluate(() => window.__here) === 1) r.ok('a save the browser refuses is said so, and the page stays'); else r.fail('the page reloaded though the save failed');
    await H.evaluate(() => { window.__filesFail = ''; });

    // ---- 4. Save and reload, and Continue ----
    const t0 = seconds(await run());
    await H.waitForTimeout(700);
    await Promise.all([H.waitForNavigation({ timeout: 60000 }), H.click('#bliss-diag button[data-action=save]')]);
    own.on = false;
    await booted();
    const fourth = await saved();
    if (fourth !== first && fourth !== 'none') r.ok('"Save and reload" saves the game'); else r.fail(`"Save and reload" left the save at ${fourth}`);
    await clickOn('Title Row 0');
    if (!(await until(async () => !(await shown('Title')), 900))) r.fail('Continue did not play the save');
    await game.frames(H, 30);
    const t1 = seconds(await run());
    await shot('03_continued');
    if (t0 > 0 && t1 >= t0 - 1 && t1 <= t0 + 8) r.ok(`Continue goes back to that moment (the run at ${t0} s when saved, ${t1} s continued)`);
    else r.fail(`Continue is at ${t1} s of the run; it was saved at ${t0} s`);
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
