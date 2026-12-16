// CONTINUE, PRESSED AT ONCE ON A FRESHLY LOADED PAGE (live v0.1.5: the title went with the press, and for about a second the
// player saw a bare wall and the clock of a house not begun, then their game).
//
// A new game in headless MICROSOFT EDGE with ?nolock=1, played a little and saved by Save and quit. Then, five times over, the
// page is reloaded and Continue clicked 0 to 0.5 s after the title shows:
//   * (first, on the same page after Save and quit, the title goes within 0.3 s: the house behind it is the save)
//   * the press is answered at once: the Continue row says "Loading";
//   * a press on New Game meanwhile does nothing;
//   * the title stays up, without a gap, until the saved game is there: the first frame without it has the saved run's time,
//     and no frame after it has the time of a house not begun;
//   * that first picture is the room: its detail is that of the same view six seconds on, whatever the light.
// The first picture after the title goes, each time, is in --shots (default build/review-shots/continue_quick), for the eye.
// Fails on any console or page error, failed request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_continue_quick.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'continue_quick')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r, { title: true });
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    const until = async (f, frames) => { for (let k = 0; k < frames; k += 2) { if (await f()) return true; await game.frames(H, 2); } return false; };
    let ids = {};
    const shown = async n => ids[n] !== undefined && game.shown(H, ids[n]);
    const booted = async quick => {
      await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
      ids = await game.ids(H, ['Title', 'Title Row 0', 'Title Row 1', 'Title Card', 'HUD Pause Card', 'HUD Pause Button 3', 'HUD Run Line', 'Title Row 0 Note']);
      if (!(await until(() => shown('Title'), 3600))) throw new Error('the title never showed');
      if (!quick) await game.frames(H, 20);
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
    const t0 = seconds(await run());                          // (the run's time as it was saved)
    console.log(`  (the player's save: ${first}, the run at ${t0} s)`);
    if (t0 < 3) throw new Error(`the run was saved at ${t0} s: too early to tell from a house not begun`);

    // ---- the usual way: Save and quit, then Continue on the same page: the house behind the title is the save, so at once ----
    {
      const at = await H.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
        return [c.left + Module._bliss_ui_rect(e, 0) + Module._bliss_ui_rect(e, 2) / 2, c.top + Module._bliss_ui_rect(e, 1) + Module._bliss_ui_rect(e, 3) / 2]; }, ids['Title Row 0']);
      await H.mouse.move(...at); await game.frames(H, 4);
      const from = Date.now();
      await H.mouse.down(); await game.frames(H, 1); await H.mouse.up();
      let gone = -1;
      for (let f = 0; f < 300 && gone < 0; f++) { if (!(await shown('Title'))) gone = Date.now() - from; else await game.frames(H, 1); }
      await shot('0_same_page');
      if (gone >= 0 && gone <= 300) r.ok(`Save and quit, then Continue: the title is gone in ${gone} ms`); else r.fail(`Save and quit, then Continue: the title held ${gone} ms, longer than 300`);
      await H.waitForTimeout(2500); await game.frames(H, 10);
      const t = seconds(await run());
      if (t >= t0 - 1 && t <= t0 + 6) r.ok(`...and the game goes on from ${t0} s (now ${t})`); else r.fail(`...the run is at ${t} s, saved at ${t0}`);
    }
    for (let k = 0; k < 5; k++) {
      const wait = k * 120, tag = `${wait} ms after the title`;
      await H.reload(); await booted(true);
      await H.waitForTimeout(wait);
      const at = await H.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
        return [c.left + Module._bliss_ui_rect(e, 0) + Module._bliss_ui_rect(e, 2) / 2, c.top + Module._bliss_ui_rect(e, 1) + Module._bliss_ui_rect(e, 3) / 2]; }, ids['Title Row 0']);
      const other = await H.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
        return [c.left + Module._bliss_ui_rect(e, 0) + Module._bliss_ui_rect(e, 2) / 2, c.top + Module._bliss_ui_rect(e, 1) + Module._bliss_ui_rect(e, 3) / 2]; }, ids['Title Row 1']);
      await H.mouse.move(...at); await H.mouse.down(); await game.frames(H, 1); await H.mouse.up();
      let note = '', bare = [], gone = -1, back = false, pressed = false, first = null;
      const from = Date.now(), looks = [];
      for (let f = 0; f < 900; f++) {
        await game.frames(H, 1);
        const up = await shown('Title');
        // A MESH DRAWN THAT NOTHING ASKED FOR, while the title holds: where it stands (metres; room n is at x = 250 (n - 1)) and the
        // tick, twice, half a second apart: rooms nobody is in, drawn behind the title?
        if (up && looks.length < 2 && (!looks.length || Date.now() - looks[0].ms >= 500)) {
          const l = await H.evaluate(() => {
            if (typeof BLISS_VIEW === 'undefined' || !BLISS_VIEW.unasked || typeof tableStr === 'undefined') return null;
            const H = Module.HEAP32, F = Module.HEAPF32, out = [], dl = Module._bliss_render_draw_list() >> 2, at = Module._bliss_render_instance_data() >> 2;
            for (let c = 0; c < H[dl]; c++) {
              if (tableStr(H[dl + 1 + c * 3]) !== BLISS_VIEW.unasked) continue;
              const first = H[dl + 2 + c * 3], n = H[dl + 3 + c * 3];
              for (let k = first; k < first + n; k++) out.push([0, 1, 2].map(i => +F[at + k * 16 + i].toFixed(2)));
            }
            return { mesh: BLISS_VIEW.unasked, count: out.length, at: out.slice(0, 4), tick: Module._bliss_current_tick() };
          });
          if (l) { looks.push({ ms: Date.now(), ...l }); console.log(`  (${tag}: ${Date.now() - from} ms in, drawn but never asked for: ${JSON.stringify(l)})`); }
        }
        if (up && gone >= 0) back = true;
        if (up) {
          const n = await H.evaluate(e => { const p = Module._bliss_ui_text(e); return p ? UTF8ToString(p) : ''; }, ids['Title Row 0 Note']);
          if (/Loading/.test(n)) note = n;
          if (note && !pressed) { pressed = true; await H.mouse.click(...other); if (await shown('Title Card')) r.fail(`${tag}: New Game opened while the save was loading`); }
          continue;
        }
        const t = seconds(await run());
        if (gone < 0) { gone = Date.now() - from; first = await H.screenshot({ path: path.join(SHOTS, `${k + 1}_first_without_the_title.png`) }); }
        if (t < t0 - 1) bare.push(t);
        if (Date.now() - from > gone + 1500) break;
      }
      // (what the engine still wanted, and any mesh drawn that nothing asked for: for every try)
      console.log(`  (${tag}: the title held ${gone} ms; ${await H.evaluate(() => typeof BLISS_VIEW === 'undefined' ? 'no BLISS_VIEW' : `wanted: ${BLISS_VIEW.why || 'nothing'}; drawn but never asked for: ${JSON.stringify(BLISS_VIEW.unasked || null)}`)})`);
      if (gone > 6000) r.fail(`${tag}: the title held ${gone} ms, longer than 6 s (8 is where it gives up)`);
      if (note) r.ok(`${tag}: the Continue row says "${note}"`); else r.fail(`${tag}: the press is not answered on the Continue row`);
      if (gone < 0) { r.fail(`${tag}: the title never went`); continue; }
      // THE PICTURE ITSELF: the first one without the title beside the same view six seconds on, when all of it is in. The eye
      // adapts to the light in between, so it is the fine detail that is compared, each point against its neighbours in
      // proportion: the same room gives 0.94 to 0.98 however bright, a bare wall about 0 (both measured on real frames)
      await H.waitForTimeout(4500); await game.frames(H, 10);
      const settled = await H.screenshot({ path: path.join(SHOTS, `${k + 1}_six_seconds_on.png`) });
      const like = await H.evaluate(async ([a, b]) => {
        const W = 128, T = 52;                                  // (the middle of the screen, clear of the HUD)
        const read = async s => { const im = await createImageBitmap(await (await fetch('data:image/png;base64,' + s)).blob(), { resizeWidth: 160, resizeHeight: 90, resizeQuality: 'high' }),
          c = new OffscreenCanvas(160, 90), g = c.getContext('2d'); g.drawImage(im, 0, 0);
          const d = g.getImageData(16, 34, W, T).data, l = []; for (let i = 0; i < d.length; i += 4) l.push(0.299 * d[i] + 0.587 * d[i + 1] + 0.114 * d[i + 2]);
          const o = []; for (let y = 1; y < T - 1; y++) for (let x = 1; x < W - 1; x++) { const q = y * W + x, m = (l[q - 1] + l[q + 1] + l[q - W] + l[q + W]) / 4; o.push((l[q] - m) / (m + 12)); }
          return o; };
        const p = await read(a), q = await read(b), mean = v => v.reduce((x, y) => x + y, 0) / v.length, mp = mean(p), mq = mean(q);
        let pq = 0, pp = 0, qq = 0; for (let i = 0; i < p.length; i++) { const x = p[i] - mp, y = q[i] - mq; pq += x * y; pp += x * x; qq += y * y; }
        return pq / (Math.sqrt(pp * qq) || 1);
      }, [first.toString('base64'), settled.toString('base64')]);
      if (like > 0.7) r.ok(`${tag}: the room is there in the first picture (its detail ${like.toFixed(2)} like the settled one)`);
      else r.fail(`${tag}: the first picture without the title is not the room yet: its detail is ${like.toFixed(2)} like the settled one, not over 0.7`);
      if (!bare.length && !back) r.ok(`${tag}: the title holds ${gone} ms, then the saved game is there (the run at ${seconds(await run())} s, saved at ${t0})`);
      else r.fail(`${tag}: ${bare.length} frames of a house not begun (run ${bare.slice(0, 4).join(', ')}), the title ${back ? 'came back' : 'went once'}`);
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
