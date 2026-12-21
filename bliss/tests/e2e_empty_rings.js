// E2E: which mesh-less objects the editor's overlay rings (editor.html drawOverlay). One level, never a whole subtree:
//   * nothing selected: the mesh-less objects at the scene's top level;
//   * a selection: each selected object (if mesh-less) and its DIRECT mesh-less children, not their children;
//   * several selected: the direct children of each.
// Read from window.__emptyRings, the mesh-less objects ringed this frame, counted before the off-screen cut so the count
// does not depend on where the camera looks.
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
  const rings = async () => { await frames(3); return page.evaluate(() => window.__emptyRings); };
  const select = ids => page.evaluate(k => {
    Module._bliss_select_clear();
    for (const e of k) Module._bliss_select_toggle(e);
    pollSelection(true);
  }, ids);

  await login(page.context().request);
  await page.goto(BASE + '/editor.html?home=0');
  await until(() => typeof engineReady !== 'undefined' && engineReady && typeof editOps === 'function', null, 'the editor to be ready');
  await frames(3);

  // a new scene, and what it rings before anything is added (whatever top-level mesh-less objects a new scene has)
  await page.evaluate(() => {
    Module.ccall('bliss_scene_new', null, ['string'], ['Rings Test']);
    Module._bliss_scene_finish();
    afterSceneRebuild();
    Module._bliss_select_clear(); pollSelection(true);
  });
  const base = await rings();
  // a parent WITH a mesh holding 4 mesh-less children, the first holding 2 mesh-less grandchildren; 3 top-level
  // mesh-less objects
  const S = await page.evaluate(() => {
    const ops = [objectOps(-1, 'Parent', 0, 0, -6000, { as: '$p', components: { MeshRenderer: { mesh: '' } } })];
    for (let j = 0; j < 4; j++) ops.push(objectOps('$p', `Child-${j}`, (j - 2) * 400, 1000, 0, j === 0 ? { as: '$c' } : {}));
    ops.push(objectOps('$c', 'Grandchild-A', 0, 100, 0), objectOps('$c', 'Grandchild-B', 0, 200, 0));
    for (let j = 0; j < 3; j++) ops.push(objectOps(-1, `Top-${j}`, (j - 1) * 3000, 0, -9000));
    editOps('setup', ops, 'all');
    Module._bliss_select_clear(); pollSelection(true);
    const id = n => names.indexOf(n);
    return { parent: id('Parent'), child: id('Child-0'), top: id('Top-0'), gk: kinds[id('Grandchild-A')], ck: kinds[id('Child-0')], pk: kinds[id('Parent')] };
  });
  if (S.parent < 0 || S.child < 0 || S.top < 0) fail('the scene was not built: ' + JSON.stringify(S));
  if (S.ck !== 0 || S.gk !== 0 || S.pk === 0) fail(`the kinds are not as built (parent ${S.pk}, child ${S.ck}, grandchild ${S.gk})`);
  ok('scene: a parent with a mesh, 4 mesh-less children (one with 2 mesh-less grandchildren), 3 top-level mesh-less objects');

  let n = await rings();
  if (n !== base + 3) fail(`nothing selected: ${n} rings (want the ${base} a new scene has + the 3 top-level ones)`);
  ok(`nothing selected: the top level only (${n}), no child or grandchild`);

  await select([S.parent]);
  if ((n = await rings()) !== 4) fail(`the parent selected: ${n} rings (want its 4 direct children)`);
  ok('the parent selected: its 4 direct mesh-less children, not the grandchildren, not the top level');

  await select([S.child]);
  if ((n = await rings()) !== 3) fail(`a mesh-less child selected: ${n} rings (want it and its 2 children)`);
  ok('a mesh-less child selected: it and its 2 direct children');

  await select([S.parent, S.top]);
  if ((n = await rings()) !== 5) fail(`two selected: ${n} rings (want the parent's 4 children + the top-level object itself)`);
  ok("two selected: the parent's direct children and the other selected object");

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('\nPASS — mesh-less rings one level deep: the top level, or the selection and its direct children');
  await browser.close();
})();
