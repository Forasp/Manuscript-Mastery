// E2E: the DESIGNER loop, end to end, WITHOUT touching code.
//
// Open the project → open a level → change a value and move an object → save
// to the project → Publish for Playtest → open /game.html and see the change.
// Plus: Project Settings picks the scenes a build includes, its starting scene
// and its heaps, and they land in project.json; a standalone build boots the
// starting scene with the designer's edit in it.
//
// Works on a scratch copy of the fixture project (tests/fixtures/projects/sample)
// with the fixture game's components, so the server must run an engine built
// with -DBLISS_TEST_FIXTURES=ON (see tests/lib/env.js).
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'designer');
const PROJECT = scratch.name;
process.on('exit', () => scratch.cleanup());
const { spawnSync } = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { pathToFileURL } = require('url');

const { BASE, SINGLE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const SCRATCH = 'e2e_settings';
const SCENE = 'courtyard';
const OBJ = 'Crate A';

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);

  const api = page.context().request;
  await login(api);
  await api.delete(BASE + '/api/projects/' + SCRATCH).catch(() => {});

  // ---- 1. open the project from the Home screen -----------------------------
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await page.waitForFunction(n => typeof PROJ !== 'undefined' &&
    PROJ.name === n && engineReady, PROJECT, { timeout: 30000 });
  await page.waitForTimeout(500);
  ok(`Home ▸ Open opened the "${PROJECT}" project (no code, no CLI)`);

  // ---- 2. load the level from the project's scene list ----------------------
  await page.click('#m-file > button');
  await page.click(`[data-srvscene="${SCENE}.bscene"]`);
  await page.waitForFunction(() =>
    UTF8ToString(Module._bliss_scene_name()) === 'Courtyard', null, { timeout: 20000 });
  await page.waitForTimeout(400);
  ok(`File ▸ ${SCENE}.bscene loaded into the editor`);

  // ---- 3. change a value through the inspector --------------------------------
  const stats = await page.evaluate(n => {
    const t = compId('TestStats');
    for (let i = 0; i < Module._bliss_comp_count(t); i++) {
      const e = Module._bliss_comp_instance_entity(t, i);
      if (UTF8ToString(Module._bliss_object_name(e)) === n)
        return { t, e, hp: Module._bliss_comp_get(t, e, 0) };
    }
    return null;
  }, OBJ);
  if (!stats) fail(`no "${OBJ}" carrying TestStats (is the server a fixture build?)`);
  await page.click(`#tn-${stats.e}`);
  await page.waitForTimeout(200);
  const hpSel = `input[type=number].compfield[data-c="${stats.t}"][data-f="0"]`;
  if (!await page.locator(hpSel).count()) fail('no hp field in the inspector');
  const NEW_HP = 77;                            // engine units; milli internally
  await page.fill(hpSel, String(NEW_HP));
  await page.locator(hpSel).dispatchEvent('change');
  await page.waitForTimeout(200);
  const hpNow = await page.evaluate(r => Module._bliss_comp_get(r.t, r.e, 0), stats);
  if (hpNow !== NEW_HP * 1000) fail(`inspector edit did not reach the engine: ${hpNow}`);
  ok(`inspector: TestStats.hp ${stats.hp / 1000} → ${NEW_HP}`);

  // ---- 4. move an object — with the mouse, then with the numbers -----------
  const pick = await page.evaluate(e => {
    if (!movableParentChain(e)) return null;
    Module._bliss_select_single(e); pollSelection(true);
    Module._bliss_camera_focus();
    return { e, name: UTF8ToString(Module._bliss_object_name(e)) };
  }, stats.e);
  if (!pick) fail(`"${OBJ}" sits under a transformed parent; the fixture changed`);
  await page.waitForTimeout(700);               // let the camera settle
  const at = await page.evaluate(e => {
    const v = entityView(), pt = [0, 0, 0];
    if (!project(null, v[e*10], v[e*10+1], v[e*10+2], pt)) return null;
    return { x: pt[0] / devicePixelRatio, y: pt[1] / devicePixelRatio, pos: localPos(e) };
  }, pick.e);
  if (!at) fail('the selected object did not project into the viewport');
  const vp = await page.locator('#viewport').boundingBox();
  await page.mouse.move(vp.x + at.x, vp.y + at.y);
  await page.mouse.down();
  await page.mouse.move(vp.x + at.x + 140, vp.y + at.y + 55, { steps: 10 });
  await page.mouse.up();
  await page.waitForTimeout(300);
  const dragged = await page.evaluate(e => localPos(e), pick.e);
  if (Math.hypot(dragged[0] - at.pos[0], dragged[2] - at.pos[2]) < 1)
    fail(`viewport drag did not move "${pick.name}": ` + JSON.stringify(dragged));
  if (Math.abs(dragged[1] - at.pos[1]) > 0.01)
    fail('a plain drag changed the height: ' + JSON.stringify(dragged));
  ok(`viewport: dragged "${pick.name}" across its own height plane ` +
     `(${at.pos[0].toFixed(1)},${at.pos[2].toFixed(1)}) → (${dragged[0].toFixed(1)},${dragged[2].toFixed(1)})`);

  const TX = Math.round(at.pos[0] + 37), TYAW = 35, TSCALE = 1.25;
  await page.fill('#f-px', String(TX));
  await page.locator('#f-px').dispatchEvent('change');
  await page.fill('#f-ey', String(TYAW));
  await page.locator('#f-ey').dispatchEvent('change');
  await page.fill('#f-scale', String(TSCALE));
  await page.locator('#f-scale').dispatchEvent('change');
  await page.waitForTimeout(250);
  const typed = await page.evaluate(e => ({
    x: Module._bliss_object_get_pos_milli(e, 0),
    yaw: quatToEuler(...localRot(e))[0],
    scale: Module._bliss_object_get_scale_milli(e),
  }), pick.e);
  if (typed.x !== TX * 1000) fail(`typed position did not reach C++: ${typed.x}`);
  if (Math.abs(typed.yaw - TYAW) > 0.5) fail(`typed rotation did not reach C++: yaw ${typed.yaw}`);
  if (typed.scale !== TSCALE * 1000) fail(`typed scale did not reach C++: ${typed.scale}`);
  ok(`inspector: position x=${TX}, Euler yaw=${TYAW}°, scale=${TSCALE} typed ` +
     'straight into the engine (rotation stored as a quaternion)');
  const moved = { name: pick.name, x1: TX * 1000, scale: TSCALE * 1000 };

  // ---- 5. save to the project ----------------------------------------------
  await page.click('#m-file > button');
  await page.click('#mi-srvsave');
  const sceneUrl = BASE + `/api/scenes/${SCENE}.bscene?project=${PROJECT}`;
  let savedXml = '';
  for (const until = Date.now() + 20000; Date.now() < until;) {
    savedXml = await (await api.get(sceneUrl)).text();
    if (savedXml.includes(`hp="${NEW_HP * 1000}"`)) break;
    await page.waitForTimeout(150);
  }
  if (!savedXml.includes(`hp="${NEW_HP * 1000}"`)) fail('saved .bscene does not carry the new hp');
  if (!savedXml.includes(`pos="${moved.x1} `)) fail('saved .bscene does not carry the moved object');
  if (!savedXml.includes(`scale="${moved.scale}"`)) fail('saved .bscene does not carry the new scale');
  ok(`File ▸ Save to Project wrote both edits into projects/${PROJECT}/scenes/`);

  // reload the saved scene: the transform survives the round trip
  await page.click('#m-file > button');
  await page.click(`[data-srvscene="${SCENE}.bscene"]`);
  await page.waitForFunction(() =>
    UTF8ToString(Module._bliss_scene_name()) === 'Courtyard', null, { timeout: 20000 });
  await page.waitForTimeout(400);
  const reloaded = await page.evaluate(n => {
    for (let e = 0; e < COUNT; e++) {
      if (names[e] !== n) continue;
      return { x: Module._bliss_object_get_pos_milli(e, 0),
               yaw: quatToEuler(...localRot(e))[0],
               scale: Module._bliss_object_get_scale_milli(e) };
    }
    return null;
  }, moved.name);
  if (!reloaded) fail(`"${moved.name}" is gone from the reloaded scene`);
  if (reloaded.x !== moved.x1 || reloaded.scale !== moved.scale || Math.abs(reloaded.yaw - 35) > 0.5)
    fail('the transform did not survive save+reload: ' + JSON.stringify(reloaded));
  ok('reloading the scene brings the typed position, rotation and scale back');

  // ---- 6. Publish for Playtest ---------------------------------------------
  await page.click('#m-file > button');
  await page.click('#mi-publish');
  await page.waitForFunction(() =>
    document.getElementById('console-out').textContent.includes('play it'), null, { timeout: 60000 });
  const conLog = await page.evaluate(() => document.getElementById('console-out').textContent);
  if (!new RegExp(`${SCENE}: \\d+ objects`).test(conLog))
    fail('publish did not log the per-scene lines:\n' + conLog);
  if (!conLog.includes('/game.html')) fail('publish did not offer the game link');
  ok('File ▸ Publish for Playtest published the project and printed the link');

  // ---- 7. the GAME reflects the change -------------------------------------
  // The player page boots the project's start scene (published/index.json).
  const readObj = n => {
    const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestStats']);
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === n)
        return { hp: Module._bliss_comp_get(t, e, 0), x: Module._bliss_object_get_pos_milli(e, 0),
                 scene: UTF8ToString(Module._bliss_scene_name()) };
    return null;
  };
  const gp = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  const gerrors = [];
  gp.on('pageerror', e => gerrors.push('pageerror: ' + e.message));
  await gp.goto(BASE + '/game.html');
  await gp.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 30000 });
  const inGameObj = await gp.evaluate(readObj, moved.name);
  if (!inGameObj) fail(`/game.html did not boot the start scene with "${moved.name}" in it`);
  if (inGameObj.hp !== NEW_HP * 1000 || inGameObj.x !== moved.x1)
    fail('the game does not show the designer\'s edits: ' + JSON.stringify(inGameObj));
  if (stats.hp === NEW_HP * 1000) fail('test is vacuous: hp did not actually change');
  ok(`/game.html booted "${inGameObj.scene}" with hp ${inGameObj.hp / 1000} (was ${stats.hp / 1000}) ` +
     'and the moved object — the designer\'s edit is live');
  if (gerrors.length) fail('game page errors:\n' + gerrors.join('\n'));
  await gp.close();

  // ---- 8. Project Settings: scene list, starting scene, heaps --------------
  await api.post(BASE + '/api/projects', { data: { name: SCRATCH } });
  await api.put(BASE + '/api/scenes/arena.bscene?project=' + SCRATCH,
    { data: savedXml, headers: { 'content-type': 'application/xml' } });
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${SCRATCH}"]`, { timeout: 20000 });
  await page.click(`[data-open="${SCRATCH}"]`);
  await page.waitForFunction(n => typeof PROJ !== 'undefined' && PROJ.name === n &&
    engineReady, SCRATCH, { timeout: 30000 });
  await page.click('#m-project > button');
  await page.click('[data-act="projsettings"]');
  await page.waitForSelector('#proj-scenes [data-scene="arena.bscene"]', { timeout: 10000 });
  await page.check('#proj-scenes [data-scene="arena.bscene"]');
  await page.selectOption('#proj-start', 'arena.bscene');
  await page.fill('#proj-title', 'Settings Test');
  await page.fill('#ph-sim', '400');
  await page.click('#proj-save');
  await page.waitForTimeout(700);
  const list = await (await api.get(BASE + '/api/projects')).json();
  const pj = list.find(p => p.name === SCRATCH) || {};
  if (!(pj.scenes || []).includes('arena.bscene')) fail('scene inclusion did not save: ' + JSON.stringify(pj.scenes));
  if (pj.default_scene !== 'arena.bscene') fail('starting scene did not save: ' + pj.default_scene);
  if (pj.title !== 'Settings Test') fail('title did not save: ' + pj.title);
  if (!pj.heaps || pj.heaps.sim !== 400) fail('heap budgets did not save: ' + JSON.stringify(pj.heaps));
  ok('Project Settings: scene list, starting scene, title and heaps land in project.json');

  // ---- 9. a STANDALONE build boots the starting scene ------------------------
  // A built page has no server: its scenes, meshes and project data travel inside it.
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-designer-'));
  const BUILT = path.join(tmp, 'built.html');
  const projDir = require('../tools/projects_dir.js').projectDir(PROJECT);
  const bsbs = fs.readdirSync(path.join(projDir, 'scenes')).filter(f => f.endsWith('.bsb'))
                 .map(f => path.join(projDir, 'scenes', f));
  const meshes = fs.readdirSync(path.join(projDir, 'assets')).filter(f => f.endsWith('.bmesh'))
                   .map(f => path.join(projDir, 'assets', f));
  const PYTHON = process.env.PYTHON || (process.platform === 'win32' ? 'python' : 'python3');
  const build = spawnSync(PYTHON, [
    'tools/build_game.py', SINGLE, 'shell/game.html', BUILT,
    '--start', SCENE, '--scenes', ...bsbs, '--assets', ...meshes,
    '--project-json', path.join(projDir, 'project.json'),
  ], { cwd: path.join(__dirname, '..'), encoding: 'utf8' });
  if (build.status !== 0) fail('build_game.py failed:\n' + (build.stdout || '') + (build.stderr || ''));
  const bp = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  try {
    await bp.goto(pathToFileURL(BUILT).href);
    await bp.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 40000 });
    const builtObj = await bp.evaluate(readObj, moved.name);
    if (!builtObj || builtObj.scene !== 'Courtyard' || builtObj.hp !== NEW_HP * 1000)
      fail('the standalone build did not boot the edited start scene: ' + JSON.stringify(builtObj));
    ok(`a standalone build boots "${builtObj.scene}" with the designer's edit, no server`);
  } finally {
    await bp.close();
    fs.rmSync(tmp, { recursive: true, force: true });
  }

  await api.delete(BASE + '/api/projects/' + SCRATCH).catch(() => {});
  const real = errors.filter(e => !e.includes('favicon') && !e.includes('Failed to load resource'));
  if (real.length) fail('page errors:\n' + real.join('\n'));
  ok('no console/page errors');
  console.log('PASS');
  await browser.close();
})();
