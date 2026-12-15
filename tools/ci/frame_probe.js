// WHERE DOES A FRAME OF THE GAME GO ON THIS MACHINE'S ADAPTER? (CI diagnostic for a software adapter on a GPU-less
// runner; docs/ci-e2e.md.) Boots the published game into the Vestibule, turns dynamic resolution OFF (the Low preset's
// own would shrink the picture behind every measurement), then for each variant: the frame's wall time, the size really
// drawn, the GPU's own time per pass (timestamps, where the device has them) and one screenshot. Variants change one
// thing each from the base (Low, 1280x720, scale 500): the scale, the window, the lighting model, the sun's shadow maps,
// the distance cull. Every step is time-boxed. Exit 0 unless the game does not boot.
//   node tools/ci/frame_probe.js [--no-publish] [--query gpu=webgl2] [--frames 6] [--step-timeout 120] [--aniso 1] [--shots DIR]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const XQ = String(L.arg('query', '') || '').replace(/^[?&]+/, '');
const SHOTS = L.arg('shots', '');
const FRAMES = +L.arg('frames', 6);
const STEP_MS = +L.arg('step-timeout', 120) * 1000;
const EDGE = L.edge();
const r = L.reporter();
const within = (p, what) => {
  let t;
  return Promise.race([p, new Promise((_, no) => { t = setTimeout(() => no(new Error(`${what}: over ${STEP_MS / 1000} s`)), STEP_MS); })])
    .finally(() => clearTimeout(t));
};
const BASE = { w: 1280, h: 720, render_scale: 500, dynamic_res: 0, lighting_model: -1, cascade_size: 512, shadow_lights: 0, shafts: 0, ssao: 0, frame_cap: 0 };
const VARIANTS = [
  ['base (Low, scale 500)', {}],
  ['scale 1000', { render_scale: 1000 }],
  ['scale 250', { render_scale: 250 }],
  ['window 640x360, scale 250', { w: 640, h: 360, render_scale: 250 }],
  ['sun shadow maps 256', { cascade_size: 256 }],
  ['simple lighting model', { lighting_model: 0 }],
  ['depth prepass and AO on', { ssao: 1 }],
  ['distance cull 16 px', { cull: 16 }],
  ['base again', {}],
];

(async () => {
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  if (SHOTS) fs.mkdirSync(SHOTS, { recursive: true });
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  // the page's own device kept (a frame is timed to the GPU's end, not the submit); --aniso N caps every sampler's anisotropy
  const newContext = browser.newContext.bind(browser);
  browser.newContext = async o => {
    const c = await newContext(o);
    await c.addInitScript(aniso => {
      if (typeof GPUAdapter === 'undefined') return;
      const rd = GPUAdapter.prototype.requestDevice;
      GPUAdapter.prototype.requestDevice = async function (...a) { const d = await rd.apply(this, a); window.__dev = d; return d; };
      if (aniso) { const cs = GPUDevice.prototype.createSampler;
        GPUDevice.prototype.createSampler = function (d) { return cs.call(this, d && d.maxAnisotropy > aniso ? Object.assign({}, d, { maxAnisotropy: aniso }) : d); }; }
    }, +L.arg('aniso', 0));
    return c;
  };
  const drawn = (page, n) => page.evaluate(async n => {   // n frames, each to the end of the GPU's work
    for (let i = 0; i < n; i++) {
      await new Promise(res => requestAnimationFrame(() => requestAnimationFrame(res)));
      if (window.__dev && GL.backend === 'webgpu') await window.__dev.queue.onSubmittedWorkDone();
    }
  }, n);
  const t0 = Date.now();
  const T = () => `[${((Date.now() - t0) / 1000).toFixed(0)} s]`;
  const errors = new Map();
  try {
    const q = [XQ, 'gfxbench=0'].filter(Boolean).join('&');
    const page = await L.watchedPage(browser, srv.base, '?' + q, '', r, {
      console: s => { if (/WebGPU (error|device lost)/i.test(s)) errors.set(s.slice(0, 300), (errors.get(s.slice(0, 300)) || 0) + 1); } });
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 300000 });
    console.log(`${T()} in game; ` + JSON.stringify(await page.evaluate(() => ({ backend: GL.backend, detect: GFX.detect,
      timestamps: typeof BlissWebGPU !== 'undefined' && !!BlissWebGPU.hasTimestamps, cores: navigator.hardwareConcurrency }))));
    console.log(`${T()} HUD: ${await game.waitHud(page, /teja/, 240) ? 'up' : 'none'}`);
    await page.quiet(3000, 240000);
    console.log(`${T()} the network is quiet`);
    await page.evaluate(() => {
      window.__gpu = [];
      if (GL.backend === 'webgpu' && BlissWebGPU.hasTimestamps) { BlissWebGPU.setGpuTiming((tag, t) => window.__gpu.push(t)); GFX.gpuHooked = true; GFX.gpuEvery = 1; }
    });
    const cull0 = await page.evaluate(() => typeof BlissLighting !== 'undefined' ? BlissLighting.config.cullPixels : null);
    console.log(`${T()} cull pixels ${cull0}`);
    for (const [label, over] of VARIANTS) {
      const v = Object.assign({}, BASE, over);
      try {
        await within(page.setViewportSize({ width: v.w, height: v.h }), 'the window');
        await within(page.evaluate(([v, cull]) => {
          for (const k of ['render_scale', 'dynamic_res', 'lighting_model', 'cascade_size', 'shadow_lights', 'shafts', 'ssao', 'frame_cap'])
            Module.ccall('bliss_graphics_set', null, ['string', 'number'], [k, v[k]]);
          const cfg = projectCfg('lighting');
          if (cfg) cfg.cull_pixels = cull;
        }, [v, v.cull || cull0 || 2]), 'the settings');
        await within(drawn(page, 3), 'settling');
        await page.evaluate(() => { window.__gpu.length = 0; });
        const a = Date.now();
        await within(drawn(page, FRAMES), `${FRAMES} frames`);
        const ms = (Date.now() - a) / FRAMES;
        const m = await within(page.evaluate(() => {
          const n = window.__gpu.length, sum = {};
          for (const t of window.__gpu) for (const k in t) sum[k] = (sum[k] || 0) + t[k] / n;
          const st = typeof BlissLighting !== 'undefined' && BlissLighting.stats || {};
          return { n, passes: Object.entries(sum).map(([k, v]) => [k.replace('gpu.', ''), Math.round(v)]).filter(x => x[1] > 0),
                   size: `${glcanvas.width}x${glcanvas.height}`, cur: GFX.cur, visible: st.visible, tris: st.viewTris, sunPasses: st.sunPasses, lights: st.lights };
        }), 'reading');
        const b = Date.now();
        let shot;
        try {
          await page.screenshot({ timeout: STEP_MS, path: SHOTS ? path.join(SHOTS, label.replace(/\W+/g, '_') + '.png') : undefined });
          shot = `${Date.now() - b} ms`;
        } catch (e) { shot = `none in ${STEP_MS / 1000} s`; }
        console.log(`${T()} VARIANT ${label}: ${ms.toFixed(0)} ms a frame (two rAFs to the GPU's end); screenshot ${shot}; canvas ${m.size} at ${m.cur}; ` +
          `visible ${m.visible}, tris ${m.tris}, sun passes ${m.sunPasses}; GPU (${m.n} timed) ${m.passes.map(p => p.join(' ')).join(', ') || '-'}`);
      } catch (e) { console.log(`${T()} VARIANT ${label}: ${e.message.split('\n')[0]}`); }
    }
    for (const [s, n] of errors) console.log(`  WEBGPU x${n}: ${s}`);
    if (!errors.size) console.log('  no WebGPU error, no device loss');
    for (const f of r.failures.slice(0, 20)) console.log('  (page) ' + f);
  } finally {
    await within(browser.close(), 'close').catch(() => {});
    srv.stop();
  }
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
