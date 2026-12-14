// E2E: viewport manipulation — rotate and scale gestures, snapping, world-space
// entry under a ROTATED parent, and relative multi-select offsets. Every check
// reads the engine's own local pose, not the inspector's boxes.
//
// EVERY WAIT IS ON A CONDITION, never on a clock (2026-11-26). The suite used to sleep 60–700 ms
// after each step, and on a slow or locked machine a sleep ends before the frame it was waiting
// for: "grabbing the X shaft did not move along X: [0,0,0]" was a grab aimed from the view
// buffer of the frame BEFORE the object was moved, so the press landed off the gizmo. Now:
//   settled(e)  the once-a-frame view buffer holds e where the engine has it, and the camera
//               and e's screen point have held still for 3 drawn frames (a focus glides);
//   gesture     a drag ends when the editor's pointerup has run, not after a pause;
//   anything else waits for the state it caused (the mode, the undo, the field, the pose).
const { chromium } = require('playwright');

const { BASE } = require('./lib/env.js');

const { login } = require('./lib/login.js');
(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message + '\n' + (e.stack || '')));
  page.on('console', m => { if (m.type() === 'error' && !/404|favicon/.test(m.text()))
                              errors.push('console: ' + m.text()); });

  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const W = { timeout: 20000 };
  // wait for a page condition; a timeout is a failure that names what never happened
  const until = (fn, arg, what) => page.waitForFunction(fn, arg, W).catch(() => fail('timed out waiting for ' + what));
  // n drawn frames (the editor draws on requestAnimationFrame, so n of ours include n-1 of its)
  const frames = n => page.evaluate(k => new Promise(r => {
    let i = 0; const f = () => (++i >= k ? r() : requestAnimationFrame(f)); requestAnimationFrame(f);
  }), n);
  // match=false: only "held still" — for reading the ENGINE's view to check it against the editor
  const settled = async (e, what, match = true) => {
    await page.evaluate(() => { window.__gzSettle = { key: '', n: 0 }; });
    await page.waitForFunction(([x, m]) => {
      const v = entityView(); if (!v) return false;
      const w = worldPos(x), st = window.__gzSettle;
      if (m && Math.hypot(v[x*10] - w[0], v[x*10+1] - w[1], v[x*10+2] - w[2]) > 1e-3) { st.n = 0; st.key = ''; return false; }
      const key = Array.from(VP).concat([v[x*10], v[x*10+1], v[x*10+2]]).join(',');
      if (key === st.key) st.n++; else { st.key = key; st.n = 0; }
      return st.n >= 3;
    }, [e, match], { polling: 'raf', timeout: 20000 }).catch(() => fail('the viewport never settled on ' + (what || 'object ' + e)));
  };
  // a pointer gesture on the viewport, over when the editor's own pointerup handler has run
  // (a window capture listener fires first, in the same dispatch)
  const gesture = async run => {
    await page.evaluate(() => {
      window.__gzUp = false;
      addEventListener('pointerup', () => { window.__gzUp = true; }, { capture: true, once: true });
    });
    await run();
    await until(() => window.__gzUp === true, null, 'the drag to end (pointerup)');
    await frames(2);
  };

  await login(page.context().request);
  await page.goto(BASE + '/editor.html?home=0');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
    (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(),
    null, { timeout: 20000 });
  await until(() => typeof engineReady !== 'undefined' && engineReady && typeof editOps === 'function' &&
                    typeof GIZMO !== 'undefined', null, 'the editor to be ready');
  await frames(3);

  // A flat scene: a group of three mesh objects, plus a ROTATED+SCALED parent
  // holding a child — the case the drag refuses and world entry must still handle.
  const scene = await page.evaluate(() => {
    Module.ccall('bliss_scene_new', null, ['string'], ['Gizmo Test']);
    Module._bliss_scene_finish();
    afterSceneRebuild();
    const g = [objectOps(-1, 'Wing', 0, 0, 0, { as: '$w' })];
    for (let j = 0; j < 3; j++)
      g.push(objectOps('$w', `Wing-${j + 1}`, (j * 9 - 13) * 1000, 0, -13000,
                       { components: { MeshRenderer: { mesh: '' } } }));
    editOps('Add "Wing"', g, 'all');
    const r = editOps('setup', [
      { op: 'object.create', name: 'Tilted', as: '$p', pos: [40, 5, -20],
        rot: [0, 0.3826834, 0, 0.9238795], scale: 2 },     // 45° yaw, ×2
      { op: 'object.create', parent: '$p', name: 'Under Tilted', pos: [0, 0, 0],
        components: { MeshRenderer: { mesh: '' } } },
    ], 'all');
    const wing = topLevelObjects()[0];
    const kids = [];
    for (let c = Module._bliss_object_first_child(wing); c >= 0;
         c = Module._bliss_object_next_sibling(c)) kids.push(c);
    return { wing, kids, tilted: r[0].id, child: r[1].id };
  });
  ok('scene: a group of 3 mesh objects plus a 45°-yawed, ×2-scaled parent with a child');

  const select = e => page.evaluate(x => {
    Module._bliss_select_single(x); pollSelection(true); buildInspector();
    Module._bliss_camera_focus();
  }, e);
  const pose = e => page.evaluate(x => ({
    pos: localPos(x), yaw: quatToEuler(...localRot(x))[0], scale: localScale(x),
    world: worldPos(x),
  }), e);
  // drag from the object's own screen point — the gizmo is centred there
  const dragFrom = async (e, dx, dy, opts = {}) => {
    await settled(e);
    const at = await page.evaluate(x => {
      const v = entityView(), pt = [0, 0, 0];
      if (!project(null, v[x*10], v[x*10+1], v[x*10+2], pt)) return null;
      return { x: pt[0] / devicePixelRatio, y: pt[1] / devicePixelRatio };
    }, e);
    if (!at) fail('the object did not project into the viewport');
    const vp = await page.locator('#viewport').boundingBox();
    // start on the handle ring for rotate/scale, on the body for move
    const sx = vp.x + at.x + (opts.grabOff || 0), sy = vp.y + at.y;
    await gesture(async () => {
      await page.mouse.move(sx, sy);
      if (opts.alt) await page.keyboard.down('Alt');
      if (opts.shift) await page.keyboard.down('Shift');
      await page.mouse.down();
      await page.mouse.move(sx + dx, sy + dy, { steps: 12 });
      await page.mouse.up();
    });
    if (opts.shift) await page.keyboard.up('Shift');
    if (opts.alt) await page.keyboard.up('Alt');
    return at;
  };
  const setMode = m => page.evaluate(x => setGizmoMode(x), m);

  // ---- 1. ROTATE ------------------------------------------------------------
  const obj = scene.kids[0];
  await select(obj);
  await settled(obj, 'the focused object');       // the focus glides the camera there
  await setMode('rotate');
  if (await page.evaluate(() => GIZMO.mode) !== 'rotate') fail('rotate mode did not stick');
  const rot0 = await pose(obj);
  await dragFrom(obj, 0, 40, { grabOff: 52 });   // grab the ring, sweep it
  const rot1 = await pose(obj);
  if (Math.abs(rot1.yaw - rot0.yaw) < 3)
    fail(`the rotate gesture did not turn the object: ${rot0.yaw} → ${rot1.yaw}`);
  if (Math.hypot(rot1.pos[0] - rot0.pos[0], rot1.pos[2] - rot0.pos[2]) > 0.01)
    fail('the rotate gesture moved the object');
  ok(`rotate gesture: yaw ${rot0.yaw.toFixed(1)}° → ${rot1.yaw.toFixed(1)}°, position untouched`);

  // it is ONE undo step, and it goes back
  await page.evaluate(() => document.activeElement && document.activeElement.blur());
  await page.keyboard.press('Control+z');
  await page.waitForFunction(([x, y0]) => Math.abs(quatToEuler(...localRot(x))[0] - y0) <= 0.2, [obj, rot0.yaw], W)
    .catch(() => fail('undo did not restore the rotation — the drag was not one op batch'));
  ok('a rotate drag is one history entry (Ctrl+Z puts the yaw back)');

  // ---- 2. ROTATION SNAP: 15° --------------------------------------------------
  await page.evaluate(() => { $('gz-snap').checked = true; $('gz-snap').dispatchEvent(new Event('change')); });
  await page.evaluate(x => {           // start from a deliberately odd angle
    const q = eulerToQuat(7, 0, 0).map(v => Math.round(v * 1000));
    Module._bliss_object_set_rot_milli(x, q[0], q[1], q[2], q[3]);
  }, obj);
  await dragFrom(obj, 0, 55, { grabOff: 52 });
  const snapped = (await pose(obj)).yaw;
  if (Math.abs(snapped / 15 - Math.round(snapped / 15)) > 0.02)
    fail(`rotation snap did not quantize to 15°: ${snapped}`);
  ok(`rotation snaps to 15° increments (landed on ${snapped.toFixed(1)}°)`);

  // ---- 3. SCALE ---------------------------------------------------------------
  await setMode('scale');
  await page.evaluate(() => { $('gz-snap').checked = false; $('gz-snap').dispatchEvent(new Event('change')); });
  const s0 = await pose(obj);
  await dragFrom(obj, 40, 0, { grabOff: 20 });   // 20px → 60px from centre
  const s1 = await pose(obj);
  if (Math.abs(s1.scale - s0.scale) < 0.05)
    fail(`the scale gesture did not resize: ${s0.scale} → ${s1.scale}`);
  if (Math.hypot(s1.pos[0] - s0.pos[0], s1.pos[2] - s0.pos[2]) > 0.01)
    fail('the scale gesture moved the object');
  ok(`scale gesture: ×${s0.scale.toFixed(2)} → ×${s1.scale.toFixed(2)}, position untouched`);

  // scale snap: 0.25 steps
  await page.evaluate(() => { $('gz-snap').checked = true; $('gz-snap').dispatchEvent(new Event('change')); });
  await dragFrom(obj, 33, 0, { grabOff: 20 });
  const ss = (await pose(obj)).scale;
  if (Math.abs(ss / 0.25 - Math.round(ss / 0.25)) > 0.02)
    fail(`scale snap did not quantize to 0.25: ${ss}`);
  ok(`scale snaps to 0.25 steps (landed on ×${ss.toFixed(3)})`);

  // ---- 4. MOVE IS CONSTRAINED BY THE HANDLE UNDER THE CURSOR -------------------
  // A shaft grab moves in that one axis, a plane quad in exactly its two. Every
  // grab point is computed from the gizmo's own screen frame, so the test grabs
  // precisely what the designer sees.
  await setMode('move');
  await page.evaluate(() => { $('gz-snap').checked = false; $('gz-snap').dispatchEvent(new Event('change')); });
  await page.evaluate(x => {
    setLocalPos(x, 1.3, 2, -2.7); Module._bliss_object_set_scale_milli(x, 1000);
  }, obj);

  const R = 52, PIN = 0.20, POUT = 0.52;            // must match editor.html
  // the gizmo's screen frame, read once the view has caught up with where the object IS
  const geomOf = async e => { await settled(e); return page.evaluate(x => {
    const g = gizmoGeom(entityView(), x);
    return g && { ox: g.ox, oy: g.oy,
                  ax: g.ax.map(a => ({ ux: a.ux, uy: a.uy, s: a.s, ok: a.ok })) };
  }, e); };
  const vpBox = await page.locator('#viewport').boundingBox();
  const dragPx = (from, delta) => gesture(async () => {
    await page.mouse.move(vpBox.x + from[0], vpBox.y + from[1]);
    await page.mouse.down();
    await page.mouse.move(vpBox.x + from[0] + delta[0], vpBox.y + from[1] + delta[1],
                          { steps: 12 });
    await page.mouse.up();
  });
  // The drag has LANDED once the editor's pointerup has run (gesture): the move handlers write
  // the pose as the pointer moves and pointerup commits it. The grab point came from geomOf,
  // which waited for the view to show the object where it is, so the press hits the handle.
  const delta = async (from, d) => {
    const p0 = (await pose(obj)).pos;
    await page.evaluate(() => { $('toast').textContent = ''; });
    await dragPx(from, d);
    const moved = (await pose(obj)).pos.map((v, k) => v - p0[k]);
    if (moved.every(v => v === 0))
      console.error('  (the editor said: ' + JSON.stringify(await page.evaluate(() => $('toast').textContent)) + ')');
    return moved;
  };
  // each gesture below starts from the same pose, so none depends on where the last one left
  // the object (three shaft and three quad drags lift it ~20 units, past what the ground cast
  // reaches from a camera aimed at its start)
  const home = () => page.evaluate(x => setLocalPos(x, 1.3, 2, -2.7), obj);

  for (const [i, name] of [[0, 'X'], [1, 'Y'], [2, 'Z']]) {
    const g = await geomOf(obj);
    if (!g) fail('the gizmo did not project into the viewport');
    const a = g.ax[i];
    if (!a.ok) fail(`the ${name} shaft has no length on screen — the camera is edge-on to it`);
    const from = [g.ox + a.ux * R * 0.7, g.oy + a.uy * R * 0.7];
    const moved = await delta(from, [a.ux * 70, a.uy * 70]);
    if (Math.abs(moved[i]) < 0.5)
      fail(`grabbing the ${name} shaft did not move along ${name}: ${JSON.stringify(moved)}`);
    if (moved.some((v, k) => k !== i && Math.abs(v) > 0.01))
      fail(`grabbing the ${name} shaft leaked into another axis: ${JSON.stringify(moved)}`);
    ok(`the ${name} shaft moves ${name} alone (${moved[i].toFixed(2)} units)`);
  }

  for (const [i, j, label] of [[0, 2, 'XZ'], [0, 1, 'XY'], [1, 2, 'YZ']]) {
    const g = await geomOf(obj);
    const a = g.ax[i], b = g.ax[j], mid = R * (PIN + POUT) / 2;
    const from = [g.ox + (a.ux + b.ux) * mid, g.oy + (a.uy + b.uy) * mid];
    const moved = await delta(from, [(a.ux + b.ux) * 55, (a.uy + b.uy) * 55]);
    const other = [0, 1, 2].find(k => k !== i && k !== j);
    if (Math.abs(moved[i]) < 0.3 || Math.abs(moved[j]) < 0.3)
      fail(`the ${label} quad did not move both of its axes: ${JSON.stringify(moved)}`);
    if (Math.abs(moved[other]) > 0.01)
      fail(`the ${label} quad moved ${'XYZ'[other]} too: ${JSON.stringify(moved)}`);
    ok(`the ${label} quad moves ${label} and nothing else ` +
       `(${moved[i].toFixed(2)} / ${moved[j].toFixed(2)})`);
  }

  // the centre ring is the body: it still slides on the ground plane
  {
    await home();
    const g = await geomOf(obj);
    const moved = await delta([g.ox, g.oy], [90, 40]);
    if (Math.hypot(moved[0], moved[2]) < 1)
      fail(`the centre ring did not slide the object: ${JSON.stringify(moved)}`);
    if (Math.abs(moved[1]) > 0.01)
      fail(`the centre ring changed the height: ${JSON.stringify(moved)}`);
    ok(`the centre ring slides on the ground plane (${moved[0].toFixed(1)} / ${moved[2].toFixed(1)}), Y held`);
  }

  // a grab that hits no handle takes the axis it points most nearly along
  {
    await home();
    const g = await geomOf(obj);
    const a = g.ax[0];
    const from = [g.ox + a.ux * (R + 8), g.oy + a.uy * (R + 8)];   // past the X arrow
    const moved = await delta(from, [a.ux * 60, a.uy * 60]);
    if (Math.abs(moved[0]) < 0.5 || Math.abs(moved[1]) > 0.01 || Math.abs(moved[2]) > 0.01)
      fail(`a grab just past the X arrow did not fall back to X: ${JSON.stringify(moved)}`);
    ok(`a grab off the handles falls back to the nearest axis (X, ${moved[0].toFixed(2)} units)`);
  }

  // Shift forces Y wherever the grab landed — the escape hatch for a camera
  // steep enough that the Y shaft has no length on screen to aim at
  {
    await home();
    const g = await geomOf(obj);
    const a = g.ax[2];
    const p0 = (await pose(obj)).pos;
    await page.keyboard.down('Shift');
    await dragPx([g.ox + a.ux * 30, g.oy + a.uy * 30], [0, -60]);
    await page.keyboard.up('Shift');
    const moved = (await pose(obj)).pos.map((v, k) => v - p0[k]);
    if (Math.abs(moved[1]) < 0.5 || Math.abs(moved[0]) > 0.01 || Math.abs(moved[2]) > 0.01)
      fail(`Shift did not force the Y axis: ${JSON.stringify(moved)}`);
    ok(`Shift forces Y from any grab point (${moved[1].toFixed(2)} units)`);
  }

  // ---- 4b. TRANSLATION SNAP: the grid in the bar -------------------------------
  await page.evaluate(() => {
    $('gz-grid').value = '5'; $('gz-grid').dispatchEvent(new Event('change'));
    $('gz-snap').checked = true; $('gz-snap').dispatchEvent(new Event('change'));
  });
  await page.evaluate(x => setLocalPos(x, 1.3, 2, -2.7), obj);
  {
    const g = await geomOf(obj);
    const a = g.ax[0], b = g.ax[2], mid = R * (PIN + POUT) / 2;
    await dragPx([g.ox + (a.ux + b.ux) * mid, g.oy + (a.uy + b.uy) * mid],
                 [(a.ux + b.ux) * 90, (a.uy + b.uy) * 90]);
  }
  const m1 = await pose(obj);
  if (m1.pos.filter((v, i) => i !== 1).some(v => Math.abs(v / 5 - Math.round(v / 5)) > 0.001))
    fail(`translation snap did not quantize to the 5-unit grid: ${JSON.stringify(m1.pos)}`);
  if (Math.abs(m1.pos[1] - 2) > 0.001)
    fail(`the ground quad snapped Y as well: ${JSON.stringify(m1.pos)}`);
  // The snap state used to be echoed into #viewhint. That element is gone (it
  // led with one game's control verbs), and the gizmo bar's own checkbox +
  // grid select are now the single place the state is shown — so assert THAT.
  const snapUi = await page.evaluate(() => ({
    checked: $('gz-snap').checked, grid: $('gz-grid').value,
    snapState: GIZMO.snap, gridState: GIZMO.grid }));
  if (!snapUi.checked || snapUi.grid !== '5')
    fail('the gizmo bar does not show the snap that is in force: ' + JSON.stringify(snapUi));
  if (snapUi.snapState !== true || snapUi.gridState !== 5)
    fail('the gizmo bar and the drag disagree about the snap: ' + JSON.stringify(snapUi));
  ok(`translation snaps to the 5-unit grid (${m1.pos.map(v => v.toFixed(1)).join(' / ')}) and the gizmo bar says so`);
  await page.evaluate(() => { $('gz-snap').checked = false; $('gz-snap').dispatchEvent(new Event('change')); });

  // ---- 5. the mode keys are the FREE ones (W/E/R belong to the camera) --------
  const mode = () => page.evaluate(() => GIZMO.mode);
  await page.evaluate(() => document.activeElement && document.activeElement.blur());
  const keys = {};
  for (const [key, want] of [['r', 'rotate'], ['t', 'scale'], ['g', 'move']]) {
    await page.keyboard.press(key);
    keys[key] = await page.waitForFunction(m => GIZMO.mode === m, want, { timeout: 5000 })
      .then(() => true, () => false);
  }
  // W and E must still reach the engine's camera bindings, unclaimed by us: a key is handled in
  // its own dispatch, and two drawn frames later the engine has had them too
  for (const key of ['w', 'e']) await page.keyboard.press(key);
  await frames(2);
  keys.free = await mode() === 'move';
  if (!keys.r || !keys.t || !keys.g) fail('G/R/T do not switch gizmo modes: ' + JSON.stringify(keys));
  if (!keys.free) fail('the gizmo hijacked W or E, which are camera bindings');
  ok('G / R / T switch modes; W and E stay with the camera');

  // ---- 6. the drag REFUSES a rotated parent, world entry places it exactly ----
  await select(scene.child);
  await settled(scene.child, 'the child of the rotated parent');
  const refused = await page.evaluate(x => movableParentChain(x), scene.child);
  if (refused) fail('test setup: the child should have a rotated/scaled parent');
  const TARGET = [11, 3, -7];
  // One axis at a time, and only dispatch once the field really holds what was
  // typed: applying an axis re-renders the inspector, and a re-render landing
  // between fill() and change() sends the pre-edit value instead. A human
  // typing never hits that; three machine-speed edits in a row did, and which
  // axis lost the race varied from run to run.
  // ...and each axis is done when the object's WORLD pose holds the typed value on that axis.
  const setWorld = async (sel, axis, v) => {
    await page.fill(sel, String(v));
    await page.waitForFunction(([s, want]) => $(s.slice(1)).value === want,
                               [sel, String(v)], { timeout: 5000 });
    await page.locator(sel).dispatchEvent('change');
    await page.waitForFunction(([x, k, want]) => Math.abs(worldPos(x)[k] - want) < 0.05,
                               [scene.child, axis, v], W)
      .catch(() => fail(`world entry ${sel} = ${v} never reached the object`));
  };
  await setWorld('#f-wx', 0, TARGET[0]);
  await setWorld('#f-wy', 1, TARGET[1]);
  await setWorld('#f-wz', 2, TARGET[2]);
  // read the ENGINE's world pose, once its view buffer agrees with the edit and has held
  // still for 3 drawn frames. Stillness alone passed on a stale view (z still the old -20)
  // when a slow frame had not redrawn yet. An engine that never lands it still fails: the
  // wait times out, and the TARGET check below measures the engine, not the editor.
  await settled(scene.child, "the engine's view of the placed child");
  const landed = await page.evaluate(x => {
    const v = entityView();
    return { world: [v[x*10], v[x*10+1], v[x*10+2]], local: localPos(x) };
  }, scene.child);
  const err = Math.hypot(landed.world[0] - TARGET[0], landed.world[1] - TARGET[1],
                         landed.world[2] - TARGET[2]);
  if (err > 0.05)
    fail(`world entry under a 45°/×2 parent missed by ${err.toFixed(3)}: ` +
         JSON.stringify(landed));
  if (Math.abs(landed.local[0]) < 0.01 && Math.abs(landed.local[2]) < 0.01)
    fail('the local position was written as if the parent were identity');
  ok(`world entry places a child of a rotated+scaled parent within ${err.toFixed(3)} units ` +
     `(local ${landed.local.map(v => v.toFixed(2)).join(' / ')})`);

  // and it undoes
  await page.evaluate(() => document.activeElement && document.activeElement.blur());
  // Ctrl+Z is handled in its own keydown (doUndo), so three presses are three undos
  for (let i = 0; i < 3; i++) await page.keyboard.press('Control+z');
  await page.waitForFunction(x => localPos(x).every(v => Math.abs(v) <= 0.01), scene.child, W)
    .catch(() => fail('undo did not restore the local position after a world-space edit'));
  ok('a world-space placement is an ordinary undo step');

  // ---- 7. relative multi-select: OFFSET, not flatten --------------------------
  const before = await page.evaluate(k => k.map(e => localPos(e)), scene.kids);
  await page.evaluate(k => {
    Module._bliss_select_clear();
    for (const e of k) Module._bliss_select_toggle(e);
    pollSelection(true);
    $('f-rel').checked = true; $('f-rel').dispatchEvent(new Event('change'));
  }, scene.kids);
  await until(() => $('f-rel') && $('f-rel').checked && $('f-px'), null, 'the relative inspector');
  const shown = await page.evaluate(() => +$('f-px').value);
  await page.fill('#f-px', String(shown + 10));
  await page.locator('#f-px').dispatchEvent('change');
  await page.waitForFunction(([k, x0]) => Math.abs(localPos(k[0])[0] - (x0 + 10)) <= 0.01,
                             [scene.kids, before[0][0]], W).catch(() => {});   // the check below says what
  const after = await page.evaluate(k => k.map(e => localPos(e)), scene.kids);
  for (let i = 0; i < before.length; i++) {
    if (Math.abs(after[i][0] - (before[i][0] + 10)) > 0.01)
      fail(`relative mode did not offset object ${i}: ${before[i][0]} → ${after[i][0]}`);
    if (Math.abs(after[i][2] - before[i][2]) > 0.01) fail('relative mode disturbed Z');
  }
  if (new Set(after.map(p => p[0])).size !== before.length)
    fail('relative mode flattened the selection onto one X');
  ok(`relative multi-select offsets all ${before.length} objects by +10 X, keeping their spread`);

  // one undo puts every one of them back
  await page.evaluate(() => document.activeElement && document.activeElement.blur());
  await page.keyboard.press('Control+z');
  await page.waitForFunction(([k, b]) => JSON.stringify(k.map(e => localPos(e))) === JSON.stringify(b),
                             [scene.kids, before], W).catch(() => {});        // the check below says what
  const undone = await page.evaluate(k => k.map(e => localPos(e)), scene.kids);
  if (JSON.stringify(undone) !== JSON.stringify(before))
    fail('one undo did not restore the whole multi-select offset');
  ok('a multi-select offset is ONE undo step');

  // ---- 8. absolute is still available, and obviously different ---------------
  await page.evaluate(() => { $('f-rel').checked = false; $('f-rel').dispatchEvent(new Event('change')); });
  await page.waitForFunction(() => /applies to 3/.test($('insp').textContent), null, W)
    .catch(() => fail('absolute mode does not say it applies to the whole selection'));
  await page.fill('#f-px', '-9');
  await page.locator('#f-px').dispatchEvent('change');
  await page.waitForFunction(k => k.every(e => Math.abs(localPos(e)[0] + 9) <= 0.01), scene.kids, W)
    .catch(() => {});                                                            // the check below says what
  const flat = await page.evaluate(k => k.map(e => localPos(e)[0]), scene.kids);
  if (flat.some(v => Math.abs(v + 9) > 0.01))
    fail('absolute mode did not set every selected object to the typed value');
  ok('absolute mode still writes one value to the whole selection, and labels itself');

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('\nPASS — rotate/scale gestures, snapping, world entry and relative multi-edit');
  await browser.close();
})();
