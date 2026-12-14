// E2E: the PROJECT OWNER's loop, with NO command line and no JSON editing.
//
// What this covers:
//   1. Scene management — create / rename / delete a scene from the File menu,
//      with project.json (scenes[] and default_scene) staying consistent, and a
//      refusal when you aim at the scene the game starts on.
//   2. Project Settings — the starting scene is a dropdown, and it persists.
//   3. Publish — the published index names the start scene the settings chose.
//
// project.json and the probe scenes are restored at the end.
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { projectDir } = require('../tools/projects_dir.js');   // wherever the project lives

// Work on a COPY of the fixture project: an interrupted run must never leave
// edits in anything committed (see tests/lib/scratch_project.js).
sweepScratch();
const scratch = cloneProject('sample', 'project');
const PROJECT = scratch.name;
process.on('exit', () => scratch.cleanup());
const fs = require('fs');
const path = require('path');

const REPO = path.join(__dirname, '..');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const PROBE = 'e2e_probe';
const PROBE2 = 'e2e_probe_renamed';
const START = 'courtyard.bscene';

const PJ = projectDir(PROJECT, 'project.json');
const scenePath = id => projectDir(PROJECT, 'scenes', id);

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  const api = page.context().request;
  await login(api);

  const ORIGINAL_PJ = fs.readFileSync(PJ, 'utf8');
  const rm = p => { try { fs.unlinkSync(p); } catch (e) {} };
  const restore = async () => {
    for (const id of [PROBE, PROBE2])
      for (const ext of ['.bscene', '.bsb']) rm(scenePath(id + ext));
    fs.writeFileSync(PJ, ORIGINAL_PJ);
  };
  const fail = async msg => {
    await restore().catch(() => {});
    await browser.close().catch(() => {});
    console.error('FAIL: ' + msg);
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);
  const pj = () => JSON.parse(fs.readFileSync(PJ, 'utf8'));

  const menu = async (m, item) => {
    await page.click(`#m-${m} > button`);
    await page.click(item);
  };
  const openSettings = async () => {
    await menu('project', '[data-act="projsettings"]');
    await page.waitForSelector('#proj-backdrop:not([hidden])');
    await page.waitForTimeout(400);
  };
  const saveSettings = async () => {
    await page.click('#proj-save');
    await page.waitForSelector('#proj-backdrop[hidden]', { state: 'attached', timeout: 10000 });
    await page.waitForTimeout(400);
  };

  // ---- 0. open the project -------------------------------------------------
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await page.waitForFunction(n => typeof PROJ !== 'undefined' &&
    PROJ.name === n && engineReady, PROJECT, { timeout: 30000 });
  ok(`project ${PROJECT} open`);

  // ---- 1. create a scene ---------------------------------------------------
  await menu('file', '#mi-scenenew');
  await page.waitForSelector('#scene-backdrop:not([hidden])');
  await page.fill('#scene-dlg-name', PROBE);
  await page.click('#scene-dlg-ok');
  await page.waitForSelector('#scene-backdrop[hidden]', { state: 'attached', timeout: 20000 });
  await page.waitForTimeout(600);
  if (!fs.existsSync(scenePath(PROBE + '.bscene')) ||
      !fs.existsSync(scenePath(PROBE + '.bsb')))
    await fail('New Scene did not write both the .bscene and its .bsb');
  if (!pj().scenes.includes(PROBE + '.bscene'))
    await fail('New Scene did not register the scene in project.json scenes[]');
  const listed = await (await api.get(`${BASE}/api/scenes?project=${PROJECT}`)).json();
  if (!listed.includes(PROBE + '.bscene'))
    await fail('the new scene is not in the project scene list');
  const opened = await page.evaluate(() => UTF8ToString(Module._bliss_scene_name()));
  if (!/probe/i.test(opened)) await fail('the new scene did not open: ' + opened);
  ok(`File ▸ New Scene in Project… created ${PROBE}.bscene + .bsb, registered it, ` +
     `and opened it ("${opened}")`);

  // ---- 2. Project Settings: the starting scene is a dropdown ---------------
  await openSettings();
  const before = await page.evaluate(() => ({
    start: $('proj-start').value, opts: [...$('proj-start').options].map(o => o.value) }));
  if (before.start !== START) await fail('the start dropdown does not show the setting: ' + JSON.stringify(before));
  if (!before.opts.includes(PROBE + '.bscene')) await fail('the start dropdown does not offer the new scene');
  await page.selectOption('#proj-start', PROBE + '.bscene');
  await saveSettings();
  let s = pj();
  if (s.default_scene !== PROBE + '.bscene') await fail('default_scene did not persist: ' + s.default_scene);
  if (!s.heaps || !s.title || !(s.scenes || []).length)
    await fail('saving settings dropped existing keys: ' + JSON.stringify(Object.keys(s)));
  ok('Project Settings sets the starting scene; project.json keeps every other key');

  await openSettings();
  const reopened = await page.evaluate(() => $('proj-start').value);
  if (reopened !== PROBE + '.bscene') await fail('reopened settings show ' + reopened);
  await page.click('#proj-cancel');
  ok('reopening Project Settings shows the saved starting scene');

  // ---- 3. Publish names it as the start --------------------------------------
  await menu('file', '#mi-publish');
  await page.waitForFunction(() =>
    document.getElementById('console-out').textContent.includes('play it'),
    null, { timeout: 60000 });
  const index = await (await api.get(BASE + '/published/index.json')).json();
  if (index.start !== PROBE) await fail('the published index starts on ' + index.start);
  ok('Publish for Playtest writes the chosen start into published/index.json');

  // ---- 4. rename: files AND every project.json reference move -------------
  await menu('file', '#mi-scenerename');
  await page.waitForSelector('#scene-backdrop:not([hidden])');
  await page.selectOption('#scene-dlg-pick', PROBE);
  await page.fill('#scene-dlg-name', PROBE2);
  await page.click('#scene-dlg-ok');
  await page.waitForSelector('#scene-backdrop[hidden]', { state: 'attached', timeout: 20000 });
  await page.waitForTimeout(400);
  if (fs.existsSync(scenePath(PROBE + '.bscene')) ||
      !fs.existsSync(scenePath(PROBE2 + '.bscene')) ||
      !fs.existsSync(scenePath(PROBE2 + '.bsb')))
    await fail('rename did not move both the .bscene and the .bsb');
  s = pj();
  if (!s.scenes.includes(PROBE2 + '.bscene') || s.scenes.includes(PROBE + '.bscene'))
    await fail('rename did not update scenes[]: ' + JSON.stringify(s.scenes));
  if (s.default_scene !== PROBE2 + '.bscene')
    await fail('rename left the starting scene dangling: ' + s.default_scene);
  ok(`File ▸ Rename Scene… moved ${PROBE} → ${PROBE2} and re-pointed scenes[] + default_scene`);

  // ---- 5. delete refuses the scene the game starts on ---------------------
  await menu('file', '#mi-scenedelete');
  await page.waitForSelector('#scene-backdrop:not([hidden])');
  await page.selectOption('#scene-dlg-pick', PROBE2);
  await page.click('#scene-dlg-ok');
  await page.waitForTimeout(600);
  const refusal = await page.evaluate(() => ({
    open: !$('scene-backdrop').hidden, err: $('scene-dlg-err').textContent }));
  if (!refusal.open || !/starting scene/i.test(refusal.err))
    await fail('deleting the starting scene was not refused clearly: ' + JSON.stringify(refusal));
  if (!fs.existsSync(scenePath(PROBE2 + '.bscene')))
    await fail('the starting scene was deleted despite the refusal');
  await page.click('#scene-dlg-cancel');
  ok("Delete Scene refuses the project's starting scene, with a reason");

  // ---- 6. point the start elsewhere, then the delete goes through ----------
  await openSettings();
  await page.selectOption('#proj-start', START);
  await saveSettings();
  await menu('file', '#mi-scenedelete');
  await page.waitForSelector('#scene-backdrop:not([hidden])');
  await page.selectOption('#scene-dlg-pick', PROBE2);
  await page.click('#scene-dlg-ok');
  await page.waitForSelector('#scene-backdrop[hidden]', { state: 'attached', timeout: 20000 });
  await page.waitForTimeout(400);
  if (fs.existsSync(scenePath(PROBE2 + '.bscene')) ||
      fs.existsSync(scenePath(PROBE2 + '.bsb')))
    await fail('delete left files behind');
  s = pj();
  if (s.scenes.includes(PROBE2 + '.bscene') || s.default_scene !== START)
    await fail('delete left project.json dangling: ' + JSON.stringify(s));
  ok('File ▸ Delete Scene… removed the .bscene + .bsb and de-registered it');

  const real = errors.filter(e => !e.includes('favicon') &&
                                  !e.includes('Failed to load resource'));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no console/page errors');

  await restore();
  await browser.close();
  console.log('e2e_project: PASS — scenes and project settings are editor work');
})();
