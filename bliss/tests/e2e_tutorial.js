// E2E: THE TUTORIAL — validates every step of "Your First Scene" in order and
// captures the screenshots the documentation site embeds.
//
//   1. create a project            2. import a model
//   3. make a Collection           4. create a scene
//   5. add the Collection          6. sky + light
//   7. play in the editor          8. build the game
//   9. open the built page
// Untracked by default; BLISS_DOC_SHOTS=1 aims this at docs/site/img when the
// documentation images are actually meant to be refreshed. See tests/lib/env.js.
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const { BASE, SHOT_DIR } = require('./lib/env.js');

const { login } = require('./lib/login.js');
const IMG = SHOT_DIR;
fs.mkdirSync(IMG, { recursive: true });
const PROJECT = 'my-first-game';
const MODEL = path.join(__dirname, 'fixtures', 'assets', 'crate.glb');

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  // An explicit CONTEXT: step 9 opens the built game, and that page must share
  // this login's cookie jar (/api/dist/ is behind the project's ownership check).
  const ctx = await browser.newContext({ viewport: { width: 1600, height: 950 } });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));

  const fail = m => { console.error('FAIL: ' + m); process.exit(1); };
  const ok = m => console.log('  ok — ' + m);
  const shot = async (name, opts) => page.screenshot({ path: path.join(IMG, name), ...opts });
  const api = page.context().request;

  await login(api);
  await api.delete(BASE + '/api/projects/' + PROJECT).catch(() => {});
  await page.goto(BASE + '/editor.html?home=0');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
    (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(),
    null, { timeout: 20000 });
  await page.waitForTimeout(900);

  // ---- 1. create a project --------------------------------------------------
  await page.evaluate(() => showHome());
  await page.waitForTimeout(400);
  await page.fill('#home-newname', PROJECT);
  await shot('00-home.png');
  await page.click('#home-create');
  await page.waitForFunction(n => PROJ.name === n, PROJECT, { timeout: 20000 });
  await page.waitForTimeout(300);
  const p1 = await page.evaluate(() => ({
    proj: PROJ.name, scene: UTF8ToString(Module._bliss_scene_name()),
    count: Module._bliss_object_count(),
    brand: document.querySelector('#menubar .brand').textContent,
  }));
  if (p1.proj !== PROJECT || p1.count !== 2)   // 2 cameras, no root object
    fail('project create: ' + JSON.stringify(p1));
  if (!p1.brand.includes(PROJECT)) fail('brand missing project');
  await page.evaluate(() => { $('m-file').querySelector('.dropdown').style.display = 'block'; });
  await shot('01-new-project.png');
  await page.evaluate(() => { $('m-file').querySelector('.dropdown').style.display = ''; });
  ok(`project "${p1.proj}" created, empty scene "${p1.scene}" (${p1.count} objects)`);

  // ---- 2. import a model ------------------------------------------------------
  // Assets ▸ Import Model…: the file picker is the hidden input behind the button.
  const [chooser] = await Promise.all([
    page.waitForEvent('filechooser'),
    page.click('#import-mesh-btn'),
  ]);
  await chooser.setFiles(MODEL);
  await page.waitForFunction(() => assetItems.some(a => a.type === 'model3d' &&
    a.name === 'crate' && a.origin === 'project'), null, { timeout: 60000 })
    .catch(() => fail('the imported model never became a project asset'));
  await page.evaluate(() => {
    const a = assetItems.find(x => x.type === 'model3d' && x.name === 'crate');
    currentFolder = a.folder; buildAssets();
  });
  await page.waitForTimeout(300);
  await shot('02-assets.png');
  ok('Import Model… compiled crate.glb into the project; "crate" is a project model');

  // ---- 3. make a Collection ----------------------------------------------------
  // An object drawing the model, a Collider from Add Engine Component, saved out.
  const colInfo = await page.evaluate(async () => {
    addMeshObject('crate');
    const e = [...Array(COUNT).keys()].find(i => names[i] === 'Crate');
    if (e === undefined) return { error: 'no Crate object' };
    Module._bliss_select_single(e); pollSelection(true); buildInspector();
    const col = compId('Collider');
    editOps('Add Collider', [{ op: 'component.attach', id: e, type: 'Collider' },
                             { op: 'component.set', id: e, type: 'Collider', fields: { radius: 1.2 } }], 'all');
    const c = collectionXmlFromSelection();
    const j = await (await fetch('/api/collections/crate.bcol' + projQ(),
                                 { method: 'PUT', body: c.xml })).json();
    addCollectionAsset('Crate', c.xml);
    return { saved: j.ok, mesh: c.xml.includes('mesh="crate"'), collider: c.xml.includes('<c n="Collider"'),
             hasCol: Module._bliss_comp_has(col, e) };
  });
  if (colInfo.error || !colInfo.saved || !colInfo.mesh || !colInfo.collider)
    fail('collection: ' + JSON.stringify(colInfo));
  await page.waitForTimeout(300);
  await shot('03-collection.png');
  ok('Collection "Crate" saved (the model + a Collider)');

  // ---- 4. create a scene ----------------------------------------------------
  await page.evaluate(() => newEmptyScene('Courtyard'));
  await page.waitForTimeout(400);
  const s4 = await page.evaluate(() => ({
    scene: UTF8ToString(Module._bliss_scene_name()), count: Module._bliss_object_count() }));
  if (s4.scene !== 'Courtyard' || s4.count !== 2) fail('new scene: ' + JSON.stringify(s4));
  await shot('04-new-scene.png');
  ok(`scene "${s4.scene}" created (empty: ${s4.count} objects)`);

  // ---- 5. add the Collection to the scene, three times ----------------------
  await page.evaluate(() => {
    const a = assetItems.find(x => x.type === 'collection' && x.name === 'Crate');
    instantiateCollection(a.xml, -6, 0);
    instantiateCollection(a.xml, 0, 0);
    instantiateCollection(a.xml, 6, 0);
  });
  await page.waitForTimeout(500);
  const s5 = await page.evaluate(() => {
    const mr = compId('MeshRenderer'), col = compId('Collider');
    const crates = [...Array(COUNT).keys()].filter(i => Module._bliss_object_alive(i) &&
      Module._bliss_comp_has(mr, i) && tableStr(Module._bliss_comp_get(mr, i, 0)) === 'crate');
    return { crates: crates.length, colliders: crates.filter(i => Module._bliss_comp_has(col, i)).length };
  });
  if (s5.crates !== 3 || s5.colliders !== 3) fail('collection instantiate: ' + JSON.stringify(s5));
  await shot('05-add-collection.png');
  ok('Collection placed three times: three crates, each with its Collider');

  // ---- 6. sky + light ----------------------------------------------------------
  await page.evaluate(() => {
    applySkyPreset(assetItems.find(a => a.type === 'sky' && a.name === 'Dusk'));
    addLightToScene();
  });
  await page.waitForTimeout(500);
  const s6 = await page.evaluate(() => {
    pollEnvironment();
    const sun = [...Array(COUNT).keys()].find(e => names[e] === 'Sun' && kinds[e] === 0);
    return { sky: ENV.sky, lightCol: ENV.lightCol, sun: sun !== undefined };
  });
  if (!s6.sun || Math.abs(s6.sky[2] - 0.09) > 0.001 || s6.lightCol[0] <= 1.0)
    fail('sky/light: ' + JSON.stringify(s6));
  await page.evaluate(() => {
    const sun = [...Array(COUNT).keys()].find(e => names[e] === 'Sun');
    Module._bliss_select_single(sun); pollSelection(true);
  });
  await page.waitForTimeout(400);
  await shot('06-skybox-light.png');
  ok('Environment ("Dusk" sky) set + Light "Sun" added and feeding the renderer');

  await page.evaluate(() => saveSceneToServer());
  await page.waitForTimeout(500);

  // ---- 7. play in the editor ----------------------------------------------------
  // With no game code the scene plays in the viewer: the camera orbits and zooms,
  // nothing moves by itself. Stop restores the snapshot exactly.
  const before = await page.evaluate(() => Module._bliss_current_tick());
  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_play_mode() === 1, null, { timeout: 10000 });
  await page.mouse.move(800, 475);
  await page.mouse.wheel(0, -400);
  await page.waitForTimeout(1500);
  await shot('07-play-mode.png');
  const ticked = await page.evaluate(() => Module._bliss_current_tick());
  if (ticked <= before) fail('play mode did not run the simulation');
  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_play_mode() === 0, null, { timeout: 10000 });
  const restored = await page.evaluate(() => {
    const mr = compId('MeshRenderer');
    return [...Array(COUNT).keys()].filter(i => Module._bliss_object_alive(i) &&
      Module._bliss_comp_has(mr, i) && tableStr(Module._bliss_comp_get(mr, i, 0)) === 'crate').length;
  });
  if (restored !== 3) fail('Stop did not restore the scene: ' + restored + ' crates');
  ok(`play mode ran the sim (${ticked - before} ticks); Stop restored the scene`);

  // ---- 8. build the game ----------------------------------------------------
  const build = await page.evaluate(async () => {
    await saveSceneToServer();
    return (await fetch('/api/build', { method: 'POST',
      body: JSON.stringify({ scene: 'courtyard.bscene', project: PROJ.name }) })).json();
  });
  if (!build.ok) fail('build: ' + JSON.stringify(build).slice(0, 900));
  if (build.bytes < 500000) fail('built game suspiciously small: ' + build.bytes);
  await page.evaluate(u => clog('build ok → ' + u + ' — host this single file anywhere'), build.url);
  await page.evaluate(() => { document.querySelector('#tabs button[data-tab="tab-console"]')?.click(); });
  await page.waitForTimeout(300);
  await shot('08-build.png');
  ok(`built standalone game: ${build.out} (${(build.bytes / 1024 / 1024).toFixed(1)} MB)`);

  // ---- 9. the built page boots the scene ------------------------------------
  const gamePage = await ctx.newPage();
  await gamePage.setViewportSize({ width: 1280, height: 800 });
  gamePage.on('pageerror', e => errors.push('game: ' + e.message));
  await gamePage.goto(BASE + build.url);
  await gamePage.waitForFunction(() => window.Module && Module._bliss_play_mode &&
    Module._bliss_play_mode() === 1, null, { timeout: 20000 });
  await gamePage.waitForTimeout(1200);
  const g9 = await gamePage.evaluate(() => ({
    gamemode: document.body.classList.contains('gamemode'),
    scene: UTF8ToString(Module._bliss_scene_name()),
    drawn: Module._bliss_rendered_instances(),
    panelsHidden: getComputedStyle(document.querySelector('.panel')).display === 'none',
  }));
  if (!g9.gamemode || g9.scene !== 'Courtyard' || g9.drawn < 3 || !g9.panelsHidden)
    fail('built game boot: ' + JSON.stringify(g9));
  await gamePage.screenshot({ path: path.join(IMG, '09-standalone-game.png') });
  ok(`standalone game boots "${g9.scene}" in game mode, drawing ${g9.drawn} meshes`);

  await api.delete(BASE + '/api/projects/' + PROJECT).catch(() => {});
  const real = errors.filter(e => !e.includes('favicon'));
  if (real.length) fail('page errors:\n' + real.join('\n'));
  console.log('E2E tutorial: ALL 9 STEPS PASS — screenshots in ' + IMG);
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
