// HOW LONG IS A FRAME OF THE GAME ON THIS MACHINE'S ADAPTER, AND HOW LONG DOES A SCREENSHOT TAKE? (CI diagnostic:
// .github/workflows/e2e.yml; a software WebGPU adapter on a GPU-less runner). Boots the game as tests/e2e_boot.js
// does (the title shown), then, at render scale 1000 (the default) and 500 milli:
//   * 10 animation frames' wall time (the page's own rAF);
//   * one page.screenshot, timed (it waits for the compositor, so for the GPU's queued work);
// then the same once in-game (New Game, Normal), and again 30 s later. Every step is time-boxed (--step-timeout, s). Prints the renderer, the graphics preset, GFX.detect. Exit 0 always
// unless the game does not boot.   node tools/ci/frame_probe.js [--no-publish] [--query gpu=webgl2]
'use strict';
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const XQ = String(L.arg('query', '') || '').replace(/^[?&]+/, '');
const EDGE = L.edge();
const r = L.reporter();
const STEP_MS = +L.arg('step-timeout', 180) * 1000;     // no one step may hang the probe
const within = (p, ms, what) => Promise.race([p, new Promise((_, no) => setTimeout(() => no(new Error(`${what}: over ${ms / 1000} s`)), ms))]);
const T = () => `${((Date.now() - T0) / 1000).toFixed(0)} s`;
let T0 = Date.now();

(async () => {
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  const t0 = Date.now(); T0 = t0;
  try {
    const page = await L.watchedPage(browser, srv.base, XQ ? '?' + XQ : '', '', r, { title: true });
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
    console.log(`in game (title) after ${((Date.now() - t0) / 1000).toFixed(1)} s`);
    const info = await page.evaluate(() => ({ backend: typeof GL !== 'undefined' && GL.backend,
      detect: typeof GFX !== 'undefined' ? GFX.detect : null, preset: Module._bliss_graphics_detected ? Module._bliss_graphics_detected() : null,
      adapter: typeof BlissWebGPU !== 'undefined' ? BlissWebGPU.adapterInfo : null }));
    console.log(JSON.stringify(info));
    const measure = async label => {
      for (const scale of [1000, 500]) {
        try {
          await within(page.evaluate(s => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['render_scale', s]), scale), STEP_MS, 'set scale');
          const a = Date.now();
          await within(game.frames(page, 10), STEP_MS, '10 frames');
          const fms = (Date.now() - a) / 10;
          const b = Date.now();
          let shot;
          try { await page.screenshot({ timeout: STEP_MS }); shot = `${Date.now() - b} ms`; }
          catch (e) { shot = 'TIMEOUT after ' + (Date.now() - b) + ' ms'; }
          console.log(`[${T()}] ${label} scale ${scale}: ${fms.toFixed(0)} ms a frame (rAF), screenshot ${shot}`);
        } catch (e) { console.log(`[${T()}] ${label} scale ${scale}: ${e.message}`); }
      }
    };
    await measure('title');
    try {
      await page.keyboard.press('Enter'); await within(game.frames(page, 6), STEP_MS, 'frames');
      await page.keyboard.press('Enter'); await within(game.frames(page, 10), STEP_MS, 'frames');
      const ledger = await within(game.waitHud(page, /teja/, 120), STEP_MS, 'the HUD');
      console.log(`[${T()}] in the Vestibule (HUD: ${ledger ? 'up' : 'none'})`);
      await within(page.quiet(3000, 120000), STEP_MS, 'network quiet');
      console.log(`[${T()}] network quiet: ${page.net.peak} in flight at most`);
      await measure('vestibule');
      // and a while later: the house streamed in around the keeper
      await page.waitForTimeout(30000);
      await measure('vestibule +30 s');
    } catch (e) { console.log(`[${T()}] ${e.message}`); }
    for (const f of r.failures.slice(0, 20)) console.log('  (page) ' + f);
  } finally {
    await within(browser.close(), 30000, 'close').catch(() => {});
    srv.stop();
  }
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
