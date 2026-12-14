// THE EDGE GLOW, in a browser (design ruling, r41: "The edges of the screen don't glow in the direction of an off-screen shelf when
// holding a book (in easy) instead we see a tiny little arrow at the edge of the screen, this is bad"; src/mm_hud.cpp).
//
// Boots the game (title skipped) in headless MICROSOFT EDGE with ?nolock=1 (the pointer free, the pointer-lock stub in
// tests/lib), takes A Short Key to the Order's first volume in hand (its home: the Vestibule) and turns the view so its
// shelf is off to the left, to the right, above, above-left (a corner), behind and below (a low row at the feet: the
// bottom glows faint), on Easy, then each view again on Hard.
// The same view on both, so what differs at the screen's edges is the glow alone:
//   * Easy: the side(s) toward the shelf warm (amber: red up, blue not) along the edge, the other sides not;
//   * Hard: no glow anywhere (the Easy view against the Hard one: every edge differs; the Hard view is the baseline);
//   * the glow fades in (a frame after the turn it is fainter than once settled) and grows the further the shelf is out.
// Shots of every view go to --shots (default build/review-shots/edge_glow). Fails on any console or page error, failed
// request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"   # playwright
//   node tests/e2e_edge_glow.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'edge_glow')));
const EDGE = L.edge();
const r = L.reporter();
const OP_DIFFICULTY = 107, EASY = 0, HARD = 2;                  // src/mm_world.h, logic/knowledge.h
const DEG = Math.PI / 180;

// each edge's warmth: the mean of (R - B) in a strip along it (left, right, top; 24 px deep, its middle 80 %)
async function edges(page, file) {
  const buf = await page.screenshot({ path: file });
  return page.evaluate(async b64 => {
    const img = new Image();
    img.src = 'data:image/png;base64,' + b64;
    await img.decode();
    const c = document.createElement('canvas');
    c.width = img.width; c.height = img.height;
    const g = c.getContext('2d');
    g.drawImage(img, 0, 0);
    const W = c.width, H = c.height, px = g.getImageData(0, 0, W, H).data;
    const warm = (x0, x1, y0, y1) => {
      let s = 0, n = 0;
      for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) { const i = (y * W + x) * 4; s += px[i] - px[i + 2]; n++; }
      return s / n;
    };
    const D = 24;
    return { left: warm(0, D, Math.round(H * 0.1), Math.round(H * 0.9)), right: warm(W - D, W, Math.round(H * 0.1), Math.round(H * 0.9)),
             top: warm(Math.round(W * 0.1), Math.round(W * 0.9), 0, D), bottom: warm(Math.round(W * 0.1), Math.round(W * 0.9), H - D, H) };
  }, buf.toString('base64'));
}

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const home = L.keyHome(writing);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    if (await game.waitHud(page, /teja/, 60)) r.ok('the HUD is up');
    else r.fail('no HUD');
    const ids = await game.ids(page, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(page, ids['Room: Vestibule']);
    const vol = await game.byField0(page, 'MMItem', home.id);
    const slots = await game.allByField0(page, 'MMSlot', home.rule);
    if (vol < 0 || !slots.length) { r.fail(`no ${home.id} or no slot of ${home.rule}`); return; }
    // the volume in hand, standing well back from its shelf (the slot out of reach: the glow is for finding it)
    await game.standBy(page, pl, vol, centre);
    await game.cmd(page, OP.GRAB, pl, vol);
    await game.frames(page, 20);
    await game.standBy(page, pl, ids['Room: Vestibule'], centre);   // (to the room's middle)
    await game.frames(page, 20);
    const text = await page.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '');
    console.log(`  (in hand: ${text.split('\n')[0] || '?'})`);
    // the shelf's bearing and elevation from the eye, read again before every view (the keeper may still be settling)
    let bearing = 0, elev = 0;
    const aim = async () => {
      const e = await game.where(page, pl), t = await game.where(page, slots[0]);
      const dx = t[0] - e[0], dy = t[1] - (e[1] + 1.6), dz = t[2] - e[2];
      bearing = Math.atan2(dx, dz); elev = Math.atan2(dy, Math.hypot(dx, dz));
      return `${Math.hypot(dx, dz).toFixed(1)} m away, ${(elev / DEG).toFixed(0)} deg up`;
    };
    await game.frames(page, 30);
    console.log(`  (the shelf: ${await aim()})`);
    // mm_debug_look(yaw, pitch) in milliradians, the game's own: a rising yaw turns left (the shelf's "right" is look -
    // bearing), a positive pitch looks down (the shelf's "up" is its elevation + the pitch)
    const look = (yaw, pitch) => page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    const setDiff = async d => { await game.cmd(page, OP_DIFFICULTY, pl, d); await game.frames(page, 4); };
    // the shelf's place in view -> (look yaw, pitch): right_deg = look - bearing, up_deg = elev + pitch
    const at = (right, up) => [bearing + right * DEG, up * DEG - elev];
    const VIEWS = [
      { name: 'left', right: -95, up: 0, lit: ['left'] },
      { name: 'right', right: 95, up: 0, lit: ['right'] },
      { name: 'above', right: 0, up: 55, lit: ['top'] },
      { name: 'corner_above_left', right: -80, up: 50, lit: ['left', 'top'] },
      // (behind: the nearer side, which a degree either way of 180 decides: one side or the other, not both)
      { name: 'behind', right: 170, up: 0, lit: [], either: ['left', 'right'] },
      // (just out: 15 degrees past the view's 40, clear of the few degrees the test's own aim may be off)
      { name: 'just_out_left', right: -55, up: 0, lit: ['left'] },
      { name: 'below_at_the_feet', right: 0, up: -60, lit: ['bottom'], min: 6 },   // (faint: under the held books; +7.5 on the chain gate before the drift was cancelled)
    ];
    // THE SCENE DRIFTS between shots (the chain gate, 92b4b267: unlit edges moved -3 to -9 Easy over Hard, the Hard view
    // alone 4 in 40 frames: the house's light moves with its clock). So the Hard baseline is shot before AND after the
    // Easy one and averaged (a steady drift cancels), and an unlit edge may move by up to CLEAR
    const MIN = 12, CLEAR = 10;                             // (R - B): a lit edge up by MIN at least; an unlit one within CLEAR
    const got = {};
    for (const v of VIEWS) {
      await aim();
      const [yaw, pitch] = at(v.right, v.up);
      await setDiff(HARD);
      await look(yaw, pitch);
      await game.frames(page, 40);                          // (any glow faded out: 0.25 s)
      const hard1 = await edges(page, path.join(SHOTS, `hard_${v.name}.png`));
      await setDiff(EASY);
      await look(yaw, pitch);
      await game.frames(page, 1);
      const early = await edges(page, path.join(SHOTS, `easy_${v.name}_fading_in.png`));
      await game.frames(page, 40);
      const easy = await edges(page, path.join(SHOTS, `easy_${v.name}.png`));
      await setDiff(HARD);
      await game.frames(page, 40);
      const hard2 = await edges(page, path.join(SHOTS, `hard_${v.name}_after.png`));
      const hard = {};
      for (const s of ['left', 'right', 'top', 'bottom']) hard[s] = (hard1[s] + hard2[s]) / 2;
      const d = {}, de = {};
      for (const s of ['left', 'right', 'top', 'bottom']) { d[s] = +(easy[s] - hard[s]).toFixed(1); de[s] = +(early[s] - hard[s]).toFixed(1); }
      got[v.name] = d;
      console.log(`  (${v.name}: Easy over Hard, R-B at the edges: left ${d.left} right ${d.right} top ${d.top} bottom ${d.bottom}; a frame in: ` +
                  `left ${de.left} right ${de.right} top ${de.top} bottom ${de.bottom})`);
      const min = v.min || MIN;
      let lit = v.lit;
      if (v.either) {                                       // one of these glows (whichever), the other stays clear
        const on = v.either.filter(s => d[s] >= min);
        if (on.length === 1) r.ok(`${v.name}: the ${on[0]} edge glows on Easy (+${d[on[0]]}), the nearer side`);
        else r.fail(`${v.name}: ${on.length ? 'both' : 'neither'} of ${v.either.join(' and ')} glow on Easy (${v.either.map(s => d[s]).join(', ')})`);
        lit = on.length ? on : [v.either[0]];
      }
      for (const s of ['left', 'right', 'top', 'bottom']) {
        if (v.either && v.either.includes(s)) continue;
        if (lit.includes(s) && d[s] >= min) r.ok(`${v.name}: the ${s} edge glows on Easy (+${d[s]})`);
        else if (lit.includes(s)) r.fail(`${v.name}: the ${s} edge does not glow on Easy (${d[s]})`);
        else if (Math.abs(d[s]) < CLEAR) r.ok(`${v.name}: the ${s} edge stays clear (${d[s]})`);
        else r.fail(`${v.name}: the ${s} edge changed though the shelf is not that way (${d[s]})`);
      }
      const s0 = lit[0];
      if (de[s0] < d[s0]) r.ok(`${v.name}: the glow fades in (a frame in +${de[s0]}, settled +${d[s0]})`);
      else console.log(`  (${v.name}: no fade seen a frame in: +${de[s0]} against +${d[s0]}; headless frames are slow)`);
    }
    if (got.left && got.just_out_left && got.left.left > got.just_out_left.left) r.ok(`the glow grows the further the shelf is out (${got.just_out_left.left} just out, ${got.left.left} at 95 deg)`);
    else r.fail('the glow does not grow with how far the shelf is out');
    // Hard: the views above on Hard are the baseline; the glow's own nodes stay hidden there (none drawn: its sprites asked
    // for only once Easy came)
    await setDiff(HARD);
    await aim();
    await look(...at(-95, 0));
    await game.frames(page, 40);
    const hardAgain = await edges(page, path.join(SHOTS, 'hard_left_again.png'));
    await game.frames(page, 40);
    const back = await edges(page, path.join(SHOTS, 'hard_left_again2.png'));
    if (Math.abs(hardAgain.left - back.left) < CLEAR) r.ok(`Hard: the left view stays steady, no glow comes (${hardAgain.left.toFixed(1)} -> ${back.left.toFixed(1)})`);
    else r.fail(`Hard: the left edge changed while held still (${hardAgain.left.toFixed(1)} -> ${back.left.toFixed(1)})`);
    r.ok('shots in ' + SHOTS);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
