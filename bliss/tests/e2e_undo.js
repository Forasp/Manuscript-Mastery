// E2E: undo/redo — ONE history for designer edits and agent batches alike.
// Every assertion reads the ENGINE (bliss_comp_get / bliss_object_*), not the
// DOM: the point of routing the editor through the op protocol is that the
// scene really goes back, not that a panel looks right.
const { chromium } = require('playwright');

const { BASE } = require('./lib/env.js');

const { login } = require('./lib/login.js');
(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message + '\n' + (e.stack||'')));
  page.on('console', m => { if (m.type() === 'error' && !/404|favicon/.test(m.text()))
                              errors.push('console: ' + m.text()); });

  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  const api = page.context().request;

  await login(api);
  await page.goto(BASE + '/editor.html?home=0');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
    (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(),
    null, { timeout: 20000 });
  await page.waitForTimeout(600);

  // a scene of our own making: two groups of mesh objects carrying the fixture
  // game's TestStats (an engine built with -DBLISS_TEST_FIXTURES=ON), each group
  // added by ONE edit, as a designer's "add" would be
  const scene = await page.evaluate(() => {
    Module.ccall('bliss_scene_new', null, ['string'], ['Undo Test']);
    Module._bliss_scene_finish();
    afterSceneRebuild();
    if (Module.ccall('bliss_comp_find', 'number', ['string'], ['TestStats']) < 0)
      return { error: 'no TestStats: run against an engine built with -DBLISS_TEST_FIXTURES=ON' };
    const group = (name, n, x, z) => {
      const ops = [objectOps(-1, name, x * 1000, 0, z * 1000, { as: '$g' })];
      for (let j = 0; j < n; j++)
        ops.push(objectOps('$g', `${name}-${j + 1}`, j * 9000, 0, 0,
          { components: { MeshRenderer: { mesh: '' }, TestStats: { hp: 30, max_hp: 30 } } }));
      editOps(`Add "${name}"`, ops, 'all');
    };
    group('Alpha', 3, 0, 0);
    group('Bravo', 2, 60, 60);
    const roots = topLevelObjects().filter(e => /^(Alpha|Bravo)$/.test(UTF8ToString(Module._bliss_object_name(e))));
    return { alpha: roots[0], bravo: roots[1], obj: Module._bliss_object_first_child(roots[0]),
             hist: HISTORY.undo.length };
  });
  if (scene.error) fail(scene.error);
  if (scene.hist !== 2) fail('two add actions should be two history entries: ' + scene.hist);
  ok('scene built through the protocol — 2 groups, 2 history entries');

  const select = e => page.evaluate(x => {
    Module._bliss_select_single(x); pollSelection(true); buildInspector();
  }, e);
  // the shortcut deliberately does NOT fire while a text field has focus, so
  // leave the field first — exactly what a designer's next click does
  const blur = () => page.evaluate(() => document.activeElement && document.activeElement.blur());
  const undo = async () => { await blur(); await page.keyboard.press('Control+z'); await page.waitForTimeout(120); };
  const redo = async () => { await blur(); await page.keyboard.press('Control+Shift+z'); await page.waitForTimeout(120); };
  const posMilli = e => page.evaluate(x =>
    [0, 1, 2].map(a => Module._bliss_object_get_pos_milli(x, a)), e);

  // ---- 1. a transform edit typed into the inspector -------------------------
  await select(scene.obj);
  const p0 = await posMilli(scene.obj);
  await page.fill('#f-px', '42');
  await page.locator('#f-px').dispatchEvent('change');
  await page.waitForTimeout(120);
  if ((await posMilli(scene.obj))[0] !== 42000) fail('typed position never reached the engine');
  await undo();
  if ((await posMilli(scene.obj))[0] !== p0[0])
    fail('undo did not restore the position: ' + (await posMilli(scene.obj))[0]);
  await redo();
  if ((await posMilli(scene.obj))[0] !== 42000) fail('redo did not re-apply the position');
  await undo();
  ok('transform edit: undo restores, redo re-applies (engine milli values)');

  // ---- 2. a reflected component field ---------------------------------------
  const hp = await page.evaluate(e => {
    const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestStats']);
    const c = GAME_COMPONENTS.find(x => x.name === 'TestStats');
    const fi = c.fields.findIndex(f => f.name === 'hp');
    return { t, fi, before: Module._bliss_comp_get(t, e, fi) };
  }, scene.obj);
  const hpBox = `.compfield[data-c="${hp.t}"][data-f="${hp.fi}"]`;
  await page.locator(hpBox).last().fill('137');
  await page.locator(hpBox).last().dispatchEvent('change');
  await page.waitForTimeout(120);
  const readHp = () => page.evaluate(([t, fi, e]) => Module._bliss_comp_get(t, e, fi),
                                     [hp.t, hp.fi, scene.obj]);
  if (await readHp() !== 137000) fail('component field edit did not reach the engine: ' + await readHp());
  await undo();
  if (await readHp() !== hp.before)
    fail(`undo did not restore TestStats.hp: ${await readHp()} ≠ ${hp.before}`);
  await redo();
  if (await readHp() !== 137000) fail('redo did not re-apply TestStats.hp');
  await undo();
  ok('component field edit: undo/redo round-trips TestStats.hp through the engine');

  // ---- 3. duplicate ---------------------------------------------------------
  await select(scene.obj);
  const n0 = await page.evaluate(() => Module._bliss_object_count());
  await page.keyboard.press('Control+d');
  await page.waitForTimeout(200);
  const n1 = await page.evaluate(() => Module._bliss_object_count());
  if (n1 !== n0 + 1) fail(`duplicate should add one object: ${n0} → ${n1}`);
  await undo();
  if (await page.evaluate(() => Module._bliss_object_count()) !== n0)
    fail('undo did not remove the duplicate');
  await redo();
  if (await page.evaluate(() => Module._bliss_object_count()) !== n0 + 1)
    fail('redo did not bring the duplicate back');
  await undo();
  ok('duplicate: undo destroys the copy, redo recreates it');

  // ---- 4. DELETE a subtree — the hard one -----------------------------------
  // Alpha is root #0 with three children; one child carries a hand-set hp.
  const snap = await page.evaluate(([alpha, t, fi]) => {
    const kids = [];
    for (let c = Module._bliss_object_first_child(alpha); c >= 0;
         c = Module._bliss_object_next_sibling(c))
      kids.push({ name: UTF8ToString(Module._bliss_object_name(c)),
                  hp: Module._bliss_comp_get(t, c, fi),
                  pos: [0, 1, 2].map(a => Module._bliss_object_get_pos_milli(c, a)) });
    return { name: UTF8ToString(Module._bliss_object_name(alpha)),
             index: Module._bliss_object_child_index(alpha),
             count: Module._bliss_object_count(), kids };
  }, [scene.alpha, hp.t, hp.fi]);
  if (snap.index !== 0 || snap.kids.length !== 3)
    fail('test setup: Alpha should be root #0 with 3 children — ' + JSON.stringify(snap));

  await select(scene.alpha);
  await page.evaluate(() => menuAction('delete'));
  await page.waitForTimeout(200);
  const gone = await page.evaluate(n => topLevelObjects()
    .every(e => UTF8ToString(Module._bliss_object_name(e)) !== n), snap.name);
  if (!gone) fail('delete left the object in the scene');
  if (await page.evaluate(() => Module._bliss_object_count()) !== snap.count - 4)
    fail('delete did not take the whole subtree');

  await undo();
  const back = await page.evaluate(([nm, t, fi]) => {
    const roots = topLevelObjects();
    const e = roots.find(r => UTF8ToString(Module._bliss_object_name(r)) === nm);
    if (e === undefined) return null;
    const kids = [];
    for (let c = Module._bliss_object_first_child(e); c >= 0;
         c = Module._bliss_object_next_sibling(c))
      kids.push({ name: UTF8ToString(Module._bliss_object_name(c)),
                  hp: Module._bliss_comp_get(t, c, fi),
                  pos: [0, 1, 2].map(a => Module._bliss_object_get_pos_milli(c, a)) });
    return { index: Module._bliss_object_child_index(e), count: Module._bliss_object_count(),
             kids, inTree: !!document.getElementById('tn-' + e) };
  }, [snap.name, hp.t, hp.fi]);
  if (!back) fail('undo did not bring the deleted subtree back');
  if (back.count !== snap.count) fail(`object count after undo: ${back.count} ≠ ${snap.count}`);
  if (back.index !== snap.index)
    fail(`undone delete landed at sibling index ${back.index}, was ${snap.index}`);
  if (JSON.stringify(back.kids) !== JSON.stringify(snap.kids))
    fail('children/component values differ after undo:\n' +
         JSON.stringify(snap.kids) + '\n' + JSON.stringify(back.kids));
  if (!back.inTree) fail('the restored subtree is not in the scene-graph panel');
  await redo();
  if (!await page.evaluate(n => topLevelObjects()
        .every(e => UTF8ToString(Module._bliss_object_name(e)) !== n), snap.name))
    fail('redo did not delete it again');
  await undo();
  ok('delete: undo restores the whole subtree — children, component values, ' +
     `sibling index ${snap.index}, and the panel`);

  // ---- 5. a UI edit ---------------------------------------------------------
  // Made through the ui.add op, not the old +Canvas/+Text buttons: interface
  // objects are ordinary objects carrying UI components, so there is no
  // separate "add a Canvas" affordance any more. uiSel still follows the
  // selection, which is what the undo assertions below read.
  const uiIds = await page.evaluate(() => {
    const r = [];
    const c = editOps('Add Canvas', [{ op: 'ui.add', type: 'canvas' }], 'all');
    Module._bliss_select_single(c[0].id); pollSelection(true);
    r.push(uiSel);
    const t = editOps('Add Text', [{ op: 'ui.add', type: 'text',
                                     parent: c[0].id, text: 'Text' }], 'all');
    Module._bliss_select_single(t[0].id); pollSelection(true);
    r.push(uiSel);
    return r;
  });
  await page.waitForTimeout(200);
  const text = uiIds[1];
  if (!(text >= 0)) fail('the UI bar did not create a Text node');
  const uiText = () => page.evaluate(n => UTF8ToString(Module._bliss_ui_text(n)), text);
  const t0 = await uiText();
  await page.fill('#ui-text', 'SCORE 42');
  await page.locator('#ui-text').dispatchEvent('change');
  await page.waitForTimeout(150);
  if (await uiText() !== 'SCORE 42') fail('UI text edit did not reach the engine');
  await undo();
  if (await uiText() !== t0) fail(`undo did not restore the UI text: "${await uiText()}"`);
  await redo();
  if (await uiText() !== 'SCORE 42') fail('redo did not re-apply the UI text');
  await undo();
  // and the widget itself undoes away
  await undo();
  if (await page.evaluate(n => Module._bliss_ui_alive(n) === 1, text))
    fail('undo did not remove the Text widget the UI bar added');
  await undo();
  ok('UI edit: text change and widget creation both undo through ui.set / ui.add');

  // ---- 6. an AGENT batch undoes as ONE step ---------------------------------
  await page.waitForFunction(() => serverMode === true && isAdmin(), null, { timeout: 10000 });
  await page.click('#m-project > button');
  await page.click('#mi-agentctl');
  await page.waitForFunction(() => AGENT.on === true, null, { timeout: 5000 });
  for (let i = 0; i < 50; i++) {
    const s = await (await api.get(BASE + '/api/editor/status')).json();
    if (s.attached) break;
    await sleep(200);
  }
  const beforeAgent = await page.evaluate(() => Module._bliss_object_count());
  const depth0 = await page.evaluate(() => HISTORY.undo.length);
  const res = await api.post(BASE + '/api/editor/ops', { data: { ops: [
    { op: 'object.create', name: 'Agent Root', as: '$r', pos: [3, 0, 3],
      components: { TestStats: { hp: 90, max_hp: 90 } } },
    { op: 'object.create', parent: '$r', name: 'Agent Kid A' },
    { op: 'object.create', parent: '$r', name: 'Agent Kid B' },
    { op: 'component.attach', id: '$r', type: 'TestMover', fields: { speed: 12 } },
  ] } });
  const rj = await res.json();
  if (!rj.ok) fail('agent batch failed: ' + JSON.stringify(rj));
  await page.waitForTimeout(300);
  const afterAgent = await page.evaluate(() => Module._bliss_object_count());
  if (afterAgent !== beforeAgent + 3) fail('agent batch did not create 3 objects');
  const depth1 = await page.evaluate(() => HISTORY.undo.length);
  if (depth1 !== depth0 + 1)
    fail(`an agent batch must be ONE history entry, got ${depth1 - depth0}`);
  if (!/Agent Batch/.test(await page.evaluate(() => $('mi-undo').textContent)))
    fail('the Edit menu does not name the agent batch');
  await undo();
  if (await page.evaluate(() => Module._bliss_object_count()) !== beforeAgent)
    fail('one undo did not remove the whole agent batch');
  if (await page.evaluate(() => topLevelObjects()
        .some(e => UTF8ToString(Module._bliss_object_name(e)) === 'Agent Root')))
    fail('the agent-created root survived undo');
  await redo();
  if (await page.evaluate(() => Module._bliss_object_count()) !== afterAgent)
    fail('redo did not re-apply the agent batch');
  await undo();
  await page.click('#m-project > button');
  await page.click('#mi-agentctl');
  await page.waitForFunction(() => AGENT.on === false, null, { timeout: 5000 });
  ok('an agent batch pushed through /api/editor/ops is ONE undo step, labelled "Agent Batch"');

  // ---- 7. the depth cap holds, and the scene survives it --------------------
  const cap = await page.evaluate(e => {
    historyClear('test');
    const cap = HISTORY.cap;
    const start = Module._bliss_object_get_pos_milli(e, 0);
    for (let i = 1; i <= cap + 20; i++)
      editOps('Nudge ' + i, [{ op: 'object.set', id: e, pos: [i, 0, 0] }]);
    return { cap, depth: HISTORY.undo.length, start,
             now: Module._bliss_object_get_pos_milli(e, 0), count: Module._bliss_object_count() };
  }, scene.obj);
  if (cap.depth !== cap.cap) fail(`history grew past the cap: ${cap.depth} > ${cap.cap}`);
  const drained = await page.evaluate(e => {
    while (HISTORY.undo.length) doUndo();
    return { depth: HISTORY.undo.length, x: Module._bliss_object_get_pos_milli(e, 0),
             count: Module._bliss_object_count(), alive: Module._bliss_object_alive(e) === 1 };
  }, scene.obj);
  // 120 edits, 100 remembered: unwinding all of them lands on edit #20's value,
  // not on garbage — the dropped entries simply are not undoable.
  if (drained.depth !== 0) fail('the stack did not drain');
  if (drained.x !== 20000)
    fail(`unwinding the capped stack landed on ${drained.x}, expected the oldest kept value 20000`);
  if (!drained.alive || drained.count !== cap.count)
    fail('the scene was corrupted by unwinding a capped stack: ' + JSON.stringify(drained));
  ok(`history caps at ${cap.cap} entries (120 edits pushed) and unwinds cleanly`);

  // ---- 8. a scene replacement is a barrier ----------------------------------
  const barrier = await page.evaluate(() => {
    editOps('Scratch', [{ op: 'object.create', name: 'Scratch' }]);
    const before = HISTORY.undo.length;
    newEmptyScene('Barrier');
    return { before, after: HISTORY.undo.length, redo: HISTORY.redo.length };
  });
  if (barrier.before === 0) fail('test setup: nothing on the stack before the barrier');
  if (barrier.after !== 0 || barrier.redo !== 0)
    fail('a whole-scene load left a stale history: ' + JSON.stringify(barrier));
  ok('loading/replacing a scene clears the history instead of leaving stale inverses');

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('\nPASS — undo/redo covers inspector, duplicate, delete, UI and agent batches');
  await browser.close();
})();
