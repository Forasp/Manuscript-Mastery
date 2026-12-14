// E2E: editor UX round — menu placement, Project Settings, leaving and reopening
// a project, asset placement by drag/click into tree, viewport, and inspector.
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const { BASE, shotPath } = require('./lib/env.js');

const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { gridScene } = require('./lib/fixture_scene.js');

// the asset-placement steps need models: a scratch copy of the fixture project has two
sweepScratch();
const scratch = cloneProject('sample', 'ux');
process.on('exit', () => scratch.cleanup());

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1600, height: 950 } });
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const fail = m => { console.error('FAIL: ' + m); process.exit(1); };
  const ok = m => console.log('  ok — ' + m);

  await login(page.context().request);
  await page.goto(BASE + '/editor.html?home=0');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
                                   (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(), null, { timeout: 20000 });
  await page.waitForTimeout(900);

  // ---- 1. menu placement ----------------------------------------------------
  // No "new demo scene" item in any menu: an editor for any genre does not offer
  // to fill your scene with one game's content. A fresh scene comes from File ▸
  // New Scene, and it is empty.
  //
  // BE-36: the tutorial and the manual are HELP, not File. File holds file
  // operations — including opening and closing the project, which is what
  // File holds in every editor — and nothing else. About moved with them.
  const menus = await page.evaluate(() => {
    const at = act => {
      const el = document.querySelector(`.menu [data-act="${act}"]`);
      return el ? el.closest('.menu').id : null;
    };
    return {
      anyHasDemo: !!document.querySelector('.menu [data-act="new"]'),
      fileHasControls: !!$('m-file').querySelector('[data-act="controls"]'),
      testingHasSolo: !!$('m-testing').querySelector('[data-act="netsolo"]'),
      projHasControls: !!$('m-project').querySelector('[data-act="controls"]'),
      projHasSettings: !!$('m-project').querySelector('[data-act="projsettings"]'),
      helpExists: !!$('m-help'),
      docsIn: at('docs'), tutorialIn: at('tutorial'), aboutIn: at('about'),
      closeIn: at('closeproj'), homeIn: at('home'),
      // File must hold ONLY file/project operations after the move
      fileActs: [...$('m-file').querySelectorAll('button[data-act]')]
                  .map(b => b.dataset.act),
    };
  });
  if (menus.anyHasDemo || menus.fileHasControls) fail('File menu not cleaned: ' + JSON.stringify(menus));
  if (!menus.testingHasSolo) fail('Testing menu incomplete');
  if (!menus.projHasControls || !menus.projHasSettings) fail('Project menu incomplete');
  if (!menus.helpExists) fail('no Help menu');
  if (menus.docsIn !== 'm-help' || menus.tutorialIn !== 'm-help' || menus.aboutIn !== 'm-help')
    fail('Documentation/Tutorial/About are not under Help: ' + JSON.stringify(menus));
  // BE-35: there IS a way out of a project, and it is where File keeps it
  if (menus.closeIn !== 'm-file' || menus.homeIn !== 'm-file')
    fail('no Close Project / Projects… under File: ' + JSON.stringify(menus));
  const FILE_OPS = new Set(['home', 'closeproj', 'newscene', 'open', 'save', 'compile',
                            'srvsave', 'srvcompile', 'scenenew', 'scenerename',
                            'scenedelete', 'publish', 'build']);
  const strays = menus.fileActs.filter(a => !FILE_OPS.has(a));
  if (strays.length) fail('non-file items left in File: ' + strays.join(', '));
  ok('menus: no demo scene anywhere, Solo under Testing, Controls+Settings under Project, ' +
     'Tutorial/Documentation/About under Help, Close Project under File, File otherwise pure');

  // ---- 2. project settings dialog + persistence -----------------------------
  await page.evaluate(async () => {
    await fetch('/api/projects', { method: 'POST', body: JSON.stringify({ name: 'ux-test' }) });
    await openProjectFrom('server', 'ux-test');
    newEmptyScene('Main');
  });
  await page.waitForTimeout(600);
  await page.evaluate(async () => { await saveSceneToServer(); });   // Main scene
  await page.waitForTimeout(400);
  await page.evaluate(() => openProjectSettings());
  await page.waitForTimeout(500);
  const dlgOpen = await page.evaluate(() => !$('proj-backdrop').hidden);
  if (!dlgOpen) fail('settings dialog did not open');
  await page.fill('#proj-title', 'UX Test Deluxe');
  await page.fill('#ph-sim', '128');
  await page.fill('#ph-asset', '256');
  const total = await page.evaluate(() => $('proj-total').textContent);
  if (!total.includes('832')) fail('heap total wrong: ' + total);   // 64+128+256+2·64+256
  await page.click('#proj-save');
  await page.waitForTimeout(500);
  const saved = await page.evaluate(async () => {
    const list = await (await fetch('/api/projects')).json();
    return list.find(p => p.name === 'ux-test');
  });
  if (!saved || saved.title !== 'UX Test Deluxe' || saved.heaps.sim !== 128 ||
      saved.default_scene !== 'main.bscene')
    fail('settings not persisted: ' + JSON.stringify(saved));
  ok(`settings persisted: title "${saved.title}", sim heap ${saved.heaps.sim} MB, start ${saved.default_scene}`);

  // over-cap rejection
  await page.evaluate(() => openProjectSettings());
  await page.waitForTimeout(300);
  await page.fill('#ph-asset', '2048');
  const overcap = await page.evaluate(() => ({
    disabled: $('proj-save').disabled, bad: $('proj-total').classList.contains('bad') }));
  if (!overcap.disabled || !overcap.bad) fail('2GB cap not enforced in dialog');
  await page.click('#proj-cancel');
  ok('2 GB heap cap enforced in the dialog');

  // ---- 3. build honors settings --------------------------------------------
  const build = await page.evaluate(async () => {
    const j = await (await fetch('/api/build', {
      method: 'POST', body: JSON.stringify({ project: 'ux-test' }) })).json();  // no scene → default_scene
    return j;
  });
  if (!build.ok) fail('build: ' + JSON.stringify(build).slice(0, 500));
  const html = fs.readFileSync(
    path.join(require('../tools/projects_dir.js').projectDir('ux-test', 'dist'), build.out), 'utf8');
  if (!html.includes('"sim": 128') && !html.includes('"sim":128')) fail('build missing heap config');
  if (!html.includes('UX Test Deluxe')) fail('build missing project title');
  ok(`build honors settings (default scene, title, heaps) → ${build.out}`);

  // ---- 3b. leaving a project (BE-35) ----------------------------------------
  // Until this existed the only way out of an open project was closing the tab.
  // Three things have to hold, and each of them is a way this can be got wrong:
  // unsaved work is not discarded silently; the editor LANDS on the picker
  // rather than on the project it just left; and a project opens again
  // afterwards — the asset browser especially, whose shared sprite and clip
  // rows loadProjectAssets OVERWRITES in place rather than shadowing.
  const libBefore = await page.evaluate(() => assetItems
    .filter(a => a.origin === 'shared').map(a => a.type + ':' + a.name).sort().join(','));
  if (!libBefore) fail('no shared asset rows to begin with — nothing would be proved');

  // dirty scene + a dismissed confirm → the project must STAY open
  page.once('dialog', d => d.dismiss());
  const refused = await page.evaluate(async () => {
    addCameraToScene();                       // any edit at all
    if (!SCENE.dirty) return 'an edit did not mark the scene dirty';
    await closeProject();
    return PROJ.name === 'ux-test' && $('home').hidden
      ? '' : 'a refused close discarded the project anyway';
  });
  if (refused) fail(refused);
  ok('unsaved changes are asked about, and declining keeps the project open');

  await page.evaluate(async () => { await saveSceneToServer(); });
  await page.waitForTimeout(400);
  const closed = await page.evaluate(async () => {
    await closeProject();                     // clean now: no dialog expected
    return { proj: PROJ.name, home: !$('home').hidden, scene: sceneName,
             dirty: SCENE.dirty, srvScenes: $('srv-scenes').innerHTML.trim(),
             objects: Module._bliss_object_count(),
             projectRows: assetItems.filter(a => a.origin === 'project').length,
             shared: assetItems.filter(a => a.origin === 'shared')
                       .map(a => a.type + ':' + a.name).sort().join(',') };
  });
  if (closed.proj !== null || !closed.home)
    fail('close did not land on the picker: ' + JSON.stringify(closed));
  if (closed.dirty) fail('the scene the editor closed onto is already dirty');
  if (closed.srvScenes) fail("the closed project's scene list survived: " + closed.srvScenes);
  if (closed.projectRows) fail(`${closed.projectRows} project asset rows survived the close`);
  if (closed.shared !== libBefore) fail('the shared asset library did not survive the close');
  await page.screenshot({ path: shotPath('ux-close-project.png') });
  ok(`closed → picker, empty scene "${closed.scene}" (${closed.objects} objects), ` +
     'asset browser back to the shared library');

  // and it opens again — the half that a close leaving stale state breaks
  const reopened = await page.evaluate(async () => {
    await openProjectFrom('server', 'ux-test');
    const seen = new Set(), dupes = [];
    for (const a of assetItems) {
      const k = a.type + ':' + a.name;
      if (seen.has(k)) dupes.push(k);
      seen.add(k);
    }
    return { proj: PROJ.name, home: !$('home').hidden, dupes,
             shared: assetItems.filter(a => a.origin === 'shared')
                       .map(a => a.type + ':' + a.name).sort().join(',') };
  });
  if (reopened.proj !== 'ux-test' || reopened.home)
    fail('reopening a project after a close failed: ' + JSON.stringify(reopened));
  if (reopened.dupes.length) fail('duplicated asset rows after reopen: ' + reopened.dupes.join(', '));
  if (reopened.shared !== libBefore) fail('shared asset rows lost on reopen');
  ok('a project opens again after a close, with no lost or duplicated asset rows');

  // ---- 4. asset placement ---------------------------------------------------
  // A project with models (a scratch copy of the fixture project), and a scene
  // with objects to drop them on, built here — the editor boots onto nothing.
  await page.evaluate(async n => { await openProjectFrom('server', n); }, scratch.name);
  await page.waitForFunction(() => assetItems.some(a => a.type === 'model3d' && a.name === 'pillar'),
    null, { timeout: 20000 });
  const fx = await gridScene(page, { name: 'UX', groups: 1, perGroup: 4, mesh: 'crate' });
  await page.waitForTimeout(400);

  // sky preset click — the preset lands on whatever object carries the
  // Environment component (created on demand; there is no root entity 0)
  const sky = await page.evaluate(() => {
    const a = assetItems.find(x => x.type === 'sky' && x.name === 'Dusk');
    applySkyPreset(a);
    const env = GAME_COMPONENTS.find(c => c.name === 'Environment');
    if (Module._bliss_comp_count(env.id) < 1) return -1;
    const e = Module._bliss_comp_instance_entity(env.id, 0);
    return Module._bliss_comp_get(env.id, e, 2);
  });
  if (sky !== 90) fail('sky preset not applied: ' + sky);
  ok('sky preset asset applies the Environment');

  // script drop onto an object (tree/inspector path): a script asset names the
  // component types it registers; dropping it attaches them and switches them on.
  // The fixture game's TestFlow stands in (an engine built with -DBLISS_TEST_FIXTURES=ON).
  const scriptDrop = await page.evaluate(e => {
    const folder = (assetFolders.find(f => f.name === 'Scripts') || {}).id;
    addAsset('e2e_flow.cpp', 'script', { code: 'd.name = "TestFlow";\n' }, folder);
    const a = assetItems.find(x => x.type === 'script' && x.name === 'e2e_flow.cpp');
    applyAssetToEntity(a.id, e);
    const t = GAME_COMPONENTS.find(c => c.name === 'TestFlow');
    if (!t) return -2;
    if (!Module._bliss_comp_has(t.id, e)) return -1;
    return Module._bliss_comp_get(t.id, e, 0);
  }, fx.kids[0][0]);
  if (scriptDrop === -2) fail('no TestFlow: run against an engine built with -DBLISS_TEST_FIXTURES=ON');
  if (scriptDrop !== 1000) fail('script drop did not enable TestFlow: ' + scriptDrop);
  ok('script asset dropped on an object attaches and enables its component');

  // mesh drop into the viewport → a NEW object drawing it at the ray/plane point
  const firstMesh = `e => tableStr(Module._bliss_comp_get(compId('MeshRenderer'), e, 0))`;
  const before = await page.evaluate(() => Module._bliss_object_count());
  const vp = await page.evaluate(fm => {
    const meshOf = eval(fm);
    const a = assetItems.find(x => x.type === 'model3d' && x.name === 'pillar');
    applyAssetToViewport(a.id, 800, 500);               // mid-viewport
    let last = -1;
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Pillar') last = e;
    return { count: Module._bliss_object_count(), ent: last,
             mesh: last >= 0 ? meshOf(last) : '' };
  }, firstMesh);
  if (vp.count !== before + 1 || vp.ent < 0 || vp.mesh !== 'pillar')
    fail('viewport mesh drop: ' + JSON.stringify({ before, vp }));
  ok(`viewport drop placed "Pillar" drawing mesh "${vp.mesh}"`);

  // REAL DOM drag-drop onto a scene-graph node (mesh → that object's model)
  const domDrop = await page.evaluate(([e, fm]) => {
    const meshOf = eval(fm);
    const a = assetItems.find(x => x.type === 'model3d' && x.name === 'crate');
    const node = document.querySelector(`#tn-${e}`);
    const dt = new DataTransfer();
    dt.setData('text/bliss-asset', a.id);
    node.dispatchEvent(new DragEvent('dragover', { dataTransfer: dt, bubbles: true, cancelable: true }));
    node.dispatchEvent(new DragEvent('drop', { dataTransfer: dt, bubbles: true, cancelable: true }));
    return meshOf(e);
  }, [vp.ent, firstMesh]);
  if (domDrop !== 'crate') fail('tree DOM drop failed: ' + domDrop);
  ok('drag-drop onto a scene-graph node assigns the model');

  if (errors.filter(e => !e.includes('favicon')).length)
    fail('page errors:\n' + errors.join('\n'));
  console.log('E2E ux: ALL PASS');
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
