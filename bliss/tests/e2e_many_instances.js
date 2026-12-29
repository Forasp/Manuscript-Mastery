#!/usr/bin/env node
// SMALL BODIES AT SCALE (2026-11-28, docs/lighting.md ▸ Small props at scale): 50,000 bodies in one awake hall, Edge.
//
//   BLISS_PORT=8312 node tests/e2e_many_instances.js [--out results.json] [--frames 40]
//
// The bighall fixture (3,000 bodies) opened in an editor booted for a 50,000-body project's caps, then
// 47,000 more bodies added in tall double-sided stacks down the hall. Every body is a MeshRenderer of one
// of three meshes and one material, its look a variant. Measured from three views, with the frame's parts
// timed (the C++ instance build, the light list, the renderer's JS, the GPU where Edge gives timestamps).
//   1. instancing: 50,000 bodies draw in about as many draw calls as 3,000 (the count follows the
//      meshes and materials, not the bodies);
//   2. small casters (lighting.small_caster 0.3): the bodies leave the sun's cascades and every cube
//      map's far side; the shadow passes' instances fall by 90% or more; the light list counts them;
//   3. the frame's CPU at 50,000 bodies stays within a sane bound (the renderer's JS under 25 ms here),
//      and the numbers are printed and written for the docs;
//   4. the occlusion probe (a measuring tool, docs/lighting.md ▸ Occlusion): down an aisle of stacks most
//      of the bodies in view are hidden, and visibleOnly then draws just the seen ones;
//   5. no WebGPU error, no page error.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const FRAMES = +arg('frames', 40);
const OUTFILE = arg('out', null);
const ADD = +arg('add', 47000);
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
  '--disable-gpu-vsync', '--disable-frame-rate-limit', '--enable-dawn-features=allow_unsafe_apis',
  '--enable-webgpu-developer-features', '--disable-dawn-features=timestamp_quantization'];
const LIGHTING = { shadow_lights: 24, cube_size: 256, cascade_size: 2048, shadow_updates: 4, shaft_steps: 24 };
const VIEWS = {
  hall:  { eye: [-8.6, 1.7, 4.2], at: [2, 2.6, -3.2] },
  aisle: { eye: [-8.6, 1.7, -0.3], at: [6, 1.6, -0.3] },
  over:  { eye: [8.9, 7.0, 4.6], at: [-3, 1.8, -3] },
};
function orbit(eye, at) {
  const d = [at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]];
  const dist = Math.hypot(...d), f = d.map(x => x / dist);
  return { target: at, yaw: Math.atan2(f[0], f[2]), pitch: Math.asin(-f[1]), dist };
}

(async () => {
  sweepScratch();
  const scratch = cloneProject('bighall', 'bodies');
  process.on('exit', () => scratch.cleanup());
  const pj = path.join(scratch.dir, 'project.json');
  const P = JSON.parse(fs.readFileSync(pj, 'utf8'));
  P.caps = Object.assign({}, P.caps, { entities: 65536, renders: 60000, scene_kb: 32768, save_kb: 32768 });
  P.heaps = Object.assign({ persistent: 8, sim: 256, asset: 64, frame: 8, debug: 8 }, P.heaps);
  fs.writeFileSync(pj, JSON.stringify(P, null, 2) + '\n');
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
  const out = { add: ADD, rows: [] };
  try {
    const ctx = await browser.newContext({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 1 });
    const page = await ctx.newPage();
    const errors = [];
    page.on('pageerror', e => errors.push('pageerror: ' + e.message));
    page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push(m.text().slice(0, 200)); });
    await login(ctx.request);
    await page.goto(BASE + '/editor.html?project=' + encodeURIComponent(scratch.name));     // booted for its caps
    await projectOpened(page, 'Hall', 120000);
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[bodies] no WebGPU here; SKIP'); await browser.close(); process.exit(0); }
    await page.waitForFunction(() => { const m = BlissWebGPU.material('hall_faces'); return m && m.layers && meshIds.SM_Slab_S_LOD1 !== undefined; },
      null, { timeout: 60000 }).catch(() => {});
    await page.evaluate(() => { document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__t = { inst: [], fi: [], render: [], gpu: [] };
      const ri = Module._bliss_render_instances;
      Module._bliss_render_instances = function () { const t = performance.now(); const r = ri.apply(this, arguments); window.__t.inst.push(performance.now() - t); return r; };
      const fi = BlissLighting.frameInputs;
      BlissLighting.frameInputs = function (...a) { const t = performance.now(); const r = fi.apply(this, a); window.__t.fi.push(performance.now() - t); return r; };
      const rr = BlissWebGPU.render;
      BlissWebGPU.render = function (...a) { BlissWebGPU.beginGpuFrame(1); const t = performance.now(); const r = rr.apply(this, a); window.__t.render.push(performance.now() - t); return r; };
      BlissWebGPU.setGpuTiming((tag, t) => { let s = 0; for (const k in t) s += t[k]; window.__t.gpu.push(s); });
      window.__gpuErr = []; BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 160)));
    });
    const measure = async (label, cfg) => {
      await page.evaluate(c => BlissLighting.setModel('advanced', Module, c), Object.assign({}, LIGHTING, cfg));
      const rows = [];
      for (const [vn, v] of Object.entries(VIEWS)) {
        const o = orbit(v.eye, v.at);
        await page.evaluate(o => { Module._bliss_set_camera_clip(0.05, 300);
          Module._bliss_camera_look_at(o.target[0], o.target[1], o.target[2], o.yaw, o.pitch, o.dist); BlissLighting.invalidate(); }, o);
        await page.waitForTimeout(2500);                         // every cube has had its turn
        await page.evaluate(() => { for (const k in window.__t) window.__t[k] = []; });
        const ts = await page.evaluate(k => new Promise(r => { const ts = []; const f = t => { ts.push(t); if (ts.length > k) r(ts); else requestAnimationFrame(f); }; requestAnimationFrame(f); }), FRAMES);
        await page.waitForTimeout(200);
        const m = await page.evaluate(() => {
          const med = a => { if (!a.length) return null; const s = a.slice().sort((x, y) => x - y); return +s[Math.floor(s.length / 2)].toFixed(3); };
          const T = window.__t, st = BlissLighting.stats;
          return { inst_ms: med(T.inst), lights_ms: med(T.fi), render_ms: med(T.render), gpu_ms: med(T.gpu),
                   instances: Module._bliss_rendered_instances(), visible: st.visible, draws: st.draws,
                   shadowInst: st.shadowInstances, casters: Module._bliss_shadow_casters(), sunPasses: st.sunPasses };
        });
        const iv = ts.slice(1).map((t, i) => t - ts[i]).sort((a, b) => a - b);
        m.frame_ms = +iv[Math.floor(iv.length / 2)].toFixed(2);
        // the shadow passes' instances with every cube redrawn (an invalidate): what one full redraw costs
        const full = await page.evaluate(() => new Promise(r => { BlissLighting.invalidate();
          requestAnimationFrame(() => requestAnimationFrame(() => r(BlissLighting.stats.shadowInstances))); }));
        m.shadowInstFull = full;
        const row = Object.assign({ label, view: vn }, m);
        rows.push(row); out.rows.push(row); console.log('[bodies] ' + JSON.stringify(row));
      }
      return rows;
    };
    const r3k = await measure('3,000 bodies', {});
    // 47,000 more, in tall double-sided stacks down the hall
    const made = await page.evaluate(more => {
      let seed = 20261128;
      const rnd = () => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) / 16777216; };
      const BODIES = [['SM_Slab_S', 0.032, 0.55], ['SM_Slab_M', 0.05, 0.3], ['SM_Slab_L', 0.07, 0.15]];
      const pick = () => { let r = rnd(); for (const b of BODIES) { if (r < b[2]) return b; r -= b[2]; } return BODIES[0]; };
      const ops = [{ op: 'object.create', name: 'Stacks', pos: [0, 0, 0], as: '$stacks' }];
      let n = 0, stack = 0;
      while (n < more) {
        const row = stack % 6, col = Math.floor(stack / 6);
        const tag = '$st' + stack;
        ops.push({ op: 'object.create', name: 'Stack ' + stack, pos: [-7 + (col % 8) * 2, col >= 8 ? 3.5 : 0, -3 + row * 1.2], parent: '$stacks', as: tag });
        for (const face of [-1, 1]) for (let sh = 0; sh < 10 && n < more; sh++) {
          let bx = -0.95;
          while (n < more) { const [m, th] = pick(); const s = 0.9 + 0.2 * rnd(), w = th * s;
            if (bx + w > 0.95) break;
            ops.push({ op: 'object.create', name: 'B' + n, pos: [bx + w / 2, 0.06 + sh * 0.34, face * 0.12],
              components: { MeshRenderer: { mesh: m, material: 'hall_faces', variant: Math.floor(rnd() * 16), vis_scale: s } }, parent: tag });
            bx += w + 0.002; n++; }
        }
        stack++;
      }
      const res = opsSession().apply(ops);
      return { n, stacks: stack, error: res && res.error };
    }, ADD);
    console.log('[bodies] added ' + JSON.stringify(made));
    if (made.error || made.n !== ADD) bad('adding the bodies: ' + JSON.stringify(made));
    await page.waitForTimeout(3000);
    const r50 = await measure('50,000 bodies', {});
    const r50s = await measure('50,000 bodies, small casters 0.3', { small_caster: 0.3 });
    // 1. instancing
    const d3 = Math.max(...r3k.map(r => r.draws)), d50 = Math.max(...r50.map(r => r.draws));
    // the levels of detail split a bucket in two (near bodies, far bodies) and the cascades add theirs: the
    // count may grow a little, never with the bodies (16 times the instances here)
    if (!(r50[0].instances >= 50000 && d50 <= 2 * d3 + 16)) bad(`draw calls: ${d3} at 3,000 bodies, ${d50} at ${r50[0].instances} instances`);
    else ok(`instancing: ${r50[0].instances} instances draw in at most ${d50} draw calls (${d3} at 3,000 bodies)`);
    // 2. small casters
    const s0 = r50.reduce((a, r) => a + r.shadowInstFull, 0), s1 = r50s.reduce((a, r) => a + r.shadowInstFull, 0);
    if (!(s1 <= s0 * 0.1)) bad(`small casters: shadow-pass instances ${s0} -> ${s1} (want 90% fewer)`);
    else ok(`small casters 0.3: the shadow passes draw ${s1} instances instead of ${s0} (every cube redrawn), the bodies near a lamp only`);
    if (!(r50s[0].casters >= 50000)) bad(`the light list counted ${r50s[0].casters} casters`);
    else ok(`the light list hashes ${r50s[0].casters} casters a frame; a small one counts toward a lamp's cube only within reach`);
    // 3. a sane CPU bound
    const worst = Math.max(...r50s.map(r => r.render_ms));
    if (!(worst < 25)) bad(`the renderer's JS at 50,000 bodies: ${worst} ms`);
    else ok(`at 50,000 bodies the renderer's JS is ${Math.min(...r50s.map(r => r.render_ms))}–${worst} ms, the light list ${Math.max(...r50s.map(r => r.lights_ms))} ms, the instance build ${Math.max(...r50s.map(r => r.inst_ms))} ms`);
    // 4. the occlusion probe, down the aisle
    {
      const o = orbit(VIEWS.aisle.eye, VIEWS.aisle.at);
      await page.evaluate(o => { Module._bliss_camera_look_at(o.target[0], o.target[1], o.target[2], o.yaw, o.pitch, o.dist); }, o);
      await page.waitForTimeout(800);
      const pr = await page.evaluate(async () => { const p = BlissLighting.probeOcclusion(); await new Promise(r => requestAnimationFrame(r)); return await p; });
      await page.evaluate(() => BlissLighting.setDebug({ visibleOnly: true }));
      const vis = await page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(() => r(BlissLighting.stats.visible)))));
      await page.evaluate(() => BlissLighting.setDebug({}));
      if (!(pr.drawn > 10000 && pr.seen > 100 && pr.seen < pr.drawn * 0.5 && vis === pr.seen))
        bad(`occlusion probe down the aisle: ${JSON.stringify(pr)}, visibleOnly drew ${vis}`);
      else ok(`the occlusion probe: down the aisle ${pr.seen} of ${pr.drawn} instances in view are seen; visibleOnly draws those ${vis}`);
    }
    // 5.
    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | ')); else ok('no WebGPU validation error');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | ')); else ok('no page error');
  } catch (e) { bad(e.stack || String(e)); }
  finally { await browser.close(); if (OUTFILE) fs.writeFileSync(OUTFILE, JSON.stringify(out, null, 1)); }
  console.log(failures ? `e2e_many_instances: ${failures} FAILED` : 'e2e_many_instances: all passed');
  process.exit(failures ? 1 : 0);
})();
