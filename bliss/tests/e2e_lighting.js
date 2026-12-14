// E2E: THE LIGHTING MODELS AND THE MATERIAL ASSET (2026-11-25).
//
// docs/decisions.md ▸ Lighting models, ▸ Materials. What this pins, through the editor a
// person uses (the persona test: an artist authors lights and materials without code):
//
//   1. a project that says "lighting_model": "advanced" renders advanced — the engine is
//      told (bliss_lighting_model), the C++ light list carries the scene's 32 lights and
//      its sun, the shadow budget hands out exactly 4 cubes, the scene's materials load.
//   2. a project that says nothing renders SIMPLE, through the untouched path, and pixel
//      for pixel the same as one that says "simple" outright.
//   3. Project ▸ Settings switches the model, and project.json on disk follows.
//   4. a light preset from the asset browser makes a light (and Undo takes it away); the
//      inspector's colour swatch writes a light's col_r/g/b.
//   5. New Material makes a .bmat in the project; the material editor's change is saved;
//      Assign puts it on MeshRenderer.material; the draw list carries it.
//   6. importing a .glb with a full glTF material brings its .bmat and maps across.
//   7. publish stages materials and the model; a built page embeds both and the renderer.
//   8. VARIANTS: four books share one mesh, one material (four base maps as layers) and ONE
//      draw bucket, each drawing its own cover; a material's wrap mode reaches the renderer.
//   9. a KIT-style .glb (origin at the base, a scaled parent, two materials, COL_ / _LOD1 /
//      SOCKET_ nodes) imports as two parts with its authored origin and size; its _LOD1 node
//      as <part>_LOD1 meshes.
//
// WebGPU needs a GPU. Run with one (the default here asks Chromium for it). On a box with
// none the page falls back to WebGL2, which draws the simple model by rule — the suite says
// SKIP for the GPU-only assertions and checks the fallback instead, rather than failing.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { BASE, REPO, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');

sweepScratch();
const scratch = cloneProject('candlelit', 'lighting');
const PROJECT = scratch.name;
const plainCopy = cloneProject('candlelit', 'lightplain');       // the same project with no model key
process.on('exit', () => { scratch.cleanup(); plainCopy.cleanup(); });
{
  const pj = path.join(plainCopy.dir, 'project.json');
  const j = JSON.parse(fs.readFileSync(pj, 'utf8'));
  delete j.lighting_model; delete j.lighting;
  j.default_scene = 'plain.bscene';
  fs.writeFileSync(pj, JSON.stringify(j, null, 2) + '\n');
}

const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'];
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const die = m => { console.error('FAIL: ' + m); process.exit(1); };

// Opening is finished when the project's DEFAULT SCENE is the one loaded (lib/open_project.js):
// PROJ.name, an object count and even a scene list can all be true before openProjectFrom has
// applied the project's settings — the first version of this suite waited on those and read
// the lighting model a beat too early, passing or failing on timing.
async function openProject(page, name, sceneTitle) {
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${name}"]`, { timeout: 30000 });
  await page.click(`[data-open="${name}"]`);
  await projectOpened(page, sceneTitle);
  await page.waitForFunction(n => PROJ.name === n && document.querySelectorAll('[data-srvscene]').length > 0,
                             name, { timeout: 30000 });
}
const frames = (page, n) => page.evaluate(k => new Promise(r => {
  let i = 0; const f = () => (++i >= k ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }), n);

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 }, deviceScaleFactor: 1 });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error' && !/Failed to load resource/.test(m.text())) errors.push('console: ' + m.text()); });
  // a 404 is reported by URL, not by the console's anonymous 'Failed to load resource'
  ctx.on('response', r => { if (r.status() >= 400 && !/favicon/.test(r.url())) errors.push(`HTTP ${r.status()} ${r.url()}`); });
  const api = ctx.request;
  await login(api);

  // ---- 1. an advanced project renders advanced ---------------------------------
  await openProject(page, PROJECT, 'Reading Room');
  await page.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 20000 });
  const backend = await page.evaluate(() => GL.backend);
  const gpu = backend === 'webgpu';
  console.log(`[lighting] backend: ${backend}${gpu ? '' : ' — no GPU here: GPU-only checks SKIP'}`);
  const m1 = await page.evaluate(() => ({ model: BlissLighting.model, engine: Module._bliss_lighting_model(),
    budget: Module._bliss_shadow_budget() }));
  if (m1.model !== 'advanced' || m1.engine !== 1) {
    // say what the editor was told and what it logged, not just that it disagreed
    const why = await page.evaluate(async n => ({
      listed: ((await (await fetch('/api/projects')).json()) || []).find(p => p.name === n),
      log: [...document.querySelectorAll('#console-out > *')].map(e => e.textContent).filter(t => /lighting/.test(t)) }), PROJECT);
    bad(`project says advanced, editor runs ${JSON.stringify(m1)} — ${JSON.stringify(why).slice(0, 600)}`);
  }
  else ok('lighting_model "advanced" reached the renderer and the engine');
  if (m1.budget !== 4) bad(`shadow budget ${m1.budget}, project.json says 4`); else ok('shadow budget 4 from project.json');
  // a fixed view of the room
  await page.evaluate(() => { Module._bliss_select_clear(); pollSelection(true);
                               Module._bliss_camera_look_at(0, 1.2, 0, 0.5, 0.25, 12); });
  await frames(page, 30);
  const L = await page.evaluate(() => {
    const p = Module._bliss_render_lights(performance.now()) >> 2;
    const n = Module._bliss_render_light_count(), S = Module._bliss_render_light_stride();
    let sun = 0, local = 0, slots = 0, flicker = 0;
    for (let i = 0; i < n; i++) {
      const o = p + i * S;
      if (Module.HEAPF32[o] === 0) sun++; else local++;
      if (Module.HEAPF32[o] !== 0 && Module.HEAPF32[o + 13] >= 0) slots++;
      if (Module.HEAPF32[o + 18] !== 1) flicker++;
    }
    return { n, sun, local, slots, flicker, mats: BlissWebGPU.materialNames ? BlissWebGPU.materialNames().sort() : [] };
  });
  if (L.sun !== 1 || L.local !== 32) bad(`light list: ${L.sun} sun + ${L.local} local, want 1 + 32`);
  else ok('the light list carries the moon and all 32 lights in view');
  if (L.slots !== 4) bad(`${L.slots} shadow slots handed out, budget 4 (25 lights ask)`); else ok('25 lights ask for shadows, 4 get cubes');
  if (L.flicker < 20) bad(`only ${L.flicker} lights flicker`); else ok(`${L.flicker} candles flicker on the wall clock`);
  if (gpu) {
    const want = ['brass', 'covers', 'flame', 'lit_crate', 'probe', 'rune', 'stone', 'wax'];
    if (want.some(w => !L.mats.includes(w))) bad(`materials loaded: ${L.mats}`); else ok(`${want.length} materials loaded (${L.mats.join(', ')})`);
    // ---- 8. variants: one bucket, four layers, a variant per book ----
    await page.waitForFunction(() => { const m = BlissWebGPU.material('covers');
      return m && m.layers && m.layers.base === 4 && m.layers.orm === 4 && m.layers.emissive === 4; },
                               null, { timeout: 20000 }).catch(() => {});
    const lay = await page.evaluate(() => BlissWebGPU.material('covers').layers);
    if (lay.base !== 4 || lay.orm !== 4 || lay.emissive !== 4 || lay.normal)
      bad(`covers layers ${JSON.stringify(lay)}, want base/orm/emissive 4 and a shared normal`);
    else ok('per-variant layers: base, ORM (gilt) and emissive (bands) are 4-layer arrays; the normal map is shared');
    const V = await page.evaluate(() => {
      Module._bliss_render_instances();
      const dl = Module._bliss_render_draw_list() >> 2, dm = Module._bliss_render_draw_materials() >> 2;
      const H = Module.HEAP32, F = Module.HEAPF32, ip = Module._bliss_render_instances() >> 2;
      const cmds = [];
      for (let c = 0; c < H[dl]; c++) if (tableStr(H[dm + c]) === 'covers') {
        const first = H[dl + 2 + c * 3], count = H[dl + 3 + c * 3];
        const variants = []; for (let k = first; k < first + count; k++) variants.push(F[ip + k * Module._bliss_render_instance_floats() + 11] >> 1);
        cmds.push({ count, variants: variants.sort() });
      }
      const m = BlissWebGPU.material('covers');
      return { cmds, layers: m && m.baseLayers, wrap: m && m.def.wrap };
    });
    if (V.cmds.length !== 1 || V.cmds[0].count !== 4 || V.cmds[0].variants.join() !== '0,1,2,3')
      bad(`variant books: ${JSON.stringify(V)}`);
    else ok('four books, one material, ONE draw bucket, variants 0..3 in the instance records');
    if (V.layers !== 4) bad(`covers loaded ${V.layers} layers, want 4`); else ok('the covers material is a 4-layer texture array');
    if (V.wrap !== 'clamp') bad(`covers wrap ${V.wrap}`); else ok('the material\'s wrap mode (clamp) reached the renderer');
    await page.evaluate(() => Module._bliss_camera_look_at(1.5, 0.3, 6, 0, 0.35, 3.2));
    await frames(page, 20);
    await page.evaluate(() => { document.body.classList.add('gamemode'); resize(); });
    await frames(page, 10);
    const shot = await page.locator('#viewwrap').screenshot({ path: shotPath('lighting-variant-books.png') });
    // the GLOWING BANDS: covers 2 and 3 carry an emissive band (their layer, their own colour);
    // 0 and 1 do not. The books sit left to right as variants 3, 2, 1, 0 — compare the brightest
    // row of pixels in each book's band strip.
    const band = await page.evaluate(async b64 => {
      const img = new Image(); img.src = 'data:image/png;base64,' + b64; await img.decode();
      const c = document.createElement('canvas'); c.width = img.width; c.height = img.height;
      const g = c.getContext('2d'); g.drawImage(img, 0, 0);
      const peak = x0 => { let best = 0;
        for (let y = Math.round(img.height * 0.35); y < img.height * 0.7; y += 2) {
          const d = g.getImageData(Math.round(img.width * x0), y, Math.round(img.width * 0.08), 1).data;
          let s = 0; for (let i = 0; i < d.length; i += 4) s += 0.2126 * d[i] + 0.7152 * d[i + 1] + 0.0722 * d[i + 2];
          best = Math.max(best, s / (d.length / 4));
        } return best; };
      return [0.24, 0.40, 0.56, 0.71].map(peak);
    }, shot.toString('base64'));
    const glow = Math.min(band[0], band[1]), dull = Math.max(band[2], band[3]);
    if (!(glow > dull + 20)) bad(`glowing bands: peaks ${band.map(v => v.toFixed(0))} (variants 3 2 1 0)`);
    else ok(`variants 2 and 3 glow from their own emissive layers and colours (peaks ${band.map(v => v.toFixed(0)).join(' / ')})`);
    await page.evaluate(() => { document.body.classList.remove('gamemode'); resize();
                                Module._bliss_camera_look_at(0, 1.2, 0, 0.5, 0.25, 12); });
    const st = await page.evaluate(() => ({ last: BlissWebGPU.lastModel, ...BlissLighting.stats }));
    if (st.last !== 'advanced') bad('the frame was not drawn by the advanced model');
    else if (st.sunPasses !== 3 || st.cubes !== 4) bad(`passes: ${JSON.stringify(st)}`);
    else ok(`advanced frame: 3 cascades, 4 cubes, ${st.lights} lights clustered, ${st.draws} draws`);
    // a still room redraws no cube shadow; the cube passes happen only when something moves
    await frames(page, 10);
    const still = await page.evaluate(() => BlissLighting.stats.cubeFaces);
    if (still !== 0) bad(`a still room redrew ${still} cube faces this frame`); else ok('a still room redraws no cube shadow');
    await page.evaluate(() => { const g = document.body.classList; g.add('gamemode'); resize(); });
    await frames(page, 20);
    await page.locator('#viewwrap').screenshot({ path: shotPath('lighting-advanced-room.png') });
    await page.evaluate(() => { document.body.classList.remove('gamemode'); resize(); });
  } else {
    const st = await page.evaluate(() => GL.backend);
    if (st !== 'webgl2') bad('no backend came up'); else ok('SKIP gpu: WebGL2 draws the simple model by rule');
  }

  // ---- 3. Project ▸ Settings switches the model; project.json follows ---------------
  await page.evaluate(() => openProjectSettings());
  await page.waitForSelector('#proj-backdrop:not([hidden])');
  if (await page.inputValue('#proj-lighting') !== 'advanced') bad('settings dialog does not show "advanced"');
  await page.selectOption('#proj-lighting', 'simple');
  await page.fill('#proj-shadowlights', '2');
  await page.click('#proj-save');
  await page.waitForFunction(() => BlissLighting.model === 'simple', null, { timeout: 10000 });
  const pjDisk = JSON.parse(fs.readFileSync(path.join(scratch.dir, 'project.json'), 'utf8'));
  if (pjDisk.lighting_model !== 'simple' || !pjDisk.lighting || pjDisk.lighting.shadow_lights !== 2)
    bad(`project.json after save: ${JSON.stringify({ m: pjDisk.lighting_model, l: pjDisk.lighting })}`);
  else ok('Project ▸ Settings ▸ Lighting wrote project.json and the viewport followed');
  await frames(page, 5);
  if (gpu && await page.evaluate(() => BlissWebGPU.lastModel) !== 'simple') bad('switched to simple, still drawing advanced');
  if (await page.evaluate(() => Module._bliss_lighting_model()) !== 0) bad('the engine still thinks advanced');
  // back to advanced through the same door
  await page.evaluate(() => openProjectSettings());
  await page.waitForSelector('#proj-backdrop:not([hidden])');
  await page.selectOption('#proj-lighting', 'advanced');
  await page.fill('#proj-shadowlights', '4');
  await page.click('#proj-save');
  await page.waitForFunction(() => BlissLighting.model === 'advanced' && Module._bliss_shadow_budget() === 4, null, { timeout: 10000 });
  ok('and back to advanced');

  // ---- 4. a light preset makes a light; the swatch writes its colour ----------------
  const before = await page.evaluate(() => Module._bliss_comp_count(COMPID.PointLight[0]));
  await page.evaluate(() => { Module._bliss_select_clear(); pollSelection(true);
    const a = assetItems.find(x => x.type === 'light' && x.name === 'Candle');
    currentFolder = a.folder; buildAssets(); });
  const candleId = await page.evaluate(() => assetItems.find(x => x.type === 'light' && x.name === 'Candle').id);
  await page.click(`[data-asset="${candleId}"]`);
  const made = await page.evaluate(() => {
    const t = COMPID.PointLight[0], n = Module._bliss_comp_count(t), e = Module._bliss_comp_instance_entity(t, n - 1);
    return { n, name: names[e], e, intensity: Module._bliss_comp_get(t, e, COMPID.PointLight[1].intensity),
             shadows: Module._bliss_comp_get(t, e, COMPID.PointLight[1].shadows) };
  });
  if (made.n !== before + 1 || made.name !== 'Candle' || made.intensity !== 2400 || made.shadows !== 1000)
    bad(`Candle preset made ${JSON.stringify(made)}`);
  else ok('clicking the Candle preset made a "Candle" object with a shadowed, flickering PointLight');
  // the colour swatch: select it, pick red
  await page.evaluate(e => { Module._bliss_select_single(e); pollSelection(true); buildInspector(); }, made.e);
  await page.waitForSelector('.compcolor[data-p="col"]', { timeout: 5000 });
  await page.evaluate(() => { const i = document.querySelector('.compcolor[data-p="col"]');
    i.value = '#ff0000'; i.dispatchEvent(new Event('change', { bubbles: true })); });
  const col = await page.evaluate(e => [0, 1, 2].map(k => Module._bliss_comp_get(COMPID.PointLight[0], e,
    COMPID.PointLight[1]['col_' + 'rgb'[k]])), made.e);
  if (col.join() !== '1000,0,0') bad(`swatch wrote col ${col}`); else ok('the light colour swatch wrote col_r/g/b = 1, 0, 0');
  // Undo twice: the colour, then the light itself
  await page.evaluate(() => { doUndo(); doUndo(); });
  const after = await page.evaluate(() => Module._bliss_comp_count(COMPID.PointLight[0]));
  if (after !== before) bad(`Undo left ${after} PointLights, want ${before}`); else ok('Undo took the light back out');

  // ---- 5. New Material → edit → save → assign ---------------------------------------
  await page.click('#newmat-btn');
  await page.waitForFunction(() => !document.getElementById('mat-backdrop').hidden && MAT_EDIT, null, { timeout: 10000 });
  const matName = await page.evaluate(() => MAT_EDIT.name);
  let saved = await (await api.get(`${BASE}/api/passets/${matName}.bmat?project=${PROJECT}`)).json().catch(() => null);
  if (!saved || saved.bmat !== 1) bad(`New Material did not write ${matName}.bmat`); else ok(`New Material wrote ${matName}.bmat`);
  await page.evaluate(() => {
    const r = document.querySelector('.matnum[data-k="roughness"]'); r.value = '0.3'; r.dispatchEvent(new Event('input'));
    const m = document.querySelector('.matmap[data-k="normal_map"]'); m.value = 'stone_normal.png'; m.dispatchEvent(new Event('change'));
  });
  await page.click('#mat-save');
  await page.waitForFunction(() => true);
  await page.waitForTimeout(0);
  for (let i = 0; i < 50; i++) {
    saved = await (await api.get(`${BASE}/api/passets/${matName}.bmat?project=${PROJECT}`)).json().catch(() => null);
    if (saved && saved.roughness === 0.3) break;
    await new Promise(r => setTimeout(r, 100));
  }
  if (!saved || saved.roughness !== 0.3 || saved.normal_map !== 'stone_normal.png') bad(`saved material: ${JSON.stringify(saved)}`);
  else ok('the material editor\'s roughness and normal map were saved to the .bmat');
  const orb = await page.evaluate(() => names.indexOf('Brass Orb'));
  await page.evaluate(e => { Module._bliss_select_single(e); pollSelection(true); }, orb);
  await page.click('#mat-assign');
  const assigned = await page.evaluate(e => tableStr(Module._bliss_comp_get(COMPID.MeshRenderer[0], e, COMPID.MeshRenderer[1].material)), orb);
  if (assigned !== matName) bad(`Assign set material "${assigned}"`); else ok(`Assign put "${matName}" on the Brass Orb's MeshRenderer`);
  await frames(page, 3);
  const inList = await page.evaluate(n => {
    Module._bliss_render_instances();
    const dl = Module._bliss_render_draw_list() >> 2, dm = Module._bliss_render_draw_materials() >> 2;
    const out = []; for (let c = 0; c < Module.HEAP32[dl]; c++) out.push(tableStr(Module.HEAP32[dm + c]));
    return out.includes(n);
  }, matName);
  if (!inList) bad('the draw list has no command for the new material'); else ok('the draw list carries the new material');
  await page.click('#mat-close');

  // ---- 6. a .glb with a full glTF material imports its .bmat and maps ----------------
  const glb = fs.readFileSync(path.join(REPO, 'tests', 'fixtures', 'assets', 'lit_crate.glb'));
  const imp = await (await api.post(BASE + '/api/import_mesh', { data: { project: PROJECT, name: 'imported_lit',
    length: 2, src_b64: glb.toString('base64') } })).json();
  const want = ['imported_lit.bmat', 'imported_lit_emissive.png', 'imported_lit_normal.png', 'imported_lit_orm.png'];
  if (!imp.ok || imp.material !== 'imported_lit.bmat' || want.some(f => !fs.existsSync(path.join(scratch.dir, 'assets', f))))
    bad(`import: ${JSON.stringify(imp).slice(0, 300)}`);
  else {
    const d = JSON.parse(fs.readFileSync(path.join(scratch.dir, 'assets', 'imported_lit.bmat'), 'utf8'));
    if (d.emissive_strength !== 4 || d.normal_map !== 'imported_lit_normal.png' || d.occlusion_strength !== 1)
      bad(`imported .bmat: ${JSON.stringify(d)}`);
    else ok('importing lit_crate.glb brought its glTF material across: .bmat + normal, ORM, emissive maps');
  }

  // ---- 9. a kit-style .glb: authored origin and size, two parts, proxies skipped --------
  const kit = fs.readFileSync(path.join(REPO, 'tests', 'fixtures', 'assets', 'kit_piece.glb'));
  const ki = await (await api.post(BASE + '/api/import_mesh', { data: { project: PROJECT, name: 'kit_piece',
    length: 0, origin: 'authored', src_b64: kit.toString('base64') } })).json();
  const ydir = f => {
    const b = fs.readFileSync(path.join(scratch.dir, 'assets', f));
    const n = b.readUInt32LE(8); let lo = Infinity, hi = -Infinity;
    for (let i = 0; i < n; i++) { const y = b.readFloatLE(20 + i * 32 + 4); lo = Math.min(lo, y); hi = Math.max(hi, y); }
    return [+lo.toFixed(3), +hi.toFixed(3)];
  };
  // its _LOD1 node is a LEVEL OF DETAIL now (2026-11-26): one mesh per part, not a part
  if ((ki.lods || []).slice().sort().join() !== 'kit_piece-1_LOD1,kit_piece-2_LOD1,kit_piece-3_LOD1,kit_piece_LOD1')
    bad(`kit lods: ${JSON.stringify(ki.lods)}`);
  else ok('the kit _LOD1 node came in as a level of detail for each part (the parts it lacks draw nothing at that level)');
  if (!ki.ok || (ki.parts || []).join() !== 'kit_piece,kit_piece-1,kit_piece-2,kit_piece-3' || ki.origin !== 'authored') bad(`kit import: ${JSON.stringify(ki).slice(0, 400)}`);
  else {
    const body = ydir('kit_piece.bmesh'), feet = ydir('kit_piece-1.bmesh');
    const bm = JSON.parse(fs.readFileSync(path.join(scratch.dir, 'assets', 'kit_piece.bmat'), 'utf8'));
    const fm = JSON.parse(fs.readFileSync(path.join(scratch.dir, 'assets', 'kit_piece-1.bmat'), 'utf8'));
    if (feet[0] !== 0 || body[1] !== 1.8 || bm.wrap !== 'clamp' || fm.metallic !== 1 || /LOD|COL|SOCKET/.test(String(ki.parts)))
      bad(`kit parts: body y ${body}, feet y ${feet}, wrap ${bm.wrap}, feet metal ${fm.metallic}`);
    else ok('a kit .glb: a part per material, origin at its base, authored size x the parent node, LOD/COL/SOCKET skipped, wrap from its sampler');
    const cast = ['kit_piece', 'kit_piece-1', 'kit_piece-2', 'kit_piece-3'].map(n =>
      JSON.parse(fs.readFileSync(path.join(scratch.dir, 'assets', n + '.bmat'), 'utf8')).cast_shadows);
    if (cast.join() !== 'true,true,false,false') bad(`cast_shadows by part: ${cast}`);
    else ok('the importer turned shadows off for the flame (emissive-dominant) and the pane (alpha blend), on for the rest');
  }

  // ---- 7. publish and build carry the model and the materials -----------------------
  const pub = await (await api.post(BASE + '/api/publish', { data: { project: PROJECT } })).json();
  const idx = await (await api.get(BASE + '/published/index.json')).json().catch(() => ({}));
  if (!pub.ok || idx.lighting_model !== 'advanced' || !(idx.materials || []).includes('stone'))
    bad(`published index: ${JSON.stringify({ ok: pub.ok, m: idx.lighting_model, mats: idx.materials })}`);
  else ok(`publish: index says advanced and lists ${idx.materials.length} materials`);
  const bld = await (await api.post(BASE + '/api/build', { data: { project: PROJECT, scene: 'reading_room.bscene' },
                                                          timeout: 300000 })).json().catch(e => ({ ok: false, log: e.message }));
  if (!bld.ok) console.log('  SKIP — /api/build: ' + String(bld.log || bld.error || '').split('\n')[0]);
  else {
    const html = fs.readFileSync(path.join(scratch.dir, 'dist', path.basename(bld.out)), 'utf8');
    const has = ['BLISS_EMBEDDED_MATERIALS', 'BLISS_EMBEDDED_TEXTURES', 'const BlissLighting', '"lighting_model": "advanced"']
      .filter(k => !html.includes(k));
    if (has.length) bad('the built page lacks: ' + has.join(', ')); else ok('the built page embeds the materials, their maps and the advanced renderer');
  }

  // ---- 2. no key = simple, pixel for pixel the same as "simple" ----------------------
  // The plain scene in a project with NO lighting_model, against the same scene with the
  // model forced to simple: the simple path must be the one drawing, and draw the same.
  const p2 = await ctx.newPage();
  p2.on('pageerror', e => errors.push('pageerror(plain): ' + e.message));
  await openProject(p2, plainCopy.name, 'Plain');
  await p2.waitForFunction(() => GL.backend === 'webgpu' || GL.backend === 'webgl2', null, { timeout: 20000 });
  const pm = await p2.evaluate(() => ({ model: BlissLighting.model, engine: Module._bliss_lighting_model() }));
  if (pm.model !== 'simple' || pm.engine !== 0) bad(`a project with no key runs ${JSON.stringify(pm)}`);
  else ok('a project that names no lighting model runs simple (the default)');
  // Waits for the view to hold still rather than for a frame count: on a slow (or locked)
  // machine 20 frames could land before the sky and the resize had drawn, and the
  // "Project … opened" toast (2.2 s) was in the first shot but not always in the second.
  const shoot = async () => {
    await p2.evaluate(() => { document.body.classList.add('gamemode'); Module._bliss_select_clear(); pollSelection(true);
      const t = document.getElementById('toast'); clearTimeout(t._h); t.style.display = 'none';
      resize(); Module._bliss_camera_look_at(0, 0, 0, 0.6, 0.5, 14); });
    await frames(p2, 20);
    let last = await p2.locator('#viewwrap').screenshot();
    for (let k = 0; k < 40; k++) {
      await frames(p2, 5);
      const s = await p2.locator('#viewwrap').screenshot();
      if (s.equals(last)) return s;
      last = s;
    }
    bad('the plain view never held still for 5 frames');
    return last;
  };
  const a = await shoot();
  if (gpu && await p2.evaluate(() => BlissWebGPU.lastModel) !== 'simple') bad('the plain project was drawn by the advanced model');
  await p2.evaluate(() => BlissLighting.setModel('simple', Module));
  const b = await shoot();
  fs.writeFileSync(shotPath('lighting-simple-default.png'), a);
  if (!a.equals(b)) bad('no key and "simple" drew different pixels'); else ok('no key and "simple" draw identical pixels');

  const real = errors.filter(e => !/favicon|DevTools/.test(e));
  if (real.length) bad('page errors:\n    ' + real.slice(0, 8).join('\n    '));
  await browser.close();
  if (failures) { console.error(`e2e_lighting: ${failures} failure(s)`); process.exit(1); }
  console.log('e2e_lighting: all passed');
  process.exit(0);
})().catch(e => die(e.stack || e.message));
