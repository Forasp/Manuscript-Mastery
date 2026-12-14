#!/usr/bin/env node
// The held-item socket contract (docs/hands-spec.md), checked in the engine: zero rotation, book k at
// (t_below + t/2, -h/2, 0) on SOCKET_Stack / SOCKET_Stack_L / SK_Keeper's SOCKET_Carry, a document at SOCKET_Letter.
//
//   BLISS_PORT=<own port> BLISS_CHROMIUM=<msedge.exe> PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1 \
//     node art/trials/tripo_keeper/scripts/e2e_hands_contract.js <repo> <shots dir> <models dir with SM_Vol_*, SM_Doc_*> [sx sz]
//
// A scratch clone of the 'candlelit' fixture gets the shipping SK_KeeperHands / SK_Keeper and the real book and letter
// meshes (tools/mesh_compiler.py, as the game imports them); HANDS_GLB=<path> puts a trial hands glb in its place. One scene: four first-person hands objects 10 m apart
// (hold_s1 + an octavo, hold_s4 + four octavos, hold_l1 + a folio, hold_letter + the Letter of Appointment), each item
// an Attach (engine component, docs/animation.md) on its socket with the contract's offset, and the keeper in carry
// with two octavos on SOCKET_Carry. sx, sz (default 1 1) multiply the offset's x and z (the importer's half turn about
// Y may flip them). Opened in the editor (game mode, headless Edge, the pointer-lock stub via chromium_path.js,
// ?nolock=1), each hands object shot from its own eye through the game's 50-degree lens and clip planes (near 0.05).
// Beyond the contract's four holds it shoots idle, walk, the floor and shelf pickups, a throw and two casts from the
// eye (CONTRACT_ONLY=1 skips them).
'use strict';
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');
const REPO = path.resolve(process.argv[2]);
const SHOTS = path.resolve(process.argv[3]);
const MODELS = path.resolve(process.argv[4]);
const SX = Number(process.argv[5] || 1), SZ = Number(process.argv[6] || 1);
const BLISS = path.join(REPO, 'bliss');
const breq = require('module').createRequire(path.join(BLISS, 'tests', 'e2e_hands_contract.js'));
const { chromium } = breq('playwright');
const { BASE } = breq('./lib/env.js');
const { login } = breq('./lib/login.js');
const { cloneProject, sweepScratch } = breq('./lib/scratch_project.js');
const { projectOpened } = breq('./lib/open_project.js');
const { withNoLock } = breq('./lib/no_pointer_lock.js');
const CHROMIUM = breq('./chromium_path.js');
const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'];
const log = m => console.log('  ' + m);

const ENV = `  <o name="Environment" pos="0 0 0" rot="-423 0 0 906" scale="1000">
    <c n="Environment" sky_r="60" sky_g="70" sky_b="90" sky_texture="" sky_tint_r="1000" sky_tint_g="1000" sky_tint_b="1000" ambient_r="420" ambient_g="440" ambient_b="520" ground_r="260" ground_g="230" ground_b="200" ambient="380" fog_r="120" fog_g="110" fog_b="100" fog_density="0" fog_start="0" exposure="1100" shafts="0"/>
    <c n="Light" on="1000" intensity="1300" col_r="1000" col_g="960" col_b="900" shadows="1000" shadow_distance="30000"/>
  </o>`;
const MR = mesh => `<c n="MeshRenderer" mesh="${mesh}" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="1000" visible="1000" material="" cast_shadows="1000" variant="0"/>`;
const AN = (clip, speed = 1000, loop = 1000) => `<c n="Animator" on="1000" clip="${clip}" speed="${speed}" loop="${loop}" crossfade="200" restart="0"/>`;
const AT = (target, socket, x, y, z) =>
  `<c n="Attach" on="1000" target="${target}" socket="${socket}" offset_x="${Math.round(x * SX * 1000)}" offset_y="${Math.round(y * 1000)}" offset_z="${Math.round(z * SZ * 1000)}" rot_x="0" rot_y="0" rot_z="0"/>`;
const BOOK = { SM_Vol_Octavo_28: [0.028, 0.23], SM_Vol_Folio_28: [0.028, 0.42] };       // thickness, height
const EYE_Y = 1.6;
// (2026-12-06) the game's clip planes (project/project.json "camera": near 0.05, far 500). The 'candlelit' fixture
// sets none, so the engine's default near plane of 1 m cut away every hand within a metre of the eye: the eye shots
// came out empty for the shipping hands and the trial's alike.
const NEAR = 0.05, FAR = 500;
// One-shot clips are shot at a set frame `f` (Blender's, 24 fps; the glb keys frame f at f/24 s): they loop, and before each view the
// test steps until the station's own animator (bliss_render_anims, by entity; else the only one drawn) reaches it.
const STATIONS = [
  { name: 'hold_s1', clip: 'hold_s1', socket: 'SOCKET_Stack', items: ['SM_Vol_Octavo_28'] },
  { name: 'hold_s4', clip: 'hold_s4', socket: 'SOCKET_Stack', items: Array(4).fill('SM_Vol_Octavo_28') },
  { name: 'hold_l1', clip: 'hold_l1', socket: 'SOCKET_Stack_L', items: ['SM_Vol_Folio_28'] },
  { name: 'hold_letter', clip: 'hold_letter', socket: 'SOCKET_Letter', items: ['SM_Doc_LetterOfAppointment'] },
  ...(process.env.CONTRACT_ONLY ? [] : [
    { name: 'idle_empty', clip: 'idle_empty', socket: 'SOCKET_Stack', items: [] },
    { name: 'walk_s', clip: 'walk_s', socket: 'SOCKET_Stack', items: Array(2).fill('SM_Vol_Octavo_28') },
    { name: 'pickup_floor', clip: 'pickup_floor', f: 10, socket: 'SOCKET_Stack', items: ['SM_Vol_Octavo_28'] },
    { name: 'pickup_shelf', clip: 'pickup_shelf', f: 24, socket: 'SOCKET_Grip_R', items: ['SM_Vol_Octavo_28'] },
    { name: 'throw', clip: 'throw', f: 8, socket: 'SOCKET_Grip_R', items: ['SM_Vol_Octavo_28'] },
    { name: 'cast_flame', clip: 'cast_flame', f: 15, socket: 'SOCKET_Stack', items: [] },
    { name: 'cast_weight', clip: 'cast_weight', f: 15, socket: 'SOCKET_Stack', items: [] },
  ]),
];
const WARM = 90;                                             // frames of 1/60 s stepped before the first shot
function scene() {
  const objs = [ENV];
  let serial = 1;                                            // the 1-based document order of <o>: Environment is 1
  STATIONS.forEach((st, i) => {
    st.x = i < 4 ? i * 10 : 100 + (i - 4) * 10;                // clear of the keeper (x 40) and the letter probe (x 60)
    objs.push(`  <o name="Hands ${st.name}" pos="${st.x * 1000} ${EYE_Y * 1000} 0" rot="0 0 0 1000" scale="${Math.round(1000 * Number(process.env.HANDS_SCALE || 1))}">
    ${MR('SK_KeeperHands')}
    ${AN(st.clip)}
  </o>`);
    const hands = ++serial; st.entity = hands;
    let below = 0;
    for (const [k, mesh] of st.items.entries()) {
      let off = [0, 0, 0];
      if (BOOK[mesh] && st.socket !== 'SOCKET_Grip_R') { const [t, h] = BOOK[mesh]; off = [below + t / 2, -h / 2, 0]; below += t; }
      objs.push(`  <o name="${st.name} item ${k}" pos="${st.x * 1000} 0 ${-3000 - k * 500}" rot="0 0 0 1000" scale="1000">
    ${MR(mesh)}
    ${AT(hands, st.socket, ...off)}
  </o>`);
      ++serial;
    }
  });
  objs.push(`  <o name="Keeper carry" pos="40000 0 0" rot="0 1000 0 0" scale="1000">
    ${MR('SK_Keeper')}
    ${AN('carry')}
  </o>`);
  const body = ++serial;
  for (let k = 0; k < 2; k++)
    objs.push(`  <o name="carry item ${k}" pos="40000 0 -3000" rot="0 0 0 1000" scale="1000">
    ${MR('SM_Vol_Octavo_28')}
    ${AT(body, process.env.CARRY_SOCKET || 'SOCKET_Carry', 0.028 * k + 0.014, -0.115, 0)}
  </o>`);
  // a free letter lying flat (its written +Z face up), and an octavo standing, for the texture's orientation
  objs.push(`  <o name="Letter probe" pos="60000 1000 0" rot="0 0 0 1000" scale="1000">
    ${MR('SM_Doc_LetterOfAppointment').replace('vis_scale="1000"', 'vis_scale="6000"')}
  </o>`);
  return `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Hands contract" speed_milli="1000">
${objs.join('\n')}
</scene>
`;
}

(async () => {
  sweepScratch();
  const proj = cloneProject('candlelit', 'handscontract');
  let browser = null;
  const done = code => { proj.cleanup(); (browser ? browser.close().catch(() => {}) : Promise.resolve()).then(() => process.exit(code)); };
  try {
    fs.mkdirSync(SHOTS, { recursive: true });
    const py = process.env.PYTHON || 'python';
    const mc = path.join(BLISS, 'tools', 'mesh_compiler.py');
    const glbs = { SK_KeeperHands: process.env.HANDS_GLB ? path.resolve(process.env.HANDS_GLB) : path.join(REPO, 'project/assets/models/SK_KeeperHands.glb'),
                   SK_Keeper: path.join(REPO, 'project/assets/models/SK_Keeper.glb') };
    for (const m of ['SM_Vol_Octavo_28', 'SM_Vol_Folio_28', 'SM_Doc_LetterOfAppointment']) glbs[m] = path.join(MODELS, m + '.glb');
    // each hands clip's length: the largest key time of its channels (glTF requires min/max on sampler inputs)
    const HANDS_DUR = (() => {
      const b = fs.readFileSync(glbs.SK_KeeperHands), n = b.readUInt32LE(12), g = JSON.parse(b.slice(20, 20 + n).toString('utf8'));
      return Object.fromEntries((g.animations || []).map(a => [a.name,
        Math.max(0, ...a.samplers.map(sm => (g.accessors[sm.input].max || [0])[0]))]));
    })();
    log('hands clip lengths: ' + ['pickup_floor', 'pickup_shelf', 'throw', 'cast_flame', 'cast_weight'].map(c => `${c} ${HANDS_DUR[c]}`).join(', '));
    for (const [name, p] of Object.entries(glbs)) {
      const out = execFileSync(py, [mc, p, path.join(proj.dir, 'assets', name + '.bmesh'),
        '--origin', 'authored', '--length', '0', '--map-format', 'webp', '--base-format', 'webp'], { encoding: 'utf8' });
      log('compiled ' + out.split('\n')[0].replace(/^.*[\\/]/, '').slice(0, 120));
    }
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'contract.bscene'), scene());
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['contract.bscene']; pj.default_scene = 'contract.bscene';
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

    browser = await chromium.launch({ executablePath: CHROMIUM, args: GPU_ARGS });
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const page = await ctx.newPage();
    const errors = [];
    page.on('pageerror', e => errors.push('pageerror: ' + e.message));
    page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text()); });
    await page.goto(withNoLock(BASE + '/editor.html'));
    await page.waitForSelector(`[data-open="${proj.name}"]`, { timeout: 30000 });
    await page.click(`[data-open="${proj.name}"]`);
    await projectOpened(page, 'Hands contract');
    await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 30000 });
    await page.waitForFunction(() => ['SK_KeeperHands', 'SK_Keeper', 'SM_Vol_Octavo_28', 'SM_Vol_Folio_28',
                                      'SM_Doc_LetterOfAppointment'].every(m => meshIds[m] !== undefined), null, { timeout: 60000 });
    await page.evaluate(() => {
      document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      Module._bliss_set_authoring(0); resize();
      if (typeof Module._bliss_camera_fov_y === 'function') Module._bliss_camera_fov_y(0.8727);
    });
    const clip = await page.evaluate(([n, f]) => typeof Module._bliss_set_camera_clip === 'function'
      ? (Module._bliss_set_camera_clip(n, f), Module._bliss_camera_clip(0)) : 'n/a', [NEAR, FAR]);
    log('camera near plane: ' + clip);
    const step = n => page.evaluate(n => { for (let i = 0; i < n; i++) { Module._bliss_frame(1000 / 60); renderGL(); } }, n);
    const look = (x, y, z, yaw, pitch, dist) => page.evaluate(a => Module._bliss_camera_look_at(...a), [x, y, z, yaw, pitch, dist]);
    await step(WARM);
    log('near plane: ' + await page.evaluate(() => (typeof BlissLighting !== 'undefined' && BlissLighting.near) || 'n/a'));
    // a one-shot station: step until the clip in view reaches frame st.f (Blender's 24 fps), then shoot
    const animTimes = () => page.evaluate(() => {
      const n = Module._bliss_render_anim_count(), s = Module._bliss_render_anim_stride(), p = Module._bliss_render_anims() >> 2;
      const out = []; for (let i = 0; i < n; i++) out.push([Module.HEAPF32[p + i * s + 7], Module.HEAPF32[p + i * s + 2]]); return out;
    });
    // the record's time is the animator's running clock; the engine wraps it by the clip's length when it samples
    // (rhi_lighting.js sampleClip), so wrap it the same way, with the length the compiler takes from the glb
    const atFrame = async st => {
      if (!st.f) return;
      const T = st.f / 24, dur = HANDS_DUR[st.clip] || 0;
      if (!(dur > T)) { log(`${st.name}: no length for ${st.clip} (${dur})`); return; }
      for (let k = 0; k < 400; k++) {
        const all = await animTimes(), own = all.filter(r => r[0] === st.entity);
        const ts = (own.length ? own : all.length === 1 ? all : []).map(r => ((r[1] % dur) + dur) % dur);
        if (ts.length === 1 && ts[0] >= T && ts[0] < T + 0.045) return;
        await step(1);
      }
      log(`${st.name}: never caught frame ${st.f} (animators in view: ${JSON.stringify(await animTimes())})`);
    };
    for (const st of STATIONS) {
      // the eye at the hands object's origin, looking down -Z (as e2e_keeper4: the hands are authored for that eye)
      await look(st.x, EYE_Y, -1.0, Math.PI, 0.0, 1.0); await step(3); await atFrame(st);
      await page.screenshot({ path: path.join(SHOTS, `contract_${st.name}.png`) });
      // and from 0.7 m behind and above the eye (past any near plane), tilted down onto the hands
      await look(st.x, EYE_Y - 0.15, -0.35, Math.PI, 0.45, 1.05); await step(3); await atFrame(st);
      await page.screenshot({ path: path.join(SHOTS, `contract_${st.name}_back.png`) });
      // just behind the eye (a few cm), looking at the hands as the player does
      await look(st.x, EYE_Y - 0.12, -0.42, Math.PI, 0.3, 0.46); await step(3); await atFrame(st);
      await page.screenshot({ path: path.join(SHOTS, `contract_${st.name}_eye.png`) });
      if (st.name === 'hold_letter')                      // from in front of the hands, facing back toward the eye
        for (const [k, yaw, d] of [['front', 0, 0.9], ['behind', Math.PI, 1.3]]) {
          await look(st.x + 0.07, EYE_Y - 0.1, -0.4, yaw, 0.0, d); await step(3);
          await page.screenshot({ path: path.join(SHOTS, `contract_${st.name}_${k}.png`) });
        }
      log('shot ' + st.name);
    }
    for (const [k, yaw] of [['', Math.PI], ['_yaw0', 0]]) {
      await look(60, 1.0, 0, yaw, 1.5, 1.6); await step(3);
      await page.screenshot({ path: path.join(SHOTS, `letter_probe${k}.png`) });
    }
    for (const [k, yaw] of [['', Math.PI * 0.8], ['_front', 0.15]]) {
      await look(40, 1.25, 0, yaw, 0.3, 1.8); await step(3);
      await page.screenshot({ path: path.join(SHOTS, `contract_carry${k}${process.env.CARRY_SOCKET ? '_' + process.env.CARRY_SOCKET : ''}.png`) });
    }
    log('shot carry; errors: ' + JSON.stringify(errors.slice(0, 5)));
    await ctx.close();
  } catch (e) {
    console.error(e.stack || String(e));
    return done(1);
  }
  done(0);
})();
