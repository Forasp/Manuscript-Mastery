#!/usr/bin/env node
// WHAT SSAO AND SPECULAR AA COST AMONG MANY SMALL BODIES (2026-11-30, docs/lighting.md ▸ What they cost), Edge.
//
//   BLISS_PORT=8312 node tests/perf_ssao_dense.js [--w 1920 --h 1080] [--frames 40] [--out results.json] [--shots dir]
//
// The bighall fixture (3,000 bodies) opened in an editor booted for a 50,000-body project's caps, measured,
// then 47,000 more bodies added in tall double-sided stacks (as tests/e2e_many_instances.js) and measured again.
// Lighting as e2e_many_instances, with small casters 0.3 (the bodies' shadow rule). At each count and view, four
// configurations alternated twice: all off, the depth prepass alone, SSAO on, specular AA on, SSAO and AA; the GPU's own pass timestamps
// (median over the frames): the total, gpu.ao (the AO's depth prepass, AO pass and blur) and gpu.scene.
// A measuring tool, not a pass/fail test: it fails only on a WebGPU or page error, or if gpu.ao is not
// timed while SSAO is on.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const FRAMES = +arg('frames', 40), VW = +arg('w', 1920), VH = +arg('h', 1080);
const OUTFILE = arg('out', null), SHOTS = arg('shots', null);
let failures = 0;
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
  '--disable-gpu-vsync', '--disable-frame-rate-limit', '--enable-dawn-features=allow_unsafe_apis',
  '--enable-webgpu-developer-features', '--disable-dawn-features=timestamp_quantization'];
const LIGHTING = { shadow_lights: 24, cube_size: 256, cascade_size: 2048, shadow_updates: 4, shaft_steps: 24, small_caster: 0.3,
                   ao_strength: +arg('strength', 1.5), ao_radius: +arg('radius', 0.6) };
const CONFIGS = { off: { ssao: 0, specular_aa: false, depth_prepass: false }, pre: { ssao: 0, specular_aa: false, depth_prepass: true },
                  ao: { ssao: 1, specular_aa: false, depth_prepass: false }, aa: { ssao: 0, specular_aa: true, depth_prepass: false },
                  both: { ssao: 1, specular_aa: true, depth_prepass: false } };
const ROUNDS = +arg('rounds', 6), PER = +arg('per', 12);   // rounds of every config, frames per config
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
const med = a => { const s = a.filter(x => x != null).sort((x, y) => x - y); return s.length ? s[Math.floor(s.length / 2)] : null; };

(async () => {
  sweepScratch();
  const scratch = cloneProject('bighall', 'ssaobodies');
  process.on('exit', () => scratch.cleanup());
  const pj = path.join(scratch.dir, 'project.json');
  const P = JSON.parse(fs.readFileSync(pj, 'utf8'));
  P.caps = Object.assign({}, P.caps, { entities: 65536, renders: 60000, scene_kb: 32768, save_kb: 32768 });
  P.heaps = Object.assign({ persistent: 8, sim: 256, asset: 64, frame: 8, debug: 8 }, P.heaps);
  fs.writeFileSync(pj, JSON.stringify(P, null, 2) + '\n');
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
  const out = { viewport: [VW, VH], lighting: LIGHTING, rows: [] };
  try {
    const ctx = await browser.newContext({ viewport: { width: VW, height: VH }, deviceScaleFactor: 1 });
    const page = await ctx.newPage();
    const errors = [];
    page.on('pageerror', e => errors.push('pageerror: ' + e.message));
    page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push(m.text().slice(0, 200)); });
    await login(ctx.request);
    await page.goto(BASE + '/editor.html?project=' + encodeURIComponent(scratch.name));
    await projectOpened(page, 'Hall', 120000);
    if (await page.evaluate(() => GL.backend) !== 'webgpu') { console.log('[ssao-bodies] no WebGPU here; SKIP'); await browser.close(); process.exit(0); }
    await page.waitForFunction(() => { const m = BlissWebGPU.material('hall_faces'); return m && m.layers && meshIds.SM_Slab_S_LOD1 !== undefined; },
      null, { timeout: 60000 }).catch(() => {});
    await page.evaluate(() => { document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      window.__g = [];
      const rr = BlissWebGPU.render;
      // each timed frame carries the segment (one config's run) it was drawn in: the timestamps come back
      // asynchronously, frames later, and must not be counted against the next config
      window.__seg = 1;
      BlissWebGPU.render = function (...a) { BlissWebGPU.beginGpuFrame(window.__seg); return rr.apply(this, a); };
      BlissWebGPU.setGpuTiming((tag, t) => { let s = 0; for (const k in t) s += t[k]; window.__g.push({ tag, total: s, ao: t['gpu.ao'], scene: t['gpu.scene'] }); });
      window.__gpuErr = []; BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 160)));
    });
    await page.evaluate(c => BlissLighting.setModel('advanced', Module, c), Object.assign({}, LIGHTING, CONFIGS.both));
    await page.waitForFunction(() => BlissLighting.stats && BlissLighting.stats.ao === true, null, { timeout: 60000 });
    const measure = async label => {
      for (const [vn, v] of Object.entries(VIEWS)) {
        const o = orbit(v.eye, v.at);
        await page.evaluate(o => { Module._bliss_set_camera_clip(0.05, 300);
          Module._bliss_camera_look_at(o.target[0], o.target[1], o.target[2], o.yaw, o.pitch, o.dist); BlissLighting.invalidate(); }, o);
        await page.waitForTimeout(2500);                         // every cube has had its turn
        // the GPU's clocks drift (a laptop's integrated GPU most of all): each round measures every config back
        // to back in a fresh order, and a config's cost is its round's median against the same round's 'off'
        const acc = {}, delta = {};
        for (let r = 0; r < ROUNDS; r++) {
          const order = Object.keys(CONFIGS).sort((a, b) => ((a.length * 7 + r * 13 + a.charCodeAt(0)) % 5) - ((b.length * 7 + r * 13 + b.charCodeAt(0)) % 5));
          const roundMed = {};
          for (const cn of order) {
          const seg = await page.evaluate(c => { BlissLighting.setModel('advanced', Module, c); return ++window.__seg; }, Object.assign({}, LIGHTING, CONFIGS[cn]));
          // this segment's frames, the first two dropped (a config's first frame may still redraw shadows)
          await page.waitForFunction(([seg, k]) => window.__g.filter(x => x.tag === seg).length >= k, [seg, PER + 2], { timeout: 120000, polling: 50 });
          const g = await page.evaluate(seg => { const g = window.__g.filter(x => x.tag === seg).slice(2); window.__g = window.__g.filter(x => x.tag > seg); return g; }, seg);
          (acc[cn] = acc[cn] || []).push(...g);
          roundMed[cn] = med(g.map(x => x.total));
          if (SHOTS && vn === 'hall' && (cn === 'off' || cn === 'both') && !acc['shot_' + cn]) {
            acc['shot_' + cn] = 1; fs.mkdirSync(SHOTS, { recursive: true });
            await page.screenshot({ path: path.join(SHOTS, `${label.replace(/[^0-9a-z]+/gi, '_')}_${vn}_${cn}.png`) });
          }
          }
          for (const cn of Object.keys(CONFIGS)) if (cn !== 'off' && roundMed[cn] != null && roundMed.off != null) (delta[cn] = delta[cn] || []).push(roundMed[cn] - roundMed.off);
        }
        const st = await page.evaluate(() => ({ instances: Module._bliss_rendered_instances(), visible: BlissLighting.stats.visible, ao: BlissLighting.stats.ao }));
        const row = Object.assign({ label, view: vn }, st);
        for (const cn of Object.keys(CONFIGS)) {
          const a = acc[cn] || [];
          row[cn] = { gpu: +(med(a.map(x => x.total)) || 0).toFixed(3), ao: +(med(a.map(x => x.ao)) || 0).toFixed(3),
                      scene: +(med(a.map(x => x.scene)) || 0).toFixed(3), n: a.length,
                      d: cn === 'off' ? 0 : +(med(delta[cn] || []) || 0).toFixed(3),
                      spread: cn === 'off' ? null : (delta[cn] || []).map(x => +x.toFixed(1)) };
        }
        if (!(row.ao.ao > 0)) bad(`${label} ${vn}: gpu.ao not timed with SSAO on (${JSON.stringify(row.ao)})`);
        out.rows.push(row);
        console.log(`[ssao-bodies] ${label.padEnd(14)} ${vn.padEnd(5)} ${row.visible} in view | gpu off ${row.off.gpu} ms` +
          ` | prepass alone ${row.pre.d} (its own ${row.pre.ao}) | SSAO ${row.ao.d} (gpu.ao ${row.ao.ao}) | spec AA ${row.aa.d}` +
          ` | both ${row.both.d} | rounds: pre ${row.pre.spread.join(',')} ao ${row.ao.spread.join(',')} aa ${row.aa.spread.join(',')}`);
      }
    };
    await measure('3,000 bodies');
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
    }, +arg('add', 47000));
    console.log('[ssao-bodies] added ' + JSON.stringify(made));
    if (made.error) bad('adding the bodies: ' + JSON.stringify(made));
    await page.waitForTimeout(3000);
    await measure('50,000 bodies');
    const gpuErr = await page.evaluate(() => window.__gpuErr);
    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
  } catch (e) { bad(e.stack || String(e)); }
  finally { await browser.close(); if (OUTFILE) fs.writeFileSync(OUTFILE, JSON.stringify(out, null, 1)); }
  console.log(failures ? `perf_ssao_dense: ${failures} FAILED` : 'perf_ssao_dense: done');
  process.exit(failures ? 1 : 0);
})();
