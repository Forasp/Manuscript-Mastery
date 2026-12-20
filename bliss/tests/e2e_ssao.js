#!/usr/bin/env node
// AMBIENT OCCLUSION (2026-11-28, docs/lighting.md ▸ Ambient occlusion), on the published player page in Edge.
// A box on a floor against a wall, the camera above and in front. Three scenes:
//   1. AMBIENT ONLY: with the occlusion on, the floor at the box's foot reads darker than the open floor;
//      with it off (the graphics settings' ssao 0, as on Low) the two read alike;
//   2. A LAMP ONLY (no ambient): the occlusion changes nothing (the lamps are never occluded);
//   3. A ROOM'S FLOOR ONLY (RegionGrade floor, no ambient): the occlusion changes nothing (never below the floor);
//   4. THE DEPTH PREPASS ALONE (lighting.depth_prepass true, the occlusion off): the same picture as without it,
//      and the renderer says it ran (each pixel shaded once; the scene pass loads the prepass's depth);
//   5. no WebGPU error, no page error.
//   BLISS_PORT=8312 node tests/e2e_ssao.js [--shot]
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

// a unit box, centred, a face's four vertices each with its normal
function box() {
  const F = [[[1, 0, 0], [0, 1, 0], [0, 0, 1]], [[-1, 0, 0], [0, 1, 0], [0, 0, -1]], [[0, 1, 0], [0, 0, 1], [1, 0, 0]],
             [[0, -1, 0], [0, 0, -1], [1, 0, 0]], [[0, 0, 1], [1, 0, 0], [0, 1, 0]], [[0, 0, -1], [-1, 0, 0], [0, 1, 0]]];
  const v = [], idx = [];
  for (const [n, a, b] of F) {
    const base = v.length / 8;
    for (const [s, t] of [[-1, -1], [1, -1], [1, 1], [-1, 1]]) {
      const p = [0, 1, 2].map(k => 0.5 * n[k] + 0.5 * s * a[k] + 0.5 * t * b[k]);
      v.push(...p, ...n, (s + 1) / 2, (t + 1) / 2);
    }
    idx.push(base, base + 1, base + 2, base, base + 2, base + 3);
  }
  const vc = v.length / 8, ic = idx.length;
  const buf = Buffer.alloc(20 + vc * 32 + ic * 2 + (ic % 2 ? 2 : 0));
  buf.write('BMSH', 0, 'latin1'); buf.writeUInt32LE(1, 4); buf.writeUInt32LE(vc, 8); buf.writeUInt32LE(ic, 12); buf.writeUInt32LE(0, 16);
  v.forEach((f, i) => buf.writeFloatLE(f, 20 + i * 4));
  idx.forEach((n, i) => buf.writeUInt16LE(n, 20 + vc * 32 + i * 2));
  return buf;
}
const mr = (sx, sy, sz) => `<c n="MeshRenderer" mesh="aobox" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="ao_grey" cast_shadows="0" variant="0" scale_x="${sx}" scale_y="${sy}" scale_z="${sz}"/>`;
const scene = (ambient, extra) => `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="AO Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="Environment" sky_r="60" sky_g="60" sky_b="70" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="1000" ambient_g="1000" ambient_b="1000" ground_r="1000" ground_g="1000" ground_b="1000" ambient="${ambient}" fog_r="0" fog_g="0" fog_b="0" fog_density="0" fog_start="0" exposure="1000" shafts="0"/>
  </o>
  <o name="Floor" pos="0 -500 0" rot="0 0 0 1000" scale="1000">${mr(20000, 1000, 20000)}</o>
  <o name="Wall" pos="0 2000 -3000" rot="0 0 0 1000" scale="1000">${mr(20000, 4000, 1000)}</o>
  <o name="Box" pos="0 500 -2000" rot="0 0 0 1000" scale="1000">${mr(1000, 1000, 1000)}</o>
${extra || ''}
</scene>
`;
const SCENES = {
  ambient: scene(600),
  lamp: scene(0, `  <o name="Lamp" pos="1500 2500 1000" rot="0 0 0 1000" scale="1000">
    <c n="PointLight" on="1000" intensity="6000" col_r="1000" col_g="1000" col_b="1000" range="12000" flicker="0" flicker_speed="6000" shadows="0" bounce="0"/>
  </o>`),
  floor: scene(0, `  <o name="Mood" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="RegionGrade" on="1000" grade_r="1000" grade_g="1000" grade_b="1000" ambient="1000" floor_r="250" floor_g="250" floor_b="250" exposure="1000" fog_r="120" fog_g="110" fog_b="100" fog_density="-1000"/>
  </o>`),
};
// the floor right at the box's foot, and the open floor away from it
const MEASURE = `(() => { refreshCamera(); renderViewport();
  const src = document.querySelector('canvas'), W = 640, H = 360, c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(src, 0, 0, W, H);
  const d = g.getImageData(0, 0, W, H).data, o = [0, 0, 0], out = {};
  for (const [n, p] of [['foot', [0, 0.01, -1.42]], ['open', [2.4, 0.01, -1.42]]]) {
    if (!project(p[0], p[1], p[2], o)) { out[n] = null; continue; }
    const cx = o[0] / canvas.width * W, cy = o[1] / canvas.height * H, r = 2; let s = 0, k = 0;
    for (let y = Math.round(cy - r); y <= cy + r; y++) for (let x = Math.round(cx - r); x <= cx + r; x++) {
      const i = (y * W + x) * 4; s += 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2]; k++; }
    out[n] = +(s / k).toFixed(1);
  }
  out.ao = BlissLighting.stats.ao; out.prepass = BlissLighting.stats.prepass;
  return out; })`;

async function run(browser, name) {
  const proj = cloneProject('candlelit', 'ssao_' + name);
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'ao.bscene'), SCENES[name]);
    fs.writeFileSync(path.join(proj.dir, 'assets', 'aobox.bmesh'), box());
    fs.writeFileSync(path.join(proj.dir, 'assets', 'ao_grey.bmat'), JSON.stringify({ bmat: 1, base_color: [0.6, 0.6, 0.6], roughness: 1 }) + '\n');
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['ao.bscene']; pj.default_scene = 'ao.bscene'; pj.lighting_model = 'advanced';
    pj.lighting = Object.assign({}, pj.lighting, { ao_strength: 1, ao_radius: 0.5 });
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) throw new Error('publish ' + pub.status());
    const g = await ctx.newPage();
    const errors = [];
    g.on('pageerror', e => errors.push(e.message));
    g.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push(m.text().slice(0, 200)); });
    await g.goto(BASE + '/game.html?gfxbench=0&nolock=1');
    await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 &&
      typeof GL !== 'undefined' && (GL.backend === 'webgpu' || GL.backend === 'webgl2'), null, { timeout: 60000, polling: 100 });
    if (await g.evaluate(() => GL.backend) !== 'webgpu') return { skip: true };
    await g.waitForFunction(() => BlissLighting.ready && meshIds.aobox !== undefined, null, { timeout: 30000 });
    await g.evaluate(() => { window.__gpuErr = []; BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      Module._bliss_set_camera_clip(0.05, 100); Module._bliss_camera_look_at(0, 0.3, -1.6, Math.PI, 0.55, 4); });
    await g.waitForTimeout(500);
    const at = async ssao => {
      await g.evaluate(v => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['ssao', v]), ssao);
      await g.waitForTimeout(700);
      const m = await g.evaluate(src => new Promise(r => requestAnimationFrame(() => r((new Function('return ' + src))()()))), MEASURE);
      m.aoTex = await g.evaluate(() => BlissLighting.probeAO());
      return m;
    };
    const on = await at(1), off = await at(0);
    // the prepass on its own: the project's key, the occlusion still off
    const setPre = v => g.evaluate(v => { const L = Object.assign({}, projectCfg('lighting') || {}, { depth_prepass: v });
      (window.BLISS_PROJECT && window.BLISS_PROJECT.lighting ? window.BLISS_PROJECT : INDEX).lighting = L; gfxApply(); }, v);
    await setPre(true);
    const pre = await at(0);
    await setPre(false);
    const none = await at(0);
    if (process.argv.includes('--shot')) { await at(1); await g.screenshot({ path: path.join(__dirname, '..', 'build', 'e2e-img', `ssao_${name}.png`) }); }
    const gpuErr = await g.evaluate(() => window.__gpuErr);
    await ctx.close();
    return { on, off, pre, none, errors: errors.concat(gpuErr) };
  } finally { proj.cleanup(); }
}

(async () => {
  sweepScratch();
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'),
    args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
  try {
    const R = {};
    for (const n of Object.keys(SCENES)) { R[n] = await run(browser, n); console.log(`[ssao] ${n}: ${JSON.stringify(R[n])}`);
      if (R[n].skip) { console.log('[ssao] no WebGPU here; SKIP'); process.exit(0); } }
    const a = R.ambient;
    // 1
    if (!(a.on.ao === true && a.off.ao === false)) bad(`the occlusion did not switch: on ${a.on.ao}, off ${a.off.ao}`);
    if (!(a.on.foot < a.on.open * 0.85 && Math.abs(a.off.foot - a.off.open) <= Math.max(6, 0.08 * a.off.open)))
      bad(`ambient only: at the box's foot ${a.on.foot} vs open ${a.on.open} with it on, ${a.off.foot} vs ${a.off.open} off`);
    else ok(`ambient only: the floor at the box's foot ${a.on.foot} against the open floor ${a.on.open} with the occlusion on; ${a.off.foot} / ${a.off.open} with it off`);
    // 2
    const l = R.lamp;
    if (!(Math.abs(l.on.foot - l.off.foot) <= 3 && Math.abs(l.on.open - l.off.open) <= 3)) bad(`a lamp only: ${JSON.stringify(l.on)} on, ${JSON.stringify(l.off)} off`);
    else ok(`a lamp only: the occlusion changes nothing (foot ${l.on.foot} / ${l.off.foot}, open ${l.on.open} / ${l.off.open})`);
    // 3
    const f = R.floor;
    if (!(f.on.foot > 10 && Math.abs(f.on.foot - f.off.foot) <= 3 && Math.abs(f.on.open - f.off.open) <= 3)) bad(`the room's floor only: ${JSON.stringify(f.on)} on, ${JSON.stringify(f.off)} off`);
    else ok(`the room's floor alone is never occluded (foot ${f.on.foot} / ${f.off.foot})`);
    // 4
    const pa = [a, l].every(r => r.pre.prepass === true && r.none.prepass === false && r.pre.ao === false &&
      Math.abs(r.pre.foot - r.none.foot) <= 2 && Math.abs(r.pre.open - r.none.open) <= 2);
    if (!pa) bad(`the prepass alone: ${JSON.stringify({ ambient: [a.pre, a.none], lamp: [l.pre, l.none] })}`);
    else ok(`the depth prepass alone draws the same picture (foot ${a.pre.foot} / ${a.none.foot}, lamp-lit ${l.pre.foot} / ${l.none.foot}) and says it ran`);
    // 5
    const errs = [].concat(a.errors, l.errors, f.errors);
    if (errs.length) bad('errors: ' + errs.slice(0, 3).join(' | ')); else ok('no WebGPU validation error, no page error');
  } catch (e) { bad(e.stack || String(e)); }
  finally { await browser.close(); }
  console.log(failures ? `e2e_ssao: ${failures} FAILED` : 'e2e_ssao: all passed');
  process.exit(failures ? 1 : 0);
})();
