// SETTINGS FROM THE TITLE, BY THE MOUSE (the live build's "frozen" title: Settings opened under the title's own screen,
// and nothing but the arrow keys reached it).
//
// Boots the game to its title (no title skip) in headless MICROSOFT EDGE with ?nolock=1, then, by the pointer alone:
//   * a click on SETTINGS opens the Settings panel, drawn (and the title screen out of its way);
//   * a click on the Text setting's value steps it; a click on the Master bar sets the level where it lands;
//   * a click on the panel's Back button closes it, back on the title;
//   * SETTINGS again, then Escape closes it; SETTINGS again, then a click off the panel closes it;
//   * the title still works after: a click on NEW GAME opens the difficulty card;
//   * the panel READS, from the title and from the pause card: its card stands behind every row and button, every button
//     has a size, the pause's dim is up over the HUD, and no hands or held letter are drawn (nor behind the pause card).
// A screenshot at each step goes to --shots (default build/review-shots/title_settings). Fails on any console or page
// error, failed request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"   # playwright
//   node tests/e2e_title_settings.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'title_settings')));
const EDGE = L.edge();
const r = L.reporter();
const NAMES = ['Title', 'Title Row 0', 'Title Row 1', 'Title Row 4', 'Title Card', 'Sound Panel', 'Setting: Text Value', 'Sound: Master Value'];

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r, { title: true });
    const shot = async name => page.screenshot({ path: path.join(SHOTS, name + '.png') });
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
    const ids = await game.ids(page, NAMES);
    for (const n of NAMES) if (ids[n] === undefined) r.fail('no UI node named ' + n);
    const shown = async n => ids[n] !== undefined && game.shown(page, ids[n]);
    const until = async (f, frames) => { for (let k = 0; k < frames; k++) { if (await f()) return true; await game.frames(page, 1); } return false; };
    const text = async e => page.evaluate(e => { const p = Module._bliss_ui_text(e); return p ? UTF8ToString(p) : ''; }, e);
    // a node's rectangle in page px; a node found by its text (a run-time one: the panel's Back button)
    const rect = async e => page.evaluate(e => {
      const c = document.querySelector('canvas').getBoundingClientRect();
      return [c.left + Module._bliss_ui_rect(e, 0), c.top + Module._bliss_ui_rect(e, 1), Module._bliss_ui_rect(e, 2), Module._bliss_ui_rect(e, 3)];
    }, e);
    const byText = async want => page.evaluate(want => {
      for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0 && i < 100000; i++) {
        const p = Module._bliss_ui_text(e);
        if (p && UTF8ToString(p) === want) return e;
      }
      return -1;
    }, want);
    const clickAt = async (x, y) => {
      await page.mouse.move(x, y); await game.frames(page, 4);
      await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 6);
    };
    const click = async e => { if (e === undefined) throw new Error('a click on a node this test never looked up (NAMES)'); const [x, y, w, h] = await rect(e); await clickAt(x + w / 2, y + h / 2); };
    const openSettings = async why => {
      await click(ids['Title Row 4']);
      const ok = await until(async () => (await shown('Sound Panel')) && !(await shown('Title')), 30);
      if (ok) r.ok(`${why}: a click on SETTINGS opens the Settings panel, drawn, the title screen out of its way`);
      else r.fail(`${why}: a click on SETTINGS: panel ${await shown('Sound Panel')}, title still up ${await shown('Title')}`);
      return ok;
    };
    // the panel reads: its card (the panel's own rectangle) holds every one of its nodes, the buttons have a size, the dim is
    // up with the pause card out of the way, and the hands are not drawn
    const handsDrawn = async () => page.evaluate(() => !/not drawn/.test(UTF8ToString(Module._mm_debug_hands_text())));
    const reads = async from => {
      const bad = await page.evaluate(panel => {
        const R = e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k));
        const [px, py, pw, ph] = R(panel), out = [];
        if (pw < 300 || ph < 300) out.push(`the card is ${pw.toFixed(0)} x ${ph.toFixed(0)}`);
        for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0 && i < 100000; i++) {
          if (Module._bliss_ui_parent(e) !== panel || Module._bliss_ui_get(e, 0) < 0.5) continue;
          const [x, y, w, h] = R(e), t = Module._bliss_ui_text(e), n = t ? UTF8ToString(t) : '#' + e;
          if (w <= 0 || h <= 0) out.push(`"${n}" is ${w.toFixed(0)} x ${h.toFixed(0)}`);
          else if (x < px - 1 || y < py - 1 || x + w > px + pw + 1 || y + h > py + ph + 1) out.push(`"${n}" stands outside the card`);
        }
        return out;
      }, ids['Sound Panel']);
      if (bad.length) r.fail(`${from}: the Settings panel does not read: ${bad.slice(0, 6).join('; ')}${bad.length > 6 ? ` (+${bad.length - 6})` : ''}`);
      else r.ok(`${from}: the Settings card stands behind every row and button`);
      const pause = await game.ids(page, ['HUD Pause', 'HUD Pause Card']);
      if (await game.shown(page, pause['HUD Pause']) && !(await game.shown(page, pause['HUD Pause Card']))) r.ok(`${from}: the dim is up behind Settings, the pause card aside`);
      else r.fail(`${from}: no dim behind Settings, or the pause card shows through it`);
      if (await handsDrawn()) r.fail(`${from}: the hands are drawn behind Settings`); else r.ok(`${from}: no hands or held letter behind Settings`);
    };
    // BEHIND SETTINGS FROM THE TITLE, the title's own picture, darkened -- not the house, which is still loading: the two
    // screens beside the card (right of it, clear of the title's rows) go light and dark together, and this one is darker
    const sameBehind = async (title, settings) => {
      const [c, dark] = await page.evaluate(async shots => {
        const lum = async s => {
          const i = await createImageBitmap(new Blob([Uint8Array.from(atob(s), c => c.charCodeAt(0))], { type: 'image/png' }));
          const g = new OffscreenCanvas(i.width, i.height).getContext('2d'); g.drawImage(i, 0, 0);
          const d = g.getImageData(900, 220, 340, 420).data, out = [];
          for (let k = 0; k < d.length; k += 4) out.push(d[k] + d[k + 1] + d[k + 2]);
          return out;
        };
        const A = await lum(shots[0]), B = await lum(shots[1]), mean = v => v.reduce((s, x) => s + x, 0) / v.length;
        const a = mean(A), b = mean(B);
        let ab = 0, aa = 0, bb = 0;
        for (let k = 0; k < A.length; k++) { ab += (A[k] - a) * (B[k] - b); aa += (A[k] - a) ** 2; bb += (B[k] - b) ** 2; }
        return [ab / Math.sqrt(aa * bb || 1), b / (a || 1)];
      }, [title.toString('base64'), settings.toString('base64')]);
      if (c > 0.9 && dark < 0.9) r.ok(`behind Settings is the title's own picture, darkened (alike ${c.toFixed(2)}, ${Math.round(dark * 100)} % as bright)`);
      else r.fail(`behind Settings is not the title's picture (alike ${c.toFixed(2)}, ${Math.round(dark * 100)} % as bright): 00_title.png, 01_settings.png`);
    };
    const backOnTitle = async how => {
      const ok = await until(async () => !(await shown('Sound Panel')) && (await shown('Title')), 30);
      if (ok) r.ok(`${how} closes Settings, back on the title`);
      else r.fail(`${how} did not close Settings (panel ${await shown('Sound Panel')}, title ${await shown('Title')})`);
    };

    if (await until(() => shown('Title'), 3600)) r.ok('the title is up');
    else throw new Error('the title never showed');
    // the corner says which build this is: a release's tag, or "dev" and the commit (tools/version.cmake)
    const stampId = (await game.ids(page, ['Title Stamp']))['Title Stamp'];
    const stamp = stampId === undefined ? '' : await text(stampId);
    if (/^(v\d+\.\d+\S*|dev \u00b7 [0-9a-f]{7,})$/.test(stamp)) r.ok(`the corner names the build: "${stamp}"`);
    else r.fail(`the corner does not name the build: "${stamp}"`);
    await game.frames(page, 20);
    const titleShot = await shot('00_title');
    // ---- 1: open by a click; change two settings by clicks; close by Back ----
    if (await openSettings('first')) {
      await reads('from the title');
      await sameBehind(titleShot, await shot('01_settings'));
      await page.setViewportSize({ width: 960, height: 720 }); await game.frames(page, 20);
      await reads('from the title at 4:3');
      await shot('01b_settings_4x3');
      await page.setViewportSize({ width: 1280, height: 720 }); await game.frames(page, 20);
      const t0 = await text(ids['Setting: Text Value']);
      await click(ids['Setting: Text Value']);
      const t1 = await text(ids['Setting: Text Value']);
      if (t1 && t1 !== t0) r.ok(`a click on the Text setting steps it ("${t0}" -> "${t1}")`);
      else r.fail(`a click on the Text setting did nothing ("${t0}" -> "${t1}")`);
      const m0 = await text(ids['Sound: Master Value']);
      // the Master bar: the track its fill is anchored in (the fill's parent, hud_ops.py)
      const fillId = (await game.ids(page, ['Sound: Master Fill']))['Sound: Master Fill'];
      const bar = fillId === undefined ? -1 : await page.evaluate(e => Module._bliss_ui_parent(e), fillId);
      if (bar >= 0) {
        const [x, y, w, h] = await rect(bar);
        await clickAt(x + w * 0.25, y + h / 2);
        const m1 = await text(ids['Sound: Master Value']);
        if (m1 && m1 !== m0) r.ok(`a click a quarter along the Master bar sets it ("${m0}" -> "${m1}")`);
        else r.fail(`a click on the Master bar did nothing ("${m0}" -> "${m1}")`);
        await clickAt(x + w * 0.66, y + h / 2);           // (back near where it was)
      } else r.fail('no Master bar found (Sound: Master Fill)');
      await shot('02_changed');
      const back = await byText('Back');
      if (back < 0) r.fail('no Back button on the Settings panel');
      else { await click(back); await backOnTitle('a click on Back'); }
    }
    // ---- 2: open again; Escape ----
    if (await openSettings('second')) {
      await page.keyboard.press('Escape'); await game.frames(page, 6);
      await backOnTitle('Escape');
    }
    // ---- 3: open again; a click off the panel ----
    if (await openSettings('third')) {
      await clickAt(30, 30);
      await backOnTitle('a click off the panel');
    }
    await shot('03_title_again');
    // ---- 4: the title still works ----
    await click(ids['Title Row 1']);
    if (await until(() => shown('Title Card'), 30)) r.ok('the title still works after: a click on NEW GAME opens the difficulty card');
    else r.fail('after Settings, a click on NEW GAME did nothing');
    await shot('04_new_game_card');
    // ---- 5: the same panel from the pause card, in play ----
    await page.keyboard.press('Enter');                       // (the card's chosen difficulty: a new game)
    if (await until(async () => !(await shown('Title')) && !(await shown('Title Card')), 600)) r.ok('NEW GAME starts the game');
    else r.fail('NEW GAME did not start the game');
    await game.frames(page, 30);
    const pids = await game.ids(page, ['HUD Pause Card', 'HUD Pause Button 1']);
    if (await handsDrawn()) r.ok('in play the hands are drawn'); else r.fail('in play the hands are not drawn');
    await shot('05a_in_play');
    await page.keyboard.press('Escape'); await game.frames(page, 6);
    if (!(pids['HUD Pause Card'] !== undefined && await game.shown(page, pids['HUD Pause Card']))) r.fail('Escape in play did not open the pause card');
    else {
      if (await handsDrawn()) r.fail('the hands are drawn behind the pause card'); else r.ok('no hands behind the pause card');
      await shot('05b_pause');
      await click(pids['HUD Pause Button 1']);
      if (await until(() => shown('Sound Panel'), 30)) r.ok('from the pause card, a click on Settings opens the panel');
      else r.fail('from the pause card, a click on Settings did not open the panel');
      const p0 = await text(ids['Setting: Text Value']);
      await click(ids['Setting: Text Value']);
      const p1 = await text(ids['Setting: Text Value']);
      if (p1 && p1 !== p0) r.ok(`from the pause card, a click on the Text setting steps it ("${p0}" -> "${p1}")`);
      else r.fail(`from the pause card, a click on the Text setting did nothing ("${p0}" -> "${p1}")`);
      await reads('from the pause card');
      await shot('05_pause_settings');
      const back = await byText('Back');
      if (back >= 0) await click(back);
      if (await until(async () => !(await shown('Sound Panel')) && await game.shown(page, pids['HUD Pause Card']), 30))
        r.ok('...and Back returns to the pause card');
      else r.fail('...Back did not return to the pause card');
      await page.keyboard.press('Escape');
      if (await until(async () => !(await game.shown(page, pids['HUD Pause Card'])), 30)) {
        if (await handsDrawn()) r.ok('the menu closed, the hands are back'); else r.fail('the menu closed, and the hands are not drawn');
        await shot('06_in_play_again');
        // ---- 6: SAVED, QUIT AND CONTINUED, all by the mouse: a loaded game's HUD is a new one, and its menus took no click
        //         (a click on the card's Settings went through to the game, and only resumed it) ----
        await page.keyboard.press('Escape'); await game.frames(page, 20);
        const quit = (await game.ids(page, ['HUD Pause Button 3']))['HUD Pause Button 3'];
        await click(quit);
        if (!(await until(() => shown('Title'), 300))) r.fail('Save and quit, clicked, did not come back to the title');
        else {
          await page.waitForTimeout(1500);                     // (the save on storage)
          await click(ids['Title Row 0']);
          if (await until(async () => !(await shown('Title')), 600)) r.ok('a click on Continue plays the save');
          else r.fail('a click on Continue did nothing');
          await page.waitForTimeout(3000); await game.frames(page, 60);
          const again = await game.ids(page, ['HUD Pause Card', 'HUD Pause Button 1', 'Sound Panel', 'HUD Paused Chip', 'HUD Run Line']);
          // ...and the house runs (it was saved from the pause card, paused): no PAUSED chip, the run's timer counting
          const run0 = await text(again['HUD Run Line']);
          await page.waitForTimeout(2500); await game.frames(page, 10);
          const run1 = await text(again['HUD Run Line']), paused = await game.shown(page, again['HUD Paused Chip']);
          if (!paused && run0 && run1 !== run0) r.ok(`after Continue the house runs on ("${run0}" -> "${run1}")`);
          else r.fail(`after Continue the house stands still (PAUSED ${paused}, the run "${run0}" -> "${run1}")`);
          await page.keyboard.press('Escape'); await game.frames(page, 20);
          if (!(await game.shown(page, again['HUD Pause Card']))) r.fail('after Continue, Escape did not open the pause card');
          await click(again['HUD Pause Button 1']);
          if (await until(() => game.shown(page, again['Sound Panel']), 30)) r.ok('after Continue, the pause card still takes a click: Settings opens');
          else r.fail('after Continue, a click on the pause card\'s Settings did not open it');
          await shot('07_continued_settings');
          const back2 = await byText('Back');
          if (back2 < 0) r.fail('after Continue, Settings has no Back button');
          else {
            await click(back2);
            if (await until(async () => !(await game.shown(page, again['Sound Panel'])), 30)) r.ok('...and its Back button closes it');
            else r.fail('after Continue, Settings\' Back button did nothing');
          }
          // ...and what was held before the load and after it (the letter) is in the hands, not left where the scene had it
          await page.keyboard.press('Escape'); await game.frames(page, 40);
          const ht = await page.evaluate(() => UTF8ToString(Module._mm_debug_hands_text()));
          const at = /^hands (\d+),.* held (-?\d+) .* attached to (-?\d+) /.exec(ht);
          if (at && at[2] !== '-1' && at[1] === at[3] && !/not drawn/.test(ht)) r.ok('after Continue, the held letter is in the hands');
          else r.fail(`after Continue, the held letter is not in the hands (${ht})`);
          await shot('08_continued_in_play');
        }
      } else r.fail('Escape did not close the pause card');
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
