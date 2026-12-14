// E2E: the ARTIST loop, end to end, WITHOUT touching code.
//
// Open the project → open a level → pick a group of objects → drag a model out
// of the Assets browser onto it to swap their model → Save to Project → Publish
// → and the published scene the game loads carries the new mesh.
//
// The acceptance bar: "If an artist wants to swap out models in a level, they
// should also be able to do that without touching code."
//
// The scene source is restored at the end, so a pass leaves the tree clean.
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

// Work on a COPY of the fixture project: an interrupted run must never leave
// edits in anything committed (see tests/lib/scratch_project.js).
sweepScratch();
const scratch = cloneProject('sample', 'artist');
const PROJECT = scratch.name;
process.on('exit', () => scratch.cleanup());

const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const SCENE = 'courtyard.bscene';

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  const api = page.context().request;
  await login(api);

  const sceneUrl = `${BASE}/api/scenes/${SCENE}?project=${PROJECT}`;
  const ORIGINAL = await (await api.get(sceneUrl)).text();
  const restore = async () => {
    await api.put(sceneUrl, { data: ORIGINAL,
                              headers: { 'content-type': 'application/xml' } });
    await api.post(BASE + '/api/publish', { data: { project: PROJECT } });
  };
  const fail = async msg => {
    await restore().catch(() => {});
    console.error('FAIL: ' + msg);
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);

  // ---- 1. open the project and the level -----------------------------------
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await page.waitForFunction(n => typeof PROJ !== 'undefined' &&
    PROJ.name === n && engineReady, PROJECT, { timeout: 30000 });
  await page.click('#m-file > button');
  await page.click(`[data-srvscene="${SCENE}"]`);
  await page.waitForFunction(() =>
    UTF8ToString(Module._bliss_scene_name()) === 'Courtyard',
    null, { timeout: 20000 });
  await page.waitForTimeout(400);
  ok(`project "${PROJECT}" open, level "Courtyard" loaded`);

  // ---- 1a. the asset browser is ENGINE furniture, not one game's --------
  // The mesh folder was once named with one game's noun, and four places looked
  // it up by that literal name — so every project, in every genre, was shown
  // it. docs/decisions.md ▸ THE ENGINE/GAME LINE: the engine may not name one
  // game's content.
  // Collections are checked here too because they are a first-class project
  // folder (projects/*/collections) and the browser has to offer one even when
  // the project has none yet — otherwise there is nowhere to save the first.
  await page.waitForFunction(() =>
    assetItems.some(a => a.type === 'model3d'), null, { timeout: 20000 })
    .catch(async () => await fail('no mesh assets ever reached the browser'));
  const shelf = await page.evaluate(() => {
    const folderName = id => (assetFolders.find(f => f.id === id) || {}).name;
    return {
      folders: assetFolders.map(f => f.name),
      meshHomes: [...new Set(assetItems.filter(a => a.type === 'model3d')
                                       .map(a => folderName(a.folder)))],
      // an empty folder must SAY it is empty rather than render blank
      emptyNote: (() => {
        const col = assetFolders.find(f => f.name === 'Collections');
        if (!col) return null;
        currentFolder = col.id; buildAssets();
        const el = document.querySelector('#assets-grid .assets-empty');
        currentFolder = null; buildAssets();
        return el ? el.textContent.trim() : '';
      })(),
    };
  });
  if (shelf.folders.some(n => !['Meshes', 'Environment', 'Scripts', 'Collections', 'Materials', 'Effects', 'Sprites', 'Audio'].includes(n)))
    await fail('the asset browser still seeds a game-specific folder: ' +
               JSON.stringify(shelf.folders));
  if (!shelf.folders.includes('Meshes'))
    await fail('no "Meshes" folder in the asset browser: ' + JSON.stringify(shelf.folders));
  if (shelf.meshHomes.length !== 1 || shelf.meshHomes[0] !== 'Meshes')
    await fail('mesh assets are filed outside Meshes: ' + JSON.stringify(shelf.meshHomes));
  if (!shelf.folders.includes('Collections'))
    await fail('the browser offers no Collections folder: ' + JSON.stringify(shelf.folders));
  if (shelf.emptyNote === null || (shelf.emptyNote !== '' && !/collection/i.test(shelf.emptyNote)))
    await fail('an empty Collections folder says nothing useful: ' + JSON.stringify(shelf.emptyNote));
  ok(`asset browser folders are game-neutral (${shelf.folders.join(' / ')}), ` +
     `meshes live in Meshes, Collections is present and explains itself when empty`);

  // ---- 1b. the library's SPRITES and CLIPS are reachable (BE-7) ------------
  // They ship with the engine and are resolved by name at runtime, but until
  // /api/sprites and /api/audio existed nothing LISTED them, so the browser
  // had no row to drag and the only sprite an artist could reach was one they
  // had imported themselves. Assert the listing, the row, and that dropping
  // one lands the component it implies — the same three things that make a
  // mesh usable.
  // loadServerAssets() is fired at boot and not awaited by anything, so the
  // library rows can still be in flight when a project finishes opening.
  await page.waitForFunction(() =>
    assetItems.some(a => a.type === 'texture') &&
    assetItems.some(a => a.type === 'audio'), null, { timeout: 20000 })
    .catch(async () => await fail('the shared library never reached the asset browser'));
  for (const [url, kind] of [['/api/sprites', 'texture'], ['/api/audio', 'audio']]) {
    const listed = await (await api.get(BASE + url)).json();
    if (!Array.isArray(listed) || !listed.length)
      await fail(`${url} listed nothing — the shared library is not reachable`);
    const rows = await page.evaluate(([k, files]) => {
      const names = files.map(f => f.replace(/\.[^.]+$/, ''));
      const items = assetItems.filter(a => a.type === k && names.includes(a.name));
      if (!items.length) return { n: 0 };
      currentFolder = items[0].folder;
      buildAssets();
      const el = document.querySelector(`[data-asset="${items[0].id}"]`);
      return { n: items.length, id: items[0].id, name: items[0].name,
               origin: items[0].origin,
               draggable: !!el && el.getAttribute('draggable') === 'true' };
    }, [kind, listed]);
    if (rows.n !== listed.length)
      await fail(`${url} lists ${listed.length} files, the browser shows ${rows.n}`);
    if (!rows.draggable)
      await fail(`the "${rows.name}" row is not draggable — it cannot reach an object`);
    if (rows.origin !== 'shared')
      await fail(`"${rows.name}" is badged "${rows.origin}", not "shared"`);
    ok(`${url}: ${rows.n} ${kind} assets, draggable, badged as the shared library`);

    // Drop it on a real object and read the engine back. The type an asset
    // IMPLIES is the point — a sprite means SpriteRenderer, a clip means
    // AudioSource — so this asserts the drop path, not just the listing.
    const landed = await page.evaluate(([id, k]) => {
      const a = assetItems.find(x => x.id === id);
      const type = k === 'texture' ? 'SpriteRenderer' : 'AudioSource';
      const field = k === 'texture' ? 'sprite' : 'clip';
      const ent = names.findIndex((n, i) => n && kinds[i] === 1);
      applyAssetToEntity(id, ent);
      const c = COMPID[type];
      return { ent, has: Module._bliss_comp_has(c[0], ent),
               value: UTF8ToString(Module._bliss_table_str(
                 Module._bliss_comp_get(c[0], ent, c[1][field]))),
               want: a.name, type };
    }, [rows.id, kind]);
    if (landed.has !== 1 || landed.value !== landed.want)
      await fail(`dropping "${landed.want}" did not set ${landed.type} ` +
                 `(attached=${landed.has}, value="${landed.value}")`);
    ok(`dropping "${landed.want}" attaches ${landed.type} and points it at the asset`);
    await page.keyboard.press('Control+z');       // leave the scene as found
    await page.waitForTimeout(150);
  }

  // ---- 2. pick a group and a DIFFERENT model to put on it --------------------
  // the first child's mesh name stands for the group's
  const groupMesh = `g => { const mt = compId('MeshRenderer');
    for (const c of childrenOf[g] || []) if (Module._bliss_comp_has(mt, c))
      return tableStr(Module._bliss_comp_get(mt, c, 0));
    return ''; }`;
  const target = await page.evaluate(gm => {
    const groupMesh = eval(gm);
    for (let g = 0; g < COUNT; g++) {
      if (names[g] !== 'Props' || parents[g] >= 0) continue;
      const mesh = groupMesh(g);
      const swap = assetItems.find(a => a.type === 'model3d' && a.name !== mesh);
      if (mesh && swap)
        return { ent: g, name: names[g], mesh, asset: swap.id, assetName: swap.name,
                 kids: (childrenOf[g] || []).length };
    }
    return null;
  }, groupMesh);
  if (!target) await fail('no "Props" group with a mesh + a different model asset available');
  // how many objects already draw the target model — the published count must
  // grow by exactly the group's children, so the check can never be vacuous
  const baseline = await page.evaluate(name => {
    const mt = compId('MeshRenderer');
    let n = 0;
    for (let i = 0; i < Module._bliss_comp_count(mt); i++)
      if (tableStr(Module._bliss_comp_get(mt,
            Module._bliss_comp_instance_entity(mt, i), 0)) === name) ++n;
    return n;
  }, target.assetName);
  ok(`group "${target.name}" (${target.kids} objects) currently draws ` +
     `"${target.mesh}"; the artist wants "${target.assetName}"`);

  // ---- 3. select it, then DRAG the model asset out of the Assets browser ---
  // The asset tile is a real draggable element and the scene-graph node is a
  // real drop target: this is the artist's actual gesture, not an API call.
  await page.click(`#tn-${target.ent}`);
  await page.waitForTimeout(200);
  const inFolder = await page.evaluate(id => {
    const a = assetItems.find(x => x.id === id);
    currentFolder = a.folder;                 // browse to the model's folder
    buildAssets();
    return !!document.querySelector(`[data-asset="${id}"]`);
  }, target.asset);
  if (!inFolder) await fail('the model asset has no tile in the Assets browser');
  await page.dragAndDrop(`[data-asset="${target.asset}"]`, `#tn-${target.ent}`);
  await page.waitForTimeout(300);

  const after = await page.evaluate(([t, gm]) => {
    const groupMesh = eval(gm);
    const mt = compId('MeshRenderer');
    return { group: groupMesh(t.ent),
             perKid: (childrenOf[t.ent] || [])
               .filter(c => Module._bliss_comp_has(mt, c))
               .map(c => tableStr(Module._bliss_comp_get(mt, c, 0))) };
  }, [target, groupMesh]);
  if (after.group !== target.assetName)
    await fail(`drag-drop did not swap the model: MeshRenderer.mesh is "${after.group}"`);
  if (!after.perKid.length || after.perKid.some(m => m !== target.assetName))
    await fail('the swap did not reach every child: ' + JSON.stringify(after.perKid));
  ok(`Assets ▸ drag "${target.assetName}" onto "${target.name}" → ` +
     `MeshRenderer.mesh "${target.mesh}" → "${after.group}" on all ` +
     `${after.perKid.length} children`);

  // the inspector shows the field the drag wrote — the artist can verify and
  // hand-correct it without leaving the panel
  const shown = await page.evaluate(t => {
    const mt = compId('MeshRenderer');
    const kid = (childrenOf[t.ent] || []).find(c => Module._bliss_comp_has(mt, c));
    Module._bliss_select_single(kid); pollSelection(true);
    const inp = document.querySelector(`input.compstr[data-c="${mt}"][data-f="0"]`);
    return inp ? inp.value : null;
  }, target);
  if (shown !== target.assetName)
    await fail('the inspector does not show the new mesh: ' + shown);
  ok('the inspector\'s MeshRenderer.mesh field shows the new model (editable text)');

  // ---- 4. Save to Project --------------------------------------------------
  await page.click('#m-file > button');
  await page.click('#mi-srvsave');
  await page.waitForTimeout(900);
  const savedXml = await (await api.get(sceneUrl)).text();
  const savedCount = (savedXml.match(new RegExp(`mesh="${target.assetName}"`, 'g')) || []).length;
  if (savedCount < after.perKid.length)
    await fail(`saved .bscene carries ${savedCount} "${target.assetName}" meshes, ` +
               `expected ${after.perKid.length}`);
  ok(`File ▸ Save to Project wrote the swap into projects/${PROJECT}/scenes/${SCENE}`);

  // ---- 5. Publish, then read the PUBLISHED scene back ----------------------
  await page.click('#m-file > button');
  await page.click('#mi-publish');
  await page.waitForFunction(() =>
    document.getElementById('console-out').textContent.includes('play it'),
    null, { timeout: 60000 });
  ok('File ▸ Publish for Playtest republished the project');

  // Reload the published .bsb in a fresh engine (that is what the game
  // loads) and read the field back out of it.
  const gp = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  const gerrors = [];
  gp.on('pageerror', e => gerrors.push('pageerror: ' + e.message));
  await gp.goto(BASE + '/game.html');
  // the player page boots the project's start scene (published/index.json)
  await gp.waitForFunction(() => typeof inGame !== 'undefined' && inGame,
    null, { timeout: 30000 });
  await gp.waitForTimeout(500);
  const inGameMeshes = await gp.evaluate(name => {
    const mt = Module.ccall('bliss_comp_find', 'number', ['string'], ['MeshRenderer']);
    let hits = 0;
    for (let i = 0; i < Module._bliss_comp_count(mt); i++) {
      const e = Module._bliss_comp_instance_entity(mt, i);
      const s = UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(mt, e, 0)));
      if (s === name) ++hits;
    }
    return hits;
  }, target.assetName);
  if (inGameMeshes !== baseline + after.perKid.length)
    await fail(`the published scene carries ${inGameMeshes} "${target.assetName}" ` +
               `meshes, expected ${baseline} + ${after.perKid.length}`);
  ok(`/game.html plays "courtyard" with ${inGameMeshes} "${target.assetName}" ` +
     `meshes (was ${baseline}) — the artist's swap shipped, no code touched`);
  if (gerrors.length) await fail('game page errors:\n' + gerrors.join('\n'));
  await gp.close();

  // ---- 6. restore ----------------------------------------------------------
  await restore();
  const back = await (await api.get(sceneUrl)).text();
  if (back !== ORIGINAL) await fail('failed to restore the scene source');
  ok('scene source restored and republished');

  // ---- 7. a collection can be made from ANY object, and lands in Collections
  // Saving one used to require a plain parent object, so in a game whose
  // reusable pieces are meshes (a prop, a tree) there was nothing on screen you
  // were allowed to save, and the refusal read as user error. A collection is a subtree; any subtree will do.
  const col = await page.evaluate(() => {
    const mt = Module.ccall('bliss_comp_find', 'number', ['string'], ['MeshRenderer']);
    const ent = Module._bliss_comp_instance_entity(mt, 0);      // a MESH object
    Module._bliss_select_single(ent); pollSelection(true);
    const c = collectionXmlFromSelection();
    if (!c) return { made: false };
    addCollectionAsset('E2E Prop', c.xml);
    const a = assetItems.find(x => x.type === 'collection' && x.name === 'E2E Prop');
    const before = Module._bliss_object_count();
    instantiateCollection(c.xml);
    return { made: true, kind: kinds[ent],
             folder: (assetFolders.find(f => f.id === a.folder) || {}).name,
             grew: Module._bliss_object_count() > before };
  });
  if (!col.made)
    await fail('a mesh object cannot be saved as a collection at all');
  if (col.kind !== 1)
    await fail('the collection test did not actually select a mesh object: ' + col.kind);
  if (col.folder !== 'Collections')
    await fail('the saved collection is filed under ' + JSON.stringify(col.folder));
  if (!col.grew) await fail('instantiating the collection added nothing to the scene');
  ok('any object saves as a collection, files itself under Collections, and instantiates');

  const real = errors.filter(e => !e.includes('favicon') &&
                                  !e.includes('Failed to load resource'));
  if (real.length) await fail('page errors:\n' + real.join('\n'));
  ok('no console/page errors');
  console.log('PASS');
  await browser.close();
})();
