// E2E: THE FIXTURE PROJECTS OPEN AND EDIT IN THE EDITOR, in Edge (a check for renames of their props and scenes).
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_fixture_edit.js
//
// For each fixture scene, on a scratch copy of its project (never the committed one):
//   1. the editor opens the project on that scene (its default), with its objects;
//   2. a named object is found by name and moved (one object.set through the editor's undoable ops);
//   3. the scene saved to the server carries the move and the renamed names, and none of the old ones.
// Every wait is on a condition, never on a clock.
'use strict';
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const CASES = [
  { fixture: 'bighall', title: 'Hall', file: 'hall.bscene', object: 'Slab 1.1', want: ['SM_Slab_', 'SM_Rack', 'hall_faces', 'Rack 1'],
    gone: /SM_Book_|SM_Bookcase|SM_ReadingTable|hall_cover|"Book |Case \d/ },
  { fixture: 'candlelit', title: 'Lamp Room', file: 'lamp_room.bscene', object: 'Slab 1', want: ['"faces"', 'Slabs'],
    gone: /"covers"|"Book |"Books"|Cursed Book|Fallen Page|Reading Room/ },
];

(async () => {
  sweepScratch();
  const scratches = [];
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); await browser.close().catch(() => {}); scratches.forEach(s => s.cleanup()); process.exit(1); };
  const ok = m => console.log('  ok — ' + m);
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 }, deviceScaleFactor: 1 });
  await login(ctx.request);
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  for (const C of CASES) {
    const s = cloneProject(C.fixture, 'fxedit');
    scratches.push(s);
    await page.goto(BASE + '/editor.html');
    await page.waitForSelector(`[data-open="${s.name}"]`, { timeout: 30000 });
    await page.click(`[data-open="${s.name}"]`);
    await projectOpened(page, C.title);
    const n = await page.evaluate(() => Module._bliss_object_count());
    if (!(n > 0)) await fail(`${C.fixture}: the editor opened ${C.title} with no objects`);
    // 2. find the object by name and move it
    const id = await page.evaluate(name => {
      for (let e = 0, hi = Module._bliss_high_index(); e <= hi; e++)
        if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === name) return e;
      return -1;
    }, C.object);
    if (id < 0) await fail(`${C.fixture}: no object named "${C.object}" in ${C.title}`);
    const moved = await page.evaluate(id => { editOps('Move for the check', [{ op: 'object.set', id, pos: [1.25, 2.5, -0.75] }]); return true; }, id);
    if (!moved) await fail(`${C.fixture}: the move did not apply`);
    ok(`${C.fixture}: the editor opened ${C.title} (${n} objects) and moved "${C.object}"`);
    // 3. save and read it back
    await page.evaluate(() => saveSceneToServer());
    const saved = await page.evaluate(() => sceneName.replace(/\W+/g, '_').toLowerCase() + '.bscene');
    let xml = '';
    for (let t = 0; t < 100 && !/1250 2500 -750/.test(xml); t++) {
      const r = await ctx.request.get(BASE + '/api/scenes/' + encodeURIComponent(saved) + '?project=' + encodeURIComponent(s.name));
      xml = r.ok() ? await r.text() : '';
      if (!/1250 2500 -750/.test(xml)) await page.waitForTimeout(100);
    }
    const line = xml.split('\n').find(l => l.includes(`name="${C.object}"`)) || '';
    if (!/pos="1250 2500 -750"/.test(line)) await fail(`${C.fixture}: the saved ${saved} does not carry the move: ${line.trim().slice(0, 160)}`);
    const missing = C.want.filter(w => !xml.includes(w));
    if (missing.length) await fail(`${C.fixture}: the saved scene lacks ${missing.join(', ')}`);
    const old = xml.match(C.gone);
    if (old) await fail(`${C.fixture}: the saved scene still names "${old[0]}"`);
    ok(`${C.fixture}: saved as ${saved}, with the move, the new names and none of the old`);
  }
  if (errors.length) await fail('page errors: ' + errors.join(' | '));
  ok('no page errors');
  await browser.close();
  scratches.forEach(s => s.cleanup());
  console.log('E2E FIXTURE EDIT: ALL PASS');
})();
