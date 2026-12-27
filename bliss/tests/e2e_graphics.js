#!/usr/bin/env node
// GRAPHICS QUALITY (2026-11-28, docs/lighting.md ▸ Graphics quality) on the player page, in a real
// browser with real WebGPU.
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_graphics.js
//
// A published probe (a floor, a shadowed lamp, an emitter) in /game.html:
//   1. the first run: the auto-detect picks a preset from the device, the benchmark measures it
//      (and may step down), and both are recorded and saved;
//   2. preset Low: the 3D canvas at half the device's pixels while the overlay stays full; no cube
//      shadows, no shaft steps, simple shading; the 30 fps cap holds (counted drawn frames); the frame cap off draws faster;
//   3. particle density: the emitter spawns about a third as many at 0.3 as at 1.0;
//   4. the lighting model: 0 is the simple model, -1 the project's own (advanced) again;
//   5. dynamic resolution decides on the GPU's own time (pass timestamps) where the device has them: frames
//      made long by the CPU (a busy wait in each frame) leave the scale alone; the GPU over budget
//      (blissGraphics.gpuOverride, a stand-in) walks it down to its floor; quick frames walk it back up.
//      With no timestamps, the long frames alone walk it down (as before 2026-12-02);
//   6. persistence: the player's DISPLAY values (render scale, frame cap) survive a reload with no new
//      detect; THE LIGHTING IS NOT A SETTING (2026-12-02): a lighting key set before the reload is not
//      remembered and nothing of the lighting is stored; the tier the first run chose comes back, applied
//      at boot while the renderer is still compiling, with the cube shadow array sized for its lights (it
//      once kept the boot-time 4: lights past them drew unshadowed);
//   7. a slow machine's first run: CPU-bound frames (a busy wait) keep the detected preset when the GPU
//      is under budget; with the GPU over budget too, the benchmark steps down (with no timestamps, the
//      slow frames alone step it down, as before);
//   8. the GPU in use (2026-12-17): blissGraphics.adapter names it from the WebGL2 renderer string, a laptop's
//      built-in Radeon is told from a discrete card by its model name (the auto-detect's rule, on a list of names),
//      the details report has a Graphics line (the GPU, the tier and why, the benchmark), and ?details=1 shows
//      the report over the running game, Keep playing closing it;
//   9. no WebGPU validation error, no page error.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'];
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Graphics Probe" speed_milli="1000">
  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="120" sky_g="140" sky_b="180" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="420" ambient_g="440" ambient_b="520" ground_r="260" ground_g="230" ground_b="200" ambient="300" fog_r="120" fog_g="110" fog_b="100" fog_density="0" fog_start="0" exposure="1000" shafts="1000"/>
    <c n="Light" on="1000" intensity="1000" col_r="1000" col_g="960" col_b="900" shadows="1000" shadow_distance="30000"/>
  </o>
  <o name="Floor" pos="0 -4000 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="4000" visible="1000" material="" cast_shadows="1000" variant="0"/>
  </o>
  <o name="Lamp" pos="0 2000 0" rot="0 0 0 1000" scale="1000">
    <c n="PointLight" on="1000" intensity="4000" col_r="1000" col_g="850" col_b="620" range="6000" flicker="0" flicker_speed="6000" shadows="1000" bounce="0"/>
  </o>
  <o name="Crate" pos="1000 500 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="500" visible="1000" material="" cast_shadows="1000" variant="0"/>
  </o>
  <o name="Smoke" pos="-1000 500 0" rot="0 0 0 1000" scale="1000">
    <c n="ParticleEmitter" on="1000" rate="200000" lifetime="1000" speed="500" spread="30000" gravity="0" drag="0" turbulence="0" size="60" size_end="40" col_r="900" col_g="900" col_b="900" col_end_r="600" col_end_g="600" col_end_b="600" alpha="1000" alpha_end="0" shape="0" extent="0" blend="0" lit="0" max="1024000" emissive="0"/>
  </o>
</scene>
`;

// in the page: drawn frames and particles spawned over `ms` (renderViewport wrapped once)
const COUNT = `(ms => new Promise(r => {
  if (!window.__gfxWrap) {
    window.__gfxWrap = true; window.__spawn = 0; window.__drawn = 0;
    const rv = renderViewport;
    renderViewport = function () {
      rv(); window.__drawn++;
      const E = Module._bliss_render_emitter_count ? Module._bliss_render_emitter_count() : 0;
      if (E) { const s = Module._bliss_render_emitter_stride(), F = Module.HEAPF32, base = window.__emitPtr;
        if (base) for (let k = 0; k < E; k++) window.__spawn += F[(base >> 2) + k * s + 7]; }
    };
  }
  const s0 = window.__spawn, d0 = window.__drawn, t0 = performance.now();
  setTimeout(() => r({ drawn: window.__drawn - d0, spawn: window.__spawn - s0, ms: performance.now() - t0 }), ms);
}))`;

const count = (pg, ms) => pg.evaluate(([src, ms]) => (new Function('return ' + src))()(ms), [COUNT, ms]);

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'graphics');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'graphics.bscene'), SCENE);
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['graphics.bscene']; pj.default_scene = 'graphics.bscene';
    pj.lighting_model = 'advanced';
    pj.lighting = Object.assign({}, pj.lighting || {}, { shadow_lights: 4, cube_size: 512, cascade_size: 2048 });
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

    const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
    browsers.push(browser);
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }

    const errors = [];
    const open = async () => {
      const g = await ctx.newPage();
      g.on('pageerror', e => errors.push('pageerror: ' + e.message));
      g.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text()); });
      await g.goto(BASE + '/game.html');
      await g.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2
        && typeof GL !== 'undefined' && (GL.backend === 'webgpu' || GL.backend === 'webgl2') && window.blissGraphics,
        null, { timeout: 60000, polling: 100 });
      return g;
    };
    let g = await open();
    if (await g.evaluate(() => GL.backend) !== 'webgpu') { console.log('[graphics] no WebGPU here; SKIP'); return done(0); }
    await g.evaluate(() => {
      window.__gpuErr = [];
      BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      // the emitter records' pointer, as the frame left it (the shell reads it in frameInputs)
      const be = Module._bliss_render_emitters;
      Module._bliss_render_emitters = function (t) { const p = be(t); window.__emitPtr = p; return p; };
      Module._bliss_camera_look_at(0, 0, 0, Math.PI, 0.3, 7);
    });

    // ---- 1. the first run: detect and benchmark ----
    await g.waitForFunction(() => blissGraphics.bench && blissGraphics.bench.to !== undefined, null, { timeout: 30000, polling: 200 })
      .catch(() => {});
    const first = await g.evaluate(() => ({ detect: blissGraphics.detect, bench: blissGraphics.bench, s: blissGraphics.get(),
      detected: Module._bliss_graphics_detected(), saved: JSON.parse(localStorage.getItem(blissGraphics.store) || 'null'),
      adapter: BlissWebGPU.adapterInfo }));
    if (!first.detect || !(first.detect.preset >= 0 && first.detect.preset <= 2)) {
      bad('the auto-detect chose nothing: ' + JSON.stringify(first.detect));
      console.log('  [detect] ' + JSON.stringify(await g.evaluate(() => ({ booted: GFX.booted, version: GFX.version, eng: Module._bliss_graphics_version(),
        saved: localStorage.getItem(blissGraphics.store), url: location.href, inGame, bench: GFX.benchPending }))));
      console.log('  [errors] ' + errors.slice(0, 5).join(' | '));
    }
    else ok(`the auto-detect chose ${['Low', 'Medium', 'High'][first.detect.preset]} (${first.detect.why}; adapter ${first.adapter.vendor || '?'} ${first.adapter.architecture || ''})`);
    if (!first.bench || first.bench.to === undefined || !first.bench.steps.length) bad('the benchmark did not finish: ' + JSON.stringify(first.bench));
    else {
      const b = first.bench;
      if (first.detected !== b.to || first.s.preset !== b.to || !(b.to <= first.detect.preset)) bad('the benchmark result is not what is in force: ' + JSON.stringify({ b, s: first.s, detected: first.detected }));
      else ok(`the benchmark measured ${b.steps.map(x => `${x.preset}: ${x.ms} ms (want ${x.want})`).join(', ')} and kept preset ${b.to}`);
    }
    if (!first.saved || first.saved.v !== 2 || first.saved.tier !== first.s.preset || first.saved.detected !== first.detected) bad('the first run\'s settings were not saved: ' + JSON.stringify(first.saved));
    else ok('the chosen tier and the detect are saved (localStorage, per game), and no lighting key on its own');

    // ---- 2. preset Low: scale, shadows, shafts, the cap ----
    await g.evaluate(() => { Module._bliss_graphics_preset(0); Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['dynamic_res', 0]); });
    await g.waitForTimeout(400);
    const low = await g.evaluate(() => ({ gw: glcanvas.width, gh: glcanvas.height, ow: canvas.width, oh: canvas.height,
      budget: Module._bliss_shadow_budget(), cfg: BlissLighting.config, model: BlissLighting.model, s: blissGraphics.get() }));
    if (low.gw !== 640 || low.gh !== 360 || low.ow !== 1280 || low.oh !== 720)
      bad(`at Low the 3D canvas is ${low.gw}x${low.gh} and the overlay ${low.ow}x${low.oh} — want 640x360 and 1280x720`);
    else ok('at Low the 3D canvas is drawn at half the pixels (640x360) and the overlay stays full (1280x720)');
    if (low.budget !== 0 || low.cfg.cubes !== 0 || low.cfg.shaftSteps !== 0 || low.cfg.cascadeSize !== 512 || low.cfg.shading !== 0 || low.s.shading !== 0 ||
        low.cfg.ssao !== 0 || low.s.ssao !== 0)
      bad('Low\'s lighting: ' + JSON.stringify({ budget: low.budget, cubes: low.cfg.cubes, shafts: low.cfg.shaftSteps, cascade: low.cfg.cascadeSize, shading: [low.cfg.shading, low.s.shading], ssao: [low.cfg.ssao, low.s.ssao] }));
    else ok('at Low: no cube shadows (budget 0), no shaft steps, 512 px cascades, simple shading, no ambient occlusion; still the project\'s advanced model');
    // ambient occlusion: off on Low only (docs/lighting.md ▸ Ambient occlusion)
    const aoAt = await g.evaluate(() => [1, 2, 3].map(p => { Module._bliss_graphics_preset(p); gfxApply(); return [blissGraphics.get().ssao, BlissLighting.config.ssao]; }));
    await g.evaluate(() => { Module._bliss_graphics_preset(0); Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['dynamic_res', 0]); gfxApply(); });
    if (aoAt.some(([s, c]) => s !== 1 || c !== 1)) bad('ambient occlusion at Medium, High, Ultra: ' + JSON.stringify(aoAt));
    else ok('ambient occlusion is on at Medium, High and Ultra');
    const capped = await count(g, 2000);
    const fpsCap = capped.drawn / (capped.ms / 1000);
    if (!(fpsCap > 24 && fpsCap < 34)) bad(`the 30 fps cap drew ${fpsCap.toFixed(1)} frames a second`);
    else ok(`the 30 fps cap holds: ${fpsCap.toFixed(1)} drawn frames a second`);
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['frame_cap', 0]));
    const free = await count(g, 2000);
    const fpsFree = free.drawn / (free.ms / 1000);
    if (!(fpsFree > fpsCap * 1.5)) bad(`with no cap it drew ${fpsFree.toFixed(1)} a second (capped ${fpsCap.toFixed(1)})`);
    else ok(`with the cap off it draws at the display's rate: ${fpsFree.toFixed(1)} a second`);

    // ---- 3. particle density ----
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['particles', 1000]));
    await g.waitForTimeout(300);
    const pFull = await count(g, 2000);
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['particles', 300]));
    await g.waitForTimeout(300);
    const pLow = await count(g, 2000);
    const rFull = pFull.spawn / (pFull.ms / 1000), rLow = pLow.spawn / (pLow.ms / 1000);
    if (!(rFull > 150 && rFull < 250 && rLow / rFull > 0.22 && rLow / rFull < 0.38))
      bad(`particles spawned ${rFull.toFixed(0)}/s at density 1.0 and ${rLow.toFixed(0)}/s at 0.3`);
    else ok(`particle density: ${rFull.toFixed(0)} a second at 1.0 (the emitter's 200), ${rLow.toFixed(0)} at 0.3`);

    // ---- 4. the lighting model ----
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['lighting_model', 0]));
    await g.waitForTimeout(300);
    const mSimple = await g.evaluate(() => [BlissLighting.model, Module._bliss_lighting_model()]);
    await g.evaluate(() => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['lighting_model', -1]));
    await g.waitForTimeout(300);
    const mProj = await g.evaluate(() => [BlissLighting.model, Module._bliss_lighting_model()]);
    if (mSimple[0] !== 'simple' || mSimple[1] !== 0 || mProj[0] !== 'advanced' || mProj[1] !== 1)
      bad(`the lighting model: ${mSimple} at 0, ${mProj} at -1`);
    else ok('lighting_model 0 draws the simple model; -1 is the project\'s advanced model again');

    // ---- 5. dynamic resolution ----
    await g.evaluate(() => {
      Module._bliss_graphics_preset(2);                    // High: full scale, no cap
      Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['dynamic_res', 1]);
      Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['dyn_min', 500]);
      window.__slow = true;
      const spin = () => { if (!window.__slow) return; const t = performance.now(); while (performance.now() - t < 45) {} requestAnimationFrame(spin); };
      requestAnimationFrame(spin);
    });
    await g.waitForFunction(() => GFX.version === Module._bliss_graphics_version() && GFX.dyn && GFX.scale === 1, null, { timeout: 5000, polling: 50 });
    await g.waitForTimeout(1500);
    const res0 = await g.evaluate(() => [blissGraphics.resizes, blissGraphics.hudResizes]);
    const timed5 = await g.evaluate(() => blissGraphics.gpuMs);
    if (timed5 !== null) {
      // CPU-bound: the frames are long, the GPU is not the slow part; the scale must stay
      await g.waitForTimeout(4000);
      const c = await g.evaluate(() => ({ scale: blissGraphics.scale, ms: blissGraphics.frameMs, gpu: blissGraphics.gpuMs }));
      if (!(c.scale >= 1 - 1e-6 && c.ms > 30)) bad(`CPU-bound frames (${c.ms.toFixed(1)} ms, GPU ${c.gpu} ms) moved the scale to ${c.scale.toFixed(2)}`);
      else ok(`CPU-bound frames (${c.ms.toFixed(1)} ms a frame, the GPU ${c.gpu.toFixed(2)} ms) leave the scale at 1: fewer pixels would not help`);
      await g.evaluate(() => blissGraphics.gpuOverride(40));       // now the GPU is over budget
    } else console.log('  (no GPU timestamps here: the frame time alone decides)');
    const t5 = Date.now();
    await g.waitForFunction(() => blissGraphics.scale <= 0.5 + 1e-6, null, { timeout: 15000, polling: 100 }).catch(e => console.log('  [floor wait] ' + e.message.split('\n')[0]));
    if (process.env.GFX_DEBUG) console.log('  [debug] floor after', Date.now() - t5, 'ms', await g.evaluate(() => [blissGraphics.scale, blissGraphics.frameMs, GFX.cur, GFX.scale, GFX.dyn, GFX.ema]));
    const dLow = await g.evaluate(() => ({ scale: blissGraphics.scale, gw: glcanvas.width, ms: blissGraphics.frameMs }));
    await g.evaluate(() => { window.__slow = false; blissGraphics.gpuOverride(1); });     // (a GPU with room: what this one needs for a full picture is not the check's, at 165 Hz it may be over one refresh)
    await g.waitForFunction(() => blissGraphics.scale >= 1 - 1e-6, null, { timeout: 20000, polling: 100 }).catch(() => {});
    const dHigh = await g.evaluate(() => ({ scale: blissGraphics.scale, gw: glcanvas.width }));
    // a GPU that keeps up below 0.7 of the scale and not above: it settles there, with ever fewer tries above
    const tries = await g.evaluate(async () => {
      window.__edge = true; const cap = GFX.cap; GFX.cap = 30;                    // (a target this machine meets with ease: its own noise is not the check's)
      Object.defineProperty(window, 'BLISS_GPU_OVERRIDE', { configurable: true, get: () => blissGraphics.scale > 0.7 ? 60 : 0.7 * gfxWant(), set() {} });
      const spin = () => { if (!window.__edge) return; if (blissGraphics.scale > 0.7) { const t = performance.now(); while (performance.now() - t < 60); } requestAnimationFrame(spin); };
      requestAnimationFrame(spin);
      const at = []; let was = blissGraphics.scale; const t0 = performance.now();
      while (performance.now() - t0 < 40000) { await new Promise(r => setTimeout(r, 50)); const s = blissGraphics.scale; if (s > 0.7 && was <= 0.7) at.push(Math.round((performance.now() - t0) / 100) / 10); was = s; }
      window.__edge = false; GFX.cap = cap; Object.defineProperty(window, 'BLISS_GPU_OVERRIDE', { configurable: true, writable: true, value: undefined });
      return at;
    });
    const waits = tries.slice(1).map((v, i) => v - tries[i]);
    if (tries.length >= 2 && tries.length <= 4 && waits.every((w, i) => !i || w > waits[i - 1])) ok(`at the edge of what the GPU can do it tries a larger picture less and less often (at ${tries.join(', ')} s)`);
    else bad(`at the edge of what the GPU can do it tried a larger picture at ${tries.join(', ')} s of 40`);
    await g.evaluate(() => blissGraphics.gpuOverride(null));
    const why5 = timed5 !== null ? 'the GPU over budget' : 'long frames';
    if (!(dLow.scale <= 0.5 + 1e-6 && dLow.gw === 640)) bad(`with ${why5} (${dLow.ms.toFixed(1)} ms) dynamic resolution only reached ${dLow.scale.toFixed(2)} (${dLow.gw} px)`);
    else ok(`with ${why5} (${dLow.ms.toFixed(1)} ms frames) dynamic resolution walked down to its floor, 0.5 (${dLow.gw} px wide)`);
    if (!(dHigh.scale >= 1 - 1e-6 && dHigh.gw === 1280)) bad(`with quick frames again it only climbed to ${dHigh.scale.toFixed(2)} (${dHigh.gw} px)`);
    else ok('with quick frames again it climbed back to the full scale (1280 px)');
    // every step resized the 3D picture; the overlay (drawn at full size) kept its size, so it was never made anew
    const res1 = await g.evaluate(() => [blissGraphics.resizes, blissGraphics.hudResizes]);
    if (!(res1[0] > res0[0] && res1[1] === res0[1])) bad(`dynamic resolution: ${res1[0] - res0[0]} picture resizes, ${res1[1] - res0[1]} overlay resizes (want some, and 0)`);
    else ok(`dynamic resolution resized the picture ${res1[0] - res0[0]} times and the overlay 0 times`);

    // ---- 6. persistence ----
    await g.evaluate(tier => { Module._bliss_graphics_preset(tier);                         // the first run's tier, as chosen
      for (const [k, v] of [['render_scale', 800], ['frame_cap', 120], ['dynamic_res', 0], ['shadow_lights', 12]])     // two display values, and a lighting one
        Module.ccall('bliss_graphics_set', null, ['string', 'number'], [k, v]); }, first.bench && first.bench.to >= 0 ? first.bench.to : 1);
    await g.waitForTimeout(300);
    const before = await g.evaluate(() => ({ s: blissGraphics.get(), detected: Module._bliss_graphics_detected(),
      stored: JSON.parse(localStorage.getItem(blissGraphics.store) || 'null') }));
    const gpuErr = await g.evaluate(() => window.__gpuErr);
    await g.close();
    g = await open();
    await g.waitForTimeout(4000);           // past the boot: dynamic resolution must not have taken the load's hitches for a slow machine
    const after = await g.evaluate(() => ({ s: blissGraphics.get(), detected: Module._bliss_graphics_detected(), restored: blissGraphics.restored,
      detect: blissGraphics.detect && blissGraphics.detect.preset,
      budget: Module._bliss_shadow_budget(), gw: glcanvas.width, slots: BlissLighting.cubeSlots, cubes: BlissLighting.config.cubes }));
    const tier = first.bench && first.bench.to >= 0 ? first.bench.to : 1, tierLights = [0, 4, 8, 16][tier];
    const lightingStored = Object.keys((before.stored && before.stored.display) || {}).concat(Object.keys(before.stored || {}))
      .filter(k => ['shadow_lights', 'shadow_size', 'cascade_size', 'shafts', 'lighting_model', 'shading', 'ssao', 'wear'].includes(k));
    if (after.detected !== before.detected || !after.restored || after.detect !== first.detect.preset ||
        after.s.render_scale !== 800 || after.s.frame_cap !== 120 || after.s.dynamic_res !== 0 || after.gw !== 1024 ||
        after.s.preset !== tier || after.s.shadow_lights !== tierLights || after.budget !== tierLights || after.cubes !== tierLights ||
        after.slots !== Math.max(1, tierLights) || !before.stored || before.stored.v !== 2 || lightingStored.length)
      bad('after a reload: ' + JSON.stringify({ before, after, tier, lightingStored }));
    else ok(`after a reload the display values are back (scale 0.8: ${after.gw} px, a 120 fps cap) with no new detect; the lighting is the tier's ` +
            `(${tier}: ${after.budget} shadow lights, ${after.slots} cube slots, not the 12 set by hand), and no lighting key is stored`);

    // ---- 7. a slow machine's first run: CPU-bound keeps the preset, GPU-bound steps down ----
    const firstRun = async gpuOver => {
      const slow = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
      await slow.addInitScript(over => {     // every frame 45 ms of CPU work, from the first; and, for the GPU-bound case, its time
        if (over) window.BLISS_GPU_OVERRIDE = 40;
        const spin = () => { const t = performance.now(); while (performance.now() - t < 45) {} requestAnimationFrame(spin); };
        requestAnimationFrame(spin);
      }, gpuOver);
      const s = await slow.newPage();
      s.on('pageerror', e => errors.push('slow pageerror: ' + e.message));
      await s.goto(BASE + '/game.html?nolock=1');
      await s.waitForFunction(() => window.blissGraphics && blissGraphics.bench && blissGraphics.bench.to !== undefined, null, { timeout: 90000, polling: 200 })
        .catch(() => {});
      const sb = await s.evaluate(() => ({ detect: blissGraphics.detect, bench: blissGraphics.bench, preset: blissGraphics.get().preset,
        stamps: typeof BlissWebGPU !== 'undefined' && GL.backend === 'webgpu' && BlissWebGPU.hasTimestamps }));
      await slow.close();
      return sb;
    };
    {
      const cpu = await firstRun(false);
      const steps = b => b.bench ? b.bench.steps.map(x => `${x.preset}: ${x.ms} ms (GPU ${x.gpu}, ${x.bound})`).join(', ') : '-';
      if (!cpu.bench || !cpu.detect) bad('a CPU-bound first run did not finish its benchmark: ' + JSON.stringify(cpu));
      else if (cpu.stamps) {
        if (!(cpu.bench.timed && cpu.bench.to === cpu.detect.preset && cpu.preset === cpu.bench.to && cpu.bench.steps[0].bound === 'cpu'))
          bad('a CPU-bound first run (GPU under budget) stepped down: ' + JSON.stringify(cpu));
        else ok(`a CPU-bound first run (45 ms of script a frame, the GPU idle) keeps the detected preset ${cpu.detect.preset}: ${steps(cpu)}`);
      } else {
        if (!(cpu.bench.to < cpu.detect.preset && cpu.preset === cpu.bench.to)) bad('a slow first run, no timestamps: ' + JSON.stringify(cpu));
        else ok(`a slow first run with no GPU timestamps steps down on frame time alone: ${cpu.detect.preset} to ${cpu.bench.to}`);
      }
      const gpu = await firstRun(true);
      if (!gpu.bench || !gpu.detect || !(gpu.bench.to < gpu.detect.preset) || gpu.preset !== gpu.bench.to || gpu.bench.steps.length < 2 ||
          (gpu.stamps && gpu.bench.steps[0].bound !== 'gpu'))
        bad('a GPU-bound first run: ' + JSON.stringify(gpu));
      else ok(`a GPU-bound first run (the GPU over budget) steps down from ${gpu.detect.preset} to ${gpu.bench.to}: ${steps(gpu)}`);
    }

    // ---- 8. the GPU in use, the details report ----
    {
      const a = await g.evaluate(() => ({ adapter: blissGraphics.adapter, info: BlissWebGPU.adapterInfo, details: BlissDiag.details(),
        names: [['amd', 'ANGLE (AMD, AMD Radeon(TM) 610M (0x0000164E) Direct3D11 vs_5_0 ps_5_0, D3D11)', true],
                ['amd', 'ANGLE (AMD, AMD Radeon(TM) Graphics (0x00001681) Direct3D11 vs_5_0 ps_5_0, D3D11)', true],
                ['amd', 'ANGLE (AMD, AMD Radeon 780M Graphics Direct3D11 vs_5_0 ps_5_0, D3D11)', true],
                ['amd', 'ANGLE (AMD, Radeon Vega 8 Graphics Direct3D11 vs_5_0 ps_5_0, D3D11)', true],
                ['amd', 'ANGLE (AMD, AMD Radeon RX 6800 XT (0x000073BF) Direct3D11 vs_5_0 ps_5_0, D3D11)', false],
                ['amd', 'ANGLE (AMD, AMD Radeon RX 7600M XT Direct3D11 vs_5_0 ps_5_0, D3D11)', false],
                ['amd', 'ANGLE (AMD, AMD Radeon Pro W6800 Direct3D11 vs_5_0 ps_5_0, D3D11)', false],
                ['amd', '', false],
                ['nvidia', 'ANGLE (NVIDIA, NVIDIA GeForce RTX 5070 Ti Laptop GPU (0x00002F58) Direct3D11 vs_5_0 ps_5_0, D3D11)', false]]
          .map(([v, n, want]) => ({ n, want, got: gfxBuiltInRadeon(v, n) })) }));
      const wrong = a.names.filter(x => x.got !== x.want);
      if (wrong.length) bad('built-in Radeon told wrongly: ' + JSON.stringify(wrong));
      else ok(`a built-in Radeon is told from a discrete card by its name (${a.names.length} names)`);
      if (a.info.renderer && !a.adapter.name) bad('the adapter has a renderer string but no name: ' + JSON.stringify(a));
      else ok(`the GPU in use: ${a.adapter.name || '(no name: ' + (a.info.vendor || '?') + ')'}${a.adapter.builtIn ? ', built-in' : ''}`);
      const line = (/^Graphics: .*$/m.exec(a.details) || [''])[0];
      if (!/^Graphics: .+; (Low|Medium|High|Ultra|custom).*; scale \d/.test(line)) bad('the details report has no Graphics line: ' + JSON.stringify(line));
      else ok('the details report: ' + line.slice(0, 160));
      const d = await ctx.newPage();
      d.on('pageerror', e => errors.push('pageerror (details): ' + e.message));
      await d.goto(BASE + '/game.html?details=1&gfxbench=0');
      const shown = await d.waitForSelector('#bliss-diag[data-kind="details"]', { timeout: 60000 }).then(() => true, () => false);
      if (!shown) bad('?details=1 showed no details report');
      else {
        const text = await d.evaluate(() => document.getElementById('bliss-diag').innerText);
        await d.click('#bliss-diag button[data-action="keep"]');
        const gone = await d.waitForFunction(() => !document.getElementById('bliss-diag'), null, { timeout: 5000 }).then(() => true, () => false);
        const ticking = await d.evaluate(async () => { const t = Module._bliss_current_tick(); await new Promise(r => setTimeout(r, 500)); return Module._bliss_current_tick() > t; });
        if (!gone || !ticking || !/Copy details/.test(text)) bad('the details report over the game: ' + JSON.stringify({ gone, ticking, text: text.slice(0, 200) }));
        else ok('?details=1 shows the report over the running game; Keep playing closes it');
      }
      await d.close();
    }

    if (gpuErr.length) bad('WebGPU errors: ' + gpuErr.slice(0, 3).join(' | '));
    else ok('no WebGPU validation error through every change');
    if (errors.length) bad('page errors: ' + errors.slice(0, 3).join(' | '));
    await g.close();
  } catch (e) {
    bad(e.stack || String(e));
  }
  console.log(failures ? `e2e_graphics: ${failures} FAILED` : 'e2e_graphics: all passed');
  done(failures ? 1 : 0);
})();
