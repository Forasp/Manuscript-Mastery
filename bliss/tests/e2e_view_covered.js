#!/usr/bin/env node
// THE WORLD COVERED BY A FULL-SCREEN UI (world_view_covered; docs/lighting.md > Texture streaming), on the published
// player page in Edge. The test says it for the game, in each frame, as a game's frame hook does.
//   1. covered: the page gives the GPU no more frames, ticks run on, and the UI is still drawn;
//   2. a texture that arrives meanwhile goes to the GPU;
//   3. the first frame it is no longer said, the world is drawn again, and looks as it did;
//   4. no page error, on WebGPU and on WebGL2.
//   BLISS_PORT=8312 node tests/e2e_view_covered.js [--shots dir]
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const SHOTS = (i => i >= 0 ? process.argv[i + 1] : null)(process.argv.indexOf('--shots'));
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

// a card 2 wide, 2 high, facing +Z
function cardMesh() {
  const v = [-1, -1, 0, 0, 0, 1, 0, 1, 1, -1, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 0, -1, 1, 0, 0, 0, 1, 0, 0], idx = [0, 1, 2, 0, 2, 3];
  const buf = Buffer.alloc(20 + v.length * 4 + idx.length * 2);
  buf.write('BMSH', 0, 'latin1'); buf.writeUInt32LE(1, 4); buf.writeUInt32LE(4, 8); buf.writeUInt32LE(6, 12); buf.writeUInt32LE(0, 16);
  v.forEach((f, i) => buf.writeFloatLE(f, 20 + i * 4));
  idx.forEach((n, i) => buf.writeUInt16LE(n, 20 + v.length * 4 + i * 2));
  return buf;
}
const card = (n, z) => `  <o name="${n}" pos="0 0 ${z * 1000}" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="${n}" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="${n}_mat" cast_shadows="0" variant="0"/>
  </o>`;
const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Covered" speed_milli="1000">
${card('vfront', 0)}
${card('vback', 40)}
  <o name="UI" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="Canvas" ref_w="960000" ref_h="540000" scale_mode="0"/>
    <c n="RectTransform" visible="1000" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="1000" anchor_max_y="1000" offset_l="0" offset_t="0" offset_r="0" offset_b="0" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>
    <o name="Cover" pos="0 0 0" rot="0 0 0 1000" scale="1000">
      <c n="RectTransform" visible="0" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="1000" anchor_max_y="1000" offset_l="0" offset_t="0" offset_r="0" offset_b="0" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>
      <c n="UiImage" bg_r="0" bg_g="1000" bg_b="0" bg_a="1000" border_w="0" radius="0"/>
    </o>
  </o>
</scene>
`;

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'covered');
  let browser;
  const done = async code => { proj.cleanup(); if (browser) await browser.close().catch(() => {}); process.exit(code); };
  try {
    const A = path.join(proj.dir, 'assets');
    const png = fs.readdirSync(A).find(f => /\.png$/.test(f));
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'covered.bscene'), SCENE);
    for (const n of ['vfront', 'vback']) {
      fs.writeFileSync(path.join(A, n + '.bmesh'), cardMesh());
      fs.copyFileSync(path.join(A, png), path.join(A, n + '_base.png'));
      fs.writeFileSync(path.join(A, n + '_mat.bmat'), JSON.stringify({ bmat: 1, base_color: [1, 1, 1], roughness: 1, emissive: [0.4, 0.4, 0.4], base_map: n + '_base.png' }) + '\n');
    }
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['covered.bscene']; pj.default_scene = 'covered.bscene'; pj.lighting_model = 'advanced';
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    browser = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
    const ctx = await browser.newContext({ viewport: { width: 960, height: 540 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }

    for (const query of ['', '&gpu=webgl2']) {
      const g = await ctx.newPage(), errors = [];
      g.on('pageerror', e => errors.push(e.message));
      let held = [];                                                    // the back card's map, held until let go
      await g.route(u => u.pathname.endsWith('/vback_base.png'), r => { if (held) held.push(r); else r.continue(); });
      await g.goto(BASE + '/game.html?gfxbench=0&nolock=1' + query);
      await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 &&
        typeof GL !== 'undefined' && (GL.backend === 'webgpu' || GL.backend === 'webgl2'), null, { timeout: 60000, polling: 100 });
      const gpu = await g.evaluate(() => GL.backend);
      if (!query && gpu !== 'webgpu') { console.log('[covered] no WebGPU here; that half SKIPPED'); await g.close(); continue; }
      const on = gpu === 'webgpu' ? 'WebGPU' : 'WebGL2';
      if (gpu === 'webgpu') await g.waitForFunction(() => BlissLighting.ready && BlissWebGPU.materialBaseIn('vfront_mat'), null, { timeout: 30000 });
      else await g.waitForFunction(() => meshIds.vfront !== undefined, null, { timeout: 30000 });
      // every frame: its 3D draws (drawCalls: 0 when nothing was drawn), the tick, whether it was covered
      await g.evaluate(() => {
        Module._bliss_set_camera_clip(0.05, 200); Module._bliss_camera_look_at(0, 0, 0, Math.PI, 0, 6);
        window.COVER = false; window.FRAMES = [];
        const f = Module._bliss_frame, r = renderViewport;
        Module._bliss_frame = dt => { f(dt); if (window.COVER) Module._bliss_view_cover(); };
        renderViewport = () => { drawCalls = -1; r(); window.FRAMES.push({ draws: drawCalls, covered: Module._bliss_view_covered(), tick: Module._bliss_current_tick() }); };
        window.ui = on => { for (let i = 0; i < Module._bliss_ui_count(); i++) { const e = Module._bliss_ui_at(i); if (UTF8ToString(Module._bliss_object_name(e)) === 'Cover') Module._bliss_ui_set(e, 0, on); } };
      });
      const shot = async name => { const b = await g.screenshot(); if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); fs.writeFileSync(path.join(SHOTS, `covered-${gpu}-${name}.png`), b); } return b.toString('base64'); };
      // how much of the middle of the picture is the cover's green, and the mean difference of two pictures
      const px = (a, b) => g.evaluate(async ([a, b]) => {
        const get = async s => { const m = await createImageBitmap(await (await fetch('data:image/png;base64,' + s)).blob());
          const c = document.createElement('canvas'); c.width = m.width; c.height = m.height; const x = c.getContext('2d'); x.drawImage(m, 0, 0); return x.getImageData(0, 0, m.width, m.height).data; };
        const A = await get(a), B = await get(b); let green = 0, diff = 0, n = 0;
        for (let o = 0; o < A.length; o += 4) { n++; if (A[o] < 20 && A[o + 1] > 235 && A[o + 2] < 20) green++; diff += Math.abs(A[o] - B[o]) + Math.abs(A[o + 1] - B[o + 1]) + Math.abs(A[o + 2] - B[o + 2]); }
        return { green: green / n, diff: diff / n / 3 };
      }, [a, b]);
      await g.waitForTimeout(1500);                                     // the exposure settled
      const before = await shot('before');
      // 1
      await g.evaluate(() => { window.COVER = true; window.ui(1); });
      await g.waitForTimeout(200);
      await g.evaluate(() => { window.FRAMES = []; });
      await g.waitForTimeout(800);
      const F = await g.evaluate(() => window.FRAMES);
      const under = await px(await shot('covered'), before);
      if (F.length > 5 && F.every(f => f.covered && f.draws === 0)) ok(`${on}: covered, ${F.length} frames and none drew the world`); else bad(`${on}: covered, draws ${JSON.stringify(F.slice(0, 5))}`);
      if (F.length && F[F.length - 1].tick > F[0].tick) ok(`${on}: ticks run on under it`); else bad(`${on}: no tick ran under it`);
      if (under.green > 0.999) ok(`${on}: the UI is drawn`); else bad(`${on}: the cover shows on ${under.green} of the picture`);
      // 2
      if (gpu === 'webgpu') {
        const early = await g.evaluate(() => BlissWebGPU.materialBaseIn('vback_mat'));
        const n = held.length, rs = held; held = null; for (const r of rs) r.continue().catch(() => {});
        const landed = await g.waitForFunction(() => BlissWebGPU.materialBaseIn('vback_mat'), null, { timeout: 15000 }).then(() => true, () => false);
        const still = await g.evaluate(() => window.FRAMES.every(f => f.draws === 0));
        if (!early && n && landed && still) ok(`${on}: a texture that arrived meanwhile is on the GPU`); else bad(`${on}: the texture: in before ${early}, held ${n}, landed ${landed}, undrawn ${still}`);
      }
      // 3
      await g.evaluate(() => { window.FRAMES = []; window.COVER = false; window.ui(0); });
      await g.waitForTimeout(1500);
      const G = await g.evaluate(() => window.FRAMES);
      const first = G.findIndex(f => !f.covered);
      if (first >= 0 && G.slice(first).every(f => f.draws > 0)) ok(`${on}: the first frame after it draws the world (${G[first].draws} draws)`); else bad(`${on}: after it, ${JSON.stringify(G.slice(0, 6))}`);
      const after = await px(await shot('after'), before);
      if (after.diff < 1.5 && after.green < 0.01) ok(`${on}: the world looks as it did (mean difference ${after.diff.toFixed(2)} of 255)`); else bad(`${on}: the world after it: ${JSON.stringify(after)}`);
      // 4
      if (errors.length) bad(`${on}: page errors: ` + errors.slice(0, 3).join(' | ')); else ok(`${on}: no page error`);
      await g.close();
    }
  } catch (e) { bad('exception: ' + e.stack); }
  console.log(failures ? `e2e_view_covered: ${failures} FAILED` : 'e2e_view_covered: all passed');
  return done(failures ? 1 : 0);
})();
