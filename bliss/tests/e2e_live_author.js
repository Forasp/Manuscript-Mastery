// E2E: live editor control — an agent (this node process, over plain HTTP)
// drives a RUNNING editor page through /api/editor/ops. Proves the whole
// chain: agent → dev server queue → editor long poll → BlissOps executor on
// the live engine → UI refresh → results back to the agent.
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
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  const api = page.context().request;                 // shares the admin cookie

  await login(api);

  // ---- the "no editor attached" path (Agent Control is OFF by default) ------
  // A previous run may still be inside the server's 15 s attach window.
  for (let i = 0; i < 40; i++) {
    const s = await (await api.get(BASE + '/api/editor/status')).json();
    if (!s.attached) break;
    await sleep(1000);
  }
  const detached = await api.post(BASE + '/api/editor/ops',
    { data: { ops: [{ op: 'query.tree' }] } });
  const dj = await detached.json();
  if (detached.status() !== 409 || dj.ok !== false || !/no editor attached/.test(dj.error))
    fail('expected a clean "no editor attached" error, got ' +
         detached.status() + ' ' + JSON.stringify(dj));
  ok('agent gets a clean "no editor attached" error with Agent Control off');

  // ---- open the editor as admin --------------------------------------------
  await page.goto(BASE + '/editor.html?home=0');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
    (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(),
    null, { timeout: 20000 });
  await page.waitForFunction(() => serverMode === true && isAdmin(), null,
    { timeout: 10000 });
  if (!await page.evaluate(() => !!window.BlissOps))
    fail('scene_ops.js did not load next to the editor page');
  ok('editor up as admin with BlissOps (scene_ops.js) loaded');

  // ---- the human opts in: Project ▸ Agent Control ---------------------------
  if (await page.evaluate(() => AGENT.on)) fail('Agent Control defaulted to ON');
  await page.click('#m-project > button');
  await page.click('#mi-agentctl');
  await page.waitForFunction(() => AGENT.on === true, null, { timeout: 5000 });
  if (await page.evaluate(() => $('agent-badge').hidden))
    fail('AGENT badge stayed hidden after opting in');
  for (let i = 0; i < 50; i++) {
    const s = await (await api.get(BASE + '/api/editor/status')).json();
    if (s.attached) break;
    await sleep(200);
  }
  ok('Agent Control toggle attaches the editor (badge visible, server sees a poller)');

  // ---- the agent's batch: object + component + child + UI, wired by $ref ----
  const ops = [
    { op: 'object.create', name: 'Agent Crate', as: '$mother',
      pos: [12, 0, -8], components: { Collider: { radius: 2.5 } } },
    { op: 'object.create', parent: '$mother', name: 'Agent Speaker', as: '$escort' },
    { op: 'component.attach', id: '$escort', type: 'AudioSource',
      fields: { volume: 0.42 } },
    { op: 'ui.add', type: 'canvas', as: '$canvas', fields: { ref_w: 1920, ref_h: 1080 } },
    { op: 'ui.add', parent: '$canvas', type: 'button', as: '$btn',
      text: 'AGENT GO', event: 'agent.go',
      fields: { offset_l: 40, offset_t: 40, offset_r: 200, offset_b: 90 } },
  ];
  const t0 = Date.now();
  const res = await api.post(BASE + '/api/editor/ops', { data: { ops } });
  const rj = await res.json();
  if (res.status() !== 200 || !rj.ok) fail('live batch failed: ' + JSON.stringify(rj));
  if (rj.results.length !== ops.length) fail('result count mismatch: ' + JSON.stringify(rj));
  const mother = rj.results[0].id, escort = rj.results[1].id, btn = rj.results[4].id;
  ok(`agent batch applied in the live editor in ${Date.now() - t0} ms ` +
     `(root #${mother}, child #${escort}, button #${btn})`);

  // ---- assert IN THE PAGE that it really landed in this engine --------------
  const live = await page.evaluate(([m, e, b]) => {
    const mv = Module.ccall('bliss_comp_find', 'number', ['string'], ['AudioSource']);
    const hp = Module.ccall('bliss_comp_find', 'number', ['string'], ['Collider']);
    Module._bliss_ui_draw_list();                    // force a layout solve
    return {
      motherAlive: Module._bliss_object_alive(m),
      escortAlive: Module._bliss_object_alive(e),
      motherName: UTF8ToString(Module._bliss_object_name(m)),
      escortParent: Module._bliss_object_parent(e),
      hasCollider: Module._bliss_comp_has(hp, m),
      hp: Module._bliss_comp_get(hp, m, 0),
      hasMove: Module._bliss_comp_has(mv, e),
      speed: Module._bliss_comp_get(mv, e, 1),
      x: Module._bliss_object_get_pos_milli(m, 0),
      uiFound: Module.ccall('bliss_ui_find', 'number', ['string'], ['agent.go']),
      uiText: UTF8ToString(Module._bliss_ui_text(b)),
      treeHasRoot: document.getElementById('tn-' + m) !== null,
      treeText: $('tree').textContent,
      btnInTree: document.getElementById('tn-' + b) !== null,
    };
  }, [mother, escort, btn]);
  if (!live.motherAlive || !live.escortAlive) fail('agent objects are not alive: ' + JSON.stringify(live));
  if (live.motherName !== 'Agent Crate') fail('name not applied: ' + JSON.stringify(live));
  if (live.escortParent !== mother) fail('child not parented via $ref: ' + JSON.stringify(live));
  if (!live.hasCollider || live.hp !== 2500) fail('component/field not applied: ' + JSON.stringify(live));
  if (!live.hasMove || live.speed !== 420) fail('attached component field wrong: ' + JSON.stringify(live));
  if (live.x !== 12000) fail('position not applied: ' + JSON.stringify(live));
  if (live.uiFound !== btn) fail('bliss_ui_find could not find the agent button: ' + JSON.stringify(live));
  if (live.uiText !== 'AGENT GO') fail('button label wrong: ' + JSON.stringify(live));
  ok('objects, components, $ref child and UI button exist in the live engine');

  // ---- the human SEES it: chrome refreshed after the batch ------------------
  if (!live.treeHasRoot || !live.treeText.includes('Agent Crate') ||
      !live.treeText.includes('Agent Speaker'))
    fail('scene tree DOM does not show the agent objects');
  // Interface objects are ordinary scene objects, so the button the agent made
  // must be a node in the ONE hierarchy — there is no UI-only sidebar to check.
  if (!live.btnInTree)
    fail('the agent-created UI button is not a node in the scene tree');
  ok('scene tree shows the agent\'s objects AND its UI button, no reload');

  // ---- a bad op reports back cleanly and does not wedge the loop ------------
  const bad = await api.post(BASE + '/api/editor/ops',
    { data: { ops: [{ op: 'component.attach', id: 999999, type: 'Nope' }] } });
  const bj = await bad.json();
  if (bad.status() !== 409 || bj.ok !== false || !bj.error)
    fail('bad batch did not report an error: ' + bad.status() + ' ' + JSON.stringify(bj));
  const after = await api.post(BASE + '/api/editor/ops',
    { data: { ops: [{ op: 'object.set', id: mother, name: 'Agent Box' }] } });
  const aj = await after.json();
  if (!aj.ok) fail('poll loop wedged after a failed batch: ' + JSON.stringify(aj));
  const renamed = await page.evaluate(m => ({
    name: UTF8ToString(Module._bliss_object_name(m)),
    tree: $('tree').textContent.includes('Agent Box'),
  }), mother);
  if (renamed.name !== 'Agent Box' || !renamed.tree)
    fail('follow-up batch did not apply: ' + JSON.stringify(renamed));
  ok('a failing batch errors back to the agent; the channel keeps working');

  // ---- opting back out detaches --------------------------------------------
  await page.click('#m-project > button');
  await page.click('#mi-agentctl');
  await page.waitForFunction(() => AGENT.on === false, null, { timeout: 5000 });
  if (!await page.evaluate(() => $('agent-badge').hidden)) fail('badge stayed after opting out');
  ok('Agent Control off again — badge hidden, loop stopped');

  const real = errors.filter(e => !e.includes('favicon') && !e.includes('Failed to load resource'));
  if (real.length) fail('page errors:\n  ' + real.join('\n  '));
  ok('no console/page errors');
  console.log('E2E LIVE AUTHOR: ALL PASS');
  await browser.close();
})();
