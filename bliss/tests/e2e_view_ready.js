#!/usr/bin/env node
// IS THE VIEW IN? (2026-12-15, docs/lighting.md > Texture streaming: world_view_ready), on the published player page in
// Edge. The page's half: what counts as missing. (The engine's half, when an answer is void: bliss_smoke --view-ready.)
// Two cards, one before the camera and one behind it, each with a mesh and a material of its own; the test holds files back.
//   1. the front card's base map held: not ready, and the page says which; it lands: ready, though the BACK card's map
//      is still held (nothing the camera does not see is waited for);
//   2. the camera turned to the back card: not ready again, until its map lands;
//   3. the front card's mesh not here: not ready; it lands: ready;
//   4. a mesh that failed (404) is not waited for; nor is a base map that failed;
//   5. the scene loaded again with the sim held: a room that will sleep is drawn until the first tick, and a mesh in it that
//      nobody asks for is not waited for (the game's title held on one for good);
//   6. nobody asks: the page judges nothing;
//   7. no page error; on WebGL2 the answer is always yes;
//   8. ARE THE REGIONS IN? (world_regions_ready), asked beside it: no while the BACK card's map is held, though the view is in, with its
//      counts; yes once it lands; the far room, which sleeps, is never counted; judged only while asked.
//   BLISS_PORT=8312 node tests/e2e_view_ready.js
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
<scene format="3" name="View Probe" speed_milli="1000">
${card('vfront', 0)}
${card('vback', 40)}
  <o name="Far Room" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="Region" control="2000" center_x="0" center_y="0" center_z="80000" half_x="5000" half_y="5000" half_z="5000"/>
  ${card('vfar', 80)}
  </o>
</scene>
`;

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'viewready');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    const A = path.join(proj.dir, 'assets');
    const png = fs.readdirSync(A).find(f => /\.png$/.test(f));
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'view.bscene'), SCENE);
    for (const n of ['vfront', 'vback', 'vfar']) {
      fs.writeFileSync(path.join(A, n + '.bmesh'), cardMesh());
      fs.copyFileSync(path.join(A, png), path.join(A, n + '_base.png'));
      fs.writeFileSync(path.join(A, n + '_mat.bmat'), JSON.stringify({ bmat: 1, base_color: [1, 1, 1], roughness: 1, base_map: n + '_base.png' }) + '\n');
    }
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['view.bscene']; pj.default_scene = 'view.bscene'; pj.lighting_model = 'advanced';
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    const browser = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
    browsers.push(browser);
    const ctx = await browser.newContext({ viewport: { width: 960, height: 540 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }

    const booted = async (page, query) => {
      await page.goto(BASE + '/game.html?gfxbench=0&nolock=1' + (query || ''));
      await page.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2 &&
        typeof GL !== 'undefined' && (GL.backend === 'webgpu' || GL.backend === 'webgl2'), null, { timeout: 60000, polling: 100 });
    };
    const g = await ctx.newPage();
    const errors = [];
    g.on('pageerror', e => errors.push(e.message));
    // HELD FILES: a name -> how its request ends once let go ('go' or 404)
    const held = new Map([['vfront_base.png', []], ['vback_base.png', []]]);
    await g.route(u => [...held.keys()].some(n => u.pathname.endsWith('/' + n)), r => {
      const n = new URL(r.request().url()).pathname.split('/').pop();
      const q = held.get(n); if (q === 'gone') return r.fulfill({ status: 404, body: '' });
      if (!q) return r.continue();
      q.push(r);
    });
    const letGo = n => { const q = held.get(n); held.delete(n); for (const r of q) r.continue().catch(() => {}); };
    await booted(g);
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[view] no WebGPU here; SKIP'); return done(0); }
    await g.waitForFunction(() => BlissLighting.ready && meshIds.vfront !== undefined && meshIds.vback !== undefined, null, { timeout: 30000 });
    const look = yaw => g.evaluate(y => { Module._bliss_set_camera_clip(0.05, 200); Module._bliss_camera_look_at(0, 0, y ? 40 : 0, y ? 0 : Math.PI, 0, 6); }, yaw);
    // the game's asking: once a frame
    await g.evaluate(() => { window.__ask = true; window.__ready = []; const f = () => { if (window.__ask) { window.__ready.push(Module._bliss_view_ready()); window.__regions = Module._bliss_regions_ready(); } requestAnimationFrame(f); }; f(); });
    // the answer, once the page has had time to change its mind
    const settled = async ms => { await g.waitForTimeout(ms || 700);
      return g.evaluate(() => ({ ready: window.__ready.slice(-10).every(Boolean), any: window.__ready.slice(-10).some(Boolean), why: BLISS_VIEW.why })); };
    const becomes = async what => { try { await g.waitForFunction(() => window.__ready[window.__ready.length - 1] === 1, null, { timeout: 15000 }); return true; }
      catch { bad(what + ': never ready; still missing ' + await g.evaluate(() => BLISS_VIEW.why)); return false; } };
    const notYet = async (what, why) => { const s = await settled();
      if (s.any || s.why !== why) bad(`${what}: ${JSON.stringify(s)}, want not ready, missing "${why}"`); else ok(`${what}: not ready, missing ${s.why}`); };

    // 1
    await look(0);
    await notYet("the front card's map held", 'material vfront_mat');
    letGo('vfront_base.png');
    if (await becomes('the front map landed')) {
      const s = await settled();
      const back = await g.evaluate(() => !!BlissWebGPU.material('vback_mat').tex.base);
      if (!s.ready || back) bad(`the front map landed: ${JSON.stringify(s)}, the back one ${back ? 'in too (the test held nothing)' : 'held'}`);
      else ok('it landed: ready, with the map behind the camera still held');
      // 8
      const r = await g.evaluate(() => ({ room: window.__regions, why: BLISS_REGIONS.why, done: BLISS_REGIONS.done, total: BLISS_REGIONS.total }));
      if (r.room || r.why !== 'material vback_mat' || r.done !== 3 || r.total !== 4) bad('the room with the back map held: ' + JSON.stringify(r) + ', want not ready, 3 of 4, missing vback_mat');
      else ok('...and the room is not in: 3 of 4, missing ' + r.why);
    }
    // 2
    await g.evaluate(() => { window.__ready = []; });
    await look(1);
    await notYet('turned to the back card', 'material vback_mat');
    letGo('vback_base.png');
    if (await becomes('the back map landed')) ok('it landed: ready');
    await settled();
    { const r = await g.evaluate(() => ({ room: window.__regions, why: BLISS_REGIONS.why, done: BLISS_REGIONS.done, total: BLISS_REGIONS.total }));
      if (!r.room || r.done !== 4 || r.total !== 4) bad('the room with both maps in: ' + JSON.stringify(r) + ', want ready, 4 of 4'); else ok('...and the room is in: 4 of 4, the sleeping one not counted'); }
    // 3: the mesh taken away, and asked for again by the stream
    await look(0);
    await becomes('back at the front card');
    held.set('vfront.bmesh', []);
    const drop = n => g.evaluate(n => { delete meshIds[n]; STREAM.state.delete('1:' + n); tableMeshCache = {}; window.__ready = []; }, n);
    await drop('vfront');
    await notYet("the front card's mesh not here", 'mesh vfront');
    letGo('vfront.bmesh');
    if (await becomes('the mesh landed')) ok('it landed: ready');
    // 4
    held.set('vfront.bmesh', 'gone');
    await drop('vfront');
    if (await becomes('a mesh that failed')) ok('a mesh that failed (404) is not waited for');
    held.set('vback_base.png', 'gone');
    await g.evaluate(() => { BlissWebGPU.setMaterial('vback_mat', BlissWebGPU.material('vback_mat').def, { base: Promise.resolve(null) }); });
    await look(1);
    await g.evaluate(() => { window.__ready = []; });
    if (await becomes('a base map that failed')) ok('a base map that failed is not waited for');
    // 5
    await g.evaluate(async () => { Module._bliss_set_sim_paused(1); await sceneRequestApply([{ op: 0, name: 'view' }]); window.__ready = []; });
    await look(0);
    if (await becomes('a sleeping room drawn')) {
      const u = await g.evaluate(() => ({ unasked: BLISS_VIEW.unasked, state: STREAM.state.has('1:vfar') }));
      if (u.unasked !== 'vfar' || u.state) bad('a sleeping room drawn: the test did not draw a mesh nobody asked for: ' + JSON.stringify(u));
      else ok('a mesh drawn in a room that will sleep, asked for by nobody, is not waited for');
    }
    await g.evaluate(() => Module._bliss_set_sim_paused(0));
    // 6
    await g.evaluate(() => { window.__ask = false; });
    await g.waitForTimeout(500);
    const idle = await g.evaluate(() => new Promise(r => { let n = 0; const was = viewMissing; viewMissing = () => { n++; return was(); };
      setTimeout(() => { viewMissing = was; r(n); }, 500); }));
    const counted = await g.evaluate(() => new Promise(r => { let n = 0; const was = regionsCount; regionsCount = () => { n++; was(); }; setTimeout(() => { regionsCount = was; r(n); }, 500); }));
    if (counted) bad(`nobody asks, and the room was counted ${counted} times`);
    if (idle) bad(`nobody asks, and ${idle} frames were judged`); else ok('nobody asks: no frame is judged');
    // 7
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | ')); else ok('no page error');
    const w = await ctx.newPage();
    await booted(w, '&gpu=webgl2');
    const w2 = await w.evaluate(() => [GL.backend, Module._bliss_view_ready(), Module._bliss_regions_ready()]);
    if (w2[0] !== 'webgl2' || w2[1] !== 1 || w2[2] !== 1) bad('WebGL2: ' + JSON.stringify(w2)); else ok('WebGL2: always yes');
  } catch (e) { bad('exception: ' + e.stack); }
  console.log(failures ? `e2e_view_ready: ${failures} FAILED` : 'e2e_view_ready: all passed');
  done(failures ? 1 : 0);
})();
