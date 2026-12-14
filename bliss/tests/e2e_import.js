// E2E: the ARTIST bringing a NEW model into the game, with NO command line.
//
// Swapping WHICH model an object uses was already point-and-click; getting a
// model into the project at all meant running tools/mesh_compiler.py in a
// terminal. This proves the whole loop from the editor:
//
//   open the project → drop a .glb into the Assets browser → the server
//   compiles it to .bmesh and stores it in projects/<project>/assets/ → the
//   asset appears (labelled "project") → drag it onto an object → Save to
//   Project → Publish → the published output CARRIES the mesh and the
//   published scene references it → reload the editor and it is still there.
//
// The model is generated here (a tiny valid GLB: 5 verts, POSITION/NORMAL/
// TEXCOORD_0 + u16 indices) so the test needs no binary fixture in the repo.
//
// Everything it touches — the project asset, the published copy, the scene
// source — is restored at the end, so a pass leaves the tree clean.
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { projectDir } = require('../tools/projects_dir.js');   // wherever the project lives

// Work on a COPY of the game: an interrupted run must never leave edits in
// the committed project (see tests/lib/scratch_project.js).
sweepScratch();
const scratch = cloneProject('sample', 'import');
const PROJECT = scratch.name;
process.on('exit', () => scratch.cleanup());
const fs = require('fs');
const path = require('path');
const os = require('os');

const REPO = path.join(__dirname, '..');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const SCENE = 'courtyard.bscene';
const MESH = 'e2e_import_model';

// ---- a minimal, valid GLB (no texture: mesh_compiler treats it as optional) --
function makeGlb() {
  const P = [[0, 0, -2], [-1, 0, 1], [1, 0, 1], [0, 1, 0], [0, -1, 0]];
  const N = [[0, 0, -1], [-1, 0, 0], [1, 0, 0], [0, 1, 0], [0, -1, 0]];
  const T = [[0, 0], [0, 1], [1, 1], [.5, 0], [.5, 1]];
  const I = [0, 1, 3, 0, 3, 2, 1, 2, 3, 0, 4, 1, 0, 2, 4];
  const f32 = a => { const b = Buffer.alloc(a.length * 4);
                     a.forEach((v, i) => b.writeFloatLE(v, i * 4)); return b; };
  const pad4 = (b, fill = 0) => b.length % 4
    ? Buffer.concat([b, Buffer.alloc(4 - b.length % 4, fill)]) : b;
  const idx = Buffer.alloc(I.length * 2);
  I.forEach((v, i) => idx.writeUInt16LE(v, i * 2));
  const parts = [f32(P.flat()), f32(N.flat()), f32(T.flat()), pad4(idx)];
  let off = 0;
  const views = parts.map(p => {
    const v = { buffer: 0, byteOffset: off, byteLength: p.length };
    off += p.length; return v;
  });
  const bin = Buffer.concat(parts);
  const gltf = {
    asset: { version: '2.0' },
    buffers: [{ byteLength: bin.length }],
    bufferViews: views,
    accessors: [
      { bufferView: 0, componentType: 5126, count: P.length, type: 'VEC3',
        min: [-1, -1, -2], max: [1, 1, 1] },
      { bufferView: 1, componentType: 5126, count: N.length, type: 'VEC3' },
      { bufferView: 2, componentType: 5126, count: T.length, type: 'VEC2' },
      { bufferView: 3, componentType: 5123, count: I.length, type: 'SCALAR' },
    ],
    meshes: [{ primitives: [{ attributes: { POSITION: 0, NORMAL: 1, TEXCOORD_0: 2 },
                              indices: 3 }] }],
    nodes: [{ mesh: 0 }], scenes: [{ nodes: [0] }], scene: 0,
  };
  const json = pad4(Buffer.from(JSON.stringify(gltf)), 0x20);
  const head = Buffer.alloc(12);
  head.writeUInt32LE(0x46546C67, 0); head.writeUInt32LE(2, 4);
  head.writeUInt32LE(12 + 8 + json.length + 8 + bin.length, 8);
  const jh = Buffer.alloc(8);
  jh.writeUInt32LE(json.length, 0); jh.writeUInt32LE(0x4E4F534A, 4);
  const bh = Buffer.alloc(8);
  bh.writeUInt32LE(bin.length, 0); bh.writeUInt32LE(0x004E4942, 4);
  return Buffer.concat([head, jh, json, bh, bin]);
}

(async () => {
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-import-'));
  const glb = path.join(tmp, MESH + '.glb');
  fs.writeFileSync(glb, makeGlb());

  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  const api = page.context().request;
  await login(api);

  const sceneUrl = `${BASE}/api/scenes/${SCENE}?project=${PROJECT}`;
  const ORIGINAL = await (await api.get(sceneUrl)).text();
  const rm = p => { try { fs.unlinkSync(p); } catch (e) {} };
  const restore = async () => {
    rm(projectDir(PROJECT, 'assets', MESH + '.bmesh'));
    fs.rmSync(tmp, { recursive: true, force: true });
    await api.put(sceneUrl, { data: ORIGINAL,
                              headers: { 'content-type': 'application/xml' } });
    await api.post(BASE + '/api/publish', { data: { project: PROJECT } });
  };
  const fail = async msg => {
    await restore().catch(() => {});
    await browser.close().catch(() => {});
    console.error('FAIL: ' + msg);
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);

  // a stale copy from an aborted run would make step 2 vacuous
  rm(projectDir(PROJECT, 'assets', MESH + '.bmesh'));

  // ---- 1. open the project and a level -------------------------------------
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
  ok(`project ${PROJECT} open, level "Courtyard" loaded`);

  const before = await page.evaluate(n =>
    assetItems.some(a => a.type === 'model3d' && a.name === n), MESH);
  if (before) await fail(`"${MESH}" already exists as an asset — not a real import`);

  // ---- 2. import the model through the Assets browser, no terminal ---------
  // "size" is mesh_compiler's --length: the longest axis in world units.
  await page.click('button[data-tab="assets"]').catch(() => {});
  await page.fill('#import-length', '6');
  await page.setInputFiles('#meshpick', glb);
  await page.waitForFunction(n => {
    const a = assetItems.find(x => x.type === 'model3d' && x.name === n);
    return a && a.origin === 'project';
  }, MESH, { timeout: 60000 });
  ok('Assets ▸ Import Model… compiled the .glb and the asset is labelled "project"');

  const stored = await (await api.get(`${BASE}/api/passets?project=${PROJECT}`)).json();
  if (!stored.includes(MESH + '.bmesh'))
    await fail('the .bmesh is not in the project: ' + JSON.stringify(stored));
  const onDisk = projectDir(PROJECT, 'assets', MESH + '.bmesh');
  if (!fs.existsSync(onDisk) || fs.statSync(onDisk).size < 64)
    await fail('projects/' + PROJECT + '/assets/' + MESH + '.bmesh is missing or empty');
  const magic = fs.readFileSync(onDisk).slice(0, 4).toString();
  if (magic !== 'BMSH') await fail('compiled file is not a .bmesh: ' + magic);
  ok(`projects/${PROJECT}/assets/${MESH}.bmesh written (${fs.statSync(onDisk).size} B, BMSH)`);

  // the tile is a real, draggable element in the grid — with an origin badge
  const tile = await page.evaluate(n => {
    const a = assetItems.find(x => x.type === 'model3d' && x.name === n);
    currentFolder = a.folder; buildAssets();
    const el = document.querySelector(`[data-asset="${a.id}"]`);
    return el ? { id: a.id, badge: (el.querySelector('.org') || {}).textContent } : null;
  }, MESH);
  if (!tile) await fail('the imported model has no tile in the Assets browser');
  if (!/project/.test(tile.badge || ''))
    await fail('the tile does not say the asset belongs to the project: ' + tile.badge);
  ok('the asset browser shows it with a "project" label (shared library still listed too)');

  // ---- 3. assign it to an object, exactly like a library model -------------
  // A group (an empty parent) whose children draw meshes: dropping a model on
  // the parent re-models every child.
  const firstMesh = `g => { const mt = compId('MeshRenderer');
    for (const c of childrenOf[g] || []) if (Module._bliss_comp_has(mt, c))
      return tableStr(Module._bliss_comp_get(mt, c, 0));
    return ''; }`;
  const target = await page.evaluate(fm => {
    const firstMesh = eval(fm);
    for (let g = 0; g < Module._bliss_high_index(); g++) {
      if (!Module._bliss_object_alive(g) || Module._bliss_object_parent(g) !== -1) continue;
      if (UTF8ToString(Module._bliss_object_name(g)) !== 'Props') continue;
      return { ent: g, name: 'Props', mesh: firstMesh(g), kids: (childrenOf[g] || []).length };
    }
    return null;
  }, firstMesh);
  if (!target) await fail('the fixture scene has no "Props" group to re-model');
  await page.click(`#tn-${target.ent}`);
  await page.waitForTimeout(200);
  await page.dragAndDrop(`[data-asset="${tile.id}"]`, `#tn-${target.ent}`);
  await page.waitForTimeout(300);
  const after = await page.evaluate(([t, fm]) => {
    const firstMesh = eval(fm);
    const mt = compId('MeshRenderer');
    return { group: firstMesh(t.ent),
             perKid: (childrenOf[t.ent] || [])
               .filter(c => Module._bliss_comp_has(mt, c))
               .map(c => tableStr(Module._bliss_comp_get(mt, c, 0))) };
  }, [target, firstMesh]);
  if (after.group !== MESH || after.perKid.some(m => m !== MESH))
    await fail('the imported mesh did not assign: ' + JSON.stringify(after));
  ok(`dragged onto "${target.name}" → all ${after.perKid.length} children draw ` +
     `"${MESH}" (was "${target.mesh}")`);

  // ---- 4. Save → Publish ---------------------------------------------------
  await page.click('#m-file > button');
  await page.click('#mi-srvsave');
  // Wait for the CONDITION this step asserts, not for a guess at how long a
  // round trip takes. saveSceneToServer() is fire-and-forget from the menu
  // handler's point of view — nothing in the page resolves when the PUT lands
  // — so the old flat 900 ms was a bet on the box being idle. Under a full
  // 20-suite run with several agents building at once it lost, and the failure
  // read as "saved .bscene references the mesh 0x", which looks exactly like a
  // serialization bug rather than a test that looked too early.
  //
  // This is the same fix BE-17 needed in e2e_home, for the same reason, and it
  // is NOT a weakened assertion: the identical check runs below and still does
  // the judging. The poll only stops the suite from judging before the work it
  // is judging has happened, and it gives up quietly so the assertion is what
  // reports the failure.
  const meshRefs = x => (x.match(new RegExp(`mesh="${MESH}"`, 'g')) || []).length;
  const deadline = Date.now() + 20000;
  let savedXml = '';
  for (;;) {
    savedXml = await (await api.get(sceneUrl)).text();
    if (meshRefs(savedXml) >= after.perKid.length || Date.now() > deadline) break;
    await page.waitForTimeout(100);
  }
  const refs = meshRefs(savedXml);
  if (refs < after.perKid.length)
    await fail(`saved .bscene references the mesh ${refs}× (expected ` +
               `${after.perKid.length})`);
  ok(`File ▸ Save to Project wrote ${refs} references into ${SCENE}`);

  await page.click('#m-file > button');
  await page.click('#mi-publish');
  await page.waitForFunction(() =>
    document.getElementById('console-out').textContent.includes('play it'),
    null, { timeout: 60000 });
  ok('File ▸ Publish for Playtest completed');

  // ---- 5. the published output carries the mesh AND the reference ---------
  const reg = await (await api.get(BASE + '/published/index.json')).json();
  if (!(reg.assets || []).includes(MESH))
    await fail('the published index does not list the mesh: ' +
               JSON.stringify(reg.assets));
  if (!(reg.project_assets || []).includes(MESH))
    await fail('the published index does not mark it a project asset');
  const pubMesh = await api.get(`${BASE}/published/assets/${MESH}.bmesh`);
  if (!pubMesh.ok()) await fail('published/assets/' + MESH + '.bmesh was not published');
  const pubBytes = Buffer.from(await pubMesh.body());
  if (pubBytes.slice(0, 4).toString() !== 'BMSH' ||
      !pubBytes.equals(fs.readFileSync(onDisk)))
    await fail('the published mesh differs from the project copy');
  ok(`published output carries published/assets/${MESH}.bmesh (${pubBytes.length} B) ` +
     `and names it in index.json`);

  const bsb = Buffer.from(await (await api.get(`${BASE}/published/courtyard.bsb`)).body());
  if (!bsb.includes(Buffer.from(MESH)))
    await fail('the published courtyard.bsb does not reference the mesh');
  ok('the published courtyard.bsb references the imported mesh by name');

  // ---- 6. it survives a reload (this is the "persisted" part) --------------
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await page.waitForFunction(n => typeof PROJ !== 'undefined' && engineReady &&
    assetItems.some(a => a.type === 'model3d' && a.name === n && a.origin === 'project'),
    MESH, { timeout: 30000 });
  const reloaded = await page.evaluate(n => ({
    mesh: meshIds[n] !== undefined,
    tiles: assetItems.filter(a => a.type === 'model3d' && a.name === n).length,
  }), MESH);
  if (!reloaded.mesh || reloaded.tiles !== 1)
    await fail('after reload: ' + JSON.stringify(reloaded));
  ok('after a full reload the imported model is still a usable project asset');

  // (favicon / resource 404s from the engine's own boot are pre-existing noise)
  const real = errors.filter(e => !e.includes('favicon') &&
                                  !e.includes('Failed to load resource'));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no console/page errors');
  await restore();
  await browser.close();
  console.log('e2e_import: PASS — an artist brought a new model into the project ' +
              'without a command line');
})();
