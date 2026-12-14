// E2E (mm/integration): THE ADVANCED LIGHTING MODEL IN A JOINED PEER.
//
// mm/mp-latejoin hands a late joiner the host's world in a join package; mm/lighting-advanced
// draws lights, shadows and materials from that world on each client. Nobody could write this
// alone: a joiner's world is not one its own page loaded, so everything the advanced model
// needs must arrive another way — the model and the light settings from the published index
// (presentation, per client), the PointLights and MeshRenderer materials from the package
// (scene state), the .bmat files and their maps from the server.
//
//   1. the candlelit fixture project (advanced, 12 materials) is published; a player page
//      HOSTS it (game.html?host=), a second DROPS IN (game.html?join=);
//   2. the joiner draws with the advanced model on WebGPU, has the materials (a 4-layer
//      cover array included) and runs the same sim (tick hashes equal);
//   3. both cameras put at one pose, the joiner's light list is the host's light for light
//      (kind, position, range, colour, entity), its shadow passes the same, and its frame is
//      not blank.
// THE SHADOW BUDGET IS EACH PLAYER'S OWN (docs/lighting.md ▸ Graphics quality): since mm/graphics-quality it
// comes from the machine's graphics preset (the auto-detect and first-run benchmark pick one per device), not
// from the host, and is never sim state. Two pages may pick different presets (this suite once saw "host 4,
// joiner 8": Medium against High), so both peers are pinned to one preset before their lights are compared,
// and a joiner switched to Low (no cube shadows) is checked to draw with its own budget while the tick hashes
// stay equal.
// Under Edge the page is WebGPU; on a WebGL2-only browser the advanced model falls back to
// simple by rule, and the suite says SKIP for the GPU-only checks. Waits on conditions only.
'use strict';
const { chromium } = require('playwright');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

(async () => {
  const W = { timeout: 40000 };
  const browsers = [];
  const errors = [];
  let cleanup = () => {};
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const room = 'dl' + Math.floor(Math.random() * 1e8);

  const proj = cloneProject('candlelit', 'dlight');
  cleanup = proj.cleanup;
  const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
  browsers.push(admin);
  const api = (await admin.newContext()).request;
  await login(api);
  const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
  if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
  const idx = await (await api.get(BASE + '/published/index.json')).json().catch(() => ({}));
  if (idx.lighting_model !== 'advanced' || !Array.isArray(idx.materials) || idx.materials.length < 4)
    fail('published index: ' + JSON.stringify({ m: idx.lighting_model, mats: idx.materials }));
  ok(`published ${proj.name}: lighting_model advanced, ${idx.materials.length} materials`);

  async function page(tag, query) {
    const b = await chromium.launch({ executablePath: require('./chromium_path.js'),
                                      args: ['--allow-insecure-localhost'] });
    browsers.push(b);
    const p = await (await b.newContext({ viewport: { width: 900, height: 560 } })).newPage();
    p.tag = tag;
    p.on('pageerror', e => errors.push(tag + ': ' + e.message));
    // no first-run benchmark (both peers are pinned to one preset below); never a real pointer lock
    await p.goto(`${BASE}/game.html?${query}&gfxbench=0&nolock=1`);
    return p;
  }
  async function waitFor(p, fn, arg, what) {
    try { await p.waitForFunction(fn, arg, W); }
    catch (e) {
      const info = await p.evaluate(() => window.netInfo && netInfo()).catch(() => '(page gone)');
      fail(`${p.tag}: ${what} — ${e.message.split(/\r?\n/)[0]} — ${JSON.stringify(info)}`);
    }
  }
  const tickOf = p => p.evaluate(() => Module._bliss_current_tick());
  const frames = (p, n) => p.evaluate(n => new Promise(r => { let k = 0; const f = () => (++k >= n ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }), n);

  // ---- 1. host, then a joiner ----
  const H = await page('host', 'host=' + room);
  await waitFor(H, () => window.netInfo && netInfo().role === 'host' && Module._bliss_current_tick() > 20, null, 'boot and host');
  ok(`game.html?host=${room}: the candlelit room hosted at tick ${await tickOf(H)}`);
  const t0 = await tickOf(H);
  await waitFor(H, t => Module._bliss_current_tick() > t + 10, t0, 'keep playing');
  const J = await page('joiner', 'join=' + room);
  await waitFor(J, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in');
  const slot = await J.evaluate(() => netInfo().slot);
  if (await J.evaluate(() => Module._bliss_net_foreign_world()) !== 1) fail("the joiner's world is not the host's");
  ok(`game.html?join=${room}: dropped in as slot ${slot}; its world came from the host's package`);

  // ---- 2. the joiner draws advanced, with the materials, on the same sim ----
  // the graphics settings are each machine's own: pin both peers to High (8 shadowed lights) and let it apply
  const pin = (p, preset) => p.evaluate(pr => { Module._bliss_graphics_preset(pr); gfxApply(); }, preset);
  const model = p => p.evaluate(() => ({ engine: Module._bliss_lighting_model(), js: BlissLighting.model,
                                         backend: GL.backend, budget: Module._bliss_shadow_budget(),
                                         preset: blissGraphics.get().preset, lights: blissGraphics.get().shadow_lights }));
  const before = [await model(H), await model(J)];
  for (const p of [H, J]) await pin(p, 2);
  await frames(H, 3); await frames(J, 3);
  const MH = await model(H), MJ = await model(J);
  if (MJ.engine !== 1 || MJ.js !== 'advanced') fail('the joiner is not on the advanced model: ' + JSON.stringify(MJ));
  if (!(MH.preset === 2 && MJ.preset === 2 && MJ.budget === MH.budget && MJ.budget === MJ.lights))
    fail(`shadow budget at one preset: host ${JSON.stringify(MH)}, joiner ${JSON.stringify(MJ)}`);
  ok(`joiner: lighting model advanced (engine and renderer); both at High, shadow budget ${MJ.budget} on each ` +
     `(as booted: host ${before[0].budget} at preset ${before[0].preset}, joiner ${before[1].budget} at ${before[1].preset}, each its own)`);
  // the budget is the joiner's own setting, not the host's, and not sim state
  {
    await pin(J, 0); await frames(J, 3);
    const low = await model(J), host = await model(H);
    if (!(low.preset === 0 && low.budget === low.lights && host.budget === MH.budget))
      fail(`a joiner at Low: joiner ${JSON.stringify(low)}, host ${JSON.stringify(host)}`);
    const at = Math.max(await tickOf(H), await tickOf(J)) + 8;
    for (const p of [H, J]) await waitFor(p, t => Module._bliss_current_tick() >= t, at, 'reach ' + at);
    const hh = await Promise.all([H, J].map(p => p.evaluate(t => Module._bliss_tick_hash_hi(t) + ':' + Module._bliss_tick_hash_lo(t), at)));
    if (hh[0] === '0:0' || hh[0] !== hh[1]) fail(`at different presets, tick ${at}: host ${hh[0]} joiner ${hh[1]}`);
    ok(`a joiner switched to Low draws with its own budget (${low.budget}) while the host keeps ${host.budget}; tick ${at} hashes equal`);
    await pin(J, 2); await frames(J, 3);
  }
  const gpu = MJ.backend === 'webgpu';
  if (gpu) {
    await waitFor(J, () => { const m = BlissWebGPU.material('covers'); return m && m.baseLayers === 4; }, null, 'the covers texture array');
    await waitFor(J, () => BlissWebGPU.lastModel === 'advanced', null, 'an advanced frame');
    ok('joiner: the covers material arrived as a 4-layer array; frames are drawn by the advanced model');
  } else ok('SKIP gpu: ' + MJ.backend + ' draws the simple model by rule');

  const top = Math.max(await tickOf(H), await tickOf(J)) + 12;
  for (const p of [H, J]) await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach ' + top);
  const span = []; for (let t = top - 10; t <= top; t++) span.push(t);
  const rows = await Promise.all([H, J].map(p => p.evaluate(ts => ts.map(t => Module._bliss_tick_hash_hi(t) + ':' + Module._bliss_tick_hash_lo(t)), span)));
  for (let i = 0; i < span.length; i++)
    if (rows[0][i] === '0:0' || rows[0][i] !== rows[1][i]) fail(`tick ${span[i]}: host ${rows[0][i]} joiner ${rows[1][i]}`);
  ok(`host and joiner hash-identical over ticks ${span[0]}..${top}`);

  // ---- 3. one camera pose: the same lights, the same passes, a real frame ----
  const POSE = [0, 1.2, 0, 0.5, 0.25, 12];
  const lightsOf = p => p.evaluate(pose => {
    Module._bliss_camera_look_at(...pose);
    const ptr = Module._bliss_render_lights(performance.now()) >> 2, n = Module._bliss_render_light_count();
    const st = Module._bliss_render_light_stride(), F = Module.HEAPF32;
    const out = [];
    for (let i = 0; i < n; i++) {
      const o = ptr + i * st, r = k => Math.round(F[o + k] * 1000);
      out.push([r(0), r(1), r(2), r(3), r(4), r(5), r(6), r(7), F[o + 15]].join(','));
    }
    Module._bliss_render_lights_invalidate();
    return out.sort();
  }, POSE);
  for (const p of [H, J]) { await p.evaluate(pose => Module._bliss_camera_look_at(...pose), POSE); await frames(p, 20); }
  const LH = await lightsOf(H), LJ = await lightsOf(J);
  if (LH.length < 3) fail(`the host lists only ${LH.length} lights from the reading-room pose`);
  if (LH.join('|') !== LJ.join('|')) fail(`light lists differ:\n host   ${LH.join(' | ')}\n joiner ${LJ.join(' | ')}`);
  ok(`the joiner's light list is the host's: ${LJ.length} lights (kind, position, range, colour, entity) equal`);
  if (gpu) {
    for (const p of [H, J]) { await p.evaluate(pose => Module._bliss_camera_look_at(...pose), POSE); await frames(p, 10); }
    const st = await Promise.all([H, J].map(p => p.evaluate(() => ({ last: BlissWebGPU.lastModel, sun: BlissLighting.stats.sunPasses,
                                                                     cubes: BlissLighting.stats.cubes, lights: BlissLighting.stats.lights }))));
    if (st[1].last !== 'advanced' || st[1].sun !== st[0].sun || st[1].cubes !== st[0].cubes || st[1].lights !== st[0].lights)
      fail('renderer passes differ: ' + JSON.stringify(st));
    ok(`renderer: joiner ${st[1].sun} cascades, ${st[1].cubes} cube shadows, ${st[1].lights} clustered lights — as the host`);
    const shot = await J.locator('canvas').first().screenshot({ path: shotPath('dropin-lighting-joiner.png') });
    if (shot.length < 8000) fail(`the joiner's frame is ${shot.length} bytes: blank`);
    await H.locator('canvas').first().screenshot({ path: shotPath('dropin-lighting-host.png') });
    ok(`joiner frame captured (${shot.length} bytes; build/e2e-img/dropin-lighting-*.png)`);
  }

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E drop-in x advanced lighting: ALL PASS');
  for (const b of browsers) await b.close().catch(() => {});
  cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
