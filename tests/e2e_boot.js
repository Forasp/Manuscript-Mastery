// THE GAME BOOTS CLEAN IN A BROWSER (game-side; nothing in the native suites can see this).
//
// First, writing's data must be in the web build (build/web/generated/writing_data, embedded):
// without it the game boots with no books, rooms or doors, and this stops and says so. Then it
// publishes the project with the engine's own publish (the step the editor's Publish runs), serves
// it, opens the player shell (/game.html) in headless MICROSOFT EDGE and FAILS on:
//
//   * any console error, any uncaught page error,
//   * any failed request (net::ERR_*, e.g. ERR_INSUFFICIENT_RESOURCES) or HTTP status >= 400,
//   * a texture array that loads with missing layers ("[bliss] material ... layers failed to load"),
//   * more than 64 requests in flight at once (--max-inflight): Edge refuses an unbounded burst only
//     SOME of the time (three runs on one machine: 258, 64 and 0 refused), so the cause is checked
//     directly and every run fails while the shell has no bounded fetch queue,
//
// waits for the HUD (the ledger line), checks the start room's covers are loaded, then plays the
// first door the way a keeper would: the Short Key to the Keeper's Order taken and shelved (the
// primer: the Reading Room's doors unlock), the doors taken (a portal: the keeper arrives in the
// Reading Room, 250 m away), and the NEXT room's covers load (the engine may stream them in when
// the room wakes; this waits up to 60 s for them). No errors at any point.
//
// EDGE ONLY: BLISS_CHROMIUM must name Microsoft Edge (msedge.exe / microsoft-edge); never a
// downloaded Chromium, never Chrome. Playwright is the driver library only.
//
//   cmake --build build/web                          # the game's web build (build/web/bliss)
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"   # playwright
//   node tests/e2e_boot.js                           # its own server on a spare port
//   node tests/e2e_boot.js --base http://127.0.0.1:8315 --no-publish   # a running dev server
//
// Options: --web <dir> (default build/web/bliss), --base <url> (use a running server: BLISS_BASE),
// --no-publish (serve what is already published), --shots <dir> (a screenshot per room).
// Exit code 0 = clean; 1 = a failure (each one printed).
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = L.arg('shots', null);
const MAX_INFLIGHT = +L.arg('max-inflight', process.env.BOOT_MAX_INFLIGHT || 64);
const MIN_MEAN = +L.arg('min-luminance', 12);       // 0-255: a lit room is ~25-45 here; a stuck black layer is ~0-6
const MIN_HUD = +L.arg('min-hud', 150);             // the ledger line's yellow text is ~210 when nothing covers it
const EDGE = L.edge();
const r = L.reporter();

// SILHOUETTE OUTLINES (world_outline_set, bliss/docs/lighting.md > Outlines) on the real room: the books in view, or
// whatever is drawn there if none is, get a bright line; its exact colour is on the screen, and gone when cleared
async function outlineShot(page) {
  const GOLD = [255, 204, 51];
  const gold = async file => {
    const png = await page.screenshot(file && SHOTS ? { path: path.join(SHOTS, file) } : {});
    return page.evaluate(async ([b64, c]) => {
      const img = await createImageBitmap(await (await fetch('data:image/png;base64,' + b64)).blob());
      const g = new OffscreenCanvas(img.width, img.height).getContext('2d'); g.drawImage(img, 0, 0);
      const d = g.getImageData(0, 0, img.width, img.height).data; let n = 0;
      for (let i = 0; i < d.length; i += 4) if (Math.abs(d[i] - c[0]) < 10 && Math.abs(d[i + 1] - c[1]) < 10 && Math.abs(d[i + 2] - c[2]) < 10) n++;
      return n;
    }, [png.toString('base64'), GOLD]);
  };
  const backend = await page.evaluate(() => (typeof GL !== 'undefined' && GL.backend) || 'none');
  if (backend !== 'webgpu') { r.ok(`outlines: not on ${backend} (WebGPU only)`); return; }
  const before = await gold();
  const set = await page.evaluate(() => {
    const F = Module.HEAPF32, ep = Module._bliss_camera_eye() >> 2, eye = [F[ep], F[ep + 1], F[ep + 2]];
    const bp = Module._bliss_camera_basis() >> 2, fwd = [F[bp + 6], F[bp + 7], F[bp + 8]];
    const near = [];
    for (let e = 1, hi = Module._bliss_high_index(); e < hi; e++) {
      const p = Module._bliss_render_drawn_pose(e) >> 2, H = Module.HEAPF32;
      if (Number.isNaN(H[p])) continue;
      const d = [H[p] - eye[0], H[p + 1] - eye[1], H[p + 2] - eye[2]], len = Math.hypot(...d);
      if (len < 0.8 || len > 14 || (d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2]) / len < 0.8) continue;
      near.push({ e, len, book: /book|volume|codex/i.test(UTF8ToString(Module._bliss_object_name(e))) });
    }
    const books = near.filter(o => o.book), use = (books.length ? books : near).sort((a, b) => a.len - b.len).slice(0, 40);
    for (const o of use) Module._bliss_outline_set(o.e, 1, 0.8, 0.2, 1, 3, 0);
    return { n: use.length, books: books.length };
  });
  await game.frames(page, 30);
  const during = await gold('outline_books.png');
  const st = await page.evaluate(() => BlissWebGPU.outlineStats);
  if (set.n && st.drawn && during > before + 100) r.ok(`outlines: ${st.drawn} drawn of ${set.n} (${set.books} books in view), ${during - before} px of the line's own colour`);
  else r.fail(`outlines: set on ${set.n} (${set.books} books in view), ${st.drawn} drawn, ${during - before} px of the colour`);
  await page.evaluate(() => Module._bliss_outline_clear_all());
  await game.frames(page, 10);
  const after = await gold();
  if (after <= before + 50) r.ok('outlines: cleared, the line is gone'); else r.fail(`outlines: cleared, ${after - before} px left`);
}

// THE LETTER OPENED AT ONCE ON A COLD LOAD (bliss/shell/game.html docviewSheet): its page art held back, the view must ask
// for it straight away, have a plain sheet up on its first frame with the text on it, and show the real page when it
// comes. The rest of the reading art must not be in the first load's way.
async function coldLetter(browser, base) {
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });
  await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
  const p = await ctx.newPage();
  p.on('pageerror', e => r.fail('cold letter: page error: ' + e.message));
  const asked = []; let release;
  const held = new Promise(go => { release = go; });
  try {
    await p.route(/\/reading_[^/]*\.png/, async route => { asked.push(route.request().url().split('/').pop()); await held; await route.continue().catch(() => {}); });
    await p.goto(L.withQuery(base + '/game.html?nolock=1'));   // (CI: the WebGL2 renderer, as every suite's page; the sheet is the overlay's)
    await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 5, null, { timeout: 180000 });
    const before = asked.length;
    // every frame from before F: the first one with the view open must already have the sheet on it (the overlay is read
    // after the game drew that frame), and its text within a few more
    await p.evaluate(() => {
      const W = window.__cold = { frames: 0, sheet: -1, text: -1, share: 0, ink: 0 };
      const look = () => {
        if (Module._bliss_docview_is_open() === 1) {
          const n = Module._bliss_docview_node(2), d = devicePixelRatio, c = document.getElementById('overlay');
          const [x, y, w, h] = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k) * d);
          const x0 = Math.max(0, Math.round(x + w * 0.1)), y0 = Math.max(0, Math.round(y + h * 0.1));
          const x1 = Math.min(c.width, Math.round(x + w * 0.9)), y1 = Math.min(c.height, Math.round(y + h * 0.9));
          let paper = 0, ink = 0, all = 0;
          if (x1 > x0 && y1 > y0) {
            const q = c.getContext('2d').getImageData(x0, y0, x1 - x0, y1 - y0).data;
            for (let i = 0; i < q.length; i += 4) { all++; if (q[i + 3] > 250) { if (Math.abs(q[i] - 216) < 12 && Math.abs(q[i + 1] - 200) < 12 && Math.abs(q[i + 2] - 164) < 12) paper++; else if (q[i] < 120) ink++; } }
          }
          if (W.sheet < 0 && all && paper > all * 0.5) { W.sheet = W.frames; W.share = paper / all; }
          if (W.text < 0 && all && ink > all * 0.005) { W.text = W.frames; W.ink = ink / all; }
          if (++W.frames > 30) return;
        }
        requestAnimationFrame(look);
      };
      requestAnimationFrame(look);
    });
    let open = false;
    for (let k = 0; k < 60 && !open; k++) {
      await p.keyboard.press('f'); await game.frames(p, 10);
      open = await p.evaluate(() => Module._bliss_docview_is_open() === 1);
    }
    if (!open) { r.fail('cold letter: F did not open the letter in the hands'); return; }
    await p.waitForFunction(() => window.__cold.frames > 30, null, { timeout: 15000 }).catch(() => {});
    const s1 = await p.evaluate(() => ({ ...window.__cold, on: DOCVIEW_SHEET.on, prefetched: DOCVIEW_FETCH.started > 0 }));
    if (s1.on && asked.length > before) r.ok(`cold letter: opened before its art came (${asked.slice(before).join(', ')} asked for at once)`);
    else r.fail(`cold letter: the open view is not waiting for art it asked for (sheet ${s1.on}, asked ${asked.join(', ') || 'nothing'})`);
    if (s1.sheet === 0) r.ok(`cold letter: the plain sheet is there on the first frame (${Math.round(s1.share * 100)} % of the page)`);
    else r.fail(`cold letter: the plain sheet ${s1.sheet < 0 ? 'never came' : 'came ' + s1.sheet + ' frame(s) after the view opened'}`);
    if (s1.text >= 0 && s1.text <= 3) r.ok(`cold letter: its text is on the sheet from frame ${s1.text}`);
    else r.fail(`cold letter: the text ${s1.text < 0 ? 'never came' : 'came only at frame ' + s1.text}`);
    if (before === 0 && !s1.prefetched) r.ok('cold letter: no reading art was fetched during the first load');
    else r.fail(`cold letter: ${before} reading image(s) fetched before the first load settled`);
    if (SHOTS) await p.screenshot({ path: path.join(SHOTS, 'cold_letter_sheet.png') });
    release();
    await p.waitForFunction(() => !DOCVIEW_SHEET.on, null, { timeout: 20000 }).catch(() => {});
    await game.frames(p, 6);
    if (!(await p.evaluate(() => DOCVIEW_SHEET.on))) r.ok('cold letter: the art came and took its place'); else r.fail('cold letter: the art came, but the plain sheet is still up');
    if (SHOTS) await p.screenshot({ path: path.join(SHOTS, 'cold_letter_ready.png') });
  } catch (e) { r.fail('cold letter: ' + String(e.message || e).split('\n')[0]); }
  finally { release(); await ctx.close(); }
}

// THE BROWSER GATE (shell/gate.html; a shipped game's front door, the export's index.html): checked in this
// Edge, which passes, and in pages where WebGPU is taken away, which must show the supported-browsers splash
// and fetch nothing heavy (no engine, no wasm, no data pack, no pack, no game page).
const HEAVY = /\/(bliss\.js|bliss\.wasm|game_data\.bdp|game\.html)(\?|$)|\/data\/[0-9a-f]+\.pack/;
async function gateChecks(browser, base) {
  const open = async (init, url) => {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });
    if (init) await ctx.addInitScript(init);
    const p = await ctx.newPage();
    const asked = [];
    p.on('request', q => asked.push(q.url().replace(base, '')));
    p.on('pageerror', e => r.fail('gate: page error: ' + e.message));
    await p.goto(base + url);
    return { ctx, p, asked };
  };
  const splashed = async (p, ms = 15000) => {
    await p.waitForFunction(() => document.body && document.body.classList.contains('unsupported'), null, { timeout: ms }).catch(() => {});
    return p.evaluate(() => document.body.classList.contains('unsupported') ? document.getElementById('why').textContent : null).catch(() => null);
  };
  // 1. this Edge can run the engine: the gate goes straight on to the game, the query kept
  {
    const { ctx, p } = await open(null, '/gate.html?nolock=1');
    try { await p.waitForURL(/\/game\.html\?nolock=1$/, { timeout: 20000 }); r.ok('gate: this Edge passes and goes on to the game (query kept)'); }
    catch (e) {
      const why = await splashed(p, 100);
      // A GPU-LESS RUNNER (BLISS_E2E_SLOW > 1: CI's software adapter): its adapter can take longer than the gate's 4 s, as the
      // engine's own wait (rhi_webgpu.js); there the splash with that reason is the right answer, not a fault
      if (L.SLOW > 1 && why && /did not answer within 4 seconds/.test(why)) r.ok(`gate: this GPU-less runner's software adapter is slower than the gate's 4 s; the splash says so ("${why.slice(0, 60)}")`);
      else r.fail('gate: this Edge did not go on to the game: ' + (why || p.url()));
    }
    await ctx.close();
  }
  // 2. no WebGPU at all, 3. WebGPU with no adapter: the splash, with the reason, and nothing heavy fetched
  const cases = [
    ['no navigator.gpu', () => { Object.defineProperty(Navigator.prototype, 'gpu', { get: () => undefined, configurable: true }); }, /navigator\.gpu/],
    ['no adapter', () => { const g = navigator.gpu; if (g) g.requestAdapter = () => Promise.resolve(null); }, /no graphics adapter/],
  ];
  for (const [name, init, want] of cases) {
    const { ctx, p, asked } = await open(init, '/gate.html');
    const why = await splashed(p);
    if (why && want.test(why)) r.ok(`gate (${name}): the splash says why: "${why.slice(0, 90)}"`);
    else r.fail(`gate (${name}): no splash with the reason (got ${why === null ? 'no splash' : '"' + why + '"'})`);
    const links = await p.evaluate(() => [...document.querySelectorAll('ul.browsers a')].map(a => a.textContent)).catch(() => []);
    if (links.length >= 3) r.ok(`gate (${name}): it names ${links.join(', ')}`); else r.fail(`gate (${name}): the browsers are not listed`);
    const heavy = asked.filter(u => HEAVY.test(u));
    if (heavy.length) r.fail(`gate (${name}): fetched ${heavy.join(', ')} for a browser that cannot play`);
    else r.ok(`gate (${name}): nothing heavy fetched (${asked.length} request(s))`);
    if (SHOTS && name === 'no navigator.gpu') { fs.mkdirSync(SHOTS, { recursive: true }); await p.screenshot({ path: path.join(SHOTS, 'gate_splash.png') }); }
    await ctx.close();
  }
  // 4. the game page of a gated export, WebGPU failing there after all: back to the gate with the reason
  {
    const { ctx, p } = await open(() => {
      window.BLISS_GATE_PAGE = 'gate.html';
      Object.defineProperty(Navigator.prototype, 'gpu', { get: () => undefined, configurable: true });
      try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {}
    }, '/game.html?nolock=1');
    try {
      await p.waitForURL(/\/gate\.html\?why=/, { timeout: 60000 });
      const why = await splashed(p);
      if (why && /WebGPU/.test(why)) r.ok(`gate: the game page without WebGPU sends the player back to the splash ("${why.slice(0, 90)}")`);
      else r.fail('gate: the game page went back to the gate, but no splash with a reason');
    } catch (e) { r.fail('gate: the game page without WebGPU did not go back to the gate (' + p.url() + ')'); }
    await ctx.close();
  }
  // 5. TRY ANYWAY with no WebGPU at all: on to the game page, which says why in place (no loop back to the gate)
  {
    const { ctx, p } = await open(() => {
      Object.defineProperty(Navigator.prototype, 'gpu', { get: () => undefined, configurable: true });
      try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {}
      if (location.pathname.endsWith('/game.html')) window.BLISS_GATE_PAGE = 'gate.html';   // as a gated export's game page
    }, '/gate.html?nolock=1');
    try {
      await splashed(p);
      const label = await p.getAttribute('#try', 'aria-label');
      if (label === 'Try anyway: the game may not work in this browser') r.ok('gate: the splash offers "Try anyway" (a button, labelled)');
      else r.fail(`gate: no "Try anyway" button with its label (aria-label ${JSON.stringify(label)})`);
      if (SHOTS) await p.screenshot({ path: path.join(SHOTS, 'gate_splash_try.png') });
      await p.click('#try');
      await p.waitForURL(/\/game\.html\?(.*&)?try=1/, { timeout: 20000 });
      await p.waitForSelector('#bliss-diag[data-kind="gate-try"]', { timeout: 60000 });
      await p.waitForTimeout(3000);
      if (/\/game\.html\?/.test(p.url())) r.ok('gate: "Try anyway" without WebGPU stays on the game page and says why (no loop to the gate)');
      else r.fail('gate: "Try anyway" without WebGPU left the game page (' + p.url() + ')');
      if (SHOTS) await p.screenshot({ path: path.join(SHOTS, 'gate_try_failed.png') });
    } catch (e) { r.fail('gate: "Try anyway" without WebGPU: ' + (e.message || e).split('\n')[0] + ' (' + p.url() + ')'); }
    await ctx.close();
  }
  // 6. TRY ANYWAY past a check that was wrong (the gate's adapter refused, the engine's given): the game boots
  {
    const { ctx, p } = await open(() => {
      try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {}
      if (location.pathname.endsWith('/gate.html') && navigator.gpu) navigator.gpu.requestAdapter = () => Promise.resolve(null);
      if (location.pathname.endsWith('/game.html')) window.BLISS_GATE_PAGE = 'gate.html';
    }, '/gate.html?nolock=1');
    try {
      await splashed(p);
      await p.click('#try');
      await p.waitForURL(/\/game\.html\?(.*&)?try=1/, { timeout: 20000 });
      await p.waitForFunction(() => typeof Module === 'object' && Module._bliss_current_tick && Module._bliss_current_tick() > 30,
                              null, { timeout: 180000 });
      const backend = await p.evaluate(() => (typeof GL !== 'undefined' && GL.backend) || 'none');
      if (backend === 'webgpu') r.ok('gate: "Try anyway" past a wrong check boots the game on WebGPU');
      else r.fail('gate: "Try anyway" past a wrong check booted on ' + backend);
    } catch (e) { r.fail('gate: "Try anyway" past a wrong check did not boot: ' + (e.message || e).split('\n')[0]); }
    await ctx.close();
  }
}

(async () => {
  const t0 = Date.now();
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const home = L.keyHome(writing);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r, { title: true, notice: true });   // (a first visit: the notice too)

    // ---- boot to the title (art's docs/ui/title-and-menus.md 1): New Game, then the difficulty card's Normal ----
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    {
      const t = await game.ids(page, ['Title', 'Title Card', 'Title Notice', 'Title Notice Continue']);
      let up = false;
      for (let k = 0; k < 120 && !up; k++) { await game.frames(page, 5); up = t.Title !== undefined && await game.shown(page, t.Title); }
      if (up && await game.waitHud(page, /NEW GAME/, 5)) r.ok('the title and main menu is up at boot (NEW GAME)');
      else r.fail('no title at boot');
      if (SHOTS) fs.mkdirSync(SHOTS, { recursive: true });
      // A FIRST VISIT'S NOTICE (the director's words over the title, #302): up on a fresh profile; a pointer click on its Continue, as a
      // player's, closes it and remembers it (bliss:persist:mm.notice.seen); then the title's own keys are the title's
      if (t['Title Notice'] !== undefined && await game.shown(page, t['Title Notice'])) r.ok('a first visit shows the notice over the title');
      else r.fail('no notice over the title on a first visit');
      if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'title_notice.png') });
      if (t['Title Notice Continue'] !== undefined) {
        const [x, y] = await page.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
          return [c.left + Module._bliss_ui_rect(e, 0) + Module._bliss_ui_rect(e, 2) / 2, c.top + Module._bliss_ui_rect(e, 1) + Module._bliss_ui_rect(e, 3) / 2]; },
          t['Title Notice Continue']);
        await page.mouse.click(x, y);
        await game.frames(page, 20);
      }
      const seen = await page.evaluate(() => { try { return localStorage.getItem('bliss:persist:mm.notice.seen'); } catch (e) { return null; } });
      if (t['Title Notice'] !== undefined && !await game.shown(page, t['Title Notice']) && seen === '1') r.ok('a click on Continue closes the notice and remembers it');
      else r.fail(`the notice did not close on a click on Continue (seen ${seen})`);
      if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'title_menu.png') });
      await page.keyboard.press('Enter'); await game.frames(page, 6);
      if (t['Title Card'] !== undefined && await game.shown(page, t['Title Card'])) r.ok('New Game opens the difficulty card');
      else r.fail('New Game did not open the difficulty card');
      if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'title_difficulty.png') });
      // the title stays (with "Loading… n%" on the row) until the room behind it is in: 30 s at the most, then it goes anyway
      await page.keyboard.press('Enter'); await game.frames(page, 10);
      const held = Date.now();
      while (t.Title !== undefined && await game.shown(page, t.Title) && Date.now() - held < 40000) await game.frames(page, 10);
      if (t.Title !== undefined && !await game.shown(page, t.Title)) r.ok(`Normal begins: the title is gone (held ${((Date.now() - held) / 1000).toFixed(1)} s for the room)`);
      else r.fail('the title is still up 40 s after the difficulty card (its wait gives up at 30 s)');
    }
    const ledger = await game.waitHud(page, /teja/, 30);
    if (ledger) r.ok('the HUD is up: ' + ledger.trim());
    else r.fail('no HUD ledger line after 30 s');
    if (await game.waitHud(page, /The Vestibule/, 5)) r.ok('the room line names the Vestibule');
    else r.fail('the room line does not name the Vestibule');
    r.ok('renderer: ' + await page.evaluate(() => (typeof GL !== 'undefined' && GL.backend) || 'none'));
    await page.quiet(3000);
    await game.covers(page, 'vestibule', 60000, r);
    const seen = async room => {                                // the frame is not near-black, the HUD is readable
      const s = await game.frameStats(page);
      if (s.mean >= MIN_MEAN && s.hud >= MIN_HUD) r.ok(`${room}: the frame is lit (mean luminance ${s.mean}), the HUD readable (${s.hud})`);
      else r.fail(`${room}: the frame is near-black or the HUD unreadable: mean luminance ${s.mean} (want >= ${MIN_MEAN}), ` +
                  `the almanac clock's brightest pixel ${s.hud} (want >= ${MIN_HUD}) — a full-screen layer left over?`);
    };
    await seen('the Vestibule');
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'boot_vestibule.png') }); }

    // ---- through one portal: the primer shelved, then the Reading Room's doors ----
    const ids = await game.ids(page, ['Librarian', 'Reading Room Doors', 'Room: Vestibule']);
    ids.key = await game.byField0(page, 'MMItem', home.id);
    ids.home = await game.byField0(page, 'MMSlot', home.rule);
    let missing = 0;
    for (const n of ['Librarian', 'key', 'home', 'Reading Room Doors', 'Room: Vestibule'])
      if (ids[n] === undefined || ids[n] < 0) { r.fail('no "' + n + '" in the scene'); ++missing; }
    if (!missing) {
      const pl = ids.Librarian;
      const centre = await game.where(page, ids['Room: Vestibule']);
      // SHELVING, SHOWN (the playtest): held and aimed at a gap, the hands offer it, and the pale marker stands there
      {
        const v = await game.byField0(page, 'MMItem', home.ids[0]);
        const slots = await game.allByField0(page, 'MMSlot', home.rule);
        await game.standBy(page, pl, v, centre);
        await game.cmd(page, OP.GRAB, pl, v);
        await game.frames(page, 20);
        await game.standBy(page, pl, slots[0], centre);
        await game.frames(page, 20);
        const e = await game.where(page, pl), sp = await game.where(page, slots[0]);
        const dx = sp[0] - e[0], dy = sp[1] + 0.04 - (e[1] + 1.6), dz = sp[2] - e[2];
        const yaw = Math.atan2(dx, dz), pitch = Math.atan2(-dy, Math.hypot(dx, dz));
        await page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
        await game.frames(page, 20);
        if (await game.waitHud(page, /shelve it here/, 3)) r.ok('held and aimed at a gap: "[LMB] shelve it here", the marker in the gap');
        else r.fail('held and aimed at a gap, the hands do not offer the slot');
        if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'boot_shelving.png') });
        // THE KEEPER'S HANDS (the director approved art's Tripo keeper, 2026-11-30): at the eye, the held book on SOCKET_Stack
        {
          const hid = (await game.ids(page, ['Keeper Hands']))['Keeper Hands'];
          if (hid === undefined || hid < 0) r.fail('no "Keeper Hands" in the scene');
          else {
            const h = await game.where(page, hid), e = await game.where(page, pl);
            const d = Math.hypot(h[0] - e[0], h[2] - e[2]), up = h[1] - e[1];
            if (d < 0.3 && up > 1.2 && up < 2.0) r.ok(`the keeper's hands at the eye (${d.toFixed(2)} m off, ${up.toFixed(2)} m up)`);
            else r.fail(`the keeper's hands are not at the eye (${d.toFixed(2)} m off, ${up.toFixed(2)} m up)`);
          }
        }
      }
      await game.shelveKey(page, pl, home, centre);               // the Short Key: every volume shelved
      // the first room opens the second at about 25 % restored (design ruling, 2026-11-27): the debug door shelves the rest
      await game.cmd(page, 121, pl, 0, 30);   // past the gate: shelving brings Book Drop arrivals, whose slots count
      await game.frames(page, 10);
      await game.standBy(page, pl, ids['Reading Room Doors'], centre);
      await game.cmd(page, OP.GRAB, pl, ids['Reading Room Doors']);   // a door taken: through it
      await game.frames(page, 30);
      const at = await game.where(page, pl);
      if (at[0] > 200) r.ok(`through the portal: the keeper is in the Reading Room (x ${at[0].toFixed(1)} m)`);
      else {
        r.fail(`the keeper did not go through the Reading Room doors (x ${at[0].toFixed(1)} m)`);
        console.log('  (the HUD: ' + (await game.hud(page)).map(s => s.replace(/\s+/g, ' ').slice(0, 120)).join(' | ') + ')');
      }
      if (await game.waitHud(page, /The Reading Room/, 5)) r.ok('the room line names the Reading Room');
      else r.fail('the room line does not name the Reading Room');
      await game.covers(page, 'reading-room', 60000, r);
      await page.quiet(3000);
      await seen('the Reading Room after the portal');          // the portal's fade (0.45 s) long gone
      if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'boot_reading_room.png') });
      await outlineShot(page);
    }
    await coldLetter(browser, srv.base);
    await gateChecks(browser, srv.base);
    // THE CAUSE, checked every run: the browser refuses requests only some of the time, but a shell
    // that fires every asset at once does so every time. Every request goes through the downloads' pool
    // (shell/bliss_downloads.js), exactly 64 slots: ITS OWN peak is the check; the network's count is the
    // cross-check, and a request the network saw that the pool did not is a bypass, named.
    const dl = await page.evaluate(() => window.BlissDownloads
      ? { s: BlissDownloads.stats(), log: BlissDownloads.entries().map(e => Object.assign(e, { url: new URL(e.url, location.href).href })) }
      : null).catch(() => null);
    const by = o => Object.entries(o || {}).sort((a, b) => b[1] - a[1]).map(([k, v]) => `${k} ${v}`).join(', ');
    if (!dl) r.fail('the downloads pool (BlissDownloads) is not on the page');
    else {
      const s = dl.s;
      if (s.peak > MAX_INFLIGHT) r.fail(`the downloads pool had ${s.peak} in flight at once (more than ${MAX_INFLIGHT})`);
      else r.ok(`the downloads pool: at most ${s.peak} of ${s.max} in flight (at ${s.peakAt} ms: ${by(s.peakBySource)}; ` +
                `${s.peakQueued} waiting then, ${s.maxQueued} at most); ${s.started} started, ${s.retries} retries, ${s.duplicates} duplicates (a file asked for again), ` +
                `${s.failed} failed, ${s.aborted} aborted, ${s.unread} bodies unread, ${s.direct} local`);
      // a body unread past its time frees its slot while the network may still be sending it: each one named, so a
      // network count over the pool's is explained, not silent
      const unread = dl.log.filter(e => e.end === 'unread');
      for (const e of unread) console.log(`  NOTE a body unread for 15 s, its slot freed at ${e.te} ms (the network may still be sending it): ${e.url.replace(srv.base, '')}`);
      const mine = new Set(dl.log.map(e => e.url));
      const PAGE_OWN = new Set(['document', 'script', 'stylesheet']);       // the page's own tags: not the shell's to route
      const bypass = page.net.seen.filter(e => !mine.has(e.url) && !PAGE_OWN.has(e.type) && !/^(data|blob):/.test(e.url));
      const kinds = {}; for (const e of bypass) kinds[e.type] = (kinds[e.type] || 0) + 1;
      if (bypass.length) console.log(`  NOTE ${bypass.length} requests the network saw outside the pool (a bypass to close): ${by(kinds)}; ` +
                                     bypass.slice(0, 8).map(e => e.url.replace(srv.base, '')).join(' '));
      else r.ok('no request outside the downloads pool (the page\'s own document and script tags aside)');
      if (SHOTS) fs.writeFileSync(path.join(SHOTS, 'boot_downloads.json'), JSON.stringify({ pool: s, poolLog: dl.log,
        network: { peak: page.net.peak, peakAt: page.net.peakAt, peakOpen: page.net.peakOpen, seen: page.net.seen, browser: page.net.browserPeak() }, bypass }, null, 1));
    }
    // the network's count BY THE BROWSER'S OWN TIMESTAMPS (tests/lib/e2e_game.js > net.browserPeak): the event-arrival count
    // (page.net.peak) runs late by tens of ms, so it is printed beside it but not judged
    const bp = page.net.browserPeak();
    if (page.net.cdpError || !bp.requests) r.fail('the browser\'s own network events were not recorded: ' + (page.net.cdpError || 'none seen'));
    const atPeak = {}; for (const u of bp.open) { const k = u.replace(srv.base, '').replace(/[^/]*$/, m => (m.match(/\.[a-z0-9]+(?=$|\?)/i) || [''])[0] || m); atPeak[k] = (atPeak[k] || 0) + 1; }
    const freedUnread = dl ? dl.log.filter(e => e.end === 'unread').length : 0;
    const also = `; by the events' arrival here ${page.net.peak}` + (dl ? `, the pool ${dl.s.peak}` : '');
    if (bp.peak > MAX_INFLIGHT) r.fail(`${bp.peak} requests open at once in the browser (more than ${MAX_INFLIGHT}); then: ${by(atPeak)}${also}` +
                                       (freedUnread ? `; ${freedUnread} slots were freed with their bodies unread (named above)` : ''));
    else r.ok(`the network: at most ${bp.peak} requests open at once in the browser (${by(atPeak)})${also}`);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(`e2e_boot: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
