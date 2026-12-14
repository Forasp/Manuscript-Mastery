// E2E: A GAME CHANGES ITS OWN SCENE, and its save survives the trip.
//
// WHAT THIS IS FOR. game/world_api.h gained world_scene_go / world_scene_load /
// world_scene_unload this pass, and the whole point of them is that they are
// reachable from GAME CODE — a component, in the sim, with no JavaScript in the
// middle. Everything else about the feature is provable natively and is:
// bliss_smoke covers the loader, the string-table merge, additive load/unload,
// the registry and the snapshot round trip, with negative controls.
//
// What only a browser can answer, and what this therefore asks:
//
//   1. a real mouse press on a button in a running game moves it to a
//      DIFFERENT SCENE — the request reaches the shell, the shell fetches the
//      right bytes, and the world is replaced at a frame boundary rather than
//      inside the tick that asked (a load mid-tick is a crash, not a failure);
//   2. the way BACK works too, from a scene that used to be a one-way door;
//   3. THE SAVE RECORD SURVIVES BOTH CROSSINGS. It is cheap to believe and
//      expensive to be wrong about: a game's record is often a process-lifetime
//      static, so it "obviously" survives — right up until some scene's on_start
//      assigns a fresh one, which reads like teardown when it is not.
//
// The game here is the fixture game (tests/fixtures/game: TestFlow reads the
// buttons, an engine built with -DBLISS_TEST_FIXTURES=ON) in the fixture
// project: a courtyard with a button to the hall, a hall with a button back and
// a counter that persists.
//
// THE NEGATIVE CONTROL is count==0. Every assertion below is about a number
// that must be non-zero and must be a number this test PUT there, so a run
// that navigated nowhere, or landed on a fresh save, fails instead of passing
// on a default that happens to match.
'use strict';
const { chromium } = require('playwright');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');

const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
sweepScratch();
const scratch = cloneProject('sample', 'flow');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1600, height: 950 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  const fail = async msg => {
    console.error('FAIL: ' + msg);
    try { await page.screenshot({ path: shotPath('scene-flow-FAIL.png') }); } catch (e) { /**/ }
    try { await browser.close(); } catch (e) { /**/ }
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);

  const sceneName = () => page.evaluate(
    () => UTF8ToString(Module._bliss_scene_name()));
  const loadedScenes = () => page.evaluate(() => {
    const out = [];
    for (let i = 0; i < Module._bliss_scene_loaded_count(); i++)
      out.push(UTF8ToString(Module._bliss_scene_loaded_id(i)));
    return out;
  });
  // The record, read where it actually lives: the engine's persistence mirror.
  // Reading a LABEL would prove the label, and a label is repainted by the same
  // code path on both sides of a scene change; the record is the thing that has
  // to have crossed.
  const count = () => page.evaluate(() => {
    for (let i = 0; i < Module._bliss_persist_count(); i++)
      if (UTF8ToString(Module._bliss_persist_key(i)) === 'test.count')
        return Number(UTF8ToString(Module._bliss_persist_text(i))) || 0;
    return 0;
  });
  const hasUi = ev => page.evaluate(e => {
    Module._bliss_ui_draw_list();
    return Module.ccall('bliss_ui_find', 'number', ['string'], [e]) >= 0;
  }, ev);
  const goTo = async (ev, name) => {
    await clickUi(ev);
    await page.waitForFunction(n => UTF8ToString(Module._bliss_scene_name()) === n,
      name, { timeout: 15000 }).catch(async () => {
        await fail(`"${ev}" did not change scene to "${name}"; on "${await sceneName()}"`);
      });
    await page.waitForTimeout(500);
  };

  const clickUi = async ev => {
    const pt = await page.evaluate(e => {
      Module._bliss_ui_draw_list();
      const n = Module.ccall('bliss_ui_find', 'number', ['string'], [e]);
      if (n < 0) return null;
      const r = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k));
      const cv = document.querySelector('canvas');
      const b = cv.getBoundingClientRect();
      const sx = b.width / cv.width, sy = b.height / cv.height;
      return { x: b.left + (r[0] + r[2] / 2) * sx, y: b.top + (r[1] + r[3] / 2) * sy };
    }, ev);
    if (!pt) throw new Error(`no UI node raises "${ev}"`);
    await page.mouse.click(pt.x, pt.y);
    await page.waitForTimeout(250);
  };

  await login(page.context().request);
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await projectOpened(page, 'Courtyard');
  if (!await page.evaluate(() => Module.ccall('bliss_comp_find', 'number', ['string'], ['TestFlow']) >= 0))
    await fail('no TestFlow: run against an engine built with -DBLISS_TEST_FIXTURES=ON');
  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_authoring() === 0, null, { timeout: 10000 });
  await page.waitForTimeout(900);

  // ---- 0. the registry knows what it loaded ---------------------------------
  // The id is the one the SHELL asked for, not the designer's label inside the
  // file, because the id is what an unload has to match.
  const loaded0 = await loadedScenes();
  if (loaded0.length !== 1)
    await fail(`expected exactly one loaded scene, got ${JSON.stringify(loaded0)}`);
  ok(`the scene registry holds one scene: ${JSON.stringify(loaded0)}`);
  await page.screenshot({ path: shotPath('scene-flow-01-courtyard.png') });

  // ---- 1. a button in the GAME changes the SCENE ----------------------------
  await goTo('test.go.hall', 'Hall');
  if (!await hasUi('test.count')) await fail('the scene says "Hall" but has no counter button');
  ok('a UI button in a running game loaded a different scene, and it is that scene');
  await page.screenshot({ path: shotPath('scene-flow-02-hall.png') });

  // ---- 2. put something in the record that only this run could have put there --
  await clickUi('test.count');
  await clickUi('test.count');
  await page.waitForTimeout(700);         // the persist mirror flushes on a timer
  const before = await count();
  if (before !== 2) await fail(`expected the counter at 2 after two presses, got ${before}`);
  ok('the counter button wrote 2 into the persisted record');

  // ---- 3. and BACK works, and THE RECORD CROSSED ------------------------------
  await goTo('test.go.courtyard', 'Courtyard');
  const across = await count();
  if (across !== before)
    await fail(`the record did not survive the scene change: ${before} before, ${across} after`);
  ok(`back to the courtyard, and the record crossed intact (${across})`);
  await goTo('test.go.hall', 'Hall');
  const back = await count();
  if (back !== before) await fail(`the record did not survive the round trip: ${before} → ${back}`);
  ok(`the record survived the round trip as well (${back})`);
  await page.screenshot({ path: shotPath('scene-flow-03-back.png') });

  // ---- 4. the world really was REPLACED, not stacked -------------------------
  // A "scene change" that left the old scene's objects behind would pass every
  // assertion above and be a leak that grows with every navigation.
  const loaded1 = await loadedScenes();
  if (loaded1.length !== 1)
    await fail(`after three scene changes the registry holds ` +
               `${JSON.stringify(loaded1)} — a replace must not stack`);
  if (await hasUi('test.go.hall'))
    await fail('the courtyard\'s button is still present in the hall — the world was not replaced');
  ok('a replace REPLACES: one scene in the registry, and the old scene\'s UI is gone');

  // a resource 404 is the sprite/clip lookup trying the project's folder before the
  // shared library (the order the shells document), not an error
  const real = errors.filter(e => !e.includes('Failed to load resource'));
  if (real.length) await fail('page errors: ' + real.join(' | '));
  ok('no console/page errors');
  console.log('PASS');
  await browser.close();
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
