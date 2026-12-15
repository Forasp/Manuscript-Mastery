// THE KEEPER'S HANDS, SHOWN (the lead, for the director, 2026-11-30): first-person shots of SK_KeeperHands (empty, holding one,
// holding four, reaching to shelve, casting) and a third-person shot of a second player in co-op (every player is the
// keeper, SK_Keeper), with the joiner's own view. Headless Edge only, no pointer lock (the stub and ?nolock=1).
//   node tests/e2e_hands.js [--base http://127.0.0.1:8315 --no-publish] [--shots <dir>]
// The shots default to build/review-shots/keeper-hands/.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const SHOTS = L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'keeper-hands'));
const BOOT = { timeout: 240000 };                            // (the re-cut house: ~150k objects, its boot and drop-in)

(async () => {
  const t0 = Date.now();
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const home = L.keyHome(writing);
  const srv = await L.serve(WEB);
  fs.mkdirSync(SHOTS, { recursive: true });
  const browser = await L.launch(EDGE);
  let browser2 = null;
  const room = 'mmhands' + Math.floor(Math.random() * 1e8);
  try {
    const H = await L.watchedPage(browser, srv.base, '?host=' + room, 'host', r);
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && window.netInfo && netInfo().role === 'host' &&
                            Module._bliss_current_tick() > 20, null, BOOT);
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule', 'Keeper Hands']);
    for (const n of Object.keys(ids)) if (ids[n] === undefined || ids[n] < 0) r.fail(`no "${n}" in the scene`);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const shot = async (p, name, what) => { await p.screenshot({ path: path.join(SHOTS, name + '.png') }); r.ok(`${name}.png: ${what}`); };
    const look = (p, yaw, pitch) => p.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    const lookAt = async (p, body, target, up = 0.0) => {
      const e = await game.where(p, body), t = await game.where(p, target);
      const dx = t[0] - e[0], dy = t[1] + up - (e[1] + 1.6), dz = t[2] - e[2];
      await look(p, Math.atan2(dx, dz), Math.atan2(-dy, Math.hypot(dx, dz)));
    };

    // WHAT THE PLAYER SEES IN THE HANDS, CHECKED IN A REAL FRAME ON ANY PIN (the playtest of r41, 2026-12-10: "I don't see the hands
    // in game yet, I don't see books being stacked in my hands yet, just limply dangling in front of me"; on cb44be0 the hands
    // got no draw bucket, the held book drew at its sim hold point, and this suite only took shots): the hands DRAWN within
    // 0.5 m of the eye, the held thing drawn within 0.6 m of the hands' drawn pose (at its socket, not dangling), the stack's
    // stand-ins shown for the books beneath and drawn at the hands, and the hold loop for the count. No drawn-pose export:
    // a failure (it cannot be told), never a pass
    const stackIds = Object.values(await game.ids(H, ['Hand Stack Book 1', 'Hand Stack Book 2', 'Hand Stack Book 3'])).map(x => (x === undefined ? -1 : x));
    // THE ONE-SHOT OVER FIRST (FP-17, fp-tests on fabadb038: every hold check read the hands while the pickup that had just
    // fired was still playing -- headless Edge gives ~9 ms of game time a frame, so a fixed frame count is no measure of a
    // clip's 1.3 s): wait until mm_debug_hands_text says "one-shot -", at most ~400 frames, before reading the loop or the socket
    const settle = async (maxFrames = 400) => {
      for (let k = 0; k < maxFrames; k += 10) {
        const t = await H.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '');
        if (!t || / one-shot -[, ]/.test(t)) return t;
        await game.frames(H, 10);
      }
      return null;
    };
    const inHands = async (label, beneath, wantLoop) => {
      if ((await settle()) === null) r.fail(`${label}: a one-shot still playing after ~400 frames`);
      const s = await H.evaluate(([hands, pl, stack]) => {
        if (!Module._bliss_render_drawn_pose) return null;
        const F = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32;
        const drawn = (e) => { if (e < 0) return null; const b = Module._bliss_render_drawn_pose(e) / 4; const v = Array.from(F.subarray(b, b + 3)); return Number.isNaN(v[0]) ? null : v; };
        const simp = (e) => { const b = Module._bliss_entity_view() / 4 + e * 10; return Array.from(F.subarray(b, b + 3)); };
        const d = (a, b) => (a && b ? Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) : -1);
        const text = Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '';
        const held = (/held (-?\d+)/.exec(text) || [])[1];
        const he = held !== undefined ? +held : -1;
        const p = simp(pl), eye = [p[0], p[1] + 1.6, p[2]];
        const hd = drawn(hands);
        const mrName = Object.keys(COMPID).find((k) => COMPID[k][1].vis_scale !== undefined && COMPID[k][1].visible !== undefined);
        const meshOf = (e) => { if (e < 0 || !mrName) return ''; const mi = Module._bliss_comp_get(COMPID[mrName][0], e, COMPID[mrName][1].mesh); return mi > 0 ? UTF8ToString(Module._bliss_table_str(mi)) : ''; };
        // the renderer's attach records this frame (render_attach.inc: an attached thing is placed at its socket only when its
        // target drew): which entities are seated on a socket now -- the held book and each stand-in must be
        const attached = new Set();
        {
          const na = Module._bliss_render_attach_count ? Module._bliss_render_attach_count() : -1;
          const stride = Module._bliss_render_attach_stride ? Module._bliss_render_attach_stride() : 12;
          const base = na > 0 ? Module._bliss_render_attaches() / 4 : 0;
          for (let i = 0; i < na; i++) attached.add(Math.round(F[base + i * stride + 11]));
          if (na < 0) attached.add(-99);                 // (no counter on this build: told apart below)
        }
        return { text, hands: hd, handsToEye: d(hd, eye), held: he, heldToHands: he >= 0 ? d(drawn(he), hd) : -2,
                 heldSeated: he >= 0 && attached.has(he), stackSeated: stack.map(e => e >= 0 && attached.has(e)), noRecords: attached.has(-99),
                 heldAt: he >= 0 ? drawn(he) : null, heldMesh: meshOf(he),
                 stack: stack.map(e => (e < 0 ? null : { drawnToHands: d(drawn(e), hd), drawn: !!drawn(e), at: drawn(e) })) };
      }, [ids['Keeper Hands'] !== undefined ? ids['Keeper Hands'] : -1, pl, stackIds]);
      if (!s) { r.fail(`${label}: this build has no bliss_render_drawn_pose, so whether the hands drew cannot be told`); return; }
      const loop = (/ loop (\S+)$/.exec(s.text) || [])[1] || '-';
      console.log(`  (${label}: hands drawn ${s.hands ? s.handsToEye.toFixed(2) + ' m from the eye' : 'NO'}; held ${s.held} drawn ` +
                  `${s.heldToHands >= 0 ? s.heldToHands.toFixed(2) + ' m from the hands' : s.heldToHands === -2 ? '(none)' : 'NOT AT THE HANDS'}; ` +
                  `stand-ins ${s.stack.map(x => (x ? (x.drawn ? x.drawnToHands.toFixed(2) : 'undrawn') : '-')).join(' / ')}; loop ${loop})`);
      const bad = [];
      if (!s.hands) bad.push('the hands not drawn');
      else if (!(s.handsToEye < 0.5)) bad.push(`the hands drawn ${s.handsToEye.toFixed(2)} m from the eye`);
      // DANGLING IS "NOT SEATED" (the short set: art's 4fc1b8f5 holds the stack further out, 0.53-0.61 m from the hands' root,
      // and the old 0.6 m bound called a seated stack dangling): the held book and each stand-in must have an attach record
      // this frame -- the renderer placed them at their sockets -- and be drawn within 1 m of the hands' root
      if (s.noRecords) bad.push('this build has no attach records (bliss_render_attach_count): seating cannot be told');
      if (s.held >= 0 && !(s.heldSeated && s.heldToHands >= 0 && s.heldToHands < 1.0))
        bad.push(`the held book ${s.heldSeated ? '' : 'not seated on its socket, '}drawn ${s.heldToHands < 0 ? 'nowhere near' : s.heldToHands.toFixed(2) + ' m from'} the hands (dangling)`);
      for (let k = 0; k < beneath; k++) {
        const x = s.stack[k];
        if (!x) bad.push(`no "Hand Stack Book ${k + 1}" in the scene`);
        else if (!(x.drawn && s.stackSeated[k] && x.drawnToHands < 1.0))
          bad.push(`the stack's book ${k + 1} ${!x.drawn ? 'not drawn' : !s.stackSeated[k] ? 'not seated on its socket' : x.drawnToHands.toFixed(2) + ' m from the hands'}`);
      }
      // (a RegExp: the per-form holds, FP-14 -- the bottom book's form picks hold_<d/s/q/f/t>N)
      if (wantLoop && !(wantLoop instanceof RegExp ? wantLoop.test(loop) : loop === wantLoop)) bad.push(`the hands play ${loop} (want ${wantLoop})`);
      // THE STACK IN LINE (art, 2026-12-10: the bottom of four sat 3-4 cm off, a stand-in left on the large hold's socket):
      // the stand-ins' drawn origins on one line, the step between two of them its direction, each within 2 cm of it across;
      // the held book's origin across from that line by half the difference of its height and an octavo's (its middle and
      // theirs on the socket's line: 0 for an octavo, 3.5 cm for a quarto), within 2 cm
      const sat = s.stack.slice(0, beneath).map(x => (x && x.at ? x.at : null));
      if (beneath >= 2 && sat.every(Boolean)) {
        const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]], dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        const ref = sat[beneath >= 3 ? 1 : 0], step = sub(sat[beneath >= 3 ? 2 : 1], ref), sl = Math.hypot(...step);
        const up = step.map(v => v / sl);
        const across = (q) => { const v = sub(q, ref), a = dot(v, up); return Math.hypot(v[0] - a * up[0], v[1] - a * up[1], v[2] - a * up[2]); };
        const lat = sat.map(across);
        const H_OF = { Duodecimo: 0.17, Octavo: 0.23, Quarto: 0.30, Folio: 0.42, Ledger: 0.30 };
        const hh = Object.keys(H_OF).find(k => (s.heldMesh || '').includes(k));
        const wantHeld = hh ? Math.abs(H_OF[hh] - 0.23) / 2 : 0;
        const heldLat = s.heldAt ? across(s.heldAt) : -1;
        console.log(`  (${label}: the stack in line -- stand-ins ${lat.map(v => (v * 100).toFixed(1)).join(' / ')} cm across; the held book ` +
                    `(${s.heldMesh || '?'}) ${heldLat < 0 ? '-' : (heldLat * 100).toFixed(1)} cm, want ${(wantHeld * 100).toFixed(1)})`);
        lat.forEach((v, k) => { if (v > 0.02) bad.push(`the stack's book ${k + 1} ${(v * 100).toFixed(1)} cm out of line`); });
        if (heldLat >= 0 && Math.abs(heldLat - wantHeld) > 0.02) bad.push(`the held book ${(heldLat * 100).toFixed(1)} cm across the stack (want ${(wantHeld * 100).toFixed(1)})`);
      }
      if (bad.length) r.fail(`${label}: ${bad.join('; ')}`);
      else r.ok(`${label}: the hands drawn at the eye, the held book in them${beneath ? `, ${beneath} beneath it` : ''}${wantLoop ? ', ' + wantLoop : ''}`);
    };

    // (headless Edge draws ~15 frames a second here: the one-shots are caught by frame counts at about mid-clip)
    // ---- 0. THE LETTER, held from the start ----
    await lookAt(H, pl, ids['Room: Vestibule'], -1.0);
    await game.frames(H, 30);
    await shot(H, 'hands_0_letter', 'the letter of appointment held (hold_letter, on SOCKET_Letter)');
    {   // WHERE THE HANDS AND THE LETTER ARE (round 43's shots: the letter hung tilted in mid-air, no hands in the frame):
        // the eye, the hands' root and the letter, so a hands rig off the view, a letter not on the hands, or a start-up
        // frame are told apart; and the same view again 3 s later
        const e = await game.where(H, pl), hr = ids['Keeper Hands'] !== undefined ? await game.where(H, ids['Keeper Hands']) : null;
        const letter = await game.byField0(H, 'MMItem', 'letter-of-appointment').catch(() => -1);
        const lp = letter >= 0 ? await game.where(H, letter) : null;
        const f = (v) => v ? v.map((x) => x.toFixed(2)).join(' ') : '-';
        const d = (a, b) => a && b ? Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]).toFixed(2) : '-';
        console.log(`  (letter: eye ${f(e && [e[0], e[1] + 1.6, e[2]])}; hands' root ${f(hr)}, ${d(hr, e && [e[0], e[1] + 1.6, e[2]])} m from the eye; ` +
                    `the letter ${f(lp)}, ${d(lp, hr)} m from the hands' root)`);
        const handsText = () => H.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '(no mm_debug_hands_text)');
        console.log(`  (letter, the hands: ${await handsText()})`);
        // EVERY CANDIDATE IN THE SAME FRAME (the lead, round 43: the letter still 0.80 m out after its parts went with it).
        // An attached instance is placed at its target's socket only when the target DREW that frame
        // (render_attach.inc attach_place_all: "not drawn, or its target is not"), else it draws at its own sim pose. So,
        // for the hands and each of the letter's drawn parts: the parent, active, region (of / awake / frozen), the mesh,
        // visible and vis_scale, the sim position and the DRAWN pose (bliss_render_drawn_pose: NaN = not drawn this
        // frame); every attach record for the letter's parts (target slot, socket k, the target's animation record: -1 =
        // no pose, the socket's bind); and the remainder: drawn letter to drawn hands, sim letter to drawn letter
        const probe = () => H.evaluate(([hands, letter, pl]) => {
          const F = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32;
          const fx = (v) => v ? v.map((x) => Number.isNaN(x) ? 'NaN' : x.toFixed(3)).join(' ') : '-';
          const dist = (a, b) => a && b && !Number.isNaN(a[0]) && !Number.isNaN(b[0]) ? Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]).toFixed(3) : '-';
          const nm = (e) => e >= 0 ? `${e} "${UTF8ToString(Module._bliss_object_name(e))}"` : '-';
          const simp = (e) => { const b = Module._bliss_entity_view() / 4 + e * 10; return Array.from(F.subarray(b, b + 3)); };
          const drawn = (e) => { const b = Module._bliss_render_drawn_pose(e) / 4; return Array.from(F.subarray(b, b + 7)); };
          const mrName = Object.keys(COMPID).find((k) => COMPID[k][1].vis_scale !== undefined && COMPID[k][1].visible !== undefined);
          const mr = mrName ? COMPID[mrName] : null;
          const fld = (e, f) => mr && mr[1][f] !== undefined ? Module._bliss_comp_get(mr[0], e, mr[1][f]) : '?';
          const parts = [];
          if (letter >= 0) {
            parts.push(letter);
            for (let c = Module._bliss_object_first_child(letter), k = 0; c >= 0 && k < 32; c = Module._bliss_object_next_sibling(c), k++)
              if (UTF8ToString(Module._bliss_object_name(c)).startsWith('~')) parts.push(c);
          }
          const out = [];
          const hd = hands >= 0 ? drawn(hands) : null;
          for (const e of [hands, ...parts]) {
            if (e < 0) continue;
            const reg = Module._bliss_region_of ? Module._bliss_region_of(e) : -2;
            const meshIdx = fld(e, 'mesh');
            out.push(`${nm(e)}: parent ${nm(Module._bliss_object_parent(e))}, active ${Module._bliss_object_active(e)}, region ${reg}` +
                     ` (awake ${reg >= 0 ? Module._bliss_region_awake(reg) : '-'}, frozen ${Module._bliss_region_frozen ? Module._bliss_region_frozen(e) : '-'}),` +
                     ` mesh ${typeof meshIdx === 'number' && meshIdx > 0 ? UTF8ToString(Module._bliss_table_str(meshIdx)) : meshIdx},` +
                     ` visible ${fld(e, 'visible')}, vis_scale ${fld(e, 'vis_scale')}; sim ${fx(simp(e))}; drawn ${fx(drawn(e))}` +
                     (e !== hands ? `; drawn to the hands' drawn ${dist(drawn(e), hd)} m, sim to drawn ${dist(simp(e), drawn(e))} m` : ''));
          }
          const n = Module._bliss_render_attach_count ? Module._bliss_render_attach_count() : 0;
          const stride = Module._bliss_render_attach_stride ? Module._bliss_render_attach_stride() : 12;
          const base = n ? Module._bliss_render_attaches() / 4 : 0;
          let mine = 0;
          for (let i = 0; i < n; i++) {
            const r = Array.from(F.subarray(base + i * stride, base + i * stride + stride));
            if (!parts.includes(Math.round(r[11]))) continue;
            ++mine;
            out.push(`attach record: entity ${Math.round(r[11])}, its slot ${r[0]}, target slot ${r[1]}, socket k ${r[2]}, offset ${fx(r.slice(3, 6))}, the target's animation record ${r[10]}`);
          }
          // physics' candidate: the (mesh, material) bucket table full (256 on cb44be0; bliss 69712e7 raises it to 2048 and
          // counts the drops), so the hands -- mesh instance ~47,096 of 47,100 -- are never bucketed nor drawn
          const I = typeof HEAP32 !== 'undefined' ? HEAP32 : Module.HEAP32;
          const nums = { buckets: I[Module._bliss_render_draw_list() >> 2], max: Module._bliss_draw_buckets_max ? Module._bliss_draw_buckets_max() : -1,
                         drops: Module._bliss_render_bucket_drops ? Module._bliss_render_bucket_drops() : -1,
                         handsDrawn: !!(hd && !Number.isNaN(hd[0])), undrawn: -1, undrawnInView: -1, undrawnList: [], undrawnTop: '', letterToHands: -1 };
          if (hd && !Number.isNaN(hd[0]))                       // the nearest of the letter's drawn parts (its sheet is part '~1')
            for (const e of parts) { const ld = drawn(e); if (Number.isNaN(ld[0])) continue;
              const dd = Math.hypot(ld[0] - hd[0], ld[1] - hd[1], ld[2] - hd[2]); if (nums.letterToHands < 0 || dd < nums.letterToHands) nums.letterToHands = dd; }
          out.push(`draw buckets this frame: ${I[Module._bliss_render_draw_list() >> 2]} of ${Module._bliss_draw_buckets_max ? Module._bliss_draw_buckets_max() : '?'}` +
                   `, dropped ${Module._bliss_render_bucket_drops ? Module._bliss_render_bucket_drops() : '(no counter on this pin)'}`);
          // WHAT ELSE THE CAP DROPS (the lead: other "missing" things -- late meshes by the doors, spawned items): every
          // active, visible mesh in an awake region (or under none) that drew nothing this frame, counted, the first named
          if (mr) {
            // EACH ONE NAMED, WITH ITS REASON (the lead, 2026-12-09: a check loosened after a failure needs proof). Whether a
            // point is in view comes from the camera's own view-projection (bliss_camera_vp); its layout (column- or row-major)
            // is the one that puts this frame's DRAWN meshes in view, decided here rather than assumed. Reasons: "scale 0"
            // (vis_scale 0: hidden by the game, as the row frames are), "out of view" (its origin outside the frustum),
            // "far" (in view past 10 m: the renderer's cull_pixels may take a small one), else "IN VIEW" -- scaled, in view and
            // near, it should have drawn: those fail the check
            const vpp = Module._bliss_camera_vp ? Module._bliss_camera_vp() / 4 : 0;
            const VP = vpp ? Array.from(F.subarray(vpp, vpp + 16)) : null;
            const ep = Module._bliss_camera_eye ? Module._bliss_camera_eye() / 4 : 0;
            const eye = ep ? Array.from(F.subarray(ep, ep + 3)) : (pl >= 0 ? simp(pl) : [0, 0, 0]);
            const clip = (v, colMajor) => {
              const m = (r, c) => colMajor ? VP[c * 4 + r] : VP[r * 4 + c];
              const o = [0, 1, 2, 3].map(r => m(r, 0) * v[0] + m(r, 1) * v[1] + m(r, 2) * v[2] + m(r, 3));
              return o[3] > 1e-4 && Math.abs(o[0]) <= o[3] * 1.1 && Math.abs(o[1]) <= o[3] * 1.1;
            };
            let undrawn = 0, live = 0, inview = 0;
            const names = new Map(), list = [], drawnPts = [];
            for (let i = 0, cn = Module._bliss_comp_count(mr[0]); i < cn; i++) {
              const e = Module._bliss_comp_instance_entity(mr[0], i);
              // ACTIVE IN THE WORLD, not only itself (run (a) on 533bde7a: entity 2054, the letter's sheet '~1', counted "IN VIEW,
              // undrawn" -- active 1 itself, but under its item "Book", active 0, so active_world 0: rightly not drawn)
              const liveSelf = Module._bliss_object_active_world ? Module._bliss_object_active_world(e) : Module._bliss_object_active(e);
              if (!liveSelf || fld(e, 'visible') < 500) continue;
              const rg = Module._bliss_region_of ? Module._bliss_region_of(e) : -1;
              if (rg >= 0 && !Module._bliss_region_awake(rg)) continue;
              ++live;
              const dpose = drawn(e);
              if (!Number.isNaN(dpose[0])) { if (drawnPts.length < 400) drawnPts.push(dpose.slice(0, 3)); continue; }
              list.push(e);
            }
            const colMajor = !VP ? true : drawnPts.filter(q => clip(q, true)).length >= drawnPts.filter(q => clip(q, false)).length;
            for (const e of list) {
              ++undrawn;
              const k = UTF8ToString(Module._bliss_object_name(e));
              const par = Module._bliss_object_parent(e);
              const pk = par >= 0 ? UTF8ToString(Module._bliss_object_name(par)) : '-';
              const at = simp(e), d = Math.hypot(at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]);
              const vs = +fld(e, 'vis_scale');
              const why = vs <= 0 ? 'scale 0' : !VP ? 'no camera' : !clip(at, colMajor) ? 'out of view' : d > 10 ? 'far' : 'IN VIEW';
              if (why === 'IN VIEW') ++inview;
              names.set(`${k} [${why}]`, (names.get(`${k} [${why}]`) || 0) + 1);
              if (nums.undrawnList.length < 40)
                nums.undrawnList.push(`${e} "${k}" under "${pk}": ${why}, vis_scale ${vs}, ${d.toFixed(1)} m from the eye at ${at.map(x => x.toFixed(2)).join(' ')}`);
            }
            const top = [...names.entries()].sort((a, b) => b[1] - a[1]).slice(0, 20).map(([k, c]) => `${k} x${c}`).join(', ');
            out.push(`the view-projection read ${colMajor ? 'column' : 'row'}-major (${drawnPts.filter(q => clip(q, colMajor)).length} of ${drawnPts.length} drawn meshes in view)`);
            out.push(`awake, active, visible meshes: ${live}; drawn nothing this frame: ${undrawn}${undrawn ? ` (${top})` : ''}`);
            for (const l of nums.undrawnList) out.push(`  undrawn: ${l}`);
            // AN IN-VIEW ONE, ITS RESIDENCY (fp-engine, 2026-12-09: an instance gets no draw slot only when not active in the
            // world, MeshRenderer shown <= 500, not in the awake room's live list -- dormant 1/2 or parked 3 --, no bucket, or
            // past the slot table): for each IN VIEW mesh and each mesh beside it under the same parent, the values that say which
            const q = (fn, ...a) => (Module[fn] ? Module[fn](...a) : '?');
            const resid = (e) => {
              const rg = q('_bliss_region_of', e);
              return `${e} "${UTF8ToString(Module._bliss_object_name(e))}" mesh ${(() => { const mi = fld(e, 'mesh'); return typeof mi === 'number' && mi > 0 ? UTF8ToString(Module._bliss_table_str(mi)) : mi; })()}: ` +
                     `active_world ${q('_bliss_object_active_world', e)}, active ${Module._bliss_object_active(e)}, region_frozen ${q('_bliss_region_frozen', e)}, ` +
                     `region ${rg} (awake ${typeof rg === 'number' && rg >= 0 ? q('_bliss_region_awake', rg) : '-'}, resident ${typeof rg === 'number' && rg >= 0 ? q('_bliss_region_resident', rg) : '-'}), ` +
                     `shown ${fld(e, 'shown')}, visible ${fld(e, 'visible')}, vis_scale ${fld(e, 'vis_scale')}, drawn ${Number.isNaN(drawn(e)[0]) ? 'NO' : 'yes'}`;
            };
            const inviewEs = list.filter(e => { const at = simp(e), d = Math.hypot(at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]);
                                                return +fld(e, 'vis_scale') > 0 && VP && clip(at, colMajor) && d <= 10; });
            if (inviewEs.length) out.push(`mesh live stats: ${q('_bliss_mesh_live_stat', 0)} / ${q('_bliss_mesh_live_stat', 1)}`);
            for (const e of inviewEs.slice(0, 4)) {
              out.push(`  in view, undrawn: ${resid(e)}`);
              const par = Module._bliss_object_parent(e);
              if (par >= 0) {
                if (fld(par, 'mesh') !== '?') out.push(`    its parent: ${resid(par)}`);
                for (let c = Module._bliss_object_first_child(par), k = 0; c >= 0 && k < 8; c = Module._bliss_object_next_sibling(c), k++)
                  if (c !== e && fld(c, 'mesh') !== '?') out.push(`    beside it: ${resid(c)}`);
              }
            }
            nums.undrawn = undrawn; nums.undrawnInView = inview; nums.undrawnTop = top;
          }
          out.push(`attach records this frame: ${n}, the letter's ${mine}; eye ${fx(pl >= 0 ? simp(pl).map((x, k) => k === 1 ? x + 1.6 : x) : null)}, the hands drawn ${dist(hd, pl >= 0 ? simp(pl).map((x, k) => k === 1 ? x + 1.6 : x) : null)} m from it`);
          out.push(nums);
          return out;
        }, [ids['Keeper Hands'] !== undefined ? ids['Keeper Hands'] : -1, letter, pl]);
        const said = (lines, label) => { for (const line of lines) if (typeof line === 'string') console.log(`  (${label}: ${line})`); return lines[lines.length - 1]; };
        said(await probe(), 'letter probe');
        await game.frames(H, 45);
        await shot(H, 'hands_0b_letter_later', 'the letter held, 3 s later (hold_letter)');
        console.log(`  (letter 3 s later, the hands: ${await handsText()})`);
        const LC = said(await probe(), 'letter probe 3 s later');
        // THE 10c3 LETTER CHECK (the lead, round 43 -> engine round 17, bliss fdb2fe0: 2048 draw buckets 69712e7): on a pin
        // that counts its buckets, the frame fits the table (buckets under the cap, 0 dropped), the hands are drawn, and the
        // letter is drawn at the hands' socket, not at its sim hold point 0.80 m out, and no mesh in view (scaled, within 10 m)
        // drew nothing -- each undrawn one is listed with its reason. On a pin without the counters (cb44be0) it says so
        if (LC && LC.max > 0) {
          const bad = [];
          if (!(LC.buckets < LC.max)) bad.push(`draw buckets ${LC.buckets} of ${LC.max}`);
          if (LC.drops !== 0) bad.push(`${LC.drops} dropped`);
          if (!LC.handsDrawn) bad.push('the hands not drawn');
          // (a mesh that drew nothing fails only IN VIEW -- scaled, its origin inside the camera's frustum, within 10 m; one at
          //  scale 0, out of view or far draws nothing by right, and is listed with its reason. The 10c3 run on 0690f89b
          //  counted 23 with no reasons; the probe now names each)
          if (LC.undrawnInView !== 0) bad.push(`${LC.undrawnInView} meshes in view, scaled and within 10 m drew nothing (${LC.undrawnTop})`);
          // (round 43: 0.80 m, at the sim hold point; the socket sits well inside 0.6)
          if (!(LC.letterToHands >= 0 && LC.letterToHands < 0.60)) bad.push(`the letter drawn ${LC.letterToHands < 0 ? 'nowhere' : LC.letterToHands.toFixed(2) + ' m'} from the hands`);
          if (!bad.length) r.ok(`the letter check: ${LC.buckets} of ${LC.max} draw buckets, 0 dropped, the hands drawn, nothing in view undrawn (${LC.undrawn} undrawn: scale 0, out of view or far), the letter ${LC.letterToHands.toFixed(2)} m from the hands`);
          else r.fail(`the letter check: ${bad.join('; ')}`);
        } else console.log('  (the letter check: this pin has no draw-bucket counters (engine round 17, bliss fdb2fe0): not checked)');
    }

    // ---- 0c. THE LETTER UNDER A BOOK (fp-engine on the 8460 build: the letter's stand-in stood on edge through the stack
    // as a bright sliver): with the letter in hand a book is taken, the letter goes under it and lies FLAT; from the eye.
    // Then the book and the letter are set down ----
    {
        const b0 = await game.byField0(H, 'MMItem', home.ids[0]);
        if (b0 < 0) r.fail('no Short Key volume in the scene: the letter-under-a-book shot is not taken');
        else {
            await game.standBy(H, pl, b0, centre);
            await game.cmd(H, OP.GRAB, pl, b0);
            await game.frames(H, 110);
            await lookAt(H, pl, ids['Room: Vestibule'], -1.35);
            await game.frames(H, 30);
            await shot(H, 'hands_0c_letter_under', 'a book held over the letter, from the eye: the letter lies flat under it (no sliver), the spine upright');
            const t = await H.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '');
            console.log(`  (the letter under a book, the hands: ${t})`);
            await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30);   // the book down (the letter comes up into the hands)
        }
    }

    // ---- 0d. A BOUND VOLUME'S SPINE (SM_Vol_*: no e2e shot had one): goodnight-seawall.v2, lying in the Vestibule, taken over
    // the letter and seen from the eye -- its band and numeral upright. Then set down ----
    {
        // (fp-tests on 1fb973529: goodnight-seawall.v2 was out of reach and the letter was shot instead -- the nearest loose
        //  bound volume in the room, on the floor or a table, and the HUD's held line checked)
        const v = await H.evaluate(() => Module._mm_debug_loose_volume_near ? Module._mm_debug_loose_volume_near() : -2);
        if (v < 0) r.fail(`no loose bound volume within reach in the Vestibule (${v}): no volume's spine shot`);
        else {
            await game.standBy(H, pl, v, centre);
            await game.cmd(H, OP.GRAB, pl, v);
            await game.frames(H, 110);
            await lookAt(H, pl, ids['Room: Vestibule'], -1.35);
            await game.frames(H, 30);
            await shot(H, 'hands_0d_volume_spine', 'a bound volume (SM_Vol_*) held, from the eye: its spine, band and numeral upright');
            const vp = await H.evaluate(() => Module._mm_debug_held_pose ? UTF8ToString(Module._mm_debug_held_pose()) : '');
            console.log(`  (0d, the volume held: ${vp})`);
            if (!/SM_Vol_/.test(vp)) r.fail(`0d: the held book is not a bound volume: ${vp}`);
            await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30);
        }
    }

    // ---- 1. EMPTY HANDS: the letter set down, looking into the hall ----
    await game.cmd(H, OP.PLACE, pl, -1);
    await game.frames(H, 60);
    await lookAt(H, pl, ids['Room: Vestibule'], -1.0);
    await game.frames(H, 30);
    await shot(H, 'hands_1_empty', 'nothing held (idle_empty)');
    await inHands('empty hands', 0, 'idle_empty');

    // ---- 1b. A BOOK TAKEN FROM A SHELF, MID-PICKUP (the lead, 2026-12-13: never its page edges): pickup_shelf carries it in
    // the right hand on SOCKET_Grip_R until its frame 30; shot about half way, its spine toward the eye. Set down after ----
    {
        // (a new game's shelves are bare: one loose book of the room is shelved first, 0.9-1.5 m up, then taken)
        let sb = await H.evaluate(() => Module._mm_debug_shelve_for_pickup ? Module._mm_debug_shelve_for_pickup() : -2);
        console.log(`  (shelf pickup fixture: ${sb >= 0 ? 'shelved ' + sb : sb === -3 ? 'no loose book in the room' : sb === -4 ? 'no free slot 0.8-1.8 m up in the room' : sb === -6 ? 'no loose book fits the free slot' : sb === -5 ? 'the shelving did not take' : sb})`);
        await game.frames(H, 10);
        if (sb < 0 && sb !== -2) sb = await H.evaluate(() => Module._mm_debug_shelved_book_near ? Module._mm_debug_shelved_book_near() : -2);
        if (sb === -2) r.fail('no mm_debug_shelved_book_near on this build: the shelf pickup is not shot');
        else if (sb < 0) r.fail('no shelved book 0.9 m up in the keeper\'s room: the shelf pickup is not shot');
        else {
            await game.standBy(H, pl, sb, centre);
            await lookAt(H, pl, sb, 0);
            await game.frames(H, 20);
            await game.cmd(H, OP.GRAB, pl, sb);
            await game.frames(H, 8);                               // (pickup_shelf: on SOCKET_Grip_R until frame 30 at 24 fps)
            const t = await H.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '');
            await shot(H, 'hands_1b_pickup_shelf', 'a book taken from a shelf, mid-pickup in the right hand (SOCKET_Grip_R): its spine toward the eye');
            if (!/SOCKET_Grip_R/.test(t)) r.fail(`mid shelf pickup, the book is not on SOCKET_Grip_R: ${t}`);
            else r.ok('a shelf pickup carries the book on SOCKET_Grip_R (shot hands_1b_pickup_shelf)');
            // A PICKUP INTERRUPTED (FP-17, the lead): the book dropped mid-pickup (G, still in the right hand): the hands come back
            // to empty, not left in pickup_shelf's grip; step 2's take then checks the hold comes back
            await game.cmd(H, OP.PLACE, pl, -1);
            const after = await settle();
            if (after === null || !/held -1/.test(after) || / loop (\S+)$/.exec(after)?.[1] === '-')
              r.fail(`a pickup interrupted by a drop: the hands did not settle empty (${after})`);
            else r.ok(`a pickup interrupted by a drop: the hands settle empty (${/ loop (\S+)$/.exec(after)?.[1]})`);
        }
    }

    // ---- 2. HOLDING ONE: a volume of the Short Key picked up ----
    const vols = [];
    for (const id of home.ids.slice(0, 4)) vols.push(await game.byField0(H, 'MMItem', id));
    await game.standBy(H, pl, vols[0], centre);
    await game.cmd(H, OP.GRAB, pl, vols[0]);
    await game.frames(H, 7);                                   // (pickup_floor: 32 frames at 24 fps, about mid-way)
    await shot(H, 'hands_2a_pickup', 'picking a book up off the floor (pickup_floor)');
    await game.frames(H, 110);                                 // (past pickup_floor into hold_s1)
    await lookAt(H, pl, ids['Room: Vestibule'], -1.0);
    await game.frames(H, 30);
    await shot(H, 'hands_2b_hold_one', 'one book on SOCKET_Stack (hold_s1)');
    await inHands('holding one', 0, /^hold_[dsqft]1$/);

    // ---- 2c. READING IT: the held reading view (round 43: art's cut-out over the world, read_hold behind it) ----
    // OPENED THE PLAYER'S WAY (design ruling, 2026-12-10: "I don't see the books opening to be read yet"): F, the "[F] read" the holding
    // line shows, pressed on the page -- not a game command
    {
      const line = await game.waitHud(H, /\[F\] read/, 5);
      if (line) r.ok(`the holding line tells the player how to read: "${line.replace(/\n/g, ' | ')}"`);
      else r.fail('no "[F] read" on the HUD while a book is held');
    }
    await H.keyboard.press('KeyF');
    await game.frames(H, 60);
    const held = await H.evaluate(() => Module._bliss_docview_fx ? Module._bliss_docview_fx(0) : -1);
    if (held === 1) r.ok('reading opens the held reading view');
    else r.fail(`reading did not open the held reading view (bliss_docview_fx(0) ${held})`);
    await shot(H, 'hands_2c_reading', 'reading the held book: the held view, the hands in read_hold behind it');
    const readingLayout = () => H.evaluate(() => Module._mm_debug_reading_layout ? Module._mm_debug_reading_layout() : -1);
    // THE HEADING ON ITS OWN PAGE (design ruling, 2026-12-07): the Short Key's first volume fits a page, so its heading is on the left
    // page and its text, with the drop cap, on the right (mm_debug_reading_layout: 2 x 100 + 2 pages)
    {
        const lay = await readingLayout();
        console.log(`  (reading layout, the Short Key I: ${lay} -- layout x 100 + pages; 2 heading left / text right, 1 flowed)`);
        if (lay === 202) r.ok('a short two-page book: the heading on the left page, the text on the right');
        else r.fail(`the Short Key I is not heading-left / text-right (mm_debug_reading_layout ${lay}, want 202)`);
        await shot(H, 'reading_short_spread', 'a short two-page book (the Short Key, I): the heading left, the text with its drop cap right');
    }
    // THE GAME'S WHOLE-HOUSE HOME PASS, TIMED IN THE WEB BUILD (the lead, 2026-12-10: the first held book after a load runs it
    // once; is it a hitch a player meets?). Printed; fails past 1 s (a player's hitch)
    {
        const hp = await H.evaluate(() => Module._mm_debug_home_pass_ms ? [Module._mm_debug_home_pass_ms(), Module._mm_debug_home_pass_count()] : null);
        if (!hp) console.log('  (home pass: no mm_debug_home_pass_ms in this build)');
        else {
            console.log(`  (home pass: the last whole-house pass took ${hp[0].toFixed(1)} ms in the web build; run ${hp[1]} times so far)`);
            if (hp[1] > 0 && hp[0] > 1000) r.fail(`the whole-house home pass took ${hp[0].toFixed(0)} ms: a hitch on the first held book`);
            else if (hp[1] > 0) r.ok(`the whole-house home pass is ${hp[0].toFixed(0)} ms`);
        }
    }
    // THE READING VIEW'S HANDS ANIMATE (the lead, round 43): the loop is read_hold or its per-width clip, whole (a 16-byte
    // buffer cut "read_hold_narrow" to "read_hold_narro", no clip, the hands still); the hands mesh is art's arms with them
    {
        const ht = await H.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '');
        const m = / loop (\S+)$/.exec(ht);
        console.log(`  (reading, the hands: ${ht || '(no mm_debug_hands_text)'})`);
        if (m && /^read_hold(_narrow|_wide|_folio)?$/.test(m[1])) r.ok(`the reading view's hands play ${m[1]}`);
        else r.fail(`the reading view's hands play ${m ? m[1] : '?'} (want read_hold, _narrow, _wide or _folio)`);
    }
    await game.cmd(H, 104, pl, -1);                            // closed again
    await game.frames(H, 30);
    const shut = await H.evaluate(() => Module._bliss_docview_fx ? Module._bliss_docview_fx(0) : -1);
    if (shut === 0) r.ok('reading again closes it');
    else r.fail(`the held reading view stayed open (bliss_docview_fx(0) ${shut})`);

    // ---- 2d. A LONG BOOK: the Register of Keepers, the Eleventh (its text runs past a page): the heading first and the
    // text flowing left to right, as before; the page turn (PageNext) and the hands' read_turn on it ----
    {
        const reg = await game.byField0(H, 'MMItem', 'register-of-keepers-eleventh');
        if (reg < 0) r.fail('no Register of Keepers, the Eleventh in the scene: the long book\'s layout is not checked');
        else {
            await game.standBy(H, pl, reg, centre);
            await game.cmd(H, OP.GRAB, pl, reg);
            await game.frames(H, 120);
            await game.cmd(H, 104, pl, -1);                    // OP_READ, the held one (the register, on top)
            await game.frames(H, 60);
            const lay = await readingLayout();
            console.log(`  (reading layout, the Register of Keepers, the Eleventh: ${lay})`);
            if (Math.floor(lay / 100) === 1 && lay % 100 > 2) r.ok(`a long two-page book flows from the heading, left to right (${lay % 100} pages)`);
            else r.fail(`the Register of Keepers, the Eleventh is not flowed past a spread (mm_debug_reading_layout ${lay}, want 1 x 100 + more than 2 pages)`);
            await shot(H, 'reading_long_flowed', 'a long two-page book (the Register of Keepers, the Eleventh): the heading first, the text flowing left to right');
            // THE PAGE TURN (the lead, round 44): PageNext turns a page and the hands play their width's read_turn once, whole
            await settle();                                    // (the Register's pickup over: the read hold is what turns)
            const ht = await H.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '');
            const m = / loop (\S+)$/.exec(ht);
            const want = m ? m[1].replace('read_hold', 'read_turn') : 'read_turn';
            const turned = await H.evaluate(() => Module._mm_debug_page_next ? Module._mm_debug_page_next() : -1);
            await game.frames(H, 4);
            const tt = await H.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '');
            const o = /one-shot (\S+),/.exec(tt);
            console.log(`  (page turn: turned ${turned}; the hands: ${tt || '(no mm_debug_hands_text)'})`);
            if (turned !== 1) r.fail(`PageNext turned no page in the held reading view (mm_debug_page_next ${turned})`);
            else if (o && o[1] === want) r.ok(`a page turn plays ${o[1]}`);
            else r.fail(`a page turn plays ${o ? o[1] : '?'} (want ${want})`);
            await game.frames(H, 40);                          // the turn over (30 frames at 24): back to the hold
            await shot(H, 'hands_2c_after_turn', 'after the page turn: the hands back in their hold');
            await game.cmd(H, 104, pl, -1);                    // closed
            await game.frames(H, 30);
            await game.cmd(H, OP.PLACE, pl, -1);               // the register set down; the Short Key I back in hand
            await game.frames(H, 60);
        }
    }

    // ---- 3. HOLDING FOUR: three more onto the stack ----
    for (const v of vols.slice(1, 4)) {
      await game.standBy(H, pl, v, centre);
      await game.cmd(H, OP.GRAB, pl, v);
      await game.frames(H, 90);
    }
    await lookAt(H, pl, ids['Room: Vestibule'], -1.0);
    await game.frames(H, 60);
    await shot(H, 'hands_3_hold_four', 'four books, the held one over three beneath (hold_s4)');
    await inHands('holding four', 3, /^hold_[dsqft]4$/);
    // THE SPINES TOWARD THE PLAYER (design ruling, 2026-12-13): the stack of four from the player's eye, looking down into the hands:
    // each book's spine -- its band, its numeral, its title -- faces the camera, not its fore-edge (pages)
    await lookAt(H, pl, ids['Room: Vestibule'], -1.35);
    await game.frames(H, 30);
    await shot(H, 'hands_3b_spines', 'four books held, from the eye: every spine toward the player (bands, numerals), not the page edges');
    await lookAt(H, pl, ids['Room: Vestibule'], -1.0);
    await game.frames(H, 20);

    // ---- 3b. THE SAME HANDS AT OTHER WINDOW SHAPES (the lead, 2026-12-10: the director's window is ~2000 x 786, 2.54:1; this suite
    // shot 16:9 only, the hands at its very bottom edge). The engine's lens holds the VERTICAL field (50 degrees, Hor+:
    // bliss game/player.cpp build_vp), so a wider window widens the view and a narrower one crops the sides. At each shape:
    // the held book and the three beneath (the stack in the hands, attached to their sockets) projected through the
    // camera's own view-projection must lie inside the frame (2 % in from each side, 3 % up from the bottom), and the hands
    // drawn; then, at the director's shape, F opens the held reading view. Shots hands_3_aspect_<w>x<h>
    for (const [w, h] of [[2000, 786], [1280, 1024], [1920, 1080]]) {
      await H.setViewportSize({ width: w, height: h });
      await game.frames(H, 30);
      await lookAt(H, pl, ids['Room: Vestibule'], -1.0);
      await game.frames(H, 30);
      await shot(H, `hands_3_aspect_${w}x${h}`, `four held, a ${w} x ${h} window (${(w / h).toFixed(2)}:1)`);
      const s = await H.evaluate(([hands, stack]) => {
        const F = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32;
        if (!Module._bliss_render_drawn_pose || !Module._bliss_camera_vp) return null;
        const drawn = (e) => { if (e < 0) return null; const b = Module._bliss_render_drawn_pose(e) / 4; const v = Array.from(F.subarray(b, b + 3)); return Number.isNaN(v[0]) ? null : v; };
        const vpp = Module._bliss_camera_vp() / 4, VP = Array.from(F.subarray(vpp, vpp + 16));
        const cw = Module.canvas ? Module.canvas.clientWidth : innerWidth, ch = Module.canvas ? Module.canvas.clientHeight : innerHeight;
        const proj = (v) => {             // column-major, as build_vp writes it (g_vp[c * 4 + r])
          const o = [0, 1, 2, 3].map(r => VP[r] * v[0] + VP[4 + r] * v[1] + VP[8 + r] * v[2] + VP[12 + r]);
          return o[3] > 1e-4 ? [(o[0] / o[3] + 1) / 2, (1 - o[1] / o[3]) / 2] : null;   // 0..1 across, 0..1 down
        };
        const text = Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '';
        const held = +((/held (-?\d+)/.exec(text) || [])[1] || -1);
        const pts = [held, ...stack].filter(e => e >= 0).map(e => ({ e, at: drawn(e) })).map(x => ({ e: x.e, s: x.at ? proj(x.at) : null }));
        return { hands: !!drawn(hands), canvas: [cw, ch], fov: Module._bliss_camera_fov_y ? Module._bliss_camera_fov_y() : -1, pts };
      }, [ids['Keeper Hands'] !== undefined ? ids['Keeper Hands'] : -1, stackIds]);
      const label = `${w} x ${h}`;
      if (!s) { r.fail(`${label}: no drawn-pose or camera export: the hands' framing cannot be told`); continue; }
      const where = s.pts.map(p => (p.s ? `${(p.s[0] * 100).toFixed(0)}%,${(p.s[1] * 100).toFixed(0)}%` : 'undrawn')).join(' ');
      console.log(`  (${label}: canvas ${s.canvas.join(' x ')}, vertical fov ${(s.fov * 180 / Math.PI).toFixed(1)} deg; hands drawn ${s.hands}; ` +
                  `the held book and the stack on screen (across, down): ${where})`);
      // (WebGL2 and the simple model draw a skinned mesh's BIND pose, and what is attached at the bind socket, below the
      //  frame: bliss/docs/animation.md. The framing is the posed hands', so it is WebGPU's to pass; tests/e2e_webgpu.js in CI)
      const posed = await H.evaluate(() => GL.backend === 'webgpu');
      const out = s.pts.filter(p => !p.s || p.s[0] < 0.02 || p.s[0] > 0.98 || p.s[1] < 0.02 || p.s[1] > 0.97);
      if (!s.hands) r.fail(`${label}: the hands not drawn`);
      else if (s.pts.length < 4) r.fail(`${label}: ${s.pts.length} of the four books found in the hands`);
      else if (!posed) console.log(`  skip ${label}: the framing of the posed hands: no WebGPU here (the bind pose is drawn)`);
      else if (out.length) r.fail(`${label}: ${out.length} of the books in the hands off the frame or at its edge (${where})`);
      else r.ok(`${label}: the hands and the four books in them inside the frame`);
      if (w === 2000) {                                        // the reading view at the director's shape, opened the player's way
        await H.keyboard.press('KeyF');
        await game.frames(H, 60);
        const rv = await H.evaluate(() => Module._bliss_docview_fx ? Module._bliss_docview_fx(0) : -1);
        await shot(H, 'reading_aspect_2000x786', 'the held reading view in a 2000 x 786 window');
        if (rv === 1) r.ok('2000 x 786: F opens the held reading view');
        else r.fail(`2000 x 786: F did not open the held reading view (bliss_docview_fx(0) ${rv})`);
        await H.keyboard.press('KeyF');                        // closed
        await game.frames(H, 30);
      }
    }
    await H.setViewportSize({ width: 1280, height: 720 });
    await game.frames(H, 30);

    // ---- 4. REACHING TO SHELVE: the top book to its slot, caught mid-reach ----
    const slots = await game.allByField0(H, 'MMSlot', home.rule);
    if (slots.length) {
      await game.standBy(H, pl, slots[0], centre);
      await game.frames(H, 20);
      await lookAt(H, pl, slots[0], 0.04);
      await game.frames(H, 20);
      await game.cmd(H, OP.PLACE, pl, slots[0]);
      await game.frames(H, 9);                                 // (reach_shelve, 1.5 s: about halfway)
      await shot(H, 'hands_4_reach_shelve', 'reaching to shelve (reach_shelve)');
    } else r.fail('no Short Key slot to shelve into');

    // ---- 5. A CAST ----
    await lookAt(H, pl, ids['Room: Vestibule'], -0.5);
    await game.frames(H, 90);
    await H.evaluate(() => Module._mm_debug_hands_cast());
    await game.frames(H, 7);                                   // (cast_book: 26 frames at 24 fps, about mid-way)
    await shot(H, 'hands_5_cast', 'a cast (cast_book), mid-thrust');

    // ---- 5a. A MIXED STACK: the Register of Keepers (a large book) taken over the Short Key's volumes ----
    {
      const reg = await game.byField0(H, 'MMItem', 'register-of-keepers-eleventh');
      if (reg < 0) r.fail('no Register of Keepers, the Eleventh: the mixed stack is not checked');
      else {
        await game.standBy(H, pl, reg, centre);
        await game.cmd(H, OP.GRAB, pl, reg);
        await game.frames(H, 90);
        await lookAt(H, pl, ids['Room: Vestibule'], -1.0);
        await game.frames(H, 30);
        await shot(H, 'hands_5a_mixed_stack', 'the Register held over the Short Key volumes (a mixed stack)');
        const n = await H.evaluate(() => { const t = Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : ''; return t; });
        await inHands('a mixed stack, the Register on top', 2, null);
        await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30);
        await inHands('the Register set down, the stack again', 1, null);
        // FP-12 (design ruling: held books only): the Register, an authored book, wears its sharp held cover once it has streamed.
        // Taken again alone and seen close from the eye; mm_debug_held_material says which cover was wanted and set
        for (let k = 0; k < 4; k++) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); }
        await game.standBy(H, pl, reg, centre);
        await game.cmd(H, OP.GRAB, pl, reg);
        await game.frames(H, 110);                             // (past the pickup one-shot into the two-handed hold)
        let hm = '';
        for (let k = 0; k < 40; k++) {                         // (up to ~4 s for the 1024 cover to stream)
          await game.frames(H, 6);
          hm = await H.evaluate(() => Module._mm_debug_held_material ? UTF8ToString(Module._mm_debug_held_material()) : '(none)');
          const [w, s] = hm.split('|');
          if (w && s === w) break;
        }
        await lookAt(H, pl, ids['Room: Vestibule'], -1.0);     // (as 5a's view of the held Register)
        await game.frames(H, 30);
        await shot(H, 'hands_5b_held_cover', 'the Register held alone, close from the eye: its sharp held cover (FP-12)');
        const [want, set] = hm.split('|');
        console.log(`  (FP-12 held cover: wanted "${want}", set "${set}")`);
        // (streamed materials are WebGPU's: the shell's materialSync answers only there)
        if (!await H.evaluate(() => GL.backend === 'webgpu')) console.log('  skip FP-12: no WebGPU here (no streamed materials)');
        else if (!want) r.fail(`FP-12: no held cover published for the Register (${hm})`);
        else if (set !== want) r.fail(`FP-12: the Register's held cover ${want} never streamed in (set "${set}")`);
        else r.ok(`FP-12: the Register wears ${want}`);
        await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30);
        const after = await H.evaluate(() => Module._mm_debug_held_material ? UTF8ToString(Module._mm_debug_held_material()) : '');
        if (after && after !== '|') r.fail(`FP-12: set down, the held material is still "${after}"`);
        else r.ok('FP-12: set down, no held material stays set');
        console.log(`  (mixed stack, the hands: ${n})`);
      }
    }

    // ---- 5c. A SCROLL ALONE, GRIPPED (FP-14, the playtest: a scroll stood on end between open palms): set everything
    // down, take a scroll of the Vestibule's: hold_scroll, the roll on SOCKET_Scroll, in the hands ----
    {
      for (let k = 0; k < 6; k++) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); }
      const sc = await game.byField0(H, 'MMItem', 'ten-classes.v1');
      if (sc < 0) r.fail('no scroll ten-classes.v1 in the scene: the scroll grip is not checked');
      else {
        await game.standBy(H, pl, sc, centre);
        await game.cmd(H, OP.GRAB, pl, sc);
        await game.frames(H, 110);                             // (past the pickup into the hold)
        await lookAt(H, pl, ids['Room: Vestibule'], -1.0);
        await game.frames(H, 30);
        await shot(H, 'hands_5c_scroll', 'a scroll alone, gripped across both hands (hold_scroll, SOCKET_Scroll)');
        const t = await H.evaluate(() => Module._mm_debug_hands_text ? UTF8ToString(Module._mm_debug_hands_text()) : '');
        if (!/on SOCKET_Scroll/.test(t)) r.fail(`the scroll is not on SOCKET_Scroll: ${t}`);
        await inHands('a scroll alone', 0, 'hold_scroll');
        await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30);
      }
    }

    // ---- 5d. THE SPINE'S DECISIVE TEST (the lead and fp-art-ui, 2026-12-13: an unidentified Short Key read upside down where
    // the identified Register read upright, under one seating; art's layers, meshes and sockets agree). One Short Key held
    // alone, shot as it is (variant 1, unidentified) and again with its MeshRenderer variant set to 0 by debug; its pose
    // logged. A label that flips with the variant alone is the engine's array layer sampling; one that does not is per item.
    // Then 5e: the Register under a Short Key -- as a stand-in, which carries no rotation of its own ----
    {
      for (let k = 0; k < 6; k++) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); }
      const sk = await game.byField0(H, 'MMItem', home.ids[0]);
      const pose = () => H.evaluate(() => Module._mm_debug_held_pose ? UTF8ToString(Module._mm_debug_held_pose()) : '(no mm_debug_held_pose)');
      const setVariant = (e, v) => H.evaluate(([e, v]) => {
        const mr = Object.keys(COMPID).find((k) => COMPID[k][1].vis_scale !== undefined && COMPID[k][1].visible !== undefined);
        if (!mr || COMPID[mr][1].variant === undefined) return false;
        Module._bliss_comp_set(COMPID[mr][0], e, COMPID[mr][1].variant, v);
        return true;
      }, [e, v]);
      if (sk < 0) r.fail('5d: no Short Key volume: the spine test is not run');
      else {
        await game.standBy(H, pl, sk, centre);
        await game.cmd(H, OP.GRAB, pl, sk);
        await game.frames(H, 110);
        await lookAt(H, pl, ids['Room: Vestibule'], -1.35);
        await game.frames(H, 30);
        await shot(H, 'hands_5d_short_key_variant1', 'one Short Key held, as it is (variant 1, unidentified): is its spine title upright?');
        console.log(`  (5d, as it is: ${await pose()})`);
        const ok = await setVariant(sk, 0);
        await game.frames(H, 30);
        await shot(H, 'hands_5d_short_key_variant0', 'the same Short Key, the same seating, its variant set to 0 by debug: does the title flip?');
        console.log(`  (5d, variant 0 ${ok ? 'set' : 'NOT set (no MeshRenderer variant field)'}: ${await pose()})`);
        await setVariant(sk, 1000);
        await game.frames(H, 10);
        const reg2 = await game.byField0(H, 'MMItem', 'register-of-keepers-eleventh');
        await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30);
        if (reg2 >= 0) {
          await game.standBy(H, pl, reg2, centre);
          await game.cmd(H, OP.GRAB, pl, reg2);
          await game.frames(H, 110);
          console.log(`  (5e, the Register held: ${await pose()})`);
          await game.standBy(H, pl, sk, centre);
          await game.cmd(H, OP.GRAB, pl, sk);                    // (the Register goes under it: a stand-in)
          await game.frames(H, 110);
          await lookAt(H, pl, ids['Room: Vestibule'], -1.35);
          await game.frames(H, 30);
          await shot(H, 'hands_5e_register_beneath', 'the Register as the stand-in under a held Short Key: does the Register still read upright?');
          console.log(`  (5e, a Short Key over the Register: ${await pose()})`);
        }
        for (let k = 0; k < 4; k++) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); }
      }
    }

    // ---- 5b. THE KEEPER'S BED (round 43: art's four-poster, its mattress 1.30 x 1.47 m; the lead, for the director) ----
    {
      const bed = (await game.ids(H, ["The Keeper's Bed"]))["The Keeper's Bed"];
      if (bed === undefined || bed < 0) r.fail("no \"The Keeper's Bed\" in the scene");
      else {
        const b = await game.where(H, bed);
        await game.cmd(H, OP.GOTO, pl, Math.round((b[0] + 1.6) * 1000), Math.round(b[1] * 1000), Math.round((b[2] - 2.2) * 1000));
        await game.frames(H, 60);
        await lookAt(H, pl, bed, 0.9);
        await game.frames(H, 40);
        await shot(H, 'bedroom_four_poster', "the Keeper's Bed from the foot's corner (the four-poster)");
      }
    }

    // ---- 6. CO-OP: a second player is the keeper too ----
    browser2 = await L.launch(EDGE);
    const J = await L.watchedPage(browser2, srv.base, '?join=' + room, 'joiner', r);
    await J.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, BOOT).catch(() => {});
    await J.waitForFunction(() => window.netInfo && netInfo().phase === 'playing', null, BOOT)
      .then(() => r.ok('the second player dropped in'), e => r.fail('the second player did not drop in: ' + e.message.split('\n')[0]));
    await game.frames(H, 30);
    const sims = await game.activeNamed(H, 'Simulacrum Template');
    if (!sims.length) r.fail('no second body on the host');
    else {
      const sim = sims[0], c = centre, s = await game.where(H, sim);
      // the second player where it dropped in, the host 3 m off toward the hall's centre, on the floor (the room root stands
      // 3 m up; a peer's commands move only its own body): each sees the other whole
      const dx = c[0] - s[0], dz = c[2] - s[2], dl = Math.hypot(dx, dz) || 1;
      // (in lockstep a tick waits for both peers' inputs: wait on ticks, not drawn frames)
      const ticks = (p, n) => p.evaluate(n => { const t0 = Module._bliss_current_tick(); return new Promise((ok, no) => {
        const s0 = performance.now(); (function w() { if (Module._bliss_current_tick() >= t0 + n) ok(); else if (performance.now() - s0 > 120000) no(new Error('ticks stalled'));
        else setTimeout(w, 50); })(); }); }, n);
      await game.cmd(H, OP.GOTO, pl, Math.round((s[0] + 3.0 * dx / dl) * 1000), Math.round(s[1] * 1000), Math.round((s[2] + 3.0 * dz / dl) * 1000));
      await ticks(H, 45);
      await ticks(J, 15);
      {
        const a = await game.where(H, pl), b = await game.where(H, sim), aj = await game.where(J, pl), bj = await game.where(J, sim);
        const f = v => v.map(x => x.toFixed(2)).join(', ');
        console.log(`  (host sees: host ${f(a)}, second ${f(b)}; joiner sees: host ${f(aj)}, second ${f(bj)}; centre ${f(c)})`);
      }
      await lookAt(H, pl, sim, 1.0);
      await ticks(H, 15);
      await game.frames(H, 10);
      await shot(H, 'coop_1_second_player', "the host's view: the second player, the keeper in third person (SK_Keeper)");
      await lookAt(J, sim, pl, 1.0);
      await ticks(J, 15);
      await game.frames(J, 10);
      await shot(J, 'coop_2_joiner_view', "the second player's own view: the host as the keeper, its own hands");
    }
  } catch (e) {
    r.fail('error: ' + (e && e.stack || e));
  } finally {
    await browser.close().catch(() => {});
    if (browser2) await browser2.close().catch(() => {});
    srv.stop();
  }
  const secs = Math.round((Date.now() - t0) / 1000);
  console.log(r.failures.length ? `e2e_hands: ${r.failures.length} failure(s) in ${secs} s` : `e2e_hands: clean in ${secs} s, shots in ${SHOTS}`);
  process.exit(r.failures.length ? 1 : 0);
})();
