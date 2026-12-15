// THE WEBGPU RENDERER, SMOKE-TESTED ON WHATEVER ADAPTER THERE IS (CI: a CPU one, about 1-5 s a frame; docs/ci-e2e.md).
// The other suites run in CI on the WebGL2 renderer, which draws a skinned mesh's bind pose and no streamed materials
// (bliss/docs/animation.md), so what only WebGPU draws is checked here, in as few frames as it takes:
//   1. the published game comes up on WebGPU (never the WebGL2 fallback), its HUD up, the Vestibule's covers loaded;
//   2. the 3D VIEW is drawn and reaches the page: the middle of a screenshot, clear of the HUD, is lit and full of
//      colours (a canvas that is never composited is black there while the HUD still shows);
//   3. THE HANDS ARE POSED: the letter held from the start, then the Register of Keepers, projected through the camera's
//      own matrix, lie inside the frame (in the bind pose they hang below it);
//   4. FP-12: the held Register wears its streamed held cover;
//   5. the Reading Room: its covers loaded, its view drawn;
//   6. no WebGPU validation error, no lost device, no page or console error, no failed request at any point.
// Edge only (BLISS_CHROMIUM). On Linux it needs BLISS_E2E_HEADED=1 and a display (xvfb-run): headless Edge there never
// composites a WebGPU canvas. Waits are for conditions, each up to its limit times BLISS_E2E_SLOW.
//   node tests/e2e_webgpu.js [--base URL] [--no-publish] [--shots DIR] [--title]     (--title: through the title menu)
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game, SLOW } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'webgpu')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  const t0 = Date.now();
  const at = () => `[${((Date.now() - t0) / 1000).toFixed(0)} s]`;
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  fs.mkdirSync(SHOTS, { recursive: true });
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  const gpu = new Map();                                  // every WebGPU complaint, counted (the shell logs them as warnings)
  try {
    const page = await L.watchedPage(browser, srv.base, '?gfxbench=0', '', r, { title: L.flag('title'),
      console: s => { if (/WebGPU (error|device lost)/i.test(s)) { const k = s.slice(0, 300); gpu.set(k, (gpu.get(k) || 0) + 1); } } });
    const until = async (fn, arg, secs) => {
      try { return await (await page.waitForFunction(fn, arg, { timeout: secs * 1000 * SLOW, polling: 250 })).jsonValue(); }
      catch (e) { return null; }
    };
    if (!await until(() => typeof inGame !== 'undefined' && inGame, null, 60)) throw new Error('the game did not come up');
    if (L.flag('title')) {
      await game.waitHud(page, /NEW GAME/, 30);
      await page.screenshot({ path: path.join(SHOTS, 'title.png'), timeout: 30000 * SLOW });
      await page.keyboard.press('Enter'); await game.frames(page, 6);
      await page.keyboard.press('Enter'); await game.frames(page, 6);
    }
    const info = await page.evaluate(() => ({ backend: GL.backend, a: typeof BlissWebGPU !== 'undefined' && BlissWebGPU.adapterInfo || {} }));
    if (info.backend !== 'webgpu') throw new Error(`the renderer is ${info.backend}, not webgpu`);
    r.ok(`renderer: webgpu on ${info.a.vendor || '?'} / ${info.a.architecture || '?'}`);
    if (await game.waitHud(page, /teja/, 30 * SLOW)) r.ok('the HUD is up'); else r.fail('no HUD');

    const ids = await game.ids(page, ['Librarian', 'Room: Vestibule', 'Room: Reading Room', 'Keeper Hands']);
    for (const n of ['Librarian', 'Room: Vestibule', 'Room: Reading Room', 'Keeper Hands'])
      if (ids[n] === undefined) throw new Error(`no "${n}" in the scene`);
    const pl = ids.Librarian, centre = await game.where(page, ids['Room: Vestibule']);
    // the look as e2e_hands' lookAt: toward the room's middle, the target `up` over its marker
    const look = async (target, up) => {
      const e = await game.where(page, pl), t = await game.where(page, target);
      const dx = t[0] - e[0], dy = t[1] + up - (e[1] + 1.6), dz = t[2] - e[2];
      await page.evaluate(([y, q]) => Module._mm_debug_look(y, q),
        [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(-dy, Math.hypot(dx, dz)) * 1000)]);
      await game.frames(page, 6);
    };
    // a screenshot, and its middle (x 20-80 %, y 30-70 %: under the HUD, over the hands): mean luminance and colours
    const view = async (name, what) => {
      await picture(true);
      const png = await page.screenshot({ path: path.join(SHOTS, name + '.png'), timeout: 60000 * SLOW });
      const s = await page.evaluate(async b64 => {
        const img = await createImageBitmap(await (await fetch('data:image/png;base64,' + b64)).blob());
        const g = new OffscreenCanvas(img.width, img.height).getContext('2d'); g.drawImage(img, 0, 0);
        const px = g.getImageData(img.width * 0.2 | 0, img.height * 0.3 | 0, img.width * 0.6 | 0, img.height * 0.4 | 0).data;
        let sum = 0; const seen = new Set();
        for (let i = 0; i < px.length; i += 4) { sum += 0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2];
          seen.add((px[i] >> 4) << 8 | (px[i + 1] >> 4) << 4 | px[i + 2] >> 4); }
        return { mean: +(sum / (px.length / 4)).toFixed(1), colours: seen.size };
      }, png.toString('base64'));
      const say = `${what}: the view's middle has mean luminance ${s.mean}, ${s.colours} colours (${name}.png) ${at()}`;
      await picture(false);
      if (s.mean >= 8 && s.colours >= 40) r.ok(say); else r.fail(say + ' -- black or near-uniform (want >= 8 and >= 40)');
    };
    // what is held, where it is DRAWN, projected by the camera: inside the frame, as e2e_hands' window shapes
    const heldInFrame = async what => {
      const s = await page.evaluate(() => {
        const F = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32;
        const text = UTF8ToString(Module._mm_debug_hands_text());
        const held = +((/held (-?\d+)/.exec(text) || [])[1] || -1);
        if (held < 0) return { text };
        const b = Module._bliss_render_drawn_pose(held) / 4, v = Array.from(F.subarray(b, b + 3));
        const VP = Array.from(F.subarray(Module._bliss_camera_vp() / 4, Module._bliss_camera_vp() / 4 + 16));
        const o = [0, 1, 2, 3].map(k => VP[k] * v[0] + VP[4 + k] * v[1] + VP[8 + k] * v[2] + VP[12 + k]);
        return { text, at: o[3] > 1e-4 ? [(o[0] / o[3] + 1) / 2, (1 - o[1] / o[3]) / 2] : null };
      });
      const where = s.at ? `${(s.at[0] * 100).toFixed(0)}% across, ${(s.at[1] * 100).toFixed(0)}% down` : 'not drawn';
      if (s.at && s.at[0] > 0.02 && s.at[0] < 0.98 && s.at[1] > 0.02 && s.at[1] < 0.97) r.ok(`${what} in the posed hands: ${where}`);
      else r.fail(`${what} is not in the frame: ${where} (${s.text})`);
    };

    // A SMALL PICTURE, so a CPU renderer's frame stays well under 4 s: the engine keeps a material's prefetch for 4 s
    // from its last ask (render_stream.inc PREFETCH_MS) and the hands ask once a frame, so on slower frames the held
    // cover is never streamed. A small window at a quarter scale while working (1-2 s a frame there), a larger one at
    // half scale for each picture checked; both 16:9, so what is in the frame is the same
    const picture = async big => {
      await page.setViewportSize(big ? { width: 960, height: 540 } : { width: 640, height: 360 });
      await page.evaluate(v => { for (const [k, x] of [['dynamic_res', 0], ['render_scale', v]]) Module.ccall('bliss_graphics_set', null, ['string', 'number'], [k, x]); }, big ? 500 : 250);
      await game.frames(page, 4);
    };
    const pace = async () => page.evaluate(async () => {
      const q = BlissWebGPU.device.queue, next = () => new Promise(res => requestAnimationFrame(res));
      await next(); await q.onSubmittedWorkDone();
      const t = performance.now(); let n = 0;
      const d0 = GFX.draws; while (GFX.draws - d0 < 5) { await next(); n++; }
      await q.onSubmittedWorkDone();
      return Math.round((performance.now() - t) / (GFX.draws - d0));
    });
    await picture(false);
    await game.covers(page, 'vestibule', 60000 * SLOW, r);
    await page.quiet(3000, 120000 * SLOW);
    const ms = await pace();
    console.log(`  (${ms} ms a frame in the small picture ${at()})`);
    if (ms > 3500) console.log('  (near the 4 s a material prefetch lives: the held cover may not stream on this machine)');
    await look(ids['Room: Vestibule'], -1.0);
    await heldInFrame('the letter of appointment');
    await view('webgpu_vestibule', 'the Vestibule');

    // ---- the Register alone in the hands, and its held cover (FP-12) ----
    const reg = await game.byField0(page, 'MMItem', 'register-of-keepers-eleventh');
    if (reg < 0) r.fail('no Register of Keepers, the Eleventh');
    else {
      await game.cmd(page, OP.PLACE, pl, -1); await game.frames(page, 4);
      await game.standBy(page, pl, reg, centre);
      await game.cmd(page, OP.GRAB, pl, reg);
      const mat = await until(reg => {
        if (!new RegExp('held ' + reg + '\\b').test(UTF8ToString(Module._mm_debug_hands_text()))) return null;
        const [want, set] = UTF8ToString(Module._mm_debug_held_material()).split('|');
        return want && want === set ? want : null;
      }, reg, 30);
      if (mat) r.ok(`FP-12: the Register wears ${mat} ${at()}`);
      else r.fail(`FP-12: the Register's held cover is not on: "${await page.evaluate(() => UTF8ToString(Module._mm_debug_held_material()))}"; ` +
                  await page.evaluate(() => UTF8ToString(Module._mm_debug_hands_text())));
      await until(() => /one-shot -/.test(UTF8ToString(Module._mm_debug_hands_text())), null, 10);   // past the pickup
      await look(ids['Room: Vestibule'], -1.0);
      await heldInFrame('the Register');
      await view('webgpu_register', 'the Register held');
    }

    // ---- the next room ----
    const rr = await game.where(page, ids['Room: Reading Room']);
    await game.cmd(page, OP.GOTO, pl, Math.round(rr[0] * 1000), 0, Math.round(rr[2] * 1000));
    if (await game.waitHud(page, /The Reading Room/, 10 * SLOW)) r.ok('the keeper is in the Reading Room'); else r.fail('the room line does not name the Reading Room');
    await game.covers(page, 'reading-room', 60000 * SLOW, r);
    await page.quiet(3000, 120000 * SLOW);
    await game.frames(page, 6);
    await view('webgpu_reading_room', 'the Reading Room');
  } catch (e) {
    r.fail('error: ' + (e && e.message || e).split('\n')[0]);
  } finally {
    await browser.close().catch(() => {});
    srv.stop();
  }
  for (const [s, n] of gpu) r.fail(`${s} (${n} time(s))`);
  if (!gpu.size) r.ok('no WebGPU validation error, no lost device');
  const secs = Math.round((Date.now() - t0) / 1000);
  console.log(r.failures.length ? `e2e_webgpu: ${r.failures.length} failure(s) in ${secs} s` : `e2e_webgpu: clean in ${secs} s, shots in ${SHOTS}`);
  process.exit(r.failures.length ? 1 : 0);
})();
