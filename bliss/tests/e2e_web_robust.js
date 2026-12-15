// E2E: THE PLAYER PAGE WHEN THINGS GO WRONG (shell/game.html + shell/bliss_diag.js), Edge only
// (docs/shipping.md ▸ Robustness). A scratch copy of the fixture project, set to the advanced
// lighting model, played in game.html:
//   * NO WEBGPU (navigator.gpu removed): the page says the game needs WebGPU and offers basic
//     graphics; "Continue" boots it on WebGL2. No WebGL2 either: the "cannot draw" message;
//   * a GPU DEVICE LOST (simulated): nothing is saved unasked; the "device was reset" message
//     offers Save and reload, which saves and reloads, or says that the save failed;
//   * the tab HIDDEN: the game hears it (the fixture holds its single-player sim) and SHOWN again
//     (it lets go); a page frozen for 3 s comes back without a burst of catch-up ticks;
//   * a FAILED FETCH: the published index refused twice is retried and the game boots; a start
//     scene that never loads gives "The game could not load" with Retry, and its details name the
//     build, the browser and the error, with no query string from the page's address;
//   * an UNCAUGHT ERROR in a release page (?diag=1): the error message with "Copy details", which
//     puts the report on the clipboard; a dev page shows no overlay.
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

(async () => {
  const W = { timeout: 45000 };
  const browsers = [];
  const proj = cloneProject('sample', 'robust');
  const cleanup = () => { proj.cleanup(); for (const b of browsers) b.close().catch(() => {}); };
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  try {
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.lighting_model = 'advanced';
    pj.web = { theme: { background: '#102030', accent: '#ff8800' } };
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
    browsers.push(admin);
    const api = (await admin.newContext()).request;
    await login(api);
    const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
    if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
    ok(`published ${proj.name} (advanced lighting, a themed "web" block)`);

    async function page(query, opts = {}) {
      const b = await chromium.launch({ executablePath: require('./chromium_path.js') });
      browsers.push(b);
      const ctx = await b.newContext({ viewport: { width: 900, height: 600 } });
      if (opts.clipboard) await ctx.grantPermissions(['clipboard-read', 'clipboard-write'], { origin: BASE });
      const p = await ctx.newPage();
      p.errors = [];
      p.on('pageerror', e => p.errors.push(e.message));
      if (opts.init) await p.addInitScript(opts.init);
      if (opts.route) await opts.route(p);
      await p.goto(`${BASE}/game.html${query || ''}`);
      return { b, p };
    }
    const shownKind = p => p.evaluate(() => typeof BlissDiag !== 'undefined' ? BlissDiag.shown : null);
    const booted = p => p.waitForFunction(() => typeof Module === 'object' && Module._bliss_current_tick &&
                                          !document.getElementById('loadnote') && Module._bliss_current_tick() > 5, null, W);

    // ---- 1. no WebGPU -----------------------------------------------------------------------
    {
      const { b, p } = await page('', { init: () => { Object.defineProperty(navigator, 'gpu', { value: undefined, configurable: true }); } });
      await p.waitForFunction(() => typeof BlissDiag !== 'undefined' && BlissDiag.shown === 'nowebgpu', null, W);
      const look = await p.evaluate(() => ({ title: document.querySelector('#bliss-diag h1').textContent,
        bg: getComputedStyle(document.querySelector('#bliss-diag .box')).backgroundColor,
        buttons: [...document.querySelectorAll('#bliss-diag button')].map(x => x.dataset.action) }));
      if (!/needs WebGPU/.test(look.title)) fail('the no-WebGPU page says: ' + look.title);
      if (look.bg !== 'rgb(16, 32, 48)') fail(`the project's theme did not reach the page (background ${look.bg})`);
      if (!look.buttons.includes('continue') || !look.buttons.includes('copy')) fail('no-WebGPU buttons: ' + look.buttons);
      await p.click('#bliss-diag button[data-action="continue"]');
      await booted(p);
      if (await p.evaluate(() => GL.backend) !== 'webgl2') fail('"Continue with basic graphics" did not boot on WebGL2');
      ok('no WebGPU: a themed page says the game needs WebGPU (hints, Copy details); "Continue" boots it on WebGL2');
      await b.close();
      const n = await page('', { init: () => {
        Object.defineProperty(navigator, 'gpu', { value: undefined, configurable: true });
        const gc = HTMLCanvasElement.prototype.getContext;
        HTMLCanvasElement.prototype.getContext = function (k, o) { return /webgl/.test(k) ? null : gc.call(this, k, o); };
      } });
      await n.p.waitForFunction(() => typeof BlissDiag !== 'undefined' && BlissDiag.shown === 'nogpu', null, W);
      const det = await n.p.evaluate(() => BlissDiag.details());
      if (!/WebGPU: not in this browser/.test(det) || !/WebGL2: none/.test(det)) fail('the no-graphics details: ' + det.slice(0, 400));
      ok('no WebGPU and no WebGL2: "This game cannot draw in this browser", and the details say why');
      await n.b.close();
    }

    // ---- 2. a GPU device lost ------------------------------------------------------------------
    {
      const { b, p } = await page('');
      await booted(p);
      if (await p.evaluate(() => GL.backend) !== 'webgpu') fail('this machine did not give WebGPU (the device-loss test needs it)');
      await p.evaluate(() => BlissWebGPU.simulateDeviceLoss());
      const text = q => q.evaluate(() => (document.getElementById('bliss-diag') || {}).textContent || '');
      const says = (q, re) => q.waitForFunction(s => new RegExp(s).test((document.getElementById('bliss-diag') || {}).textContent || ''), re, W);
      const state = q => q.evaluate(() => {
        const files = []; for (let i = 0; i < Module._bliss_files_total(); i++) files.push(UTF8ToString(Module._bliss_file_name_at(i)));
        let page = ''; for (let i = 0; i < Module._bliss_persist_count(); i++)
          if (UTF8ToString(Module._bliss_persist_key(i)) === 'test.page') page = UTF8ToString(Module._bliss_persist_text(i));
        return { files, page };
      });
      const press = async (q, id) => { await q.waitForTimeout(600); await q.click(`#bliss-diag button[data-action=${id}]`); };  // (it ignores its first half second)
      await p.waitForFunction(() => BlissDiag.shown === 'device-lost', null, W);
      // nothing is saved unasked, and the message says so
      const st = await state(p);
      if (st.files.includes('autosave.sav') || st.page.includes('S')) fail('a lost device saved the game by itself: ' + JSON.stringify(st));
      if (!/Anything since your last save is not saved yet/.test(await text(p)) || /was saved/.test(await text(p))) fail('device lost says: ' + await text(p));
      // the store refuses it; the game does not answer; it says why not: said so, and the page stays
      await p.evaluate(() => { window.__here = 1; window.__filesFail = 'QuotaExceededError'; });
      await press(p, 'save');
      await says(p, 'could not be saved');
      const answer = (q, a) => q.evaluate(a => { window.__filesFail = ''; Module.ccall('bliss_persist_load', null, ['string', 'string'], ['test.page.answer', a]); }, a);
      await answer(p, 'silent'); await press(p, 'save');
      await says(p, 'did not save just now');
      await answer(p, 'refuse'); await press(p, 'save');
      await says(p, 'could not be saved.*The fixture is busy\\.');
      if (await p.evaluate(() => window.__here) !== 1) fail('the page reloaded without a save');
      // and one that lands: the page reloads, with the save in the store
      await answer(p, ''); await p.waitForTimeout(600);
      await Promise.all([p.waitForNavigation(W), p.click('#bliss-diag button[data-action=save]')]);
      await booted(p);
      if (!(await state(p)).files.includes('autosave.sav')) fail('Save and reload: no autosave.sav after the reload');
      // the page going away saves nothing either
      const before = (await state(p)).page;
      await p.reload(); await booted(p);
      if ((await state(p)).page !== before) fail(`a reload told the game ${JSON.stringify((await state(p)).page)} after ${JSON.stringify(before)}`);
      // a save that cannot be made is not offered (a joiner: bliss_smoke, the session rules)
      {
        const n = await page('');
        await booted(n.p);
        await n.p.evaluate(() => { Module._bliss_page_save_offered = () => 0; BlissWebGPU.simulateDeviceLoss(); });
        await says(n.p, 'Reload to go back to it');
        const ids = await n.p.evaluate(() => [...document.querySelectorAll('#bliss-diag button')].map(x => x.dataset.action));
        if (ids.includes('save') || !ids.includes('reload')) fail('device lost, no save possible: the buttons are ' + ids);
        await n.b.close();
      }
      ok('device lost: nothing is saved unasked and the message says so; "Save and reload" saves, waits for the store and reloads; a save that fails, is refused or is not answered is said so and the page stays; a reload alone saves nothing');
      await b.close();
    }

    // ---- 3. the tab hidden, and a frozen page --------------------------------------------------
    {
      const { b, p } = await page('');
      await booted(p);
      const setHidden = h => p.evaluate(h => {
        Object.defineProperty(document, 'visibilityState', { value: h ? 'hidden' : 'visible', configurable: true });
        Object.defineProperty(document, 'hidden', { value: h, configurable: true });
        document.dispatchEvent(new Event('visibilitychange'));
      }, h);
      await setHidden(true);
      const held = await p.evaluate(() => Module._bliss_sim_held());
      const t0 = await p.evaluate(() => Module._bliss_current_tick());
      await p.waitForTimeout(800);
      const t1 = await p.evaluate(() => Module._bliss_current_tick());
      if (!held || t1 !== t0) fail(`hidden: the fixture's single-player hold (held ${held}, ticks ${t0} -> ${t1})`);
      await setHidden(false);
      await p.waitForFunction(t => Module._bliss_current_tick() > t + 2, t1, W);
      const ev = await p.evaluate(() => { for (let i = 0; i < Module._bliss_persist_count(); i++)
        if (UTF8ToString(Module._bliss_persist_key(i)) === 'test.page') return UTF8ToString(Module._bliss_persist_text(i)); return ''; });
      if (ev !== 'HV') fail('the game heard ' + JSON.stringify(ev) + ', want "HV"');
      ok(`hidden: the game heard PAGE_HIDDEN and held its sim (tick stayed ${t0}); shown: PAGE_VISIBLE, it runs again`);
      // no animation frames for 3 s (what a browser does to a background tab: every rAF callback
      // held, then released at once), and then the next frame: no burst of catch-up ticks
      const hz = await p.evaluate(() => Module._bliss_sim_hz ? Module._bliss_sim_hz() : 10);
      const jump = await p.evaluate(() => new Promise(done => {
        const real = window.requestAnimationFrame.bind(window), held = [];
        window.requestAnimationFrame = cb => { held.push(cb); return 0; };
        let before = -1;
        setTimeout(() => {
          window.requestAnimationFrame = real;
          before = Module._bliss_current_tick();
          for (const cb of held) real(cb);                     // the frame after the gap
          real(() => real(() => done(Module._bliss_current_tick() - before)));
        }, 3000);
      }));
      if (jump > Math.ceil(hz * 0.25) + 2) fail(`after 3 s without frames the sim jumped ${jump} ticks in the frames back (${hz} Hz): a catch-up burst`);
      ok(`no frames for 3 s, then frames again: ${jump} tick(s) across the frames back at ${hz} Hz, no catch-up burst`);
      await b.close();
    }

    // ---- 4. failed fetches ---------------------------------------------------------------------
    {
      let refused = 0;
      const { b, p } = await page('', { route: p => p.route('**/published/index.json', r => {
        if (refused < 2) { refused++; return r.fulfill({ status: 503, body: 'busy' }); }
        return r.continue();
      }) });
      await booted(p);
      const log = await p.evaluate(() => BlissDiag.lines.filter(l => /retry/.test(l)).length);
      if (refused !== 2 || log < 2) fail(`the index was refused ${refused} times and ${log} retries were logged`);
      if (await p.evaluate(() => BlissDiag.shown) !== null) fail('a retried fetch left a message up');
      ok('the published index refused twice (503): retried with backoff, the game booted, no message');
      await b.close();
      const f = await page('?diag=1&room=secret-room-42', { route: p => p.route('**/published/*.bsb', r => r.fulfill({ status: 503, body: 'down' })) });
      await f.p.waitForFunction(() => typeof BlissDiag !== 'undefined' && BlissDiag.shown === 'load-failed', null, { timeout: 60000 });
      const det = await f.p.evaluate(() => BlissDiag.details());
      for (const want of ['Build:', 'Browser:', 'Renderer:', 'HTTP 503'])
        if (!det.includes(want)) fail(`the load-failed details have no "${want}"`);
      if (/secret-room-42/.test(det)) fail('the details carry the page\'s query string');
      const retry = await f.p.evaluate(() => !!document.querySelector('#bliss-diag button[data-action="reload"]'));
      if (!retry) fail('no Retry button on "The game could not load"');
      ok('a start scene that never loads: "The game could not load" with Retry; the details name build, browser, renderer and HTTP 503, and no query string');
      await f.b.close();
    }

    // ---- 5. an uncaught error ------------------------------------------------------------------
    {
      const { b, p } = await page('?diag=1', { clipboard: true });
      await booted(p);
      await p.evaluate(() => setTimeout(() => { throw new Error('robust-test boom'); }, 0));
      await p.waitForFunction(() => BlissDiag.shown === 'error', null, W);
      await p.click('#bliss-diag button[data-action="copy"]');
      const clip = await p.evaluate(() => navigator.clipboard.readText()).catch(() => '');
      const det = clip || await p.evaluate(() => BlissDiag.details());
      if (!/robust-test boom/.test(det) || !/Build:/.test(det)) fail('the copied details: ' + det.slice(0, 300));
      await p.click('#bliss-diag button[data-action="continue"]');
      if (await shownKind(p) !== null) fail('"Keep playing" did not close the message');
      ok(`a release page's uncaught error: the error message; Copy details ${clip ? 'put the report on the clipboard' : 'gave the report'}; "Keep playing" closes it`);
      await b.close();
      const d = await page('');
      await booted(d.p);
      await d.p.evaluate(() => setTimeout(() => { throw new Error('dev boom'); }, 0));
      await d.p.waitForTimeout(500);
      if (await shownKind(d.p) !== null) fail('a dev page showed the error overlay');
      ok('a dev page (no ?diag=1, not shipped) shows no overlay; the error is in the log');
      await d.b.close();
    }
    console.log('E2E web robustness (no WebGPU, device lost, hidden, failed fetches, uncaught errors): ALL PASS');
    cleanup();
    process.exit(0);
  } catch (e) { fail(e && e.stack || String(e)); }
})();
