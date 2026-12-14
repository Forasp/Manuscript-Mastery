// E2E: ONE SCENE, EVERY ROOM — through the dev server's own pages.
//
// A game whose rooms are regions of one scene needs more of the engine than its defaults:
// more scene strings, more colliders, more object references, a bigger sim heap. Those are
// PROJECT settings (project.json "caps" and "heaps"), and they size the engine at boot. This
// suite builds a 31-room scene (8,400 objects, all named, 8,370 colliders, 4,929 joint
// references, 620 rigid bodies) in a scratch project that sets them, and proves:
//   1. publish (tools/publish_project.js through POST /api/publish) compiles it with the caps;
//   2. game.html on the dev server boots with the project's caps AND heaps (read from the
//      published index), loads the scene whole, and runs the ADVANCED physics model on it;
//   3. the editor, booted with its own caps, reopens itself FOR the project when the project
//      does not fit (editor.html?project=<name>), with the caps and heaps applied before
//      bliss_init, and opens the scene whole.
// bliss_smoke --scene-capacity proves the same natively (round trip, additive load, replay).
// Run against a fixture build (-DBLISS_TEST_FIXTURES=ON), under Edge. Every wait is on a
// condition, never on a clock.
'use strict';
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const ROOMS = 31, SHELVES = 9, BOOKS = 260, LINKED = 160, LOOSE = 20;
const CAPS = { entities: 32768, colliders: 16384, collider_pairs: 32768, strings: 16384,
               strings_kb: 1024, scene_kb: 8192, save_kb: 16384, components: { Joint: 8192 } };
const HEAPS = { persistent: 8, sim: 128, asset: 32, frame: 4, debug: 8 };

// ---- the scene, as the editor writes it (.bscene format 3) ---------------------------------
// Entity fields carry the 1-based document-order serial of the target <o>.
function roomsScene() {
  const out = ['<?xml version="1.0" encoding="UTF-8"?>',
               '<scene format="3" name="All rooms" speed_milli="1000">'];
  let serial = 0, colliders = 0, joints = 0, names = 0;
  const box = (name, x, y, z, hx, hy, hz, extra = '') => {
    ++serial; ++colliders; ++names;
    out.push(`    <o name="${name}" pos="${x} ${y} ${z}" rot="0 0 0 1000" scale="1000">` +
             `<c n="Collider" shape="1000" half_x="${hx}" half_y="${hy}" half_z="${hz}"/>${extra}</o>`);
    return serial;
  };
  for (let r = 0; r < ROOMS; ++r) {
    const rn = String(r).padStart(2, '0');
    ++serial; ++names;
    out.push(`  <o name="Room ${rn}" pos="${r * 80000} 0 0" rot="0 0 0 1000" scale="1000">`);
    out.push('    <c n="Region" control="1000" half_x="30000" half_z="30000"/>');
    box(`Room ${rn} floor`, 0, -50, 0, 25000, 50, 25000);
    let prev = -1;
    for (let s = 0; s < SHELVES; ++s) {
      const sx = (s % 3) * 7000 - 7000, sz = Math.floor(s / 3) * 6000 - 6000;
      box(`Room ${rn} shelf ${s}`, sx, 300, sz, 3000, 10, 300);
      const per = Math.floor(BOOKS / SHELVES) + (s < BOOKS % SHELVES ? 1 : 0);
      for (let k = 0; k < per; ++k) {
        const idx = s * Math.floor(BOOKS / SHELVES) + Math.min(s, BOOKS % SHELVES) + k;
        let extra = '';
        if (idx < LINKED && prev >= 0) { extra += `<c n="Joint" connected="${prev}" enabled="0"/>`; ++joints; }
        if (idx >= BOOKS - LOOSE) extra += '<c n="RigidBody" mass="450"/>';
        prev = box(`Room ${rn} shelf ${s} book ${String(k).padStart(3, '0')}`, sx - 2900 + k * 200, 430, sz, 15, 110, 80, extra);
      }
    }
    out.push('  </o>');
  }
  out.push('</scene>', '');
  return { xml: out.join('\n'), objects: serial, colliders, joints, names };
}

sweepScratch();
const scratch = cloneProject('sample', 'scenecap');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;
const scene = roomsScene();
fs.writeFileSync(path.join(scratch.dir, 'scenes', 'rooms.bscene'), scene.xml);
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
Object.assign(pj, { default_scene: 'rooms.bscene', scenes: ['rooms.bscene'], physics_model: 'advanced',
                    caps: CAPS, heaps: HEAPS });
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const errors = [];
  let cur = null;
  const fail = async msg => {
    console.error('FAIL: ' + msg);
    try { if (cur) await cur.screenshot({ path: shotPath('scene-capacity-FAIL.png') }); } catch (e) { /**/ }
    try { await browser.close(); } catch (e) { /**/ }
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);
  const until = async (p, fn, arg, what, timeout = 60000) => {
    try { await p.waitForFunction(fn, arg, { timeout }); } catch (e) { await fail('timed out waiting for ' + what); }
  };
  if (scene.names <= 8000 || scene.colliders <= 8000 || scene.joints <= 4096)
    await fail('the generated scene is too small to prove anything: ' + JSON.stringify(scene).slice(0, 80));

  // What a page reports about the world it loaded and the engine it booted.
  const census = () => {
    const comp = n => Module.ccall('bliss_comp_find', 'number', ['string'], [n]);
    const tJ = comp('Joint');
    let linked = 0;
    for (let i = 0; i < Module._bliss_comp_count(tJ); ++i) {
      const e = Module._bliss_comp_instance_entity(tJ, i);
      const c = Module._bliss_comp_get(tJ, e, 1);
      if (c >= 0 && Module._bliss_object_alive(c)) ++linked;
    }
    const st = JSON.parse(UTF8ToString(Module._bliss_stats_json()));
    const sim = st.heaps.find(h => h.name === 'sim');
    const cap = n => Module.ccall('bliss_get_cap', 'number', ['string'], [n]);
    return {
      scene: UTF8ToString(Module._bliss_scene_name()),
      objects: Module._bliss_object_count(), strings: Module._bliss_table_count(),
      colliders: Module._bliss_comp_count(comp('Collider')), joints: Module._bliss_comp_count(tJ), linked,
      caps: { strings: cap('strings'), strings_kb: cap('strings_kb'), colliders: cap('colliders'),
              entities: cap('entities'), joint: cap('component:Joint') },
      simMB: sim ? Math.round(sim.capacity / 1048576) : 0,
      physicsMB: Module._bliss_physics_heap_bytes() / 1048576, bodies: Module._bliss_physics_stat(0),
    };
  };
  const checkWorld = async (c, where) => {
    if (c.caps.strings !== CAPS.strings || c.caps.colliders !== CAPS.colliders || c.caps.joint < CAPS.components.Joint)
      await fail(`${where}: the project's caps were not applied: ${JSON.stringify(c.caps)}`);
    if (c.simMB !== HEAPS.sim) await fail(`${where}: the sim heap is ${c.simMB} MB, the project asked for ${HEAPS.sim}`);
    if (c.objects < scene.objects || c.colliders !== scene.colliders || c.joints !== scene.joints || c.linked !== scene.joints)
      await fail(`${where}: the scene did not load whole: ${JSON.stringify(c)} (want ${scene.objects} objects, ` +
                 `${scene.colliders} colliders, ${scene.joints} linked joints)`);
    if (c.strings <= 8000) await fail(`${where}: only ${c.strings} strings in the table`);
  };

  const page0 = await browser.newPage();
  const api = page0.context().request;
  await login(api);
  // ---- 1. publish: the node door compiles the scene under the project's caps ---------------
  const pub = await api.post(BASE + '/api/publish', { data: { project: PROJECT } });
  const pj2 = await pub.json().catch(() => ({}));
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + JSON.stringify(pj2).slice(0, 400));
  const session = await page0.context().storageState();     // the editor needs the login
  await page0.close();
  ok(`published a ${ROOMS}-room scene: ${scene.objects} objects, ${scene.colliders} colliders, ${scene.joints} references`);

  // ---- 2. game.html on the dev server: caps AND heaps from the published index -------------
  const game = await browser.newPage({ viewport: { width: 800, height: 600 } });
  cur = game;
  game.on('pageerror', e => errors.push('game pageerror: ' + e.message));
  game.on('console', m => { if (m.type() === 'error') errors.push('game console: ' + m.text()); });
  await game.goto(BASE + '/game.html');
  await until(game, () => typeof inGame !== 'undefined' && inGame && engineReady &&
                          UTF8ToString(Module._bliss_scene_name()) === 'All rooms', null, 'the game to load the rooms scene');
  // the advanced model allocates its buffers on its first tick, from the sim heap
  await until(game, () => Module._bliss_physics_heap_bytes() > 0 && Module._bliss_physics_stat(0) > 0, null,
              'the advanced physics model to run');
  const g = await game.evaluate(census);
  await checkWorld(g, 'game.html');
  ok(`game.html: caps (strings ${g.caps.strings}, colliders ${g.caps.colliders}) and heaps (sim ${g.simMB} MB) ` +
     `from the published index; ${g.objects} objects, ${g.strings} strings, ${g.colliders} colliders, ` +
     `${g.linked} references; advanced physics ${g.bodies} bodies in ${g.physicsMB.toFixed(1)} MB`);
  await game.close();

  // ---- 3. the editor: booted small, it reopens itself FOR the project ----------------------
  const edCtx = await browser.newContext({ storageState: session, viewport: { width: 1280, height: 800 } });
  const ed = await edCtx.newPage();
  cur = ed;
  ed.on('pageerror', e => errors.push('editor pageerror: ' + e.message));
  await ed.goto(BASE + '/editor.html?home=0');
  await until(ed, () => typeof engineReady !== 'undefined' && engineReady && serverMode === true && isServer(),
              null, 'the editor to boot and log in');
  const small = await ed.evaluate(() => ({ strings: Module.ccall('bliss_get_cap', 'number', ['string'], ['strings']),
                                           colliders: Module.ccall('bliss_get_cap', 'number', ['string'], ['colliders']) }));
  if (small.strings >= CAPS.strings || small.colliders >= CAPS.colliders)
    await fail('the editor booted with the project caps already — nothing to prove: ' + JSON.stringify(small));
  await Promise.all([
    ed.waitForURL(u => new URL(u).searchParams.get('project') === PROJECT, { timeout: 30000 })
      .catch(() => fail('opening the project did not reopen the editor for it')),
    ed.evaluate(p => { openProjectFrom('server', p); }, PROJECT),
  ]);
  await until(ed, () => typeof engineReady !== 'undefined' && engineReady && typeof PROJ !== 'undefined' &&
                        PROJ.name !== '' && UTF8ToString(Module._bliss_scene_name()) === 'All rooms',
              null, 'the reopened editor to open the project and its rooms scene', 120000);
  const e1 = await ed.evaluate(census);
  await checkWorld(e1, 'editor');
  ok(`editor: booted with ${JSON.stringify(small)}, reopened as ?project= with caps (strings ${e1.caps.strings}, ` +
     `colliders ${e1.caps.colliders}) and heaps (sim ${e1.simMB} MB); ${e1.objects} objects, ${e1.strings} strings, ` +
     `${e1.colliders} colliders, ${e1.linked} references`);

  const real = errors.filter(e => !e.includes('favicon') && !e.includes('Failed to load resource'));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no console/page errors');
  console.log('E2E SCENE CAPACITY: ALL PASS');
  await browser.close();
})();
