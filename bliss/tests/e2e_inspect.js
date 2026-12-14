// E2E: find-by-component — the gameplay programmer's view of a scene.
//
// "Where does this behaviour live?" cannot be answered one selected object at
// a time. This asserts the component-centric panel: every registered type
// with a live count, drill down to the objects, click one to select + focus.
const { chromium } = require('playwright');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

// Work on a COPY of the fixture project: an interrupted run must never leave
// edits in anything committed (see tests/lib/scratch_project.js).
sweepScratch();
const scratch = cloneProject('sample', 'inspect');
const PROJECT = scratch.name;
process.on('exit', () => scratch.cleanup());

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

  // ---- open a real project scene -------------------------------------------
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await page.waitForFunction(n => typeof PROJ !== 'undefined' &&
    PROJ.name === n && engineReady, PROJECT, { timeout: 30000 });
  await page.click('#m-file > button');
  await page.click('[data-srvscene="courtyard.bscene"]');
  await page.waitForFunction(() =>
    UTF8ToString(Module._bliss_scene_name()) === 'Courtyard',
    null, { timeout: 20000 });
  await page.waitForTimeout(400);
  ok('project scene "Courtyard" open in the editor');

  // ---- View ▸ Components ----------------------------------------------------
  if (await page.locator('#comppanel').isVisible()) fail('panel open before asking');
  await page.click('#m-view > button');
  await page.click('[data-act="compview"]');
  await page.waitForSelector('#comppanel .crow', { timeout: 10000 });
  ok('View ▸ Components opens the panel');

  // ---- every registered type is listed, counts come from the engine ---------
  const shown = await page.locator('#comp-list .crow').evaluateAll(rs =>
    rs.map(r => ({ id: +r.dataset.ct, n: r.querySelector('.n').textContent.trim()
                     .replace(/^[▸▾]\s*/, ''), c: +r.querySelector('.ct').textContent })));
  const truth = await page.evaluate(() => GAME_COMPONENTS.map(c =>
    ({ id: c.id, n: c.name, c: Module._bliss_comp_count(c.id) })));
  if (shown.length !== truth.length)
    fail(`panel lists ${shown.length} types, engine registers ${truth.length}`);
  for (let i = 0; i < truth.length; i++)
    if (shown[i].id !== truth[i].id || shown[i].n !== truth[i].n ||
        shown[i].c !== truth[i].c)
      fail('row disagrees with bliss_comp_count: ' +
           JSON.stringify([shown[i], truth[i]]));
  const carried = truth.filter(t => t.c > 0);
  if (carried.length < 3) fail('scene carries almost no components — vacuous test');
  ok(`${truth.length} component types listed, counts match bliss_comp_count ` +
     `(${carried.length} present in this scene)`);

  // ---- the filter narrows the list -----------------------------------------
  await page.fill('#comp-filter', 'collider');
  await page.waitForTimeout(150);
  const filtered = await page.locator('#comp-list .crow').evaluateAll(rs =>
    rs.map(r => r.querySelector('.n').textContent.trim().replace(/^[▸▾]\s*/, '')));
  // every type whose name holds "collider" (Collider, and ColliderOffset since mm/collider-offset), and
  // only those: fewer than the whole list, Collider among them
  if (!filtered.includes('Collider') || filtered.length >= truth.length ||
      !filtered.every(n => /collider/i.test(n)))
    fail('filter did not narrow to the collider types: ' + JSON.stringify(filtered));
  ok('filter box narrows the type list');
  await page.fill('#comp-filter', '');
  await page.waitForTimeout(150);

  // ---- drill into a type: the objects carrying it ---------------------------
  const type = await page.evaluate(() => {
    const t = compId('Collider');
    const ents = [];
    for (let i = 0; i < Module._bliss_comp_count(t); i++)
      ents.push(Module._bliss_comp_instance_entity(t, i));
    return { t, ents, names: ents.map(e => UTF8ToString(Module._bliss_object_name(e))) };
  });
  if (type.ents.length < 2) fail('need at least 2 Collider objects for this test');
  await page.click(`#comp-list .crow[data-ct="${type.t}"]`);
  await page.waitForSelector('#comp-list .erow', { timeout: 5000 });
  const listed = await page.locator('#comp-list .erow').evaluateAll(rs =>
    rs.map(r => +r.dataset.ent));
  if (JSON.stringify(listed) !== JSON.stringify(type.ents))
    fail('object list does not match bliss_comp_instance_entity: ' +
         JSON.stringify([listed, type.ents]));
  const labels = await page.locator('#comp-list .erow').allTextContents();
  if (!labels[0].includes(type.names[0]))
    fail('objects are not listed by name: ' + labels[0]);
  ok(`clicking Collider lists its ${listed.length} objects by name`);

  // ---- clicking an object selects it and focuses the camera -----------------
  const target = type.ents[1];
  await page.click(`#comp-list .erow[data-ent="${target}"]`);
  await page.waitForTimeout(300);
  const after = await page.evaluate(t => ({
    sel: Array.from({ length: Module._bliss_selection_count() },
      (_, i) => Module.HEAP32[(Module._bliss_selection_list() >> 2) + i]),
    treeSel: !!document.querySelector(`#tn-${t}.sel`) ||
             !!document.querySelector(`#tn-${t}`).className.includes('sel'),
    insp: document.getElementById('insp').textContent + ' ' +
          ((document.getElementById('f-name') || {}).value || ''),
    open: !document.getElementById('comppanel').hidden,
    toast: document.getElementById('toast').textContent,
  }), target);
  if (after.sel.length !== 1 || after.sel[0] !== target)
    fail('clicking the object did not select it: ' + JSON.stringify(after.sel));
  if (!after.treeSel) fail('hierarchy does not show the object as selected');
  if (!after.insp.includes(type.names[1]))
    fail('inspector did not follow the selection');
  if (!after.open) fail('panel closed on click — the list must stay usable');
  // the row goes through focusEntity — the same select+focus the tree uses
  if (after.toast !== 'Camera → ' + type.names[1])
    fail('click did not run the focus helper: ' + after.toast);
  ok(`clicking "${type.names[1]}" selects it in the hierarchy, inspector follows, ` +
     'camera focuses, panel stays open');

  // ---- counts stay live as the scene changes --------------------------------
  const before = await page.evaluate(t =>
    +document.querySelector(`#comp-list .crow[data-ct="${t}"] .ct`).textContent, type.t);
  await page.evaluate(t => { Module._bliss_detach(t, Module._bliss_comp_instance_entity(t, 0));
                             refreshStructure(); }, type.t);
  await page.waitForTimeout(200);
  const nowCount = await page.evaluate(t =>
    +document.querySelector(`#comp-list .crow[data-ct="${t}"] .ct`).textContent, type.t);
  if (nowCount !== before - 1)
    fail(`count did not follow the scene: ${before} → ${nowCount}`);
  ok('counts are live — detaching a component drops the count');

  // ---- the shortcut toggles it ---------------------------------------------
  await page.keyboard.press('Control+Shift+C');
  await page.waitForTimeout(150);
  if (await page.locator('#comppanel').isVisible()) fail('Ctrl+Shift+C did not close the panel');
  await page.keyboard.press('Control+Shift+C');
  await page.waitForTimeout(150);
  if (!await page.locator('#comppanel').isVisible()) fail('Ctrl+Shift+C did not reopen the panel');
  ok('Ctrl+Shift+C toggles the panel');

  // ---- the COLLIDER surface -------------------------------------------------
  // Physics is only real to a designer if it can be attached and edited without
  // writing code. Nothing about this panel is collider-specific: the dropdown is
  // filtered by the schema's `engine` flag and the property grid is generated
  // from the schema's fields, so this asserts the collider arrives through the
  // machinery every other component uses rather than through a special case.
  const collider = await page.evaluate(() =>
    GAME_COMPONENTS.find(c => c.name === 'Collider') || null);
  if (!collider) fail('Collider is not registered at all');
  if (!collider.engine)
    fail('Collider registered past mark_engine_types() — it is engine work, ' +
         'and the editor would refuse to offer it');
  const cfields = collider.fields.map(f => f.name).join(',');
  // Fields are APPEND-ONLY (old scenes read back unchanged): the box shape, its
  // half extents and the collision group came after, so the first two are the
  // contract, and the rest must follow them, never precede them.
  if (!(cfields === 'radius,allow_overlap' || cfields.startsWith('radius,allow_overlap,')))
    fail('Collider authored fields do not begin [radius, allow_overlap]: ' + cfields);
  ok('Collider is a registered ENGINE component: radius + allow_overlap first (' + cfields + ')');

  // An object with no collider yet: the crates have one already, a pillar does not.
  const bare = await page.evaluate(() => {
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Pillar L') return e;
    return -1;
  });
  if (bare < 0) fail('the fixture scene has no "Pillar L"');
  await page.keyboard.press('Control+Shift+C');          // panel out of the way
  await page.waitForTimeout(150);
  await page.click(`#tn-${bare}`);
  await page.waitForSelector('#f-addcomp', { timeout: 5000 });
  const offered = await page.locator('#f-addcomp option').allTextContents();
  if (!offered.includes('Collider'))
    fail('"Add Engine Component" does not offer Collider: ' + JSON.stringify(offered));
  await page.selectOption('#f-addcomp', String(collider.id));
  await page.waitForTimeout(400);
  if (!await page.evaluate(([c, e]) => !!Module._bliss_comp_has(c, e),
                           [collider.id, bare]))
    fail('adding Collider from the inspector did not attach it');
  ok('Add Engine Component ▸ Collider attaches one through the op protocol');

  // The generated property grid, and a value that must reach the engine.
  const radius = `input[type="number"].compfield[data-c="${collider.id}"][data-f="0"]`;
  await page.waitForSelector(radius, { timeout: 5000 });
  if (!await page.locator(`.compfield[data-c="${collider.id}"][data-f="1"]`).first().isVisible())
    fail('inspector renders no control for allow_overlap');
  await page.fill(radius, '2.5');
  await page.dispatchEvent(radius, 'change');
  await page.waitForTimeout(300);
  const stored = await page.evaluate(([c, e]) => Module._bliss_comp_get(c, e, 0),
                                     [collider.id, bare]);
  if (stored !== 2500) fail(`radius did not reach the engine: ${stored} milli`);
  ok('typing a radius writes 2500 milli into the component');

  // Undo puts it back — the collider edit is an ordinary history step, not a
  // side channel that quietly skips the one history the editor keeps.
  await page.evaluate(() => document.activeElement && document.activeElement.blur());
  await page.keyboard.press('Control+z');
  await page.waitForTimeout(400);
  const undone = await page.evaluate(([c, e]) => Module._bliss_comp_get(c, e, 0),
                                     [collider.id, bare]);
  if (undone !== 1000) fail(`undo did not restore the default radius: ${undone}`);
  ok('undo restores the radius — collider edits ride the normal history');

  // ---- the collider is VISIBLE while it is authored -------------------------
  // A radius you cannot see is a radius you get wrong. The wire sphere is
  // drawn on the 2D overlay in an EXACT colour, so this counts pixels of that
  // colour near the object rather than eyeballing a screenshot: more paint at
  // a bigger radius, none at all once Play starts.
  const WIRE = [94, 231, 255];             // '#5ee7ff' — see drawColliders
  const wirePixels = () => page.evaluate(([e, rgb]) => {
    const v = entityView(), p = [0, 0, 0];
    if (!v || !project(null, v[e * 10], v[e * 10 + 1], v[e * 10 + 2], p)) return -1;
    const R = 260;
    const x0 = Math.max(0, Math.round(p[0] - R)), y0 = Math.max(0, Math.round(p[1] - R));
    const w = Math.min(canvas.width - x0, R * 2), h = Math.min(canvas.height - y0, R * 2);
    if (w <= 0 || h <= 0) return -1;
    const d = ctx.getImageData(x0, y0, w, h).data;
    let n = 0;
    for (let i = 0; i < d.length; i += 4)
      // Antialiased curve pixels are partly covered, so the alpha floor is
      // low; getImageData un-premultiplies, so the RGB stays the stroke's own
      // colour. The tolerance is well inside the nearest thing on this canvas
      // (the gizmo's Z axis, #6cb6ff, is 49 away on green).
      if (d[i + 3] > 40 && Math.abs(d[i] - rgb[0]) < 25 &&
          Math.abs(d[i + 1] - rgb[1]) < 25 && Math.abs(d[i + 2] - rgb[2]) < 25) ++n;
    return n;
  }, [bare, WIRE]);

  const setRadius = async milli => {
    await page.evaluate(([c, e, m]) => { Module._bliss_comp_set(c, e, 0, m); },
                        [collider.id, bare, milli]);
    await page.waitForTimeout(400);        // a few frames of the overlay
  };
  await page.evaluate(t => { Module._bliss_select_single(t); pollSelection(true); }, bare);
  // Two radii far enough apart that neither the count nor the comparison is
  // near a boundary: 2.5 drew only 6px at this framing, which is a pass one
  // camera nudge away from a flake.
  await setRadius(8000);
  const small = await wirePixels();
  await setRadius(25000);
  const big = await wirePixels();
  if (small <= 0)
    fail('no collider wire drawn at all — the radius is still invisible');
  if (big <= small)
    fail(`the wire sphere does not follow the radius: ${small}px at 8, ${big}px at 25`);
  ok(`the collider draws: ${small}px of wire at radius 8, ${big}px at radius 25`);

  // AUTHORING ONLY. The camera gizmo shipped in every built game once because
  // its loop had no such gate (95bd648) and no test looks at pixels. This one
  // does.
  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_authoring() === 0,
                             null, { timeout: 15000 });
  await page.waitForTimeout(600);
  const playing = await wirePixels();
  if (playing !== 0)
    fail(`the collider wire is still drawn in Play (${playing}px) — it is an ` +
         'authoring aid and must not appear in a game');
  ok('pressing Play removes it entirely — nothing of it reaches a built game');
  await page.click('#play-btn');            // back to authoring
  await page.waitForFunction(() => Module._bliss_authoring() === 1,
                             null, { timeout: 15000 });
  await page.waitForTimeout(400);

  // ---- tint is authored as a COLOUR, and only the AUTHORED half -------------
  // The swatch must write tint_* and let the C++ sync hook mirror rt_*. If it
  // ever wrote the runtime half directly, a scene saved mid-play would persist
  // whatever a script last decided — the exact bug the split exists to stop.
  const tintEnt = await page.evaluate(() => {
    const mt = compId('MeshRenderer');
    const e = Module._bliss_comp_instance_entity(mt, 0);
    Module._bliss_select_single(e); pollSelection(true); buildInspector();
    return e;
  });
  await page.waitForSelector('.comptint', { timeout: 5000 });
  const mesh = await page.evaluate(() => GAME_COMPONENTS.find(c => c.name === 'MeshRenderer'));
  const tintOf = e => page.evaluate(([c, ent]) => {
    const f = GAME_COMPONENTS.find(x => x.id === c).fields.map(x => x.name);
    return ['tint_r', 'tint_g', 'tint_b'].map(n => Module._bliss_comp_get(c, ent, f.indexOf(n)));
  }, [mesh.id, e]);
  const tint0 = await tintOf(tintEnt);
  await page.evaluate(() => {
    const sw = document.querySelector('.comptint');
    sw.value = '#ff8000';
    sw.dispatchEvent(new Event('change'));
  });
  await page.waitForTimeout(400);
  const tint = await tintOf(tintEnt);
  if (tint[0] !== 1000 || Math.abs(tint[1] - 502) > 2 || tint[2] !== 0)
    fail('the swatch did not write the AUTHORED tint fields: ' + JSON.stringify(tint));
  ok(`picking #ff8000 writes authored tint ${tint.join('/')} milli`);

  // ONE undo step for the whole colour, not three.
  await page.evaluate(() => document.activeElement && document.activeElement.blur());
  await page.keyboard.press('Control+z');
  await page.waitForTimeout(400);
  const back = await tintOf(tintEnt);
  if (JSON.stringify(back) !== JSON.stringify(tint0))
    fail(`undo did not restore the authored tint in one step: was ` +
         `${tint0.join('/')}, set to ${tint.join('/')}, undo left ${back.join('/')}`);
  ok('one Ctrl+Z restores all three channels — a colour is one history step');

  const real = errors.filter(e => !e.includes('favicon') &&
                                  !e.includes('Failed to load resource'));
  if (real.length) fail('page errors:\n' + real.join('\n'));
  ok('no console/page errors');
  console.log('PASS');
  await browser.close();
})();
