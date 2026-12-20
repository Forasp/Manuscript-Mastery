// E2E: an empty object's dashed ring (editor.html drawOverlay ▸ EMPTY RINGS) shows only when the object is selected or
// hovered in the Scene Graph, or is under one that is. A wall of shelves with thousands of empty slots was a dotted fog;
// select the shelf and its slots' rings appear. Read from window.__emptyRings: how many empty objects the overlay
// would ring this frame (before the camera's cut, so the count does not depend on where the view looks).
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error' && !/404|favicon/.test(m.text())) errors.push('console: ' + m.text()); });
  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const W = { timeout: 20000 };
  const until = (fn, arg, what) => page.waitForFunction(fn, arg, W).catch(() => fail('timed out waiting for ' + what));
  const frames = n => page.evaluate(k => new Promise(r => {
    let i = 0; const f = () => (++i >= k ? r() : requestAnimationFrame(f)); requestAnimationFrame(f);
  }), n);

  await login(page.context().request);
  await page.goto(BASE + '/editor.html?home=0');
  await until(() => typeof engineReady !== 'undefined' && engineReady && typeof editOps === 'function', null, 'the editor to be ready');
  await frames(3);

  // a shelf (it has a mesh) holding 5 empty slots, one of which holds 2 empty sub-slots; and 3 loose empty objects
  const S = await page.evaluate(() => {
    Module.ccall('bliss_scene_new', null, ['string'], ['Rings Test']);
    Module._bliss_scene_finish();
    afterSceneRebuild();
    const ops = [objectOps(-1, 'Shelf', 0, 0, -6000, { as: '$s', components: { MeshRenderer: { mesh: '' } } })];
    for (let j = 0; j < 5; j++) ops.push(objectOps('$s', `Slot-${j}`, (j - 2) * 400, 1000, 0, j === 0 ? { as: '$slot' } : {}));
    ops.push(objectOps('$slot', 'Sub-A', 0, 100, 0), objectOps('$slot', 'Sub-B', 0, 200, 0));
    for (let j = 0; j < 3; j++) ops.push(objectOps(-1, `Loose-${j}`, (j - 1) * 3000, 0, -9000));
    const r = editOps('setup', ops, 'all');
    Module._bliss_select_clear(); pollSelection(true);
    const id = n => names.indexOf(n);
    return { shelf: id('Shelf'), slot0: id('Slot-0'), loose: id('Loose-0'), kinds: ['Shelf', 'Slot-0', 'Loose-0'].map(n => kinds[id(n)]), made: r && r.length };
  });
  if (S.shelf < 0 || S.slot0 < 0 || S.loose < 0) fail('the scene was not built: ' + JSON.stringify(S));
  if (S.kinds[1] !== 0 || S.kinds[2] !== 0) fail('the slots are not empty objects (kinds ' + S.kinds + ')');
  ok('scene: a shelf with 5 empty slots (one holding 2), and 3 loose empty objects');

  const rings = async () => { await frames(3); return page.evaluate(() => window.__emptyRings); };
  const select = async e => { await page.evaluate(x => { if (x < 0) Module._bliss_select_clear(); else Module._bliss_select_single(x); pollSelection(true); }, e); };

  await select(-1);
  if (await rings() !== 0) fail(`nothing selected: ${await rings()} rings (want 0)`);
  ok('nothing selected: no empty object is ringed');

  await select(S.shelf);
  if (await rings() !== 7) fail(`the shelf selected: ${await rings()} rings (want its 7 empty descendants)`);
  ok('the shelf selected: its 5 slots and 2 sub-slots are ringed, the loose objects are not');

  await select(S.slot0);
  if (await rings() !== 3) fail(`one slot selected: ${await rings()} rings (want the slot and its 2 sub-slots)`);
  ok('one slot selected: it and its 2 sub-slots');

  await select(S.loose);
  if (await rings() !== 1) fail(`a loose empty object selected: ${await rings()} rings (want 1)`);
  ok('a loose empty object selected: just it');

  // the Scene Graph's hovered row does the same, with nothing selected
  await select(-1);
  await until(x => !!document.getElementById('tn-' + x), S.shelf, "the shelf's Scene Graph row");
  await page.hover('#tn-' + S.shelf + ' .nm');
  if (await rings() !== 7) fail(`the shelf hovered in the Scene Graph: ${await rings()} rings (want 7)`);
  ok("the shelf hovered in the Scene Graph: its slots' rings show");
  await page.mouse.move(700, 450);
  if (await rings() !== 0) fail(`the pointer off the Scene Graph: ${await rings()} rings (want 0)`);
  ok('the pointer off the Scene Graph: they go again');

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('\nPASS — empty rings only under the selection or the hovered Scene Graph row');
  await browser.close();
})();
