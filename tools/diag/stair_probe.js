// STAIR PROBE (fp-art-ui, 2026-12-13; FP-4: a candlestick dropped on a stair stood sunk in a step, its feet out of the
// riser). Read-only: the game booted as e2e_boot does (headless Edge, the pointer-lock stub, ?nolock=1, title skipped),
// then on the Vestibule's first grand stair (Stair_Grand_3m: 18 treads of 0.30 m, 3 m rise, climbing along the ramp's
// side of the stair):
//   1. DROPS: the first Short Key volume picked up, the keeper set on a step facing up the flight, the book set down where
//      it floats (OP_PLACE -1), at three steps. After it settles: the step under it, that tread's top, and the book's
//      lowest corner (its collider box, turned as it lies). PASS when every drop's lowest corner is no more than 1.5 cm
//      under its tread (the old wedge left a thing up to half a riser, ~8 cm, under the front of a tread) and none ended
//      off the flight above the floor.
//   2. THE CLIMB: the keeper at the foot, turned up the flight, W held through the real input path; the body's height
//      every frame. PASS when it reaches the top (within 0.3 m of 3 m) and no frame is a LIFT (below): the
//      ramp's toe (author_slice.ramp_toe) carries its slope down to the floor, so there is no lip at the foot, and a
//      tread is 16.7 cm (the keeper's queries walk the ramp, never the treads). Each lift is logged with where
//      it happened along the flight: one at the foot is the lip, one a step is the treads.
//   3. THE SPIRALS: one of each kind (oak, iron, iron under the hatch) walked round from the floor before its first step,
//      W in short pulses with the look steered round the column between them; PASS when it reaches the storey and no
//      frame rises more than 4 cm past the ramp's slope.
//   4. THE CLOSED TRAPDOOR over the Undercroft shaft: the keeper standing and walking on it, a book dropped on it, and
//      both again after a quick save and load; nothing may fall into the shaft (--no-trapdoor skips it).
//   A LIFT, on the flight and the spirals alike, is what a frame rose beyond the surface's own slope over the ground it
//   covered (and over 6 cm): the page samples only every few sim ticks when it is slow, so a smooth climb can rise
//   9 cm in one sample; a riser met head-on rises its full height over a few cm.
// Edge only, as every test here.   node tools/diag/stair_probe.js [--no-publish] [--query ...] [--out DIR] [--stair NAME]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const XQ = String(L.arg('query', '') || '').replace(/^[?&]+/, '');
const OUT = path.resolve(L.arg('out', path.join(L.ROOT, 'build', 'test-results', 'stair-probe')));
const STAIR = L.arg('stair', 'Vestibule Stair_Grand_3m 1');
const N = 18, RISE = 3.0, GO = 0.30, W = 2.4, R_ = RISE / N, SLOPE = R_ / GO;          // art/kit_spec.json big_rooms.grand_stair
// one spiral of each kind (author_slice.spiral_ramp): its object, the kit's radius and signed turn a step (deg)
const SPIRALS = [
  { name: 'Long Stair Stair_Spiral 1', R: 1.6, turn: -22.5, r: 3 / 16 },
  // (Flett's first is a real iron climb, 0 to 3 m, up into the gallery's well)
  { name: "Flett's Shelves Stair_Spiral_Iron 1", R: 0.9, rho: 0.45, turn: -360 * 0.85 / 14, r: 3 / 14 },
  // its outer band, 0.6 m from the column: his capsule reaches the treads' edge, 0.5 m from the round wall's face
  { name: "Flett's Shelves Stair_Spiral_Iron 1", label: "Flett's Shelves Stair_Spiral_Iron 1 (outer band)", R: 0.9, rho: 0.6,
    turn: -360 * 0.85 / 14, r: 3 / 14 },
  // the hatch spiral climbs to the Undercroft trapdoor, which a player has opened before he can go up (its open state
  // has no collider): the probe takes the closed leaf away for the walk and puts it back after
  { name: 'Vestibule Stair_Spiral_Iron_Hatch 1', R: 0.9, rho: 0.45, turn: -360 * 0.85 / 14, r: 3 / 14, open: 'Undercroft Trapdoor' },
  // THE OUTER BAND: the same hatch spiral walked 0.6 m from its column, so his capsule reaches 0.9 m, the treads' edge (the
  // shaft's walls stand 1.0 m from the column, and the Vestibule's walls over the shaft keep their collision outside it)
  { name: 'Vestibule Stair_Spiral_Iron_Hatch 1', label: 'Vestibule Stair_Spiral_Iron_Hatch 1 (outer band)', R: 0.9, rho: 0.6,
    turn: -360 * 0.85 / 14, r: 3 / 14, open: 'Undercroft Trapdoor' },
];
const sleep = ms => new Promise(res => setTimeout(res, ms));

(async () => {
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await L.launch(EDGE);
  const out = { stair: STAIR, drops: [], climb: null };
  try {
    const page = await L.watchedPage(browser, srv.base, XQ ? '?' + XQ : '', '', r);
    if (!L.flag('no-trapdoor')) {                                     // the trapdoor's quick load (9) is a developer's key:
      await page.context().addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.dev', '1'); } catch (e) {} });
      await page.reload();                                            // (dev_mode reads the pref once, at boot)
    }
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(page, /teja/, 60);
    const ids = await game.ids(page, ['Librarian', 'Room: Vestibule', STAIR]);
    const pl = ids.Librarian, st = ids[STAIR];
    if (st === undefined) throw new Error(`no "${STAIR}" in the scene`);
    // the stair's frame: its origin (the foot, the middle) and its climb, read off its ramp child (authored at local
    // (0, 1.5, 2.7): straight up the flight from the origin), so no quaternion convention is assumed
    const frame = await page.evaluate(st => {
      let ramp = -1;
      for (let c = Module._bliss_object_first_child(st); c >= 0 && c !== 0xFFFFFFFF; c = Module._bliss_object_next_sibling(c))
        if (/^COL_Stair_.*_Ramp$/.test(UTF8ToString(Module._bliss_object_name(c)))) ramp = c;
      const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
      const p = e => [F[V + e * 10], F[V + e * 10 + 1], F[V + e * 10 + 2]];
      return { o: p(st), ramp: ramp >= 0 ? p(ramp) : null };
    }, st);
    if (!frame.ramp) throw new Error('the stair has no COL_Stair_*_Ramp child');
    const o = frame.o;
    let fx = frame.ramp[0] - o[0], fz = frame.ramp[2] - o[2];
    const fl = Math.hypot(fx, fz); fx /= fl; fz /= fl;                // the climb, level
    const sx = -fz, sz = fx;                                          // across the flight
    const local = p => ({ along: (p[0] - o[0]) * fx + (p[2] - o[2]) * fz, across: (p[0] - o[0]) * sx + (p[2] - o[2]) * sz, up: p[1] - o[1] });
    const at = (along, up) => [o[0] + fx * along, o[1] + up, o[2] + fz * along];
    console.log(`stair_probe: ${STAIR} (#${st}) at ${o.map(v => v.toFixed(2)).join(', ')}, climbing (${fx.toFixed(3)}, ${fz.toFixed(3)})`);

    // the look's yaw that faces the climb: calibrated by a short walk with the look at 0 (the convention is the game's)
    const goto = async (p) => { await game.cmd(page, OP.GOTO, pl, Math.round(p[0] * 1000), Math.round(p[1] * 1000), Math.round(p[2] * 1000)); await game.frames(page, 12); };
    const look = (yaw, pitch) => page.evaluate(([y, p]) => Module._mm_debug_look(Math.round(y * 1000), Math.round(p * 1000)), [yaw, pitch]);
    const room = await game.where(page, ids['Room: Vestibule']);
    await goto([room[0], o[1], room[2]]);
    await look(0, 0); await game.frames(page, 5);
    const a0 = await game.where(page, pl);
    await page.keyboard.down('KeyW'); await sleep(500); await page.keyboard.up('KeyW'); await sleep(300);
    const a1 = await game.where(page, pl);
    const wx = a1[0] - a0[0], wz = a1[2] - a0[2];
    if (Math.hypot(wx, wz) < 0.2) throw new Error(`the calibration walk moved ${Math.hypot(wx, wz).toFixed(2)} m`);
    // the yaw that turns the walk at 0 onto the climb: try the turn either way, keep the one that walks up
    const turn = Math.atan2(wx * fz - wz * fx, wx * fx + wz * fz);
    let climbYaw = null;
    for (const y of [turn, -turn]) {
      await goto(at(-0.8, 0)); await look(y, 0); await game.frames(page, 5);
      const b0 = await game.where(page, pl);
      await page.keyboard.down('KeyW'); await sleep(300); await page.keyboard.up('KeyW'); await sleep(200);
      const b1 = await game.where(page, pl);
      if ((b1[0] - b0[0]) * fx + (b1[2] - b0[2]) * fz > 0.15) { climbYaw = y; break; }
    }
    if (climbYaw === null) throw new Error('found no look that walks up the flight');

    if (!L.flag('only-spirals')) {
    // ---- 1. DROPS ----
    const home = L.keyHome(writing);
    const book = await game.byField0(page, 'MMItem', home.ids[0]);
    const box = await page.evaluate(book => {                        // its collider box (the "body" child)
      const t = COMPID.Collider[0];
      for (let c = Module._bliss_object_first_child(book); c >= 0 && c !== 0xFFFFFFFF; c = Module._bliss_object_next_sibling(c))
        if (Module._bliss_comp_has(t, c) === 1)
          return { half: [3, 4, 5].map(k => Module._bliss_comp_get(t, c, k) / 1000), at: [0, 1, 2].map(k => Module._bliss_object_get_pos_milli(c, k) / 1000) };
      return null;
    }, book);
    for (const step of [4, 9, 13]) {
      await game.standBy(page, pl, book, room);
      await game.cmd(page, OP.GRAB, pl, book);
      await game.frames(page, 20);
      await goto(at((step + 0.5) * GO, (step + 1) * R_));
      await look(climbYaw, -0.35); await game.frames(page, 30);
      await game.cmd(page, OP.PLACE, pl, -1);
      await sleep(4000);
      const s = await page.evaluate(([book, box]) => {
        const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
        const p = [F[V + book * 10], F[V + book * 10 + 1], F[V + book * 10 + 2]];
        const q = [0, 1, 2, 3].map(k => Module._bliss_object_get_rot_milli(book, k) / 1000);
        const rot = v => {                                           // q * v (x, y, z, w)
          const [x, y, z, w] = q, tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
          return [v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz), v[2] + w * tz + (x * ty - y * tx)];
        };
        let low = Infinity, lowPt = null;
        if (box) for (const a of [-1, 1]) for (const b of [-1, 1]) for (const c of [-1, 1]) {
          const d = rot([box.at[0] + a * box.half[0], box.at[1] + b * box.half[1], box.at[2] + c * box.half[2]]);
          if (p[1] + d[1] < low) { low = p[1] + d[1]; lowPt = [p[0] + d[0], p[1] + d[1], p[2] + d[2]]; }
        }
        return { p, q, low: box ? low : p[1], lowPt: lowPt || p };
      }, [book, box]);
      const lp = local(s.lowPt), k = Math.floor(lp.along / GO);
      const onFlight = Math.abs(lp.across) < W / 2 && k >= 0 && k < N;
      const tread = onFlight ? (k + 1) * R_ : 0;
      const under = tread - lp.up;
      const d = { asked: step, restsOnStep: onFlight ? k : null, treadTop: +tread.toFixed(3), lowest: +lp.up.toFixed(3),
                  under: +under.toFixed(3), across: +lp.across.toFixed(2), along: +lp.along.toFixed(2) };
      out.drops.push(d);
      console.log(`  drop at step ${step}: ${onFlight ? `rests on step ${k}: its lowest corner ${(under * 100).toFixed(1)} cm under the tread's top (${tread.toFixed(3)} m)`
                                                     : `off the flight (along ${lp.along.toFixed(2)}, across ${lp.across.toFixed(2)}, up ${lp.up.toFixed(2)})`}`);
      if (onFlight && under > 0.015) r.fail(`drop at step ${step}: the book sits ${(under * 100).toFixed(1)} cm into step ${k}`);
      else if (!onFlight && lp.up > 0.1) r.fail(`drop at step ${step}: the book came to rest off the flight ${lp.up.toFixed(2)} m up`);
      else r.ok(`drop at step ${step}: ${onFlight ? `on step ${k}'s tread` : 'off the flight, on the floor'}`);
    }
    await page.screenshot({ path: path.join(OUT, 'drops.png') });

    // ---- 2. THE CLIMB ----
    await goto(at(-0.8, 0)); await look(climbYaw, 0); await game.frames(page, 10);
    await page.evaluate(pl => {
      window.__sp = { rows: [], on: true };
      const tick = () => {
        if (!window.__sp.on) return;
        const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
        window.__sp.rows.push([F[V + pl * 10], F[V + pl * 10 + 1], F[V + pl * 10 + 2]]);
        requestAnimationFrame(tick);
      };
      requestAnimationFrame(tick);
    }, pl);
    await page.keyboard.down('KeyW'); await sleep(5000); await page.keyboard.up('KeyW'); await sleep(300);
    const rows = await page.evaluate(() => { window.__sp.on = false; return window.__sp.rows; });
    // every frame that lifts the keeper more than 6 cm, with where it happened along the flight. Before the ramp's toe
    // (FP-4, 2026-12-14) its foot was a riser-high lip at the first nose: one 16.7 cm pop at along 0.
    const jumps = [];
    let maxUp = 0, at_ = -1;
    for (let i = 1; i < rows.length; i++) {
      const dy = rows[i][1] - rows[i - 1][1];
      if (dy > maxUp) { maxUp = dy; at_ = i; }
      // a lift is what the frame rose BEYOND the flight's own slope over the ground it covered: a slow frame (the page
      // sampled only every few sim ticks: an earlier gate, 8.7 cm in a frame that covered 16.6 cm of ramp) climbs a lot
      // and is no pop; a riser met head-on rises 16.7 cm over a few cm
      const run = Math.hypot(rows[i][0] - rows[i - 1][0], rows[i][2] - rows[i - 1][2]);
      if (dy - SLOPE * run > 0.04 && dy > 0.06) { const lp = local(rows[i - 1]); jumps.push({ frame: i, up: +dy.toFixed(3), run: +run.toFixed(3), along: +lp.along.toFixed(2), from: +lp.up.toFixed(3) }); }
    }
    const foot = j => j.from < 0.03 && j.along > -0.4 && j.along < 0.15 && j.up <= R_ + 0.03;
    const top = local(rows[rows.length - 1]);
    out.climb = { frames: rows.length, maxStepUp: +maxUp.toFixed(3), atFrame: at_, endUp: +top.up.toFixed(2), endAlong: +top.along.toFixed(2), jumps };
    console.log(`  climb: ${rows.length} frames, ends ${top.up.toFixed(2)} m up (${top.along.toFixed(2)} m along); the largest step up in a frame ${(maxUp * 100).toFixed(1)} cm`);
    for (const j of jumps) console.log(`    up ${(j.up * 100).toFixed(1)} cm over ${(j.run * 100).toFixed(1)} cm at frame ${j.frame}, ${j.along} m along, from ${j.from} m${foot(j) ? ' (at the foot: the ramp\'s lip)' : ' (on the flight: the treads?)'}`);
    if (Math.abs(top.up - RISE) > 0.3) r.fail(`the climb ends ${top.up.toFixed(2)} m up, not at the top (${RISE} m)`);
    else r.ok('the keeper climbs to the top');
    if (jumps.length) r.fail(`the climb pops up more than 4 cm past the slope ${jumps.length} time(s) (first ${(jumps[0].up * 100).toFixed(1)} cm, ${jumps[0].along} m along, frame ${jumps[0].frame}): ${jumps.every(foot) ? 'a lip at the ramp\'s foot' : 'the keeper meets the treads'}`);
    else r.ok('the climb is smooth (no frame rises more than 4 cm past the flight\'s slope, the foot included)');
    await page.screenshot({ path: path.join(OUT, 'climb.png') });

    }
    // ---- 3. THE SPIRALS: one of each kind, walked round from the floor before its first step ----
    // The kit's frame (art/blender build_rooms2 / build_bigrooms, author_slice.spiral_steps): the first step's leading
    // edge at 180 deg (atan2(z, x)), each step a signed turn, the storey 3 m. W in pulses, the look steered between
    // them onto the circle at 0.6 of the radius (tangent, plus a pull back onto it); PASS when he reaches the storey and
    // no frame is a LIFT (see the top). A walk that leaves the spiral (past its rim by 0.5 m) stops there and says so.
    out.spirals = [];
    for (const sp of SPIRALS) {
      const sid = (await game.ids(page, [sp.name]))[sp.name];
      if (sid === undefined) { r.fail(`no "${sp.name}" in the scene`); continue; }
      const so = await game.where(page, sid);
      const lid = sp.open ? (await game.ids(page, [sp.open]))[sp.open] : undefined;
      if (sp.open && lid === undefined) { r.fail(`no "${sp.open}" in the scene`); continue; }
      // (the leaf itself is put back every tick by its MMReveal, src/mm_library.cpp 1. reveals: an earlier run met
      // COL_Trapdoor_Shaft still there; its collider children are not, so those are what the probe takes away)
      const lidCols = lid === undefined ? [] : await page.evaluate(e => {
        const out = [];
        for (let c = Module._bliss_object_first_child(e); c >= 0 && c !== 0xFFFFFFFF; c = Module._bliss_object_next_sibling(c))
          if (/^COL_/.test(UTF8ToString(Module._bliss_object_name(c)))) out.push(c);
        for (const c of out) Module._bliss_object_set_active(c, 0);
        return out;
      }, lid);
      if (lid !== undefined) { console.log(`  spiral ${sp.label || sp.name}: "${sp.open}" open for the walk (${lidCols.length} collider(s) off)`); await game.frames(page, 5); }
      const q = await page.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_object_get_rot_milli(e, k) / 1000), sid);
      const qrot = v => { const [x, y, z, w] = q, tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
                          return [v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz), v[2] + w * tz + (x * ty - y * tx)]; };
      const worldAng = a => { const v = qrot([Math.cos(a), 0, Math.sin(a)]); return Math.atan2(v[2], v[0]); };
      const t = sp.turn * Math.PI / 180;
      const a0w = worldAng(Math.PI), dir = Math.sign(Math.sin(worldAng(Math.PI + t) - a0w)) || Math.sign(t);
      // the walk's radius: 0.6 of the oak spiral's 1.6 m; the iron ones at 0.45 m (an earlier run: at 0.54-0.67 his capsule met
      // the Vestibule's wall over the shaft's edge, 0.85 m from the axis, and Flett's round-wall hull by the entry; the
      // ramp clears his capsule from 0.40 m out). He starts on the floor a third of a step's turn before the first step.
      const rho = sp.rho || 0.6 * sp.R;
      const start = a0w - dir * 0.3 * Math.abs(t);
      await goto([so[0] + rho * Math.cos(start), so[1], so[2] + rho * Math.sin(start)]);
      await game.frames(page, 90); await sleep(1500);               // the room streamed in and its frames back to pace
      // a far room (Flett's tower: the keeper never moved there) may be stored (parked) or dormant when he
      // lands; his motion runs only out of a frozen region (src/mm_components.cpp in_world): wait for it to wake
      const wake = { t0: Date.now() };
      wake.before = await page.evaluate(([pl, st]) => ({ frozen: Module._bliss_region_frozen(pl), parked: Module._bliss_entity_parked(st),
                                                        awake: Module._bliss_region_awake(Module._bliss_region_of(st)) }), [pl, sid]);
      try {
        await page.waitForFunction(pl => Module._bliss_region_frozen(pl) === 0, pl, { timeout: 60000, polling: 250 });
      } catch (e) { /* logged below */ }
      wake.after = await page.evaluate(([pl, st]) => ({ frozen: Module._bliss_region_frozen(pl), parked: Module._bliss_entity_parked(st),
                                                       awake: Module._bliss_region_awake(Module._bliss_region_of(st)) }), [pl, sid]);
      console.log(`  spiral ${sp.label || sp.name}: on landing ${JSON.stringify(wake.before)}, after ${Date.now() - wake.t0} ms ${JSON.stringify(wake.after)}`);
      if (wake.after.frozen) { r.fail(`spiral ${sp.label || sp.name}: the keeper's region stays frozen after the jump (the probe cannot walk it)`); continue; }
      await game.frames(page, 30);
      const head = p => {                                            // the look for the tangent, pulled onto the circle
        const dx = p[0] - so[0], dz = p[2] - so[2], d = Math.hypot(dx, dz) || 1;
        const tx = -dir * dz / d, tz = dir * dx / d;                 // the turn's direction round the column
        const pull = 4 * (d - rho);
        // the look's yaw straight from the camera's own basis (src/mm_player.cpp look: forward (sin y, 0, cos y), the yaw
        // growing to the left), not from the calibration's sign: on the grand stair the calibration walk and the climb
        // both head +z, so +turn and -turn both pass and s came out mirrored (an earlier trace: from the second
        // pulse every spiral walk headed 95-118 deg off the tangent, outward, and the pull pushed him further out)
        const hx = tx - pull * dx / d, hz = tz - pull * dz / d;
        return Math.atan2(hx, hz);
      };
      await look(head(await game.where(page, pl)), 0); await game.frames(page, 5);
      await page.evaluate(pl => {
        window.__sp = { rows: [], on: true };
        const tick = () => {
          if (!window.__sp.on) return;
          const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
          window.__sp.rows.push([F[V + pl * 10], F[V + pl * 10 + 1], F[V + pl * 10 + 2]]);
          requestAnimationFrame(tick);
        };
        requestAnimationFrame(tick);
      }, pl);
      // W in short pulses, the look set again between them: a frame the page is late for (an earlier gate: the first
      // after the jump took a quarter turn) walks him on a tangent no further than one pulse
      // THE TRACE (an earlier gate: each spiral climbed smoothly to 0.3-0.45 m and stopped): every pulse's radius, angle
      // round from the first step (in steps, p), height and the ramp's height there (r p); at a STALL (six pulses that
      // gain under 2 cm) the probe looks round him before giving up: rays straight ahead at knee to head height and
      // 30 deg in and out, and rays down onto the ground just ahead, each naming the collider it met and its parent
      // (a ramp slab, a tread, the column, a wall, something else), so one run says which it is.
      const t0 = Date.now();
      let p = await game.where(page, pl);
      const trace = [], stall = { at: null, rays: [] };
      const polar = q => {
        const dx = q[0] - so[0], dz = q[2] - so[2];
        let da = (Math.atan2(dz, dx) - a0w) * dir;                   // round from the first step's leading edge, climbing +
        while (da < -Math.PI) da += 2 * Math.PI; while (da > Math.PI) da -= 2 * Math.PI;
        return { d: Math.hypot(dx, dz), p: da / Math.abs(t), up: q[1] - so[1] };
      };
      const named = e => e < 0 ? '-' : page.evaluate(e => {
        const nm = x => x >= 0 && x !== 0xFFFFFFFF ? UTF8ToString(Module._bliss_object_name(x)) : '-';
        const par = Module._bliss_object_parent ? Module._bliss_object_parent(e) : -1;
        return nm(e) + ' < ' + nm(par);
      }, e);
      const ray = async (o, dv, max) => {
        const t_ = await page.evaluate(([o, dv, max]) => Module._bliss_phys_raycast_milli(...o.map(v => Math.round(v * 1000)), ...dv.map(v => Math.round(v * 1000)), Math.round(max * 1000)), [o, dv, max]);
        const c = t_ >= 0 ? await page.evaluate(() => Module._bliss_phys_ray_collider()) : -1;
        return { t: t_ < 0 ? null : t_ / 1000, hit: await named(c) };
      };
      // the top is within 5 cm of the storey: he stands on the hatch stair's last step at 2.97 m, and walking on from
      // there only steered him off its end and reported a stall that was not one
      while (Date.now() - t0 < 45000 && p[1] - so[1] < 3.0 - 0.05) {
        const yaw = head(p);
        await look(yaw, 0);
        const was = p;
        await page.keyboard.down('KeyW'); await sleep(120); await page.keyboard.up('KeyW');
        p = await game.where(page, pl);
        const pp = polar(p);
        // the move this pulse against the tangent there (deg; + = outward of it), and how far
        const mx = p[0] - was[0], mz = p[2] - was[2], mv = Math.hypot(mx, mz);
        const wdx = was[0] - so[0], wdz = was[2] - so[2], wd = Math.hypot(wdx, wdz) || 1;
        const off = mv > 0.005 ? Math.atan2((mx * wdx + mz * wdz) / wd, (mx * -dir * wdz + mz * dir * wdx) / wd) * 180 / Math.PI : null;
        trace.push({ ms: Date.now() - t0, d: +pp.d.toFixed(3), p: +pp.p.toFixed(2), up: +pp.up.toFixed(3), ramp: +(sp.r * Math.max(0, pp.p)).toFixed(3),
                     moved: +mv.toFixed(3), offTangent: off === null ? null : +off.toFixed(1) });
        const n = trace.length;
        if (pp.d > sp.R + 0.5) { stall.left = trace[n - 1]; break; }
        const still = n > 6 && trace.slice(n - 6).every(x => x.moved < 0.005);
        if (n > 8 && trace[n - 1].up - trace[n - 7].up < 0.02 && (pp.up > 0.05 || still)) {
          stall.at = trace[n - 1];
          stall.pos = p.map(v => +v.toFixed(3));
          stall.hands = await page.evaluate(() => { try { return UTF8ToString(Module._mm_debug_hands_text()); } catch (e) { return '?'; } });
          stall.inGame = await page.evaluate(() => typeof inGame !== 'undefined' ? !!inGame : null);
          const dx = p[0] - so[0], dz = p[2] - so[2], d = Math.hypot(dx, dz) || 1;
          const tx = -dir * dz / d, tz = dir * dx / d, ix = -dx / d, iz = -dz / d;
          for (const [lab, ax, az] of [['ahead', tx, tz], ['in30', tx * 0.866 + ix * 0.5, tz * 0.866 + iz * 0.5], ['out30', tx * 0.866 - ix * 0.5, tz * 0.866 - iz * 0.5], ['in', ix, iz]])
            for (const hh of [0.2, 0.45, 0.7, 1.0, 1.4, 1.7]) {
              const rr = await ray([p[0], p[1] + hh, p[2]], [ax, 0, az], 1.0);
              stall.rays.push({ dir: lab, h: hh, t: rr.t, hit: rr.hit });
            }
          for (const ah of [0.0, 0.1, 0.2, 0.3, 0.4]) {                // the ground ahead: what is on top there, and how high
            const o = [p[0] + tx * ah, p[1] + 2.0, p[2] + tz * ah];
            const rr = await ray(o, [0, -1, 0], 3.0);
            stall.rays.push({ dir: 'down', ahead: ah, top: rr.t === null ? null : +(2.0 - rr.t).toFixed(3), hit: rr.hit });
          }
          const rr = await ray([p[0], p[1] + 2.0, p[2]], [0, -1, 0], 3.0);
          stall.rays.push({ dir: 'down', ahead: 'under him', top: rr.t === null ? null : +(2.0 - rr.t).toFixed(3), hit: rr.hit });
          break;
        }
      }
      await sleep(300);
      console.log(`  spiral ${sp.label || sp.name}: trace (every 5th pulse: d radius, p steps round, up, the ramp's r p):`);
      for (let i = 0; i < trace.length; i += 5) console.log(`    ${trace[i].ms} ms  d ${trace[i].d}  p ${trace[i].p}  up ${trace[i].up}  ramp ${trace[i].ramp}  moved ${trace[i].moved}  off-tangent ${trace[i].offTangent}`);
      if (stall.left) console.log(`  spiral ${sp.label || sp.name}: LEFT the spiral at d ${stall.left.d}, p ${stall.left.p}, up ${stall.left.up} (the steering)`);
      if (stall.at) {
        console.log(`  spiral ${sp.label || sp.name}: STALL at d ${stall.at.d}, p ${stall.at.p}, up ${stall.at.up} (ramp ${stall.at.ramp}); at ${stall.pos}; in game ${stall.inGame}; hands "${stall.hands}"; what is round him:`);
        for (const x of stall.rays) console.log(`    ${x.dir === 'down' ? `down at ${x.ahead} ahead: top ${x.top}` : `${x.dir} at +${x.h} m: ${x.t === null ? 'clear 1 m' : x.t + ' m'}`}  ${x.hit}`);
      }
      const rows2 = await page.evaluate(() => { window.__sp.on = false; return window.__sp.rows; });
      const lifts = [];
      let top2 = -1e9;
      for (let i = 1; i < rows2.length; i++) {
        const dy = rows2[i][1] - rows2[i - 1][1];
        top2 = Math.max(top2, rows2[i][1] - so[1]);
        // past the ramp's own slope at this radius (r a step's turn of arc), as on the grand stair
        const d = Math.hypot(rows2[i - 1][0] - so[0], rows2[i - 1][2] - so[2]) || 1;
        const run = Math.hypot(rows2[i][0] - rows2[i - 1][0], rows2[i][2] - rows2[i - 1][2]);
        const slope = sp.r / (d * Math.abs(sp.turn) * Math.PI / 180);
        if (dy - slope * run > 0.04 && dy > 0.06) lifts.push({ frame: i, up: +dy.toFixed(3), run: +run.toFixed(3), from: +(rows2[i - 1][1] - so[1]).toFixed(3),
                                    deg: +(Math.atan2(rows2[i - 1][2] - so[2], rows2[i - 1][0] - so[0]) * 180 / Math.PI).toFixed(1) });
      }
      out.spirals.push({ name: sp.label || sp.name, frames: rows2.length, top: +top2.toFixed(3), lifts, trace, stall });
      if (lidCols.length) await page.evaluate(cs => { for (const c of cs) Module._bliss_object_set_active(c, 1); }, lidCols);
      console.log(`  spiral ${sp.label || sp.name}: ${rows2.length} frames, reaches ${top2.toFixed(2)} m up`);
      for (const j of lifts) console.log(`    up ${(j.up * 100).toFixed(1)} cm over ${(j.run * 100).toFixed(1)} cm at frame ${j.frame}, from ${j.from} m, at ${j.deg} deg`);
      if (top2 < 3.0 - 0.1) r.fail(`spiral ${sp.label || sp.name}: the walk reaches ${top2.toFixed(2)} m, not the storey (3 m)`);
      else r.ok(`spiral ${sp.label || sp.name}: the keeper walks up to the storey`);
      if (lifts.length) r.fail(`spiral ${sp.label || sp.name}: ${lifts.length} frame(s) rise more than 4 cm past the ramp's slope (first ${(lifts[0].up * 100).toFixed(1)} cm from ${lifts[0].from} m)`);
      else r.ok(`spiral ${sp.label || sp.name}: smooth (no frame rises more than 4 cm past the ramp's slope)`);
      await page.screenshot({ path: path.join(OUT, `spiral_${sp.name.replace(/[^A-Za-z0-9]+/g, '_')}.png`) });
    }

    // ---- 4. THE CLOSED TRAPDOOR (the Vestibule's ground now leaves the Undercroft shaft open, so the
    // closed leaf alone holds the floor there until the Cellar Archive unlocks): the keeper stood on it and walked across,
    // a book dropped on it, then a quick save (5) and, after both are moved away, a quick load (9): the load must put
    // them back on the leaf, and neither may fall into the shaft, before or after
    if (!L.flag('no-trapdoor')) {
      const hid = (await game.ids(page, ['Vestibule Stair_Spiral_Iron_Hatch 1']))['Vestibule Stair_Spiral_Iron_Hatch 1'];
      const lid = (await game.ids(page, ['Undercroft Trapdoor']))['Undercroft Trapdoor'];
      if (hid === undefined || lid === undefined) r.fail('trapdoor: no hatch spiral or no "Undercroft Trapdoor" in the scene');
      else {
        const hs = await game.where(page, hid);
        const top = [hs[0], hs[1] + 3.0, hs[2]];                       // the shaft's middle, at the Vestibule's floor
        const floorY = top[1];
        out.trapdoor = { shut: await page.evaluate(e => Module._bliss_object_active(e), lid) };
        const lowest = async (ms) => {                                  // the keeper's lowest height over ms
          let lo = 1e9; const t0 = Date.now();
          while (Date.now() - t0 < ms) { lo = Math.min(lo, (await game.where(page, pl))[1]); await sleep(60); }
          return lo;
        };
        await goto([top[0], floorY + 0.05, top[2]]);
        const stand = await lowest(1500);
        await look(0, 0);
        let walk = 1e9;
        for (const yaw of [0, Math.PI / 2, Math.PI, -Math.PI / 2]) {     // across the leaf every way from its middle
          await goto([top[0], floorY + 0.05, top[2]]); await look(yaw, 0);
          await page.keyboard.down('KeyW'); walk = Math.min(walk, await lowest(450)); await page.keyboard.up('KeyW');
        }
        out.trapdoor.stand = +(stand - floorY).toFixed(3); out.trapdoor.walk = +(walk - floorY).toFixed(3);
        console.log(`trapdoor: shut ${out.trapdoor.shut}; standing on it the keeper's lowest ${out.trapdoor.stand} m, walking across ${out.trapdoor.walk} m (from the floor)`);
        if (stand < floorY - 0.1 || walk < floorY - 0.1) r.fail(`trapdoor: the keeper sank into the shaft (${Math.min(stand, walk) - floorY} m)`);
        else r.ok('trapdoor: the closed leaf holds the keeper, standing and walking across');
        // a book on it
        const home = L.keyHome(writing);
        const book = await game.byField0(page, 'MMItem', home.ids[1] !== undefined ? home.ids[1] : home.ids[0]);
        await game.standBy(page, pl, book, room);
        await game.cmd(page, OP.GRAB, pl, book); await game.frames(page, 20);
        await goto([top[0] - 0.6, floorY + 0.05, top[2]]); await look(-Math.PI / 2, -0.6); await game.frames(page, 20);
        await game.cmd(page, OP.PLACE, pl, -1); await sleep(3000);
        const bookAt = async () => (await game.where(page, book))[1] - floorY;
        const b1 = await bookAt();
        out.trapdoor.book = +b1.toFixed(3);
        console.log(`trapdoor: the book dropped on it rests ${b1.toFixed(3)} m from the floor`);
        if (b1 < -0.1) r.fail(`trapdoor: the book fell into the shaft (${b1.toFixed(2)} m)`); else r.ok('trapdoor: a book dropped on it stays on it');
        // save, move both away, load: back on the leaf, and still held up by it
        await goto([top[0] - 0.4, floorY + 0.05, top[2] + 0.3]); await game.frames(page, 10);
        const kSaved = await game.where(page, pl);
        await page.keyboard.press('Digit5'); await sleep(2500);
        await game.standBy(page, pl, book, room);
        await game.cmd(page, OP.GRAB, pl, book); await game.frames(page, 10);
        await goto([room[0], floorY + 0.05, room[2]]); await game.frames(page, 20);
        await page.keyboard.press('Digit9'); await sleep(6000);
        await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 60000 }).catch(() => {});
        const kAfter = await game.where(page, pl);
        const back = Math.hypot(kAfter[0] - kSaved[0], kAfter[2] - kSaved[2]);
        const lowAfter = await lowest(2000);
        const b2 = await bookAt();
        out.trapdoor.afterLoad = { keeperBack: +back.toFixed(3), keeperLow: +(lowAfter - floorY).toFixed(3), book: +b2.toFixed(3),
                                   shut: await page.evaluate(e => Module._bliss_object_active(e), lid) };
        console.log(`trapdoor: after the quick load the keeper is ${back.toFixed(2)} m from where he was saved, lowest ${(lowAfter - floorY).toFixed(3)} m; the book ${b2.toFixed(3)} m; the leaf shut ${out.trapdoor.afterLoad.shut}`);
        if (back > 0.5) r.fail(`trapdoor: the quick load did not put the keeper back (${back.toFixed(2)} m off): no save or no load happened`);
        else if (lowAfter < floorY - 0.1 || b2 < -0.1) r.fail('trapdoor: after the load the keeper or the book fell into the shaft');
        else r.ok('trapdoor: after a quick save and load, the closed leaf still holds the keeper and the book');
      }
    }
    fs.writeFileSync(path.join(OUT, 'stair.json'), JSON.stringify(out, null, 1));
  } catch (err) {
    r.fail('error: ' + (err && err.stack || err));
  } finally {
    await browser.close().catch(() => {});
    srv.stop();
  }
  process.exit(r.failures.length ? 1 : 0);
})();
