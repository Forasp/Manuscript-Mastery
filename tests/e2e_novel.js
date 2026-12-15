// THE KEEPER'S BEDROOM AND NOVEL, END TO END IN EDGE (GDD §4.15): the published game, played through
// the game's own commands (the lockstep wire: OP_GOTO, OP_GRAB, OP_PLACE, OP_READ, OP_REFINE, OP_UPGRADE,
// OP_CAST) and read back from what the player sees (the HUD's lines, which of Novel's parts show, where
// things are). Nothing is granted: the teja the tree costs is earned by reading the Vestibule's books.
//
//   the collar from the Long Stair's first landing, put on the stuffed calico on the bed: Novel wakes
//   (the wake line, the living calico in place of the toy); petting (a pet line, the skinned cat's "petted" clip);
//   Novel following the keeper across the bedroom and through its door into the Vestibule; the tree
//   bought (Fetch, the Nose, Mouser, a pamor refined for Lap cat); Fetch bringing Wen's second thread to the
//   keeper holding the first, then refusing while it cools down; the Nose sitting by the sea-glass; the
//   sound panel (M) turning the Ambience bus down.
//
// EDGE ONLY: BLISS_CHROMIUM must name Microsoft Edge. Same options as tests/e2e_boot.js (--base, --no-publish).
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const OPX = { READ: 104, REFINE: 114, CAST: 116, UPGRADE: 117 };
const BED_MIN = +L.arg('bedroom-luminance', 22);            // 0-255: the Vestibule's lit frames are ~35; near-black is < 12
const SHOTS = L.arg('shots', '');                            // a screenshot of the lit bedroom (novel_petted.png)
const hash = s => {                                          // fact_hash (src/logic/knowledge.cpp): FNV-1a, never 0
  let h = 2166136261;
  for (const ch of Buffer.from(s, 'utf8')) h = Math.imul(h ^ ch, 16777619) >>> 0;
  return (h || 1) | 0;
};

(async () => {
  const t0 = Date.now();
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    await game.waitHud(page, /teja/, 30);
    const said = async (re, secs = 6) => !!(await game.waitHud(page, re, secs));
    const hudText = async () => (await game.hud(page)).join(' ');
    // the HUD's teja pill (the director's HUD: "32  teja", the count first; the old ledger line said "teja 32")
    // the ledger's own line (hidden under the director's HUD, still kept: "teja 32   pamor 0 ..."), not a pill's "32  teja"
    // (the resource pill reads "34  teja", number first, since the director's HUD (src/mm_hud.cpp, the resources); the older "teja 34"
    //  is read too. Before this the reader found neither order and said -1: the trace run on 012f75ef, "teja -1 -> -1")
    const teja = async () => {
      for (const x of await game.hud(page)) {
        const m = /^(\d+)\s+teja$/.exec(x.trim()) || /^teja (\d+)/.exec(x.trim());
        if (m) return +m[1];
      }
      return -1;
    };
    const active = e => page.evaluate(e => Module._bliss_object_active_world(e) === 1, e);
    const dist = async (a, b) => { const p = await game.where(page, a), q = await game.where(page, b); return Math.hypot(p[0] - q[0], p[2] - q[2]); };
    const goto = (body, p) => game.cmd(page, OP.GOTO, body, Math.round(p[0] * 1000), Math.round(p[1] * 1000), Math.round(p[2] * 1000));
    const ids = await game.ids(page, ['Librarian', 'Novel', 'Novel (stuffed)', 'Novel Form 0', 'Novel Collar Slot',
                                      'Room: Vestibule', "Room: Keeper's Bedroom", 'Room: Bindery', 'Bedroom Door (inside)']);
    for (const [n, e] of Object.entries(ids)) if (e === undefined || e < 0) r.fail(`no "${n}" in the scene`);
    // THE TEACHING LINES SEEN, WHENEVER THEY SHOW (First Playable: the [U] line and the pamor fold were code-done 2026-12-08,
    // mm_teach.cpp, and never checked on a screen). A teaching line is up for a few seconds, one at a time, so a watcher in
    // the page reads the HUD's texts once a second and keeps the first time each was up; it stops once both have been seen
    await page.evaluate(() => {
      window.__teach = { u: '', fold: '' };
      // (the game's own teaching line too, mm_debug_teach_line: under the no-lock stub the view is never captured, and the
      //  status box shows "Click to look around." in its place -- a player's first click takes the view)
      const w = setInterval(() => {
        const ends = [[0, Module._bliss_high_index ? Module._bliss_high_index() : 40000]].concat(Module._mm_debug_ui_high ? [[Module._mm_debug_ui_base(), Module._mm_debug_ui_high() - 1]] : []);   // (the UI band too: e2e_game.hud)
        const texts = [];
        if (Module._mm_debug_teach_line) texts.push(UTF8ToString(Module._mm_debug_teach_line()));
        for (const [a, b] of ends) for (let e = a; e <= b; e++) { const p = Module._bliss_ui_text(e); if (p) texts.push(UTF8ToString(p)); }
        for (const s of texts) {
          if (!window.__teach.u && /\[U\]: a working can be made better/.test(s)) window.__teach.u = s;
          if (!window.__teach.fold && /Teja folds into pamor at the circulation desk/.test(s)) window.__teach.fold = s;
        }
        if (window.__teach.u && window.__teach.fold) clearInterval(w);
      }, 1000);
    });
    const pl = ids.Librarian;
    const item = id => game.byField0(page, 'MMItem', id);

    // ---- EARN THE TREE: read the Vestibule's books, then the Reading Room's (about 2 teja each) ----
    const books = await page.evaluate(() => {
      const t = COMPID.MMItem[0], out = [];
      const H = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32;
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        const x = H[Module._bliss_entity_view() / 4 + e * 10];
        if (Math.abs(x) < 30 || Math.abs(x - 250) < 30) out.push(e);   // the Vestibule (x = 0), then the Reading Room (250)
      }
      return out;
    });
    const vcentre = await game.where(page, ids['Room: Vestibule']);
    for (const b of books) {
      if (await teja() >= 36) break;          // the tree's 24 and a pamor at 10 (README's ruled rate)
      const bp = await game.where(page, b);
      await game.standBy(page, pl, b, bp[0] > 200 ? [250, 0, 0] : vcentre);
      await game.cmd(page, OP.GRAB, pl, b); await game.frames(page, 4);
      await game.cmd(page, OPX.READ, pl, -1); await game.frames(page, 4);
      await game.cmd(page, OPX.READ, pl, -1); await game.frames(page, 2);
      await game.cmd(page, OP.PLACE, pl, -1); await game.frames(page, 4);
    }
    const earned = await teja();
    if (earned >= 34) r.ok(`${earned} teja earned by reading the house's first books`);
    else r.fail(`only ${earned} teja from the first two rooms' books (want 34: the tree and a pamor)`);

    // ---- THE COLLAR: from the Long Stair's first landing to the stuffed cat on the bed ----
    const collar = await item('novel-collar');
    if (collar < 0) r.fail('no novel-collar in the scene');
    else {
      const ls = await game.where(page, collar);
      if (ls[0] > 700 && ls[0] < 800 && ls[1] > 2.5) r.ok(`the collar lies on the Long Stair's first landing (x ${ls[0].toFixed(1)}, y ${ls[1].toFixed(1)})`);
      else r.fail(`the collar is not on the Long Stair's first landing (${ls.map(v => v.toFixed(1))})`);
      await goto(pl, [ls[0] + 0.8, 3.0, ls[2]]); await game.frames(page, 10);
      await game.cmd(page, OP.PLACE, pl, -1); await game.frames(page, 4);   // (the letter you start with, set down: design ruling 2026-11-28)
      await game.cmd(page, OP.GRAB, pl, collar); await game.frames(page, 6);
      // writing's look name (look-texts.yaml) is "Collar"
      if (await said(/Holding (The )?Collar/, 4)) r.ok('the keeper holds the collar');
      else r.fail('the keeper did not take the collar');
      if (await active(ids['Novel (stuffed)']) && !(await active(ids['Novel Form 0']))) r.ok('the stuffed calico is on the bed, asleep');
      else r.fail('the stuffed calico is not showing as a toy');
      const bed = await game.where(page, ids['Room: Keeper\'s Bedroom']);
      await game.standBy(page, pl, ids['Novel Collar Slot'], bed);
      await game.frames(page, 6);
      await game.cmd(page, OP.PLACE, pl, ids['Novel Collar Slot']); await game.frames(page, 10);
      if (await said(/The bell rings once/, 6)) r.ok('Novel wakes: the wake line');
      else {
        r.fail('no wake line after the collar went on');
        const at = await game.where(page, pl), sl = await game.where(page, ids['Novel Collar Slot']);
        console.log(`  (the keeper at ${at.map(v => v.toFixed(2))}, the collar slot at ${sl.map(v => v.toFixed(2))}; the collar at ` +
                    `${(await game.where(page, collar)).map(v => v.toFixed(2))}; the HUD: ` +
                    (await game.hud(page)).map(s => s.replace(/\s+/g, ' ').slice(0, 120)).join(' | ') + ')');
      }
      if (!(await active(ids['Novel (stuffed)'])) && await active(ids['Novel Form 0'])) r.ok('the toy is gone, the living calico shows');
      else r.fail('the toy did not give way to the living calico');
      if (await active(collar)) r.fail('the collar is still in the world'); else r.ok('the collar is on the cat (out of the world)');
    }

    // ---- PETTING ----
    await game.frames(page, 60);
    await game.standBy(page, pl, ids.Novel, await game.where(page, ids['Room: Keeper\'s Bedroom']));
    await game.frames(page, 4);
    {                                                          // the cat called out from behind the bed, then looked at (yaw: +Z at 0)
      const room = await game.where(page, ids['Room: Keeper\'s Bedroom']);
      await goto(pl, [room[0] + 1.5, 0.4, room[2] - 1.0]); await game.frames(page, 6);
      await game.cmd(page, OPX.CAST, pl, hash('novel'), -1);
      for (let n = 0; n < 600 && await dist(ids.Novel, pl) > 1.4; n += 10) await game.frames(page, 10);
      await game.frames(page, 20);
      // crouched (eye at 1 m, OP_INTENT's crouch bit), so the cat is seen face on rather than from above
      const me = await game.where(page, pl), cat = await game.where(page, ids.Novel);
      const dx = cat[0] - me[0], dz = cat[2] - me[2], dy = (cat[1] + 0.2) - (me[1] + 1.0);
      const yaw = Math.atan2(dx, dz), down = -Math.atan2(dy, Math.hypot(dx, dz));   // the look's pitch: down positive
      const bam = a => Math.round(a / (2 * Math.PI) * 4294967296) | 0;
      await page.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(yaw * 1000), Math.round(down * 1000)]);
      await game.frames(page, 6);                              // (the client sends the turn itself)
      await game.cmd(page, 100, pl, 4 + 16, bam(yaw), bam(down));
      await game.frames(page, 20);
    }
    if (await game.waitHud(page, /Novel\s+\[LMB\] pet/, 2)) r.ok('the cat is in front of the keeper (the focus line: Novel [LMB] pet)');
    else r.fail('the cat is not where the keeper is looking');
    // THE PET, WATCHED UNTIL IT SHOWS (the lead, 2026-12-13: fcab80d1's run under load, 105 s against ~65, failed "petting said
    // nothing" and "loaf, not petted" while its own shot showed the pet line on screen: a 4-frame look after standing up missed
    // a message and a short pose that had come and gone). From the grab, before standing up, for up to 8 s of wall time: the pet
    // line on the HUD and the calico's "petted" clip, each passing the moment it is seen
    const petClip = () => page.evaluate(e => {
      const c = typeof COMPID !== 'undefined' ? COMPID.Animator : null;
      if (!c) return null;
      return UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(c[0], e, 1)));
    }, ids['Novel Form 0']);
    await game.cmd(page, OP.GRAB, pl, ids.Novel);
    let petLine = false, clip = null, clipSeen = false;
    for (const t0 = Date.now(); Date.now() - t0 < 8000 && !(petLine && clipSeen); ) {
      await game.frames(page, 2);
      if (!petLine) petLine = /Novel (leans|purrs|allows|butts)|purr/i.test(await hudText());
      if (!clipSeen) { clip = await petClip(); clipSeen = clip === 'petted'; }
    }
    if (SHOTS) { require('fs').mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'novel_petted.png') }); }
    await game.cmd(page, 100, pl, 4, 0, 0); await game.frames(page, 4);         // standing again
    if (petLine) r.ok('petting: a pet line');
    else r.fail('petting said nothing');
    // the skinned calico plays the clip its state asks for (engine mm/skinning: the Animator's clip, presentation)
    if (clipSeen) r.ok('the skinned calico plays its "petted" clip'); else r.fail(`the calico's clip is "${clip}", not "petted"`);
    // THE BEDROOM IS LIT (a lived-in room the keeper wakes in: the bedside lamp, the reading lamp, the window's daylight),
    // as the Vestibule's frames are in e2e_boot: looking at the cat by the bed, not a near-black frame
    {
      // from the middle of the room, facing the bed (north: +Z), a little down: the room as the keeper sees it waking
      const back = await game.where(page, pl);
      const bc = await game.where(page, ids['Room: Keeper\'s Bedroom']);
      await goto(pl, [bc[0] + 1.5, 0.4, bc[2] - 2.0]);
      await page.evaluate(() => Module._mm_debug_look(0, 140));                   // north, 8 degrees down
      await game.frames(page, 30);
      const s = await game.frameStats(page);
      if (s.mean >= BED_MIN) r.ok(`the Keeper's Bedroom is lit (mean luminance ${s.mean}, want >= ${BED_MIN})`);
      else r.fail(`the Keeper's Bedroom is too dark: mean luminance ${s.mean} (want >= ${BED_MIN})`);
      if (SHOTS) { require('fs').mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'bedroom_lit.png') }); }
      await goto(pl, back); await game.frames(page, 10);
    }

    // ---- FOLLOWING: across the room, and through the door into the Vestibule ----
    await game.frames(page, 120);
    const here = await game.where(page, pl);
    // Waits for the cat to arrive rather than a frame count: Novel walks the trail and rests about
    // 1.3 m behind, but at a fixed 150 frames it was still walking (2.6-3.0 m, how many sim ticks
    // 150 frames hold varies with the frame rate). Up to 600 frames, checked every 10.
    const until = async (cond, max = 600) => { for (let n = 0; n < max; n += 10) { if (await cond()) return; await game.frames(page, 10); } };
    await goto(pl, [here[0] + 4, here[1], here[2] - 3]);
    await until(async () => await dist(ids.Novel, pl) < 2.8, 1500);   // (a loaded machine's slow frames: as the door's)
    const d1 = await dist(ids.Novel, pl);
    if (d1 < 2.8) r.ok(`Novel followed across the bedroom (${d1.toFixed(1)} m behind)`); else r.fail(`Novel did not follow across the room (${d1.toFixed(1)} m)`);
    await game.standBy(page, pl, ids['Bedroom Door (inside)'], await game.where(page, ids['Room: Keeper\'s Bedroom']));
    await game.cmd(page, OP.GRAB, pl, ids['Bedroom Door (inside)']); await game.frames(page, 30);
    const v = await game.where(page, pl);
    await goto(pl, [v[0] - 3, v[1], v[2]]);
    // (under a loaded machine the frames come slowly and Novel was still trotting up, 3.8 m behind, at 600: main round 36)
    await until(async () => Math.abs((await game.where(page, ids.Novel))[0]) < 30 && await dist(ids.Novel, pl) < 3.0, 1500);
    const nv = await game.where(page, ids.Novel), d2 = await dist(ids.Novel, pl);
    if (Math.abs(nv[0]) < 30 && d2 < 3.0) r.ok(`Novel came through the door into the Vestibule after the keeper (${d2.toFixed(1)} m)`);
    else r.fail(`Novel did not follow through the door (it is at x ${nv[0].toFixed(1)}, ${d2.toFixed(1)} m from the keeper)`);

    // ---- THE TREE, bought with what was read ----
    const before = await teja();
    await game.cmd(page, OPX.UPGRADE, pl, hash('novel'), 0); await game.frames(page, 4);
    if (await said(/Teach Novel to fetch|You know Fetch/, 4) && await teja() === before - 6) r.ok('Fetch bought (6 teja)');
    else r.fail(`Fetch was not bought for 6 teja (teja ${before} -> ${await teja()})`);
    await game.cmd(page, OPX.UPGRADE, pl, hash('novel'), 1); await game.frames(page, 4);
    if (await teja() === before - 14) r.ok('A nose for secrets bought (8 teja)'); else r.fail('the Nose was not bought for 8 teja');
    // (the Mouser and Lap cat: cut, design ruling 2026-11-28; the tree is Fetch and the Nose)

    // ---- FETCH: Wen's first thread in hand, the second loose in the Bindery; Novel brings it ----
    const w1 = await item('wens-five-threads-1'), w2 = await item('wens-five-threads-2');
    const bc = await game.where(page, ids['Room: Bindery']);
    await game.standBy(page, pl, w2, bc); await game.cmd(page, OP.GRAB, pl, w2); await game.frames(page, 4);
    await game.cmd(page, OP.PLACE, pl, -1); await game.frames(page, 20);
    await game.standBy(page, pl, w1, bc); await game.cmd(page, OP.GRAB, pl, w1); await game.frames(page, 4);
    const away = await game.where(page, pl);
    await goto(pl, [away[0] + (bc[0] - away[0]) * 0.5, 0, away[2] + (bc[2] - away[2]) * 0.5]); await game.frames(page, 120);
    // NOVEL HERE FIRST (the lead, 2026-11-30: a run with Novel 138 m off, left behind by the keeper's jump into the Bindery):
    // the fetch is tested once the cat has caught up, however long its walk takes
    {
      let near = await dist(ids.Novel, pl);
      for (let k = 0; k < 120 && near > 5.0; k++) { await game.frames(page, 15); near = await dist(ids.Novel, pl); }
      if (near > 5.0) r.fail(`Novel never caught up with the keeper in the Bindery (${near.toFixed(1)} m off): the fetch cannot be tested`);
    }
    // FETCH OF ITS OWN ACCORD (design ruling, 2026-11-28): no cast; now and then Novel goes for the next volume of the set in hand
    let brought = false;
    const w2from = await game.where(page, w2);
    // which volume does the cat bring? every thread's place before and after, and the fetch line in full
    const threads = [];
    for (let v = 1; v <= 5; v++) threads.push(await item(`wens-five-threads-${v}`));
    const threadsAt = async () => (await Promise.all(threads.map(async (t, i) => `${i + 1}:${t} ${t >= 0 ? (await game.where(page, t)).map(x => x.toFixed(2)).join(' ') : '-'}`))).join(', ');
    const threadsBefore = await threadsAt();
    const lineBefore = (await game.hud(page)).filter(l => /Novel (sets|drops)/.test(l));   // a stale line already up?
    // THE FETCH UNDER TEST IS THIS ONE (game core, 2026-12-08; the trace on 012f75ef: Novel's only fetch decision came
    // before the thread was in hand -- a loose almanac, its line still up at the wait -- and its cooldown, T10(900),
    // outlasted the whole wait): Novel's fetch cooldown is cleared here (test-only, solo), and only a NEW line naming the
    // second thread counts. The decision itself is mm_pet.cpp's: the next volume of the set in hand
    // (the post-merge gate on 5b376b71: COMPID lists editor fields only, and cool_fetch is runtime, so that clear never
    //  happened. mm_debug_pet_fetch_ready: 0 while an errand is under way -- it ends first, setting its own cooldown --, then
    //  every pet's fetch cooldown to 0 and 1; -1 or missing: the fetch under test cannot be set up, a failure)
    let cleared = false, readyWait = 0;
    for (; readyWait < 80; readyWait++) {
      const k = await page.evaluate(() => (Module._mm_debug_pet_fetch_ready ? Module._mm_debug_pet_fetch_ready() : -2));
      if (k === 1) { cleared = true; break; }
      if (k < 0) break;
      await game.frames(page, 15);
    }
    console.log(`  (fetch: the cooldown cleared before the wait: ${cleared}, after ${readyWait} waits for an errand to end)`);
    if (!cleared) r.fail('the fetch under test could not be set up: no mm_debug_pet_fetch_ready, or Novel still on an errand');
    const threadLine = l => /Novel (sets|drops)/.test(l) && /Five Threads, II\b/.test(l) && !lineBefore.includes(l);
    // OR THE FETCH, AS THE SIM RECORDS IT (reruns 2 and 3 on 5b376b71: Novel decided with thread 1 in hand, brought thread 2
    // and set it 0.6 m from the keeper at t1104-1112, before this wait looked, so its line was gone or counted stale): the
    // fetch trace holds a decision made holding thread 1, and a return carrying thread 2 whose line names it
    const tracedFetch = async () => {
      const log = await page.evaluate(() => (Module._mm_debug_pet_fetch_log ? UTF8ToString(Module._mm_debug_pet_fetch_log()) : ''));
      const decided = new RegExp(`decides for body ${pl} holding ${w1} wens-five-threads-1\\b`).test(log);
      const back = new RegExp(`back at the keeper ${pl},[^;]*carrying ${w2} wens-five-threads-2; the line names wens-five-threads-2\\b`).test(log);
      return decided && back;
    };
    for (let k = 0; k < 120 && !brought; k++) {
      brought = (await game.hud(page)).some(threadLine) || (await tracedFetch());
      if (!brought) await game.frames(page, 15);
    }
    // THE DROP, TRACED (the 0.6 m / 2.2-2.6 m split since 2026-12-03): the cat, the keeper and the thread at the fetch line
    // and as the thread settles, so a far landing shows whether the cat dropped it short or the thread moved after
    {
      const f = v => v.map(x => x.toFixed(2)).join(' ');
      const cat0 = await game.where(page, ids.Novel), kp0 = await game.where(page, pl);
      const trace = [];
      for (const n of [0, 2, 4, 8, 16, 32]) {
        if (n) await game.frames(page, n - (trace.length ? [0, 2, 4, 8, 16, 32][trace.length - 1] : 0));
        trace.push(`+${n}f thread ${f(await game.where(page, w2))}`);
      }
      console.log(`  (fetch drop: the thread was at ${f(w2from)}; at the line the cat ${f(cat0)}, the keeper ${f(kp0)}, ` +
                  `cat-keeper ${Math.hypot(cat0[0] - kp0[0], cat0[2] - kp0[2]).toFixed(2)} m; ${trace.join('; ')}; ` +
                  `the HUD: ${(await hudText()).slice(0, 160)})`);
      const hl = (await game.hud(page)).filter(l => /Novel (sets|drops)/.test(l));
      console.log(`  (fetch which: the line${hl.length > 1 ? 's' : ''}: ${hl.map(l => JSON.stringify(l)).join(' | ') || 'none now'}; ` +
                  `already up before the wait: ${lineBefore.map(l => JSON.stringify(l)).join(' | ') || 'none'}; threads before: ${threadsBefore}; after: ${await threadsAt()}; the keeper ${(await game.where(page, pl)).map(x => x.toFixed(2)).join(' ')})`);
    }
    {   // THE FETCH TRACE (game core, 2026-12-08: mm_pet.cpp's log, every candidate in one run): what Novel decided and why,
        // each give-up, the take, the set-down and where the item was after its teleport; the thread ids to read it by
      const log = await page.evaluate(() => Module._mm_debug_pet_fetch_log ? UTF8ToString(Module._mm_debug_pet_fetch_log()) : '(no mm_debug_pet_fetch_log)');
      console.log(`  (fetch trace: threads ${threads.map((t, i) => `${i + 1}=${t}`).join(' ')}, the keeper ${pl}, Novel ${ids.Novel}; ` +
                  `fetch line seen: ${brought})`);
      for (const l of log.split('\n').filter(Boolean)) console.log(`  (fetch trace: ${l})`);
    }
    const dd = await dist(w2, pl);
    if (brought && dd < 2.0) r.ok(`Fetch: Novel brought Wen's second thread of its own accord (${dd.toFixed(1)} m from the keeper)`);
    else r.fail(`Fetch did not bring the second thread (a fetch line: ${brought}, ${dd.toFixed(1)} m away)`);
    await game.cmd(page, OP.PLACE, pl, -1); await game.frames(page, 4);

    // ---- THE NOSE: the sea-glass in the bedroom's mess ----
    const glass = await item('keepers-bedroom.sea-glass');
    const g = await game.where(page, glass);
    await goto(pl, [g[0] + 2.4, 0, g[2]]); await game.frames(page, 30);
    let nosed = false;
    for (let k = 0; k < 40 && !nosed; k++) { await game.frames(page, 15); nosed = /Novel stops|ears go forward/.test(await hudText()); }
    if (nosed) r.ok('the Nose: Novel stops by something hidden'); else r.fail('the Nose found nothing near the sea-glass');
    for (let k = 0; k < 20; k++) await game.frames(page, 15);
    const dg = await dist(ids.Novel, glass);
    if (dg < 1.2) r.ok(`Novel sits by the sea-glass (${dg.toFixed(2)} m)`); else r.fail(`Novel is not by the sea-glass (${dg.toFixed(2)} m)`);

    // ---- THE [U] LINE AND THE PAMOR FOLD (writing/teaching.yaml 30 and 31, mm_teach.cpp) ----
    // [U]: once a working is known (Novel, woken) and an upgrade is ready and affordable (Fetch, 6 teja of 36), the line
    // that teaches the key. The fold: Fetch's Quick (4 teja) and Quicker (6) bought, its Errands (1 pamor) is ready with no
    // pamor in hand, so the line that says where teja becomes pamor
    {
      const teachState = () => page.evaluate(() => (Module._mm_debug_teach_state ? UTF8ToString(Module._mm_debug_teach_state()) : '(no mm_debug_teach_state)'));
      console.log(`  (teaching before the purchases: ${await teachState()})`);
      const t0 = await teja();
      // (a sim tick between the two: Quicker needs Quick bought, and 4 headless frames -- ~25 ms -- could put both commands
      //  in one tick, where the second was refused: "22 -> 18", run 1 of 65310a79's three, on the old engine too)
      const tickOn = async (n) => { const t = await page.evaluate(() => Module._bliss_current_tick());
        for (let k = 0; k < 200 && (await page.evaluate(() => Module._bliss_current_tick())) < t + n; k++) await game.frames(page, 2); };
      await game.cmd(page, OPX.UPGRADE, pl, hash('novel-fetch'), 0); await tickOn(3);
      await game.cmd(page, OPX.UPGRADE, pl, hash('novel-fetch'), 1); await tickOn(3);
      const t1 = await teja();
      if (t1 === t0 - 10) r.ok(`Fetch's Quick and Quicker bought (10 teja: ${t0} -> ${t1}); Errands (1 pamor) is next`);
      else r.fail(`Fetch's Quick and Quicker were not bought for 10 teja (${t0} -> ${t1})`);
      let seen = null;
      // BY THE CLOCK, NOT FRAMES (65310a79's three runs: headless frames run at 100+ a second, so 120 x 15 frames was ~11 s;
      // the teaching shows one line at a time for 6.5 s of play, and this test's quick first actions leave 5-6 queued ahead
      // of [U] and the fold -- first_volume, first_call_number, first_teja, first_edge_mark ...): up to 90 s
      const until = Date.now() + 90000;
      while (Date.now() < until && !(seen && seen.u && seen.fold)) { await game.frames(page, 30); await page.waitForTimeout(250); seen = await page.evaluate(() => window.__teach); }
      console.log(`  (teaching after the wait: ${await teachState()})`);
      if (seen && seen.u) r.ok(`the [U] line was shown: "${seen.u.trim()}"`);
      else r.fail('the [U] line never showed (a working known, an upgrade ready and affordable)');
      if (seen && seen.fold) r.ok(`the pamor fold was shown: "${seen.fold.trim()}"`);
      else r.fail('the pamor fold never showed (Errands ready, 1 pamor, none in hand)');
    }

    // ---- THE SOUND PANEL (the director's HUD: Pause > Settings; M is freed): the Ambience bus ----
    await page.keyboard.press('Escape'); await game.frames(page, 6);           // the pause card
    await page.keyboard.press('ArrowDown'); await game.frames(page, 4);        // Resume -> Settings
    await page.keyboard.press('Enter'); await game.frames(page, 6);
    if (await said(/Ambience/, 3)) r.ok('the sound panel opens (Pause > Settings) with an Ambience row'); else r.fail('no sound panel from Pause > Settings');
    for (let i = 0; i < 3; i++) { await page.keyboard.press('ArrowDown'); await game.frames(page, 4); }
    const ambId = (await game.ids(page, ['Sound: Ambience Value']))['Sound: Ambience Value'];
    const pct = () => page.evaluate(e => { const p = Module._bliss_ui_text(e); const m = /(\d+) %/.exec(p ? UTF8ToString(p) : ''); return m ? +m[1] : -1; }, ambId);
    const amb0 = await pct();
    for (let i = 0; i < 3; i++) { await page.keyboard.press('ArrowLeft'); await game.frames(page, 4); }
    await game.frames(page, 10);
    const amb1 = await pct();
    if (amb0 > 0 && amb1 >= 0 && amb1 <= amb0 - 20) r.ok(`Left turns the Ambience bus down (${amb0} % -> ${amb1} %)`);
    else r.fail(`the Ambience bus did not go down (${amb0} % -> ${amb1} %)`);
    // ---- THE SETTINGS on the same menu: gentle possession (per body); no difficulty (fixed at New Game, design ruling 2026-11-28) ----
    const sids = await game.ids(page, ['Setting: Gentle possession Value', 'Setting: Difficulty Value']);
    if (sids['Setting: Difficulty Value'] == null || sids['Setting: Difficulty Value'] < 0) r.ok('Settings has no difficulty row (fixed at New Game)');
    else r.fail('Settings still has a difficulty row');
    const stext = e => page.evaluate(e => { const p = Module._bliss_ui_text(e); return p ? UTF8ToString(p) : ''; }, e);
    await page.keyboard.press('ArrowDown'); await game.frames(page, 4);
    const g0 = await stext(sids['Setting: Gentle possession Value']);
    await page.keyboard.press('ArrowRight'); await game.frames(page, 12);
    const g1 = await stext(sids['Setting: Gentle possession Value']);
    if (g0 === 'Off' && g1 === 'On') r.ok('the menu turns gentle possession on (Off -> On)');
    else r.fail(`gentle possession did not turn on from the menu (${g0} -> ${g1})`);
    await page.keyboard.press('ArrowLeft'); await game.frames(page, 12);
    // the Text speed (NG+'s speed affordance): Auto, then Normal
    const tid = (await game.ids(page, ['Setting: Text Value']))['Setting: Text Value'];
    await page.keyboard.press('ArrowDown'); await game.frames(page, 4);
    const tx0 = await stext(tid);
    await page.keyboard.press('ArrowRight'); await game.frames(page, 4);
    const tx1 = await stext(tid);
    if (tx0 === 'Auto' && tx1 === 'Normal') r.ok('the menu steps the text speed (Auto -> Normal)');
    else r.fail(`the text speed did not step from the menu (${tx0} -> ${tx1})`);
    await page.keyboard.press('ArrowLeft'); await game.frames(page, 4);
    // FOOTSTEPS' OWN LEVEL (the playtest: far too loud): 35 % to start, Left turns it down
    const fid = (await game.ids(page, ['Sound: Footsteps Value']))['Sound: Footsteps Value'];
    await page.keyboard.press('ArrowDown'); await game.frames(page, 4);
    const fs0 = await stext(fid);
    await page.keyboard.press('ArrowLeft'); await game.frames(page, 4);
    const fs1 = await stext(fid);
    if (/^\d+ %$/.test(fs0) && parseInt(fs1) < parseInt(fs0)) r.ok(`the menu turns the footsteps down (${fs0} -> ${fs1})`);
    else r.fail(`the footsteps did not step down from the menu (${fs0} -> ${fs1})`);
    await page.keyboard.press('ArrowRight'); await game.frames(page, 4);
    if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'settings_menu.png') });
    await page.keyboard.press('Escape'); await game.frames(page, 4);           // Settings -> the pause card
    if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'pause_card.png') });
    await page.keyboard.press('Escape'); await game.frames(page, 4);           // the pause card -> play
    // ---- NEVER STUCK IN THE PAUSE CARD (the lead, 12-04: a soak saw it up after four Esc): Esc opens and closes it, every
    //      time, and a click back into the game resumes play ----
    {
        // (its visibility, not the HUD's words: a hidden node keeps its text, and late-join's soak read a closed card as up)
        const pauseId = (await game.ids(page, ['HUD Pause']))['HUD Pause'];
        const cardUp = () => game.shown(page, pauseId);
        const seen = [];
        for (let i = 0; i < 3; i++) {
            await page.keyboard.press('Escape'); await game.frames(page, 4); seen.push(await cardUp());
            await page.keyboard.press('Escape'); await game.frames(page, 4); seen.push(await cardUp());
        }
        if (seen.join() === 'true,false,true,false,true,false') r.ok('Esc opens and closes the pause card, three times over');
        else r.fail(`Esc did not toggle the pause card (up after each press: ${seen.join(' ')})`);
        // A CLICK OFF THE CARD resumes (since b30e202a the card's buttons answer the mouse, design ruling 2026-12-10: the canvas's
        // centre is the Controls button, and a click there opens Controls). Where the card is drawn, from the UI
        const ids2 = await game.ids(page, ['HUD Pause Card', 'HUD Pause Button 0']);
        const rectOf = e => page.evaluate(e => {
            const c = document.querySelector('canvas').getBoundingClientRect();
            return { x: c.left + Module._bliss_ui_rect(e, 0), y: c.top + Module._bliss_ui_rect(e, 1), w: Module._bliss_ui_rect(e, 2), h: Module._bliss_ui_rect(e, 3),
                     cl: c.left, ct: c.top, ch: c.height };
        }, e);
        await page.keyboard.press('Escape'); await game.frames(page, 4);
        const upBefore = await cardUp();
        const card = await rectOf(ids2['HUD Pause Card']);
        const offX = Math.max(card.cl + 20, card.x - 80), offY = card.ct + card.ch / 2;   // left of the card, mid-height
        await page.mouse.click(offX, offY); await game.frames(page, 6);
        const upAfter = await cardUp();
        if (upBefore && !upAfter) r.ok('a click back into the game (off the card) closes the pause card');
        else r.fail(`the click did not resume cleanly (card up before ${upBefore}, after ${upAfter})`);
        // ...and a click on its Resume button does too (a player's own click on the card)
        await page.keyboard.press('Escape'); await game.frames(page, 4);
        const upBefore2 = await cardUp();
        const res = await rectOf(ids2['HUD Pause Button 0']);
        // NOVEL_DIAG=1 (2026-12-14: the data-pack head's Resume click left the card up, twice; integration's did not):
        // everything around the click, in one run -- the hit target, what the engine answered, the rects, focus,
        // hover, pause, the heap -- before, between and after
        const DIAG = !!process.env.NOVEL_DIAG;
        const diagSnap = (label, x, y) => page.evaluate(([label, x, y, b0, card]) => {
            const c = document.querySelector('canvas'), cr = c.getBoundingClientRect();
            const el = document.elementFromPoint(x, y);
            const rect = id => [0, 1, 2, 3].map(k => +Module._bliss_ui_rect(id, k).toFixed(1));
            return { label, x, y, el: el ? el.tagName + '#' + (el.id || '') + '.' + (el.className || '') : null,
                     canvas: [cr.left, cr.top, cr.width, cr.height, c.width, c.height], dpr: devicePixelRatio,
                     b0: rect(b0), card: rect(card), over: Module._bliss_ui_pointer_over(), focus: Module._bliss_ui_focus(),
                     heapMB: Math.round(Module.HEAPU8.length / 1048576), inGame: typeof inGame !== 'undefined' ? inGame : '?',
                     engineReady: typeof engineReady !== 'undefined' ? engineReady : '?',
                     plock: typeof plockHeld === 'function' ? plockHeld() : '?', log: (window.__novelDiag || []).splice(0) };
        }, [label, x, y, ids2['HUD Pause Button 0'], ids2['HUD Pause Card']]);
        if (DIAG) await page.evaluate(() => {
            window.__novelDiag = [];
            const L = (...a) => window.__novelDiag.push(a.join(' '));
            const wrap = n => { const f = Module[n]; if (!f || f.__w) return; Module[n] = (...a) => { const r = f(...a); L(n, a.join(','), '->', r); return r; }; Module[n].__w = 1; };
            wrap('_bliss_ui_pointer_button'); wrap('_bliss_ui_pointer_move'); wrap('_bliss_input_button');
            for (const t of ['pointerdown', 'pointerup', 'pointermove'])
                document.addEventListener(t, e => L('dom', t, e.target.tagName + '#' + (e.target.id || ''), e.offsetX, e.offsetY, 'btn', e.button), true);
        });
        const cx = res.x + res.w / 2, cy = res.y + res.h / 2;
        if (DIAG) console.log('  [diag] ' + JSON.stringify(await diagSnap('before move', cx, cy)));
        await page.mouse.move(cx, cy); await game.frames(page, 4);
        if (DIAG) console.log('  [diag] ' + JSON.stringify(await diagSnap('after move', cx, cy)));
        await page.mouse.down(); await game.frames(page, 2);
        if (DIAG) console.log('  [diag] ' + JSON.stringify(await diagSnap('after down', cx, cy)));
        await page.mouse.up(); await game.frames(page, 6);
        if (DIAG) console.log('  [diag] ' + JSON.stringify(await diagSnap('after up', cx, cy)) + ' card up ' + await cardUp());
        const upAfter2 = await cardUp();
        if (upBefore2 && !upAfter2) r.ok('a click on the card\'s Resume closes it');
        else r.fail(`a click on Resume did not close the card (up before ${upBefore2}, after ${upAfter2})`);
        await page.mouse.move(offX, offY); await game.frames(page, 2);   // (the pointer off the card's rows again)
        // ...and A FAST TAP does too: the press and its release in the same gap between two game frames (a trackpad tap at
        // a low frame cap, or a slow machine). Both are sent in one script turn, so no frame can run between them; the card
        // must still close (a press seen only as it is held is lost)
        await page.keyboard.press('Escape'); await game.frames(page, 4);
        const upBefore3 = await cardUp();
        const res3 = await rectOf(ids2['HUD Pause Button 0']);
        await page.mouse.move(res3.x + res3.w / 2, res3.y + res3.h / 2); await game.frames(page, 4);
        await page.waitForTimeout(250);                          // (the game takes two clicks within 150 ms as one: a quick machine got here sooner)
        // (to #overlay, the canvas the page listens on: the first canvas, #glcanvas, is under it and hears nothing. What the
        //  engine was told is counted, and whether a frame ran meanwhile, so a tap that never arrived is not called a lost one)
        const told = await page.evaluate(([x, y]) => {
            const c = document.getElementById('overlay'), told = [], button = Module._bliss_ui_pointer_button;
            const f0 = Module._bliss_frame_number();
            Module._bliss_ui_pointer_button = (...a) => { const took = button(...a); told.push([a[0], took]); return took; };
            const at = { clientX: x, clientY: y, button: 0, buttons: 1, pointerId: 1, pointerType: 'mouse', bubbles: true, cancelable: true };
            c.dispatchEvent(new PointerEvent('pointerdown', at));
            c.dispatchEvent(new PointerEvent('pointerup', { ...at, buttons: 0 }));
            Module._bliss_ui_pointer_button = button;
            return { told, frames: Module._bliss_frame_number() - f0 };
        }, [res3.x + res3.w / 2, res3.y + res3.h / 2]);
        await game.frames(page, 6);
        const upAfter3 = await cardUp();
        const arrived = told.told.length === 2 && told.told[0][0] === 1 && told.told[0][1] && told.told[1][0] === 0 && told.frames === 0;
        if (!arrived) r.fail(`the test's tap did not reach the Resume button within one frame (${JSON.stringify(told)})`);
        if (upBefore3 && !upAfter3) r.ok('a fast tap on Resume (press and release within one frame) closes the card');
        else r.fail(`a fast tap on Resume was lost (card up before ${upBefore3}, after ${upAfter3})`);
        if (upAfter3) { await page.keyboard.press('Escape'); await game.frames(page, 4); }   // (closed, for the steps after)
        await page.mouse.move(offX, offY); await game.frames(page, 2);
    }
    // ENTER SKIPS the message on screen: H here, with nothing waiting on a hint in the Vestibule's doorway, says so (the
    // difficulty's own line is gone: fixed at New Game, design ruling 2026-11-28)
    await page.keyboard.press('h'); await game.frames(page, 8);
    // (any of H's lines, journal.hint.*: where the keeper stands decides which -- Novel awake now leaves the keeper by the
    //  bedroom's own puzzles)
    const HINT_LINE = /waits on a hint|rests on|Marked:|No hints|Marking the book|holds what this one needs|costs \d+ teja|Nothing more to note|noted in the Commonplace/;
    const msgUp = HINT_LINE.test(await hudText());
    await page.keyboard.press('Enter'); await game.frames(page, 4);
    const msgGone = !HINT_LINE.test(await hudText());
    if (msgUp && msgGone) r.ok('Enter skips the message on screen');
    else r.fail(`Enter did not skip the message (shown ${msgUp}, gone ${msgGone})`);
    // THE RUN PANEL (L): the categories this run plays for, its progress and its splits
    await page.keyboard.press('KeyL'); await game.frames(page, 6);
    const runText = await hudText();
    if (/The [Rr]un/.test(runText) && /Any%/.test(runText) && /books/.test(runText) && /Splits/.test(runText)) r.ok('L opens the run panel (categories, progress, splits)');
    else r.fail('no run panel on L');
    if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'run_panel.png') });
    await page.keyboard.press('KeyL'); await game.frames(page, 4);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(`e2e_novel: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
