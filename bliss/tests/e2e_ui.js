// E2E: BlissUI authoring in the editor — add widgets, inspect, drag-place,
// .bscene XML round trip, and the game-side pointer/event pipeline.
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
                                   (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(), null, { timeout: 20000 });
  await page.waitForTimeout(600);

  // ---- author a canvas + button through the op protocol ---------------------
  // The editor has no +Canvas/+Button buttons any more: interface objects are
  // ordinary objects carrying UI components, made like anything else.
  await page.evaluate(() => {
    const c = editOps('Add Canvas', [{ op: 'ui.add', type: 'canvas' }], 'all');
    const b = editOps('Add Button', [{ op: 'ui.add', type: 'button',
                                       parent: c[0].id, text: 'BUTTON' }], 'all');
    // select it, the way the old toolbar did — uiSel follows the selection and
    // the UI inspector (the #ui-* fields this test drives) renders off it
    Module._bliss_select_single(b[0].id); pollSelection(true);
  });
  await page.waitForTimeout(200);
  // UI nodes ARE scene objects now: ids are entity ids, so enumerate them
  // in solved order rather than assuming compact indices.
  const made = await page.evaluate(() => {
    const ids = Array.from({ length: Module._bliss_ui_count() },
                           (_, i) => Module._bliss_ui_at(i));
    return {
      count: ids.length,
      types: ids.map(n => Module._bliss_ui_type(n)),
      parent: Module._bliss_ui_parent(ids[1]) === ids[0] ? 0 : -1,
      // they are real objects in the one hierarchy, in the presentation band
      objects: ids.every(n => Module._bliss_object_alive(n) === 1),
      rectComp: ids.every(n => Module._bliss_comp_has(
        Module.ccall('bliss_comp_find', 'number', ['string'], ['RectTransform']), n) === 1),
    };
  });
  if (!made.objects || !made.rectComp)
    fail('UI nodes are not scene objects carrying RectTransform');
  if (made.count !== 2 || made.types[0] !== 0 || made.types[1] !== 3 || made.parent !== 0)
    fail('toolbar authoring failed: ' + JSON.stringify(made));
  ok('editor toolbar builds Canvas → Button (real objects, presentation band)');
  // the button's entity id — every later step addresses it directly
  const BTN = await page.evaluate(() => Module._bliss_ui_at(1));

  // ---- inspector: schema fields + text + event ------------------------------
  await page.fill('#ui-text', 'START GAME');
  await page.dispatchEvent('#ui-text', 'change');
  await page.fill('#ui-event', 'test.launch');
  await page.dispatchEvent('#ui-event', 'change');
  // anchor preset: center
  await page.selectOption('#ui-preset', '4');
  const insp = await page.evaluate(n => ({
    text: UTF8ToString(Module._bliss_ui_text(n)),
    event: UTF8ToString(Module._bliss_ui_event(n)),
    ax: Module._bliss_ui_get(n, 2), ay: Module._bliss_ui_get(n, 3),
  }), BTN);
  if (insp.text !== 'START GAME' || insp.event !== 'test.launch')
    fail('inspector text/event did not land: ' + JSON.stringify(insp));
  if (insp.ax !== 0.5 || insp.ay !== 0.5) fail('anchor preset did not apply');
  ok('inspector edits text, click event and anchor presets');

  // ---- drag-to-place over the viewport --------------------------------------
  // The anchor preset is laid out by a LATER frame: until then the widget's rect is still the
  // old one (0,0), and a drag aimed there misses it. Wait for the centred layout, not a clock.
  await page.waitForFunction(n => Module._bliss_ui_rect(n, 0) > 0 && Module._bliss_ui_rect(n, 1) > 0, BTN, { timeout: 10000 })
    .catch(() => fail('the centre anchor preset was never laid out'));
  const before = await page.evaluate(n =>
    [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k)), BTN);
  const cv = await page.locator('#viewport').boundingBox();
  const cx = cv.x + before[0] + before[2] / 2, cy = cv.y + before[1] + before[3] / 2;
  await page.mouse.move(cx, cy);
  await page.mouse.down();
  await page.mouse.move(cx + 80, cy + 50, { steps: 5 });
  await page.mouse.up();
  const after = await page.evaluate(n =>
    [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k)), BTN);
  if (Math.abs(after[0] - before[0] - 80) > 12 || Math.abs(after[1] - before[1] - 50) > 12)
    fail(`drag did not move the widget (${before} → ${after})`);
  if (Math.abs(after[2] - before[2]) > 1) fail('drag changed the widget size');
  ok('drag-to-place moves the widget without resizing it');

  // ---- font weight: authored, inspected, drawn -----------------------------
  // Nothing in a Bliss UI could be bold: the shells wrote a font string with no
  // weight in it. The fix is a real authored field, so it has to show up
  // everywhere an authored field does — schema, generated inspector, engine
  // getter, draw list, and the actual font the canvas is given.
  const wf = await page.evaluate(() => {
    const f = UI_SCHEMA.findIndex(x => x.name === 'text_weight');
    return { f, spec: UI_SCHEMA[f],
             row: !!document.querySelector(`[data-uif="${f}"]`) };
  });
  if (wf.f < 0) fail('the UI schema has no text_weight field');
  if (wf.spec.min !== 100 || wf.spec.max !== 900 || wf.spec.step !== 100)
    fail('text_weight is not the CSS 100..900 scale: ' + JSON.stringify(wf.spec));
  if (!wf.row) fail('the generated UI inspector has no text_weight row');
  // the default must be what the old renderer drew, or every existing UI moves
  if (await page.evaluate(([n, f]) => Module._bliss_ui_get(n, f), [BTN, wf.f]) !== 400)
    fail('text_weight does not default to 400 (normal)');
  ok('text_weight is in the schema (100..900), in the inspector, and defaults to normal');

  // author it the way a person does: type in the inspector row
  await page.fill(`[data-uif="${wf.f}"]`, '700');
  await page.dispatchEvent(`[data-uif="${wf.f}"]`, 'change');
  const drawn = await page.evaluate(([n, f]) => {
    const got = Module._bliss_ui_get(n, f);
    const p = Module._bliss_ui_draw_list() >> 2, cnt = Module._bliss_ui_draw_count();
    const F = Module.HEAPF32, S = Module._bliss_ui_draw_stride();
    let slot = null;
    for (let i = 0; i < cnt; i++)
      if ((F[p + i * S + 22] | 0) === n) slot = F[p + i * S + 23];
    // and what the editor's own preview hands the canvas
    const seen = [];
    const d = Object.getOwnPropertyDescriptor(CanvasRenderingContext2D.prototype, 'font');
    Object.defineProperty(ctx, 'font', {
      configurable: true, get() { return d.get.call(this); },
      set(v) { seen.push(v); d.set.call(this, v); } });
    renderEditorUi();
    delete ctx.font;
    return { got, slot, fonts: seen };
  }, [BTN, wf.f]);
  if (drawn.got !== 700) fail('the inspector edit did not reach the engine: ' + drawn.got);
  if (drawn.slot !== 700)
    fail('text_weight never reached the draw list: ' + JSON.stringify(drawn.slot));
  if (!drawn.fonts.some(f => /^700 /.test(f)))
    fail('the editor preview draws a font with no authored weight: ' +
         JSON.stringify(drawn.fonts));
  ok('an authored weight reaches the draw list and the editor preview draws it bold');

  // ---- .bscene XML round trip -----------------------------------------------
  const xml = await page.evaluate(() => buildSceneXml());
  if (!xml.includes('<c n="Canvas"') || !xml.includes('<c n="UiButton"') ||
      !xml.includes('test.launch'))
    fail('scene XML lacks the UI objects/components');
  const rt = await page.evaluate(([x, btn]) => {
    const posBefore = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(btn, k));
    applySceneXml(x);
    Module._bliss_ui_draw_list();          // force a layout solve
    const n = Module.ccall('bliss_ui_find', 'number', ['string'], ['test.launch']);
    return { n, text: n >= 0 ? UTF8ToString(Module._bliss_ui_text(n)) : '',
             posBefore, pos: [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k)) };
  }, [xml, BTN]);
  if (rt.n < 0 || rt.text !== 'START GAME') fail('UI lost in XML round trip');
  // the weight is authored data, so the scene file has to carry it
  if (!xml.includes('text_weight'))
    fail('the scene XML does not serialize text_weight');
  if (await page.evaluate(([f]) => {
        const n = Module.ccall('bliss_ui_find', 'number', ['string'], ['test.launch']);
        return Module._bliss_ui_get(n, f); }, [wf.f]) !== 700)
    fail('text_weight did not survive the XML round trip');
  if (rt.pos.some((v, k) => Math.abs(v - rt.posBefore[k]) > 0.01))
    fail('UI geometry drifted in XML round trip');
  ok('.bscene XML round-trips the UI tree exactly');

  // ---- engine-side interaction: press/release fires the click event ---------
  const clicked = await page.evaluate(() => {
    Module._bliss_ui_draw_list();
    const n = Module.ccall('bliss_ui_find', 'number', ['string'], ['test.launch']);
    const r = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k));
    const cx2 = r[0] + r[2] / 2, cy2 = r[1] + r[3] / 2;
    const a = Module._bliss_ui_pointer_button(1, cx2, cy2);
    const b = Module._bliss_ui_pointer_button(0, cx2, cy2);
    return { a, b, ev: UTF8ToString(Module._bliss_ui_poll_event()) };
  });
  if (!clicked.a || !clicked.b || clicked.ev !== 'test.launch')
    fail('engine click pipeline failed: ' + JSON.stringify(clicked));
  ok('pointer capture + click event pipeline works end to end');

  // ---- the three capabilities BlissUI was missing ---------------------------
  // Each is asserted where it actually has to be true: reaching the engine,
  // reaching the DRAW LIST (which is the whole contract between the engine and
  // a shell), surviving the .bscene, and — for the two that a person operates —
  // responding to a real mouse and a real keyboard in the editor's Play mode.

  // 1. A UiImage CARRIES A TEXTURE. The gap that ruled out building a game
  //    board from UI nodes: an image widget that could not show one.
  // NOT the BTN captured at the top: the XML round trip above rebuilt the
  // scene, so that id belongs to a destroyed object. Re-find it by its event.
  const BTN2 = await page.evaluate(() =>
    Module.ccall('bliss_ui_find', 'number', ['string'], ['test.launch']));
  if (BTN2 < 0) fail('the button vanished before the texture checks');
  const tex = await page.evaluate(([btn]) => {
    Module.ccall('bliss_ui_set_image', null, ['string', 'number'], ['circle', btn]);
    const fields = JSON.parse(UTF8ToString(Module._bliss_ui_schema_json())).fields;
    const fit = fields.find(f => f.name === 'img_fit');
    Module._bliss_ui_set(btn, fit.id, 1);
    Module._bliss_ui_draw_list();
    const p = Module._bliss_ui_draw_list() >> 2, cnt = Module._bliss_ui_draw_count();
    const F = Module.HEAPF32, S = Module._bliss_ui_draw_stride();
    let idx = null, fitSlot = null, tintSlot = null;
    for (let i = 0; i < cnt; i++)
      if ((F[p + i * S + 22] | 0) === btn) {
        idx = F[p + i * S + 24]; fitSlot = F[p + i * S + 25];
        tintSlot = F[p + i * S + 26];
      }
    return { name: UTF8ToString(Module._bliss_ui_image(btn)), idx, fitSlot, tintSlot,
             resolved: idx >= 0 ? UTF8ToString(Module._bliss_table_str(idx | 0)) : '',
             types: JSON.parse(UTF8ToString(Module._bliss_ui_schema_json())).types };
  }, [BTN2]);
  if (tex.name !== 'circle') fail('UiImage did not take a texture name');
  if (!(tex.idx >= 0) || tex.resolved !== 'circle')
    fail('the texture never reached the draw list: ' + JSON.stringify(tex));
  if (tex.fitSlot !== 1) fail('img_fit did not reach the draw list');
  // the tint starts WHITE, or full-colour art arrives stained
  if (tex.tintSlot !== 1) fail('the texture tint does not default to white');
  if (!tex.types.includes('input') || !tex.types.includes('scroll'))
    fail('the UI schema does not list the new widget types: ' + JSON.stringify(tex.types));
  ok('a UiImage carries a texture, a fit and a white-by-default tint, all in the draw list');

  // an UNTEXTURED node must say so with -1, not with index 0 — index 0 is a
  // real string in any loaded scene
  const untex = await page.evaluate(() => {
    const ids = Array.from({ length: Module._bliss_ui_count() },
                           (_, i) => Module._bliss_ui_at(i));
    const panel = ids.find(n => Module._bliss_ui_type(n) === 1);
    if (panel === undefined) return { skipped: true };
    const p = Module._bliss_ui_draw_list() >> 2, cnt = Module._bliss_ui_draw_count();
    const F = Module.HEAPF32, S = Module._bliss_ui_draw_stride();
    for (let i = 0; i < cnt; i++)
      if ((F[p + i * S + 22] | 0) === panel) return { slot: F[p + i * S + 24] };
    return { missing: true };
  });
  // A panel may not exist in this scene; say so rather than passing by
  // measuring nothing.
  if (untex.skipped) {
    const made = await page.evaluate(() => {
      const cv = Module._bliss_ui_at(0);
      const n = Module._bliss_ui_add(cv, 1);
      Module._bliss_ui_draw_list();
      const p = Module._bliss_ui_draw_list() >> 2, cnt = Module._bliss_ui_draw_count();
      const F = Module.HEAPF32, S = Module._bliss_ui_draw_stride();
      let slot = null;
      for (let i = 0; i < cnt; i++)
        if ((F[p + i * S + 22] | 0) === n) slot = F[p + i * S + 24];
      Module._bliss_ui_remove(n);
      return { slot };
    });
    if (made.slot !== -1) fail('an untextured panel does not report -1: ' + made.slot);
  } else if (untex.missing) {
    fail('the panel under test is not in the draw list — nothing was measured');
  } else if (untex.slot !== -1) {
    fail('an untextured panel does not report -1: ' + untex.slot);
  }
  ok('an untextured node reports -1, so "no texture" cannot collide with index 0');

  // 2 and 3. A TEXT FIELD AND A SCROLL VIEWPORT, operated by a real mouse and
  //    keyboard in Play mode — which is where the editor promises that
  //    interface behaves as it will in the built game.
  const built = await page.evaluate(() => {
    Module._bliss_ui_clear();
    const F = {};
    JSON.parse(UTF8ToString(Module._bliss_ui_schema_json())).fields
      .forEach(f => { F[f.name] = f.id; });
    const set = (n, k, v) => Module._bliss_ui_set(n, F[k], v);
    const cv = Module._bliss_ui_add(-1, 0);
    set(cv, 'scale_mode', 0);
    const box = Module._bliss_ui_add(cv, 4);          // input
    set(box, 'offset_l', 40); set(box, 'offset_t', 40);
    set(box, 'offset_r', -340); set(box, 'offset_b', -80);
    const uin = Module.ccall('bliss_comp_find', 'number', ['string'], ['UiInput']);
    Module._bliss_comp_set(uin, box, 1,
      Module.ccall('bliss_table_add_str', 'number', ['string'], ['name.done']));
    const view = Module._bliss_ui_add(cv, 5);         // scroll viewport
    set(view, 'offset_l', 40); set(view, 'offset_t', 120);
    set(view, 'offset_r', -240); set(view, 'offset_b', -240);
    const rows = [];
    for (let i = 0; i < 10; i++) {
      const r = Module._bliss_ui_add(view, 3);
      set(r, 'offset_t', i * 30); set(r, 'offset_b', -(i * 30 + 28));
      set(r, 'offset_l', 0); set(r, 'offset_r', -180);
      rows.push(r);
    }
    Module._bliss_ui_draw_list();
    return { box, view, rows, cv };
  });
  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_authoring() === 0, null, { timeout: 10000 });
  await page.waitForTimeout(200);

  const canvasOrigin = await page.evaluate(() => {
    const r = document.querySelector('canvas').getBoundingClientRect();
    return [r.left, r.top];
  });
  const boxRect = await page.evaluate(n => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k)),
                                      built.box);
  await page.mouse.click(canvasOrigin[0] + boxRect[0] + 20,
                         canvasOrigin[1] + boxRect[1] + boxRect[3] / 2);
  await page.waitForTimeout(150);
  await page.keyboard.type('Sunken Ruins');
  await page.waitForTimeout(100);
  await page.keyboard.down('Shift');
  for (let i = 0; i < 5; i++) await page.keyboard.press('ArrowLeft');
  await page.keyboard.up('Shift');
  await page.waitForTimeout(100);
  const typed = await page.evaluate(n => {
    const p = Module._bliss_ui_draw_list() >> 2, cnt = Module._bliss_ui_draw_count();
    const F = Module.HEAPF32, S = Module._bliss_ui_draw_stride();
    let caret = null, lo = null, hi = null;
    for (let i = 0; i < cnt; i++)
      if ((F[p + i * S + 22] | 0) === n) {
        caret = F[p + i * S + 30]; lo = F[p + i * S + 31]; hi = F[p + i * S + 32];
      }
    return { value: UTF8ToString(Module._bliss_ui_text(n)),
             focused: Module._bliss_ui_focus() === n, caret, lo, hi };
  }, built.box);
  if (typed.value !== 'Sunken Ruins')
    fail('typing into a UiInput did not reach the value: ' + JSON.stringify(typed));
  if (!typed.focused) fail('the field did not take keyboard focus');
  if (typed.caret !== 7 || typed.lo !== 7 || typed.hi !== 12)
    fail('caret/selection did not reach the draw list: ' + JSON.stringify(typed));
  ok('a real keyboard types into a UiInput; caret and selection reach the draw list');

  await page.keyboard.press('Enter');
  await page.waitForTimeout(100);
  const submitted = await page.evaluate(() => UTF8ToString(Module._bliss_ui_poll_event()));
  if (submitted !== 'name.done')
    fail('Enter did not commit through the UI event queue: ' + JSON.stringify(submitted));
  await page.keyboard.press('Escape');
  await page.waitForTimeout(100);
  if (await page.evaluate(() => Module._bliss_ui_focus()) !== -1)
    fail('Escape did not release keyboard focus');
  ok('Enter commits through the button queue and Escape gives the keyboard back');

  const viewRect = await page.evaluate(n => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k)),
                                       built.view);
  const scrolled = await (async () => {
    const before = await page.evaluate(([v, r]) => ({
      content: Module._bliss_ui_content(v, 1),
      rowY: Module._bliss_ui_rect(r, 1),
    }), [built.view, built.rows[9]]);
    await page.mouse.move(canvasOrigin[0] + viewRect[0] + 40,
                          canvasOrigin[1] + viewRect[1] + 40);
    for (let i = 0; i < 2; i++) { await page.mouse.wheel(0, 120); await page.waitForTimeout(60); }
    await page.waitForTimeout(200);
    const after = await page.evaluate(([v, r]) => {
      const p = Module._bliss_ui_draw_list() >> 2, cnt = Module._bliss_ui_draw_count();
      const F = Module.HEAPF32, S = Module._bliss_ui_draw_stride();
      let clipW = null, contentSlot = null;
      for (let i = 0; i < cnt; i++)
        if ((F[p + i * S + 22] | 0) === r) clipW = F[p + i * S + 35];
      for (let i = 0; i < cnt; i++)
        if ((F[p + i * S + 22] | 0) === v) contentSlot = F[p + i * S + 38];
      return { rowY: Module._bliss_ui_rect(r, 1), clipW, contentSlot,
               // a row scrolled off the TOP must not answer a pointer
               topHit: Module._bliss_ui_pointer_move(
                 Module._bliss_ui_rect(v, 0) + 10,
                 Module._bliss_ui_rect(v, 1) - 20) };
    }, [built.view, built.rows[9]]);
    return { before, after };
  })();
  // content is MEASURED from the children: ten 30px rows, last one 28 tall
  if (scrolled.before.content !== 298)
    fail('the viewport did not measure its content: ' + JSON.stringify(scrolled.before));
  if (!(scrolled.after.rowY < scrolled.before.rowY - 50))
    fail('the wheel did not scroll the viewport: ' + JSON.stringify(scrolled));
  if (!(scrolled.after.clipW > 0))
    fail('a row inside a viewport carries no clip rect: ' + JSON.stringify(scrolled.after));
  if (scrolled.after.contentSlot !== 298)
    fail('content size did not reach the draw list: ' + JSON.stringify(scrolled.after));
  if (scrolled.after.topHit !== 0)
    fail('a point outside the viewport still hit a scrolled row');
  ok('a real wheel scrolls a viewport, content is measured, and the clip rect ships');

  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_authoring() === 1, null, { timeout: 10000 });
  if (await page.evaluate(() => Module._bliss_ui_focus()) !== -1)
    fail('leaving Play left a field holding the keyboard');
  ok('leaving Play releases keyboard focus, so editor shortcuts come back');

  const benign = errors.filter(e => !e.includes('favicon') && !e.includes('Failed to load resource'));
  if (benign.length) fail('page errors:\n  ' + benign.join('\n  '));
  console.log('E2E BLISSUI: ALL PASS');
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + e.message); process.exit(1); });
