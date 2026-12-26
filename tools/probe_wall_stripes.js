// PROBE: which map, light or pass draws vertical stripes on a wall. One change per picture, against a baseline, at each
// view, so the change that takes the stripes away convicts its source. Headless MICROSOFT EDGE on the published game,
// WebGPU, the High preset, the wear layer off (but in the "wear_on" step).
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   node tools/probe_wall_stripes.js [http://127.0.0.1:8315] [OUT_DIR] [--views JSON] [--material RM_WallPanel] [--steps a,b]
//
// Every step is a live switch in one game, put back before the next: base, shadows_off (no lamp holds a cube shadow),
// lights_off (every PointLight and SpotLight off), ssao_off, cases_hidden (every MeshRenderer whose mesh starts
// SM_RM_Bookcase hidden), shadow_low and shadow_high (cube shadow faces of 64 and 2048 px), wear_on, shadow_bias_x2
// (every cube-shadow bias doubled), light_1_off .. light_4_off (the nearest lights to the camera, one at a time), and on the wall's
// material (--material, as loaded): metal_0 (metallic 0), flat_normal (its normal map dropped), flat_albedo (its base map
// dropped, its mean colour instead), flat_orm (its ORM map dropped). The maps stay loaded and come back after their step.
//
// OUT_DIR gets <view>_<step>.png and stripes.json / stripes.txt: per picture, a STRIPE INDEX, how much the image's
// column means wander against its row means in the middle of the frame (each detrended over 41 px): 1 is as much across
// as down, higher is vertical banding. A number to rank the pictures by; the pictures are the evidence.
'use strict';
const fs = require('fs');
const path = require('path');
require('../tests/lib/no_real_pointer_lock.js');   // no automated Edge ever takes a REAL pointer lock (the user's mouse)
const { chromium } = require('playwright');

const EDGE = process.env.BLISS_CHROMIUM;
if (!EDGE || !/msedge/i.test(EDGE)) throw new Error('set BLISS_CHROMIUM to msedge.exe (Edge only)');
const pos = process.argv.slice(2).filter((a, i, all) => !a.startsWith('--') && !(i > 0 && all[i - 1].startsWith('--')));
const arg = (k, d) => { const i = process.argv.indexOf(k); return i > 0 ? process.argv[i + 1] : d; };
const BASE = pos[0] || 'http://127.0.0.1:8315';
const OUT = pos[1] || path.join(__dirname, '..', 'build', 'wall-stripes');
const MAT = arg('--material', 'RM_WallPanel');
// [name, x, y, z (engine metres), yaw, pitch (degrees)]
const VIEWS = JSON.parse(arg('--views', 'null')) || [
  ['rm_baldr', 8009.5, 0, -5.85, 90, 0],
  ['rm_fallen', 7990.5, 0, -5.85, 270, 0],
];
const LIVE = ['base', 'shadows_off', 'lights_off', 'ssao_off', 'cases_hidden', 'shadow_low', 'shadow_high', 'wear_on',
              'shadow_bias_x2', 'metal_0', 'flat_normal', 'flat_albedo', 'flat_orm',
              'light_1_off', 'light_2_off', 'light_3_off', 'light_4_off', 'base_end'];   // (base_end: every switch put back)
const STEPS = arg('--steps', null) ? String(arg('--steps')).split(',') : LIVE;   // --steps base,ssao_off: only those

// the stripe index of a PNG's pixels (decoded in the page, so no image library here)
async function stripeIndex(page, png) {
  return page.evaluate(async b64 => {
    const img = new Image(); img.src = 'data:image/png;base64,' + b64; await img.decode();
    const W = img.width, H = img.height, c = new OffscreenCanvas(W, H), g = c.getContext('2d');
    g.drawImage(img, 0, 0);
    const x0 = Math.round(W * 0.3), x1 = Math.round(W * 0.95), y0 = Math.round(H * 0.25), y1 = Math.round(H * 0.8);
    const d = g.getImageData(x0, y0, x1 - x0, y1 - y0).data, w = x1 - x0, h = y1 - y0;
    const col = new Float64Array(w), row = new Float64Array(h);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
      const k = (y * w + x) * 4, l = 0.2126 * d[k] + 0.7152 * d[k + 1] + 0.0722 * d[k + 2];
      col[x] += l / h; row[y] += l / w;
    }
    const wander = a => {              // the std of a profile minus its 41-px moving mean
      let s = 0, n = 0;
      for (let i = 20; i < a.length - 20; i++) {
        let m = 0; for (let j = -20; j <= 20; j++) m += a[i + j];
        const r = a[i] - m / 41; s += r * r; n++;
      }
      return Math.sqrt(s / Math.max(n, 1));
    };
    const cw = wander(col), rw = wander(row);
    return { stripe: +(cw / Math.max(rw, 1e-3)).toFixed(2), col: +cw.toFixed(2), row: +rw.toFixed(2) };
  }, png.toString('base64'));
}

async function boot(browser) {
  const ctx = await browser.newContext({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 2 });
  await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  await page.goto(BASE + '/game.html?nolock=1');
  await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
  await page.waitForTimeout(4000);
  const pl = await page.evaluate(() => {
    for (let e = 0, n = Module._bliss_high_index(); e < n; e++) if (UTF8ToString(Module._bliss_object_name(e)) === 'Librarian') return e;
    return -1;
  });
  if (pl < 0) throw new Error('no Librarian');
  await page.evaluate(() => Module._bliss_graphics_preset(2));
  await page.waitForTimeout(6000);
  await gfx(page, 'wear', 0);
  return { ctx, page, pl, errors };
}
const gfx = (page, key, v) => page.evaluate(([k, v]) => Module.ccall('bliss_graphics_set', null, ['string', 'number'], [k, v]), [key, v]);
const pose = (page, pl, [, x, y, z, yaw, pitch]) => page.evaluate(([e, x, y, z, yw, pt]) => {
  Module._bliss_object_set_pos_milli(e, Math.round(x * 1000), Math.round(y * 1000), Math.round(z * 1000));
  if (Module._mm_debug_look) Module._mm_debug_look(Math.round(yw * Math.PI / 180 * 1000), Math.round(-pt * Math.PI / 180 * 1000));
}, [pl, x, y, z, yaw, pitch]);
// every instance of a component type: set field k to v (milli), optionally only where the mesh name matches
const setAll = (page, type, k, v, meshPrefix) => page.evaluate(([type, k, v, pre]) => {
  const T = Module.ccall('bliss_comp_find', 'number', ['string'], [type]);
  if (T < 0) return 0;
  let n = 0;
  for (let i = Module._bliss_comp_count(T) - 1; i >= 0; i--) {
    const e = Module._bliss_comp_instance_entity(T, i);
    if (pre && !UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(T, e, 0))).startsWith(pre)) continue;
    Module._bliss_comp_set(T, e, k, v); n++;
  }
  return n;
}, [type, k, v, meshPrefix || '']);

// the wall's material as loaded: one change (its metal to 0, or one map dropped), and a function that puts it back. The
// material's uniforms and bind group are rebuilt when its version moves (rhi_lighting materialBG)
async function matEdit(page, what) {
  const ok = await page.evaluate(([name, what]) => {
    const m = BlissWebGPU.material(name);
    if (!m) return 'no material ' + name;
    window.__matSave = { def: m.def, tex: Object.assign({}, m.tex) };
    if (what === 'metal') m.def = Object.assign({}, m.def, { metallic: 0 });
    else {
      if (!m.tex[what]) return 'skip';                                // (that map not loaded: nothing to drop)
      delete m.tex[what];
      if (what === 'base') m.def = Object.assign({}, m.def, { base_color: [0.71, 0.73, 0.72] });   // (the base map's mean colour)
    }
    m.version++;
    return 'ok';
  }, [MAT, what]);
  if (ok === 'skip') { console.log(`  ${what} map: none loaded on ${MAT}, the step is the base`); return async () => {}; }
  if (ok !== 'ok') throw new Error(ok);
  return () => page.evaluate(name => {
    const m = BlissWebGPU.material(name), s = window.__matSave;
    m.def = s.def; Object.assign(m.tex, s.tex); m.version++;
  }, MAT);
}

async function step(page, name) {
  // apply one live change; returns a function that puts it back
  switch (name) {
    case 'base': case 'base_end': return async () => {};
    case 'shadows_off': await gfx(page, 'shadow_lights', 0); return () => gfx(page, 'shadow_lights', -1);
    case 'lights_off': {
      const n = (await setAll(page, 'PointLight', 0, 0)) + (await setAll(page, 'SpotLight', 0, 0));
      console.log(`  lights off: ${n}`);
      return async () => { await setAll(page, 'PointLight', 0, 1000); await setAll(page, 'SpotLight', 0, 1000); };
    }
    case 'ssao_off': await gfx(page, 'ssao', 0); return () => gfx(page, 'ssao', 1);
    case 'cases_hidden': {
      const n = await setAll(page, 'MeshRenderer', 5, 0, 'SM_RM_Bookcase');
      console.log(`  cases hidden: ${n}`);
      return () => setAll(page, 'MeshRenderer', 5, 1000, 'SM_RM_Bookcase');
    }
    case 'shadow_low': await gfx(page, 'shadow_size', 64); return () => gfx(page, 'shadow_size', -1);
    case 'shadow_high': await gfx(page, 'shadow_size', 2048); return () => gfx(page, 'shadow_size', -1);
    case 'wear_on': await gfx(page, 'wear', 1); return () => gfx(page, 'wear', 0);
    // every cube-shadow bias doubled: the receivers' normal, slope and depth offsets and the casters' depth bias
    case 'shadow_bias_x2': await page.evaluate(() => BlissLighting.shadowDiag({ noff: 2, slopeOff: 2, zbias: 0.0016, bias: 2, slope: 3 }));
      return () => page.evaluate(() => BlissLighting.shadowDiag());
    case 'metal_0': return matEdit(page, 'metal');
    case 'flat_normal': return matEdit(page, 'normal');
    case 'flat_albedo': return matEdit(page, 'base');
    case 'flat_orm': return matEdit(page, 'orm');
  }
  const lm = /^light_(\d)_off$/.exec(name);
  if (lm) {                      // the n-th nearest PointLight or SpotLight to the camera, alone, off
    const r = await page.evaluate(n => {
      const all = [];
      for (const type of ['PointLight', 'SpotLight']) {
        const T = Module.ccall('bliss_comp_find', 'number', ['string'], [type]);
        if (T < 0) continue;
        for (let i = 0; i < Module._bliss_comp_count(T); i++) {
          const e = Module._bliss_comp_instance_entity(T, i);
          if (!Module._bliss_comp_get(T, e, 0)) continue;                  // (already off)
          all.push({ T, e, type, name: UTF8ToString(Module._bliss_object_name(e)),
                     p: [0, 1, 2].map(k => Module._bliss_object_get_pos_milli(e, k) / 1000) });
        }
      }
      const pl = (() => { for (let e = 0, m = Module._bliss_high_index(); e < m; e++) if (UTF8ToString(Module._bliss_object_name(e)) === 'Librarian') return e; return -1; })();
      const c = [0, 1, 2].map(k => Module._bliss_object_get_pos_milli(pl, k) / 1000);
      all.sort((a, b) => Math.hypot(a.p[0] - c[0], a.p[2] - c[2]) - Math.hypot(b.p[0] - c[0], b.p[2] - c[2]));
      const L = all[n - 1];
      if (!L) return null;
      Module._bliss_comp_set(L.T, L.e, 0, 0);
      window.__lightOff = [L.T, L.e];
      return `${L.type} "${L.name}" at ${L.p.map(v => v.toFixed(2)).join(', ')}`;
    }, +lm[1]);
    console.log(`  ${name}: ${r || 'none'}`);
    return () => page.evaluate(() => { if (window.__lightOff) Module._bliss_comp_set(window.__lightOff[0], window.__lightOff[1], 0, 1000); window.__lightOff = null; });
  }
  throw new Error('no step ' + name);
}

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await chromium.launch({
    executablePath: EDGE, headless: true,
    args: ['--allow-insecure-localhost', '--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'],
  });
  const rows = [];
  const errors = [];
  const shoot = async (page, view, stepName) => {
    await page.waitForTimeout(2500);
    const png = await page.screenshot({ path: path.join(OUT, `${view[0]}_${stepName}.png`) });
    const s = await stripeIndex(page, png);
    rows.push(Object.assign({ view: view[0], step: stepName }, s));
    console.log(`${view[0]} ${stepName}: stripe index ${s.stripe} (columns ${s.col}, rows ${s.row})`);
  };
  try {
    const g = await boot(browser);
    for (const v of VIEWS) {
      await pose(g.page, g.pl, v);
      await g.page.waitForTimeout(3000);
      for (const s of STEPS) {
        const undo = await step(g.page, s);
        await shoot(g.page, v, s);
        await undo();
      }
    }
    errors.push(...g.errors);
    await g.ctx.close();
  } finally {
    await browser.close();
  }
  const lines = ['view | step | stripe index (1 = none) | column wander | row wander', '---|---|---|---|---'];
  for (const r of rows) lines.push(`${r.view} | ${r.step} | ${r.stripe} | ${r.col} | ${r.row}`);
  fs.writeFileSync(path.join(OUT, 'stripes.txt'), lines.join('\n') + '\n');
  fs.writeFileSync(path.join(OUT, 'stripes.json'), JSON.stringify({ material: MAT, views: VIEWS, rows, errors }, null, 2));
  console.log(lines.join('\n'));
  if (errors.length) { console.log('ERRORS:\n' + errors.join('\n')); process.exit(1); }
})().catch(e => { console.error(e); process.exit(2); });
