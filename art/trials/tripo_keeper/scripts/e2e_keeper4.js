#!/usr/bin/env node
// Tripo keeper trial, in-engine check (art/trials/tripo_keeper/README.md). Adapted from bliss/tests/e2e_skinning.js.
//
//   BLISS_PORT=<own port> BLISS_CHROMIUM=<msedge.exe> PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1 \
//     node art/trials/tripo_keeper/scripts/e2e_keeper4.js <repo> <shots dir>
//
// A scratch clone of the 'candlelit' fixture gets the trial meshes (f3a/SK_TripoKeeper.glb with its LOD1,
// f3a/SK_TripoKeeperHands.glb) and the shipping ones (SK_Keeper.glb, SK_KeeperHands.glb), compiled by the engine's
// tools/mesh_compiler.py exactly as the game would (lossless WebP maps, WebP base). Two scenes, identical but for the
// meshes: four keepers side by side, each an Animator on its own clip (walk, idle, carry, cast), and the first-person
// hands in front of the camera on hold_s2. Each scene is opened in the editor (game mode, headless Edge, the
// pointer-lock stub via chromium_path.js, ?nolock=1), stepped 180 frames with the CPU frame and draw timed and the GPU
// queue awaited each frame, and shot (the four, a close-up, the hands through a 50-degree lens).
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync } = require('child_process');
const REPO = path.resolve(process.argv[2]);
const SHOTS = path.resolve(process.argv[3]);
const BLISS = path.join(REPO, 'bliss');
const breq = require('module').createRequire(path.join(BLISS, 'tests', 'e2e_keeper4.js'));
const { chromium } = breq('playwright');
const { BASE } = breq('./lib/env.js');
const { login } = breq('./lib/login.js');
const { cloneProject, sweepScratch } = breq('./lib/scratch_project.js');
const { projectOpened } = breq('./lib/open_project.js');
const { withNoLock } = breq('./lib/no_pointer_lock.js');
const CHROMIUM = breq('./chromium_path.js');          // loads tests/no_real_pointer_lock.js: every context is stubbed
const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'];
const log = m => console.log('  ' + m);

const ENV = `  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="60" sky_g="70" sky_b="90" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="420" ambient_g="440" ambient_b="520" ground_r="260" ground_g="230" ground_b="200" ambient="380" fog_r="120" fog_g="110" fog_b="100" fog_density="0" fog_start="0" exposure="1100" shafts="0"/>
    <c n="Light" on="1000" intensity="1300" col_r="1000" col_g="960" col_b="900" shadows="1000" shadow_distance="30000"/>
  </o>`;
const MR = mesh => `<c n="MeshRenderer" mesh="${mesh}" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="" cast_shadows="1000" variant="0"/>`;
const AN = clip => `<c n="Animator" on="1000" clip="${clip}" speed="1000" loop="1000" crossfade="200" restart="0"/>`;
const CLIPS = ['walk', 'idle', 'carry', 'cast'];
// hands: authored in the camera's frame (forward -Z, up +Y in the engine); placed with its origin at HANDS
const HANDS = [0, 1600, 6000];
const scene = (name, body, hands) => `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="${name}" speed_milli="1000">
${ENV}
${CLIPS.map((c, i) => `  <o name="Keeper ${i}" pos="${(i - 1.5) * 900} 0 0" rot="0 1000 0 0" scale="1000">
    ${MR(body)}
    ${AN(c)}
  </o>`).join('\n')}
  <o name="Hands" pos="${HANDS.join(' ')}" rot="0 0 0 1000" scale="1000">
    ${MR(hands)}
    ${AN('hold_s2')}
  </o>
</scene>
`;

const MEASURE = `(async (n) => {
  const dev = BlissWebGPU.device, cpu = [], tot = [], draws = [];
  for (let i = 0; i < n; i++) {
    const a = performance.now(); Module._bliss_frame(1000 / 60); renderGL(); const b = performance.now();
    await dev.queue.onSubmittedWorkDone(); const c = performance.now();
    cpu.push(b - a); tot.push(c - a); draws.push((BlissLighting.stats && BlissLighting.stats.draws) || 0);
  }
  const q = (a, p) => { const s = [...a].sort((x, y) => x - y); return s[Math.min(s.length - 1, Math.floor(p * s.length))]; };
  const mean = a => a.reduce((s, x) => s + x, 0) / a.length;
  const k = Math.floor(n / 6);                                   // drop the first sixth (pipelines, streaming)
  const C = cpu.slice(k), T = tot.slice(k);
  return { frames: C.length, cpu_mean: mean(C), cpu_p95: q(C, 0.95), total_mean: mean(T), total_p95: q(T, 0.95),
           draws: draws[draws.length - 1], animated: BlissLighting.stats && BlissLighting.stats.animated,
           anims: Module._bliss_render_anim_count() };
})`;

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'keeper4');
  let browser = null;
  const done = code => { proj.cleanup(); (browser ? browser.close().catch(() => {}) : Promise.resolve()).then(() => process.exit(code)); };
  const result = {};
  try {
    fs.mkdirSync(SHOTS, { recursive: true });
    const py = process.env.PYTHON || 'python';
    const mc = path.join(BLISS, 'tools', 'mesh_compiler.py');
    const glbs = { SK_TripoKeeper: 'art/trials/tripo_keeper/f3a/SK_TripoKeeper.glb',
                   SK_TripoKeeperHands: 'art/trials/tripo_keeper/f3a/SK_TripoKeeperHands.glb',
                   SK_Keeper: 'project/assets/models/SK_Keeper.glb', SK_KeeperHands: 'project/assets/models/SK_KeeperHands.glb' };
    for (const [name, rel] of Object.entries(glbs)) {
      const out = execFileSync(py, [mc, path.join(REPO, rel), path.join(proj.dir, 'assets', name + '.bmesh'),
        '--origin', 'authored', '--length', '0', '--map-format', 'webp', '--base-format', 'webp'], { encoding: 'utf8' });
      log('compiled ' + out.split('\n')[0].replace(/^.*[\\/]/, '').slice(0, 150));
    }
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'tripo.bscene'), scene('Tripo keepers', 'SK_TripoKeeper', 'SK_TripoKeeperHands'));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'current.bscene'), scene('Current keepers', 'SK_Keeper', 'SK_KeeperHands'));
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['tripo.bscene', 'current.bscene'];

    browser = await chromium.launch({ executablePath: CHROMIUM, args: GPU_ARGS });
    for (const [tag, file, title, body] of [['tripo', 'tripo.bscene', 'Tripo keepers', 'SK_TripoKeeper'],
                                            ['current', 'current.bscene', 'Current keepers', 'SK_Keeper']]) {
      pj.default_scene = file; fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
      const ctx = await browser.newContext({ viewport: { width: 1600, height: 900 }, deviceScaleFactor: 1 });
      await login(ctx.request);
      const page = await ctx.newPage();
      const errors = [];
      page.on('pageerror', e => errors.push('pageerror: ' + e.message));
      page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text()); });
      await page.goto(withNoLock(BASE + '/editor.html'));
      await page.waitForSelector(`[data-open="${proj.name}"]`, { timeout: 30000 });
      await page.click(`[data-open="${proj.name}"]`);
      await projectOpened(page, title);
      await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
      const backend = await page.evaluate(() => GL.backend);
      await page.waitForFunction(b => meshIds[b] !== undefined, body, { timeout: 60000 });
      await page.evaluate(() => {
        document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
        Module._bliss_set_authoring(0); resize();
        window.__gpuErr = [];
        if (window.BlissWebGPU && BlissWebGPU.device)
          BlissWebGPU.device.addEventListener('uncapturederror', e => window.__gpuErr.push(e.error.message.slice(0, 200)));
      });
      const step = n => page.evaluate(n => { for (let i = 0; i < n; i++) { Module._bliss_frame(1000 / 60); renderGL(); } }, n);
      const look = (x, y, z, yaw, pitch, dist) => page.evaluate(a => Module._bliss_camera_look_at(...a), [x, y, z, yaw, pitch, dist]);
      // the four, framed as a co-op player would see them across a room
      await look(0, 0.95, 0, Math.PI, 0.08, 4.4);
      await step(60);
      const m = await page.evaluate(([src, n]) => (new Function('return ' + src))()(n), [MEASURE, 180]);
      await step(1);
      await page.screenshot({ path: path.join(SHOTS, `engine_${tag}_four.png`) });
      await look(-0.45, 1.25, 0, Math.PI, 0.05, 1.6); await step(2);
      await page.screenshot({ path: path.join(SHOTS, `engine_${tag}_close.png`) });
      // the hands, from the camera they are authored for: the eye at the hands object's origin, looking down -Z
      const near = await page.evaluate(() => (typeof BlissLighting !== 'undefined' && BlissLighting.near) || null);
      for (const [k, back, pitch] of [['hands', 0.0, 0.0], ['hands_back', 0.6, 0.3], ['hands_low', 1.0, 0.5]]) {
        // the eye `back` m behind the hands' origin (past the near plane), tilted down by `pitch`
        await look(HANDS[0] / 1000, HANDS[1] / 1000, HANDS[2] / 1000 - 1.0, Math.PI, pitch, 1.0 + back); await step(2);
        await page.screenshot({ path: path.join(SHOTS, `engine_${tag}_${k}.png`) });
      }
      m.backend = backend;
      m.gpu_errors = await page.evaluate(() => window.__gpuErr || []);
      m.page_errors = errors.slice(0, 5);
      result[tag] = m;
      log(`${tag}: ${JSON.stringify(m)}`);
      await ctx.close();
    }
    fs.writeFileSync(path.join(SHOTS, 'engine_keeper4.json'), JSON.stringify(result, null, 2) + '\n');
  } catch (e) {
    console.error(e.stack || String(e));
    return done(1);
  }
  done(0);
})();
