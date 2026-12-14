// E2E: Phase 3 slice 2 — data-driven scenes + .bsb pipeline (served mode).
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');

const { login } = require('./lib/login.js');
const { gridScene } = require('./lib/fixture_scene.js');
(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text() + ' @' + (m.location() ? m.location().url : '?')); });
  page.on('requestfailed', r => errors.push('reqfail: ' + r.url()));
  page.on('response', r => { if (r.status() >= 400) errors.push('http' + r.status() + ': ' + r.url()); });

  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);

  await login(page.context().request);
  await page.goto(BASE + '/editor.html?home=0');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
                                   (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(), null, { timeout: 20000 });
  await page.waitForTimeout(800);

  // The fixture, built here: the editor boots onto an empty scene, so a suite
  // that wants content makes it — 16 groups of 64 mesh objects with colliders,
  // two model names, round robin.
  const GROUPS = 16, PER = 64, EXPECT = 2 + GROUPS * (1 + PER);
  const fx = await gridScene(page, { name: 'Grid', groups: GROUPS, perGroup: PER,
                                     meshes: ['crate', 'pillar'], collider: true, spacing: 4 });
  const T = fx.kids[0][0];           // the object every step below edits
  await page.waitForTimeout(300);

  // 1. names come from C++ — groups are plain objects, mesh identity is the
  // MeshRenderer "mesh" string field
  const boot = await page.evaluate(([g0, t]) => {
    const mr = GAME_COMPONENTS.find(c => c.name === 'MeshRenderer');
    return {
      count: Module._bliss_object_count(),
      scene: UTF8ToString(Module._bliss_scene_name()),
      g0: UTF8ToString(Module._bliss_object_name(g0)),
      mesh0: UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(mr.id, t, 0))),
      treeFirst: document.querySelector(`#tn-${g0} .nm`).textContent,
    };
  }, [fx.roots[0], T]);
  if (boot.count !== EXPECT) fail('fixture counts ' + JSON.stringify(boot));
  if (boot.scene !== 'Grid' || boot.g0 !== 'Group 1' || boot.mesh0 !== 'crate')
    fail('names/mesh from C++ wrong: ' + JSON.stringify(boot));
  if (boot.treeFirst !== 'Group 1') fail('tree root label: ' + boot.treeFirst);
  ok(`fixture scene: ${boot.count} objects in "${boot.scene}", group0 "${boot.g0}" mesh "${boot.mesh0}"`);

  // 2. edit: rename scene + object, tweak a reflected field, then save to server
  await page.evaluate(t => {
    Module.ccall('bliss_set_scene_name', null, ['string'], ['Pipeline Test']);
    sceneName = UTF8ToString(Module._bliss_scene_name());
    Module.ccall('bliss_object_set_name', null, ['string', 'number'], ['Test Crate', t]);
    const col = GAME_COMPONENTS.find(c => c.name === 'Collider');
    Module._bliss_comp_set(col.id, t, 0, 7700);           // radius 7.7
    readStructure();
    return saveSceneToServer();
  }, T);
  await page.waitForTimeout(600);
  const list1 = await (await page.context().request.get(BASE + '/api/scenes')).json();
  if (!list1.includes('pipeline_test.bscene')) fail('server save missing: ' + list1);
  const xml = await (await page.context().request.get(BASE + '/api/scenes/pipeline_test.bscene')).text();
  if (!xml.includes('format="3"') || !xml.includes('<o name="Group 1"') ||
      !xml.includes('<c n="Collider"') || !xml.includes('mesh="crate"') ||
      !xml.includes('Test Crate')) fail('XML v3 shape wrong:\n' + xml.slice(0, 600));
  ok('XML format-3 saved to server (topology + names + mesh names present)');

  // 3. mutate live state, then load the scene back — must restore
  await page.evaluate(t => {
    const col = GAME_COMPONENTS.find(c => c.name === 'Collider');
    Module._bliss_comp_set(col.id, t, 0, 1200);
    Module.ccall('bliss_object_set_name', null, ['string', 'number'], ['Clobbered', t]);
    return loadServerScene('pipeline_test.bscene');
  }, T);
  await page.waitForTimeout(600);
  const after = await page.evaluate(t => {
    const col = GAME_COMPONENTS.find(c => c.name === 'Collider');
    return {
      scene: UTF8ToString(Module._bliss_scene_name()),
      count: Module._bliss_object_count(),
      nameT: UTF8ToString(Module._bliss_object_name(t)),
      radiusT: Module._bliss_comp_get(col.id, t, 0),
      treeT: document.querySelector(`#tn-${t} .nm`).textContent,
    };
  }, T);
  if (after.scene !== 'Pipeline Test' || after.count !== EXPECT) fail('XML reload: ' + JSON.stringify(after));
  if (after.nameT !== 'Test Crate' || after.radiusT !== 7700 || after.treeT !== 'Test Crate')
    fail('XML reload state: ' + JSON.stringify(after));
  ok(`XML load rebuilds topology: "${after.nameT}" radius ${after.radiusT}`);

  // 4. compile on server (headless node engine) → .bsb appears
  const comp = await page.evaluate(async () => {
    const j = await (await fetch('/api/compile', {
      method: 'POST', body: JSON.stringify({ scene: 'pipeline_test.bscene' }) })).json();
    return j;
  });
  if (!comp.ok) fail('server compile: ' + JSON.stringify(comp).slice(0, 800));
  if (comp.bytes < 10000) fail('bsb suspiciously small: ' + comp.bytes);
  ok(`server compile: ${comp.out} (${comp.bytes} bytes) — ` + comp.log.trim().split('\n').pop());

  // 5. clobber again, load the BINARY — must restore identically
  await gridScene(page, { name: 'Clobber', groups: 1, perGroup: 3 });
  await page.evaluate(() => loadServerScene('pipeline_test.bsb'));
  await page.waitForTimeout(600);
  const bin = await page.evaluate(([t, g1]) => {
    const col = GAME_COMPONENTS.find(c => c.name === 'Collider');
    const mr = GAME_COMPONENTS.find(c => c.name === 'MeshRenderer');
    const k1 = Module._bliss_object_first_child(g1);
    return {
      scene: UTF8ToString(Module._bliss_scene_name()),
      count: Module._bliss_object_count(),
      nameT: UTF8ToString(Module._bliss_object_name(t)),
      radiusT: Module._bliss_comp_get(col.id, t, 0),
      mesh1: k1 >= 0 ? UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(mr.id, k1, 0))) : '',
      activeT: Module._bliss_object_active_world(t),
    };
  }, [T, fx.roots[1]]);
  if (bin.scene !== 'Pipeline Test' || bin.count !== EXPECT || bin.nameT !== 'Test Crate' ||
      bin.radiusT !== 7700 || bin.mesh1 !== 'pillar' || bin.activeT !== 1)
    fail('.bsb load: ' + JSON.stringify(bin));
  ok(`.bsb binary load: "${bin.nameT}" radius ${bin.radiusT}, group1 mesh "${bin.mesh1}"`);

  // 6. sim still runs and renders after all the reloads
  const sim = await page.evaluate(async () => {
    const h0 = Module._bliss_state_hash_lo();
    await new Promise(r => setTimeout(r, 700));
    return {
      changed: Module._bliss_state_hash_lo() !== h0,
      drawn: Module._bliss_rendered_instances(),
      sprites: Module._bliss_render_sprite_count(),
    };
  });
  if (!sim.changed) fail('sim hash frozen after reloads');
  if (sim.drawn === 0) fail('nothing rendering');
  ok(`sim ticking (hash advancing), ${sim.drawn} meshes drawn`);

  // 7. rename via inspector input still works (UI path)
  await page.evaluate(t => { Module._bliss_select_single(t); pollSelection(true); }, T);
  await page.fill('#f-name', 'Renamed Crate');
  await page.press('#f-name', 'Enter');
  const renamed = await page.evaluate(t => UTF8ToString(Module._bliss_object_name(t)), T);
  if (renamed !== 'Renamed Crate') fail('inspector rename: ' + renamed);
  ok('inspector rename lands in C++');

  const realErrors = errors.filter(e => !e.includes('favicon'));
  if (realErrors.length) fail('page errors:\n' + realErrors.join('\n'));
  console.log('E2E scene pipeline: ALL PASS');
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.message); process.exit(1); });
