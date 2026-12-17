// E2E: THE DAY, PARTICLES AND DECALS (2026-11-25; docs/atmosphere.md).
//
//   1. the window room's Atmosphere drives the scene: at a time and season a game hands over
//      (bliss_atmosphere_set — what world_atmosphere_set is to C++) the keys blend, the window
//      light turns (low from the west at dusk: a beam; steep at noon: none), the shafts rise at
//      dusk and vanish at night, the seasons shift the colour
//   2. the advanced frame draws its particles (three emitters, three rings) and decals (four)
//   3. the beam reads: at dusk the floor under the window is brighter than at noon
//   4. the editor's "Day & Seasons" preset builds an Atmosphere, its window light and its keys,
//      and points the Atmosphere at that light; the inspector's time field scrubs the day
//   5. the SIMPLE model keeps its share: the sky and the sun follow the day; no particles,
//      no decals, no errors
// Needs a GPU for 2 and 3 (WebGPU); without one they SKIP and the rest still runs.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');

sweepScratch();
const scratch = cloneProject('candlelit', 'atmo');
const PROJECT = scratch.name;
process.on('exit', () => scratch.cleanup());

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const near = (a, b, e = 0.02) => Math.abs(a - b) <= e;
const frames = (page, n) => page.evaluate(k => new Promise(r => {
  let i = 0; const f = () => (++i >= k ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }), n);

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'),
    args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 }, deviceScaleFactor: 1 });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text()); });
  await login(ctx.request);
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 30000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await projectOpened(page, 'Reading Room');
  await page.evaluate(() => loadServerScene('window_room.bscene'));
  await projectOpened(page, 'Window Room');
  const gpu = await page.evaluate(() => GL.backend === 'webgpu');
  console.log(`[atmosphere] backend: ${gpu ? 'webgpu' : 'webgl2 — GPU checks SKIP'}`);
  await page.evaluate(() => { Module._bliss_select_clear(); pollSelection(true); Module._bliss_set_authoring(0);
                              Module._bliss_camera_look_at(-1, 1.6, 0, -1.2, 0.18, 7.5); });

  // ---- 1. the keys, at the times a game hands over ----------------------------------
  const at = (h, s) => page.evaluate(([h, s]) => {
    Module._bliss_atmosphere_set(h * 1000, s * 1000);
    Module._bliss_render_instances();
    const E = Module.HEAPF32, ep = Module._bliss_render_env() >> 2;
    const lp = Module._bliss_render_lights(performance.now()) >> 2;
    return { active: E[ep + 20], shafts: E[ep + 19], skyR: E[ep + 13], skyB: E[ep + 15],
             sun: [E[lp + 8], E[lp + 9], E[lp + 10]], strength: E[lp + 19] };
  }, [h, s]);
  const dusk = await at(18, 3.4), noon = await at(12, 0), night = await at(0, 1);
  if (dusk.active !== 1) bad('the Atmosphere is not driving the scene');
  // autumn dusk (1.8) and winter's (borrowed every-season) dusk (1.6), 0.4 of the way to winter
  if (!near(dusk.shafts, 1.8 * 0.6 + 1.6 * 0.4)) bad(`dusk shafts ${dusk.shafts}, want 1.72`); else ok('late-autumn dusk blends autumn and winter keys (shafts 1.72)');
  if (!(dusk.sun[0] > 0.9 && dusk.sun[1] < -0.1)) bad(`dusk light points ${dusk.sun}`); else ok('at dusk the window light comes low from the west (+X, down)');
  if (!(noon.sun[1] < -0.4)) bad(`winter noon light ${noon.sun}`); else ok('at a winter noon it comes steeply');
  if (night.shafts !== 0 || !(night.strength < 0.1)) bad(`night: shafts ${night.shafts}, strength ${night.strength}`); else ok('at night: no shafts, the window nearly dark');
  if (!(noon.skyB > noon.skyR)) bad(`winter noon sky ${noon.skyR}/${noon.skyB}`); else ok('winter noon is the brittle blue-white of its own key');

  // ---- 2 + 3. the frame: particles, decals, the beam ----------------------------------
  if (gpu) {
    await at(18, 3.4); await frames(page, 30);
    const st = await page.evaluate(() => ({ model: BlissWebGPU.lastModel, ...BlissLighting.stats }));
    if (st.model !== 'advanced' || st.particles !== 3 || st.decals !== 4) bad(`frame: ${JSON.stringify(st)}`);
    else ok('the advanced frame carries 3 emitters (3 rings) and 4 decals');
    await page.evaluate(() => { document.body.classList.add('gamemode'); resize(); });
    await frames(page, 30);
    // the floor where the dusk beam lands, at dusk and at noon (same view, same everything else)
    const floorLuma = async (name) => {
      const png = await page.locator('#viewwrap').screenshot({ path: shotPath(name) });
      return page.evaluate(async b64 => {
        const img = new Image(); img.src = 'data:image/png;base64,' + b64; await img.decode();
        const c = document.createElement('canvas'); c.width = img.width; c.height = img.height;
        const g = c.getContext('2d'); g.drawImage(img, 0, 0);
        // a patch low and left of centre: the floor under the window, on the beam's line
        const d = g.getImageData(Math.round(img.width * 0.33), Math.round(img.height * 0.85), 60, 40).data;
        let s = 0; for (let i = 0; i < d.length; i += 4) s += 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2];
        return s / (d.length / 4);
      }, png.toString('base64'));
    };
    const duskL = await floorLuma('atmo-dusk.png');
    await at(12, 0); await frames(page, 30);
    const noonL = await floorLuma('atmo-winter-noon.png');
    if (!(duskL > noonL * 1.3)) bad(`the beam's floor: dusk ${duskL.toFixed(1)} vs noon ${noonL.toFixed(1)}`);
    else ok(`the dusk beam lights the floor under the window (${duskL.toFixed(0)} vs ${noonL.toFixed(0)} at noon)`);
    await page.evaluate(() => { document.body.classList.remove('gamemode'); resize(); });
  } else ok('SKIP gpu: particles, decals and the beam are drawn by the advanced model only');

  // ---- 4. the editor's preset, and scrubbing the day ---------------------------------
  const before = await page.evaluate(() => ({
    atmo: Module._bliss_comp_count(COMPID.Atmosphere[0]), keys: Module._bliss_comp_count(COMPID.AtmosphereKey[0]) }));
  await page.evaluate(() => { Module._bliss_select_clear(); pollSelection(true);
    const a = assetItems.find(x => x.type === 'light' && x.name === 'Day & Seasons'); currentFolder = a.folder; buildAssets(); });
  const presetId = await page.evaluate(() => assetItems.find(x => x.type === 'light' && x.name === 'Day & Seasons').id);
  await page.click(`[data-asset="${presetId}"]`);
  const made = await page.evaluate(() => {
    const A = COMPID.Atmosphere, n = Module._bliss_comp_count(A[0]), e = Module._bliss_comp_instance_entity(A[0], n - 1);
    const sun = Module._bliss_comp_get(A[0], e, A[1].sun);
    return { n, keys: Module._bliss_comp_count(COMPID.AtmosphereKey[0]), e, sunName: sun >= 0 ? names[sun] : null,
             sunParent: sun >= 0 ? parents[sun] : null, children: (childrenOf[e] || []).length };
  });
  if (made.n !== before.atmo + 1 || made.keys !== before.keys + 8 || made.sunName !== 'Window Light' || made.sunParent !== made.e)
    bad(`Day & Seasons preset: ${JSON.stringify(made)}`);
  else ok('"Day & Seasons" made an Atmosphere, its Window Light (which it drives) and 8 keys');
  await page.evaluate(() => doUndo());
  // every effect preset makes its object, with its component
  const fx = await page.evaluate(() => {
    const out = [];
    for (const a of assetItems.filter(x => EFFECT_PRESETS.some(p => p.name === x.name))) {
      const p = EFFECT_PRESETS.find(p => p.name === a.name), T = COMPID[p.comp][0], n = Module._bliss_comp_count(T);
      Module._bliss_select_clear(); pollSelection(true); currentFolder = a.folder; buildAssets();
      document.querySelector(`[data-asset="${a.id}"]`).click();
      out.push([p.name, Module._bliss_comp_count(T) - n]);
      doUndo();
    }
    return { out, want: EFFECT_PRESETS.length };
  });
  if (fx.out.length !== fx.want || fx.out.some(x => x[1] !== 1)) bad('effect presets: ' + JSON.stringify(fx)); else ok(`each of the ${fx.want} effect presets makes its object (${fx.out.map(x => x[0]).join(', ')})`);
  // scrub: the inspector's time field on the room's Atmosphere is the authored value, mirrored to runtime
  const scrub = await page.evaluate(() => {
    const A = COMPID.Atmosphere, e = names.indexOf('Atmosphere');
    editOps('scrub', [{ op: 'component.set', id: e, type: 'Atmosphere', fields: { time: 0, season: 1 } }], 'inspector');
    Module._bliss_frame(16.7);
    const ep = Module._bliss_render_env() >> 2;
    return { shafts: Module.HEAPF32[ep + 19], count: Module._bliss_comp_count(A[0]) };
  });
  if (scrub.shafts !== 0 || scrub.count !== before.atmo) bad(`scrub to midnight: ${JSON.stringify(scrub)}`);
  else ok('Undo removed the preset; scrubbing the authored time to midnight moved the picture (shafts 0)');

  // ---- 5. the simple model keeps its share ------------------------------------------
  await page.evaluate(() => BlissLighting.setModel('simple', Module));
  const simple = await page.evaluate(async () => {
    Module._bliss_atmosphere_set(18000, 3400);
    pollEnvironment();
    await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
    const a = Module._bliss_atmosphere_simple() >> 2, H = Module.HEAPF32;
    return { active: H[a], sky: ENV.sky.map(v => +v.toFixed(3)), want: [H[a + 1], H[a + 2], H[a + 3]].map(v => +v.toFixed(3)),
             dir: ENV.lightDir.map(v => +v.toFixed(2)), last: typeof BlissWebGPU !== 'undefined' ? BlissWebGPU.lastModel : null };
  });
  if (simple.active !== 1 || simple.sky.join() !== simple.want.join() || !(simple.dir[0] < -0.9))
    bad(`simple model's share: ${JSON.stringify(simple)}`);
  else ok('the simple model: the sky and the sun follow the day (dusk light from the west)');
  if (gpu && simple.last !== 'simple') bad('switched to simple, still drawing advanced');
  await page.evaluate(() => { document.body.classList.add('gamemode'); resize(); });
  await frames(page, 10);
  await page.locator('#viewwrap').screenshot({ path: shotPath('atmo-simple-dusk.png') });

  const real = errors.filter(e => !/favicon|DevTools/.test(e));
  if (real.length) bad('page errors:\n    ' + real.slice(0, 8).join('\n    '));
  await browser.close();
  if (failures) { console.error(`e2e_atmosphere: ${failures} failure(s)`); process.exit(1); }
  console.log('e2e_atmosphere: all passed');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
