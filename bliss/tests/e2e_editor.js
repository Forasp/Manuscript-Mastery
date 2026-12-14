// E2E: editor authoring — duplicate/instantiate, the prefab workflow, the
// entity-reference picker, and interface objects in the one scene hierarchy.
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');

const { login } = require('./lib/login.js');
(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);

  await login(page.context().request);
  await page.goto(BASE + '/editor.html?home=0');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
    (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(),
    null, { timeout: 20000 });
  await page.waitForTimeout(600);

  // ---- a spawner with three children ----------------------------------------
  // The fixture game (an engine built with -DBLISS_TEST_FIXTURES=ON) supplies the
  // components: TestSpawner carries an ENTITY field ("prefab", field 0), the
  // children carry TestStats.
  const spawner = await page.evaluate(() => {
    Module.ccall('bliss_scene_new', null, ['string'], ['Polish Test']);
    Module._bliss_scene_finish();
    afterSceneRebuild();
    if (Module.ccall('bliss_comp_find', 'number', ['string'], ['TestSpawner']) < 0) return -2;
    const ops = [objectOps(-1, 'Test Group', 0, 0, 0, { as: '$g', components: { TestSpawner: {} } })];
    for (let j = 0; j < 3; j++)
      ops.push(objectOps('$g', `Test Group-${j + 1}`, j * 9000, 0, 0,
        { components: { MeshRenderer: { mesh: '' }, TestStats: {} } }));
    editOps('Add "Test Group"', ops, 'all');
    const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestSpawner']);
    return Module._bliss_comp_instance_entity(t, 0);
  });
  if (spawner === -2) fail('no TestSpawner: run against an engine built with -DBLISS_TEST_FIXTURES=ON');
  if (spawner < 0) fail('no TestSpawner object created');
  ok('scene with a spawner (TestSpawner) + 3 children');

  // ---- duplicate via the Ctrl+D shortcut ------------------------------------
  const objA = await page.evaluate(g => {
    const c = Module._bliss_object_first_child(g);
    Module._bliss_select_single(c); pollSelection(true);
    return c;
  }, spawner);
  const before = await page.evaluate(() => Module._bliss_object_count());
  // The click only gives the page keyboard focus — but it is a click on empty viewport,
  // which the ENGINE turns into "deselect" on a later frame (the viewer picks on release,
  // inside player_frame), not synchronously. Selecting before that frame runs got the
  // selection wiped (and Ctrl+D then copied nothing, or whatever the click left). objA is
  // selected above, so the click's own effect is the condition: the selection empties.
  let clicked = true;
  await page.click('#viewwrap', { position: { x: 5, y: 5 } }).catch(() => { clicked = false; });
  if (clicked)
    await page.waitForFunction(() => Module._bliss_selection_count() === 0, null, { timeout: 10000 })
      .catch(() => fail('the empty-viewport click never deselected'));
  await page.evaluate(g => { Module._bliss_select_single(g); pollSelection(true); },
    objA);
  const f1 = await page.evaluate(() => Module._bliss_frame_number());
  await page.waitForFunction(([g, f]) => Module._bliss_frame_number() >= f + 2 &&
    Module._bliss_selection_count() === 1 && selection.has(g), [objA, f1], { timeout: 10000 })
    .catch(() => fail('selecting the child did not stick'));
  await page.keyboard.press('Control+d');
  await page.waitForFunction(n => Module._bliss_object_count() > n, before, { timeout: 5000 })
    .catch(() => fail('Ctrl+D made no copy'));
  const dup = await page.evaluate(([src, n0]) => {
    const sel = Array.from({ length: Module._bliss_selection_count() },
      (_, i) => Module.HEAP32[(Module._bliss_selection_list() >> 2) + i]);
    const copy = sel[0];
    const compsOf = e => {
      const out = [];
      for (let t = 0; t < Module._bliss_comp_type_count(); t++)
        if (Module._bliss_comp_has(t, e)) out.push(t);
      return out;
    };
    return {
      grew: Module._bliss_object_count() - n0,
      selCount: sel.length, copy,
      sameParent: Module._bliss_object_parent(copy) === Module._bliss_object_parent(src),
      srcComps: compsOf(src).join(','), copyComps: compsOf(copy).join(','),
      name: UTF8ToString(Module._bliss_object_name(copy)),
      dx: Module._bliss_object_get_pos_milli(copy, 0) - Module._bliss_object_get_pos_milli(src, 0),
      dz: Module._bliss_object_get_pos_milli(copy, 2) - Module._bliss_object_get_pos_milli(src, 2),
      inTree: !!document.getElementById('tn-' + copy),
    };
  }, [objA, before]);
  if (dup.grew !== 1) fail('object count did not rise by 1: ' + JSON.stringify(dup));
  if (!dup.sameParent) fail('copy is not parented to the original\'s parent');
  if (dup.srcComps !== dup.copyComps) fail('copy has different components: ' + JSON.stringify(dup));
  if (dup.dx === 0 || dup.dz === 0) fail('copy was not offset in X/Z');
  if (dup.selCount !== 1 || !dup.inTree) fail('copy not selected / not in the hierarchy');
  ok('Ctrl+D duplicates: count +1, same parent + components, offset, selected, in tree');

  // ---- the copy is INDEPENDENT: same field values, editing one is local ------
  const indep = await page.evaluate(([src, copy]) => {
    // TestStats.hp is a wide-range field, so an edit lands unclamped
    const hT = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestStats']);
    const nf = GAME_COMPONENTS.find(c => c.name === 'TestStats').fields.length;
    const read = e => Array.from({ length: nf }, (_, f) => Module._bliss_comp_get(hT, e, f));
    const before = { src: read(src), copy: read(copy) };
    Module._bliss_comp_set(hT, copy, 0, before.copy[0] + 7000);      // edit the COPY
    return { before, srcAfter: read(src), copyAfter: read(copy) };
  }, [objA, dup.copy]);
  if (indep.before.src.join() !== indep.before.copy.join())
    fail('copy did not inherit the original field values: ' + JSON.stringify(indep.before));
  if (indep.srcAfter.join() !== indep.before.src.join())
    fail('editing the copy changed the ORIGINAL: ' + JSON.stringify(indep));
  if (indep.copyAfter[0] === indep.before.copy[0])
    fail('the copy did not take the edit');
  ok('copy is independent: inherits field values, edits do not touch the original');

  // ---- duplicate via the Edit menu, multi-selection --------------------------
  const before2 = await page.evaluate(() => Module._bliss_object_count());
  await page.evaluate(g => {
    Module._bliss_select_clear();
    let n = 0;
    for (let c = Module._bliss_object_first_child(g); c >= 0 && n < 2;
         c = Module._bliss_object_next_sibling(c), n++) Module._bliss_select_toggle(c);
    pollSelection(true);
  }, spawner);
  await page.click('#m-edit > button');
  await page.click('#mi-duplicate');
  await page.waitForTimeout(150);
  const multi = await page.evaluate(n0 => ({
    grew: Module._bliss_object_count() - n0, sel: Module._bliss_selection_count(),
  }), before2);
  if (multi.grew !== 2 || multi.sel !== 2)
    fail('menu duplicate of 2 objects: ' + JSON.stringify(multi));
  ok('Edit ▸ Duplicate Selection duplicates every selected object');

  // ---- make prefab from selection -------------------------------------------
  await page.evaluate(e => { Module._bliss_select_single(e); pollSelection(true); }, objA);
  await page.click('#m-edit > button');
  await page.click('#mi-mkprefab');
  await page.waitForTimeout(150);
  const pre = await page.evaluate(src => {
    let box = -1;
    for (let e = Module._bliss_object_first_child(-1); e >= 0;
         e = Module._bliss_object_next_sibling(e))
      if (UTF8ToString(Module._bliss_object_name(e)) === 'Prefabs') box = e;
    const kids = [];
    for (let c = Module._bliss_object_first_child(box); c >= 0;
         c = Module._bliss_object_next_sibling(c)) kids.push(c);
    const unitT = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestStats']);
    return {
      box, active: Module._bliss_object_active(box),
      worldActive: box >= 0 ? Module._bliss_object_active_world(kids[0]) : 1,
      kids, srcAlive: Module._bliss_object_alive(src),
      units: kids.filter(k => Module._bliss_comp_has(unitT, k)).length,
      name: kids.length ? UTF8ToString(Module._bliss_object_name(kids[0])) : '',
    };
  }, objA);
  if (pre.box < 0) fail('no "Prefabs" container created');
  if (pre.active !== 0) fail('"Prefabs" container is not inactive');
  if (pre.kids.length !== 1 || pre.units !== 1)
    fail('prefab template missing from the container: ' + JSON.stringify(pre));
  if (pre.worldActive !== 0) fail('template participates in play (active in world)');
  if (pre.srcAlive !== 1) fail('the original object was destroyed');
  ok('Make Prefab from Selection → inactive "Prefabs" container holding the template');
  const TEMPLATE = pre.kids[0];

  // ---- entity-field picker on TestSpawner.prefab -----------------------------
  await page.evaluate(g => { Module._bliss_select_single(g); pollSelection(true); }, spawner);
  await page.waitForTimeout(100);
  const sq = await page.evaluate(() =>
    Module.ccall('bliss_comp_find', 'number', ['string'], ['TestSpawner']));
  const selSel = `select.compent[data-c="${sq}"][data-f="0"]`;
  if (!await page.locator(selSel).count()) fail('no picker rendered for TestSpawner.prefab');
  const optionValues = await page.locator(selSel + ' option')
    .evaluateAll(os => os.map(o => ({ v: o.value, t: o.textContent.trim() })));
  if (optionValues[0].v !== '-1' || !/none/.test(optionValues[0].t))
    fail('picker lacks a "(none)" option');
  if (!optionValues.some(o => +o.v === TEMPLATE))
    fail('template not listed in the prefab picker: ' + JSON.stringify(optionValues));
  if (+optionValues[1].v !== TEMPLATE)
    fail('a "prefab" field should list the Prefabs container templates first: ' +
         JSON.stringify(optionValues.slice(0, 3)));
  await page.selectOption(selSel, String(TEMPLATE));
  await page.waitForTimeout(100);
  const got = await page.evaluate(([t, g]) => Module._bliss_comp_get(t, g, 0), [sq, spawner]);
  if (got !== TEMPLATE) fail(`prefab field is ${got}, expected ${TEMPLATE}`);
  const shows = await page.locator(selSel).evaluate(s => s.closest('.field').textContent);
  if (!shows.includes(pre.name)) fail('picker does not show the current value name');
  ok('prefab picker lists templates first, writes the object id, shows the name');

  // ---- "pick" mode: arm, then click a scene-graph node ------------------------
  await page.evaluate(([t, g]) => Module._bliss_comp_set(t, g, 0, -1), [sq, spawner]);
  await page.evaluate(() => buildInspector());
  await page.click(`.entpick[data-c="${sq}"][data-f="0"]`);
  await page.click(`#tn-${TEMPLATE}`);
  await page.waitForTimeout(100);
  const picked = await page.evaluate(([t, g]) => Module._bliss_comp_get(t, g, 0), [sq, spawner]);
  if (picked !== TEMPLATE) fail(`pick mode wrote ${picked}, expected ${TEMPLATE}`);
  ok('"pick" arms a one-shot reference pick from the scene graph');

  // ---- "use selection": spawner + template selected together -----------------
  await page.evaluate(([t, g, tmpl]) => {
    Module._bliss_comp_set(t, g, 0, -1);
    Module._bliss_select_clear();
    Module._bliss_select_toggle(g); Module._bliss_select_toggle(tmpl);
    pollSelection(true);
  }, [sq, spawner, TEMPLATE]);
  await page.waitForTimeout(100);
  const useBtn = `.entuse[data-c="${sq}"][data-f="0"]`;
  if (!await page.locator(useBtn).count()) fail('no "use selection" button with 2 objects selected');
  if (await page.locator(useBtn).isDisabled()) fail('"use selection" disabled with one other object selected');
  await page.click(useBtn);
  await page.waitForTimeout(100);
  const used = await page.evaluate(([t, g]) => Module._bliss_comp_get(t, g, 0), [sq, spawner]);
  if (used !== TEMPLATE) fail(`"use selection" wrote ${used}, expected ${TEMPLATE}`);
  const soloDisabled = await page.evaluate(g => {
    Module._bliss_select_single(g); pollSelection(true);
    const b = document.querySelector('.entuse');
    return !!b && b.disabled;
  }, spawner);
  if (!soloDisabled) fail('"use selection" is not disabled without a second selected object');
  ok('"use selection" wires the one other selected object, disabled otherwise');

  // ---- interface objects in the scene tree get their own glyph ---------------
  // scene selection and UI-tree selection are exclusive — drop the scene one
  await page.evaluate(() => { Module._bliss_select_clear(); pollSelection(true); });
  // Interface objects are made the way anything else is — the ui.add op. The
  // editor no longer carries +Canvas/+Panel/+Text/+Button buttons: a Canvas is
  // an object with a Canvas component, not a separate kind of thing to add.
  await page.evaluate(() => {
    const c = editOps('Add Canvas', [{ op: 'ui.add', type: 'canvas' }], 'all');
    editOps('Add Button', [{ op: 'ui.add', type: 'button',
                             parent: c[0].id, text: 'BUTTON' }], 'all');
  });
  await page.waitForTimeout(150);
  const icons = await page.evaluate(() => {
    const ids = Array.from({ length: Module._bliss_ui_count() }, (_, i) => Module._bliss_ui_at(i));
    return ids.map(n => {
      const el = document.getElementById('tn-' + n);
      return el ? el.querySelector('.icon').textContent : null;
    });
  });
  if (icons.length !== 2 || icons.some(i => i === null))
    fail('interface objects are missing from the scene tree: ' + JSON.stringify(icons));
  if (icons[0] !== '▦' || icons[1] !== '▶')
    fail('interface objects do not get their own glyphs: ' + JSON.stringify(icons));
  ok('scene tree renders interface objects with Canvas/Button glyphs');

  // ---- prefab round trip through the .bscene writer ---------------------------
  const xml = await page.evaluate(() => buildSceneXml());
  if (!/name="Prefabs"[^>]*active="0"/.test(xml.replace(/\n/g, ' ')))
    fail('Prefabs container did not serialize as inactive');
  ok('.bscene writer keeps the inactive Prefabs container');

  // ---- the prefab REFERENCE survives save → load (document-order serials) ----
  const trip = await page.evaluate(([t, g, tmpl]) => {
    const spawnerName = UTF8ToString(Module._bliss_object_name(g));
    const tmplName = UTF8ToString(Module._bliss_object_name(tmpl));
    applySceneXml(buildSceneXml());
    // find the reloaded spawner + its reference in the FRESH entity ids
    let spawner2 = -1;
    for (let i = 0; i < Module._bliss_comp_count(t); i++) {
      const e = Module._bliss_comp_instance_entity(t, i);
      if (UTF8ToString(Module._bliss_object_name(e)) === spawnerName) spawner2 = e;
    }
    const ref = spawner2 >= 0 ? Module._bliss_comp_get(t, spawner2, 0) : -1;
    let box = -1;
    for (let e = Module._bliss_object_first_child(-1); e >= 0;
         e = Module._bliss_object_next_sibling(e))
      if (UTF8ToString(Module._bliss_object_name(e)) === 'Prefabs') box = e;
    return {
      spawner2, ref, tmplName, box,
      refName: ref >= 0 ? UTF8ToString(Module._bliss_object_name(ref)) : '',
      refParent: ref >= 0 ? Module._bliss_object_parent(ref) : -2,
      refAlive: ref >= 0 ? Module._bliss_object_alive(ref) : 0,
      boxActive: box >= 0 ? Module._bliss_object_active(box) : 1,
    };
  }, [sq, spawner, TEMPLATE]);
  if (trip.spawner2 < 0) fail('spawner did not survive the XML round trip');
  if (trip.refAlive !== 1) fail('prefab reference is dangling after reload: ' + JSON.stringify(trip));
  if (trip.refName !== trip.tmplName || trip.refParent !== trip.box)
    fail('prefab reference points at the wrong object after reload: ' + JSON.stringify(trip));
  if (trip.boxActive !== 0) fail('reloaded Prefabs container is active');
  ok('buildSceneXml → applySceneXml keeps the prefab reference on the right object');

  const real = errors.filter(e => !e.includes('favicon') && !e.includes('Failed to load resource'));
  if (real.length) fail('page errors:\n' + real.join('\n'));
  ok('no console/page errors');
  console.log('PASS');
  await browser.close();
})();
