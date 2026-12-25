// THE ROOM AROUND THE PLAYER IS THERE WHEN THE TITLE GOES, in every direction (not only ahead): each thing in it has its mesh and
// its basic colour texture. Without that a room shows as plain beige shapes until its textures come.
//
// An exported bundle, as a player downloads it, from a static host that sends whole packs (no HTTP Range), in headless
// MICROSOFT EDGE with ?nolock=1. Each way in, at each speed, starts with nothing in the browser's cache and is pressed as soon
// as the title shows:
//   new        New Game, Normal
//   continue   a game played a little and saved in the first room
//   elsewhere  a save made in another room (tests/fixtures/saves, brought in by the title's import, then saved again)
//   stalled    New Game, and from that press on the host answers no new request: the title still goes, once nothing new has come
//              for 8 s and before 32 s; then the host answers again, and all of it comes
//   door       (asked for by name; needs an export of a build that is not MM_PUBLIC_BUILD, for the command that puts a keeper at
//              a door) the save in another room gone on from, then through a door into a room never visited: the screen stays
//              black until that room is in, 4 s at the most; then back through it, where a room that is in hardly waits
// For each of the first three:
//   * the row pressed says "Loading", with a percentage that only climbs;
//   * ON THE FIRST FRAME WITHOUT THE TITLE nothing the drawn rooms want lacks its mesh or its base texture. The page's own
//     loader is asked (what it wants now, at the first priority), with no look at where the camera points;
//   * the player turns all the way round at once, eight pictures, and again when everything has had time to come: the two
//     rounds are in --shots side by side by name, for the eye, with how alike each pair is in fine detail;
//   * one more picture, the first way again a few seconds on (c_soon): how far the finer maps have come;
//   * how long the title held, what it took off the network (bytes, whole packs), and when the last base texture and the last
//     finer map came are printed.
//
//   node tests/e2e_title_room.js --bundle <an exported bundle> [--ways new,continue,elsewhere,stalled,door] [--mbps 0,50,25] [--shots <dir>]
//     --mbps: megabits a second, with 40 ms of latency; 0 is as fast as it goes. (stalled runs once, at the last speed given)
'use strict';
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const L = require('./lib/e2e_game.js');
const { startStaticServer } = require('../bliss/tools/static_server.js');
const { game } = L;

const BUNDLE = path.resolve(L.arg('bundle', path.join(L.ROOT, 'build', 'web-export', 'bundle')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'title_room')));
const WAYS = L.arg('ways', 'new,continue,elsewhere,stalled').split(',').filter(Boolean);
const SPEEDS = L.arg('mbps', '0,50,25').split(',').map(Number);
const SAVE = path.join(L.ROOT, 'tests', 'fixtures', 'saves', 'c30031db-40-chandlery.sav'), SAVE_VERSION = 2;
const EDGE = L.edge();
const r = L.reporter();
const MB = b => (b / 1e6).toFixed(1) + ' MB';

// a world save as the file a player exports: the game's header (src/logic/save_version.h) in the engine's container
// (bliss/engine/core/save_file.h: stored, its CRC last)
function exported(world, version) {
  const name = JSON.parse(fs.readFileSync(path.join(L.ROOT, 'project', 'project.json'), 'utf8')).name || L.PROJECT;
  const body = Buffer.concat([Buffer.from(`MMSAVE 1\nversion ${version}\nscene slice\nnote 1|Autumn\n\n`), world]);
  const str = s => { const b = Buffer.from(s), n = Buffer.alloc(2); n.writeUInt16LE(b.length); return Buffer.concat([n, b]); };
  const head = Buffer.alloc(24);
  head.write('BSV1', 0, 'latin1'); head.writeUInt16LE(1, 4); head.writeUInt32LE(body.length, 16); head.writeUInt32LE(body.length, 20);
  const file = Buffer.concat([head, str(name), str('a test save'), body]), crc = Buffer.alloc(4);
  crc.writeUInt32LE(zlib.crc32 ? zlib.crc32(file) : crc32(file));
  return Buffer.concat([file, crc]);
}
function crc32(b) { let c = ~0; for (const x of b) { c ^= x; for (let k = 0; k < 8; k++) c = c >>> 1 ^ (c & 1 ? 0xEDB88320 : 0); } return ~c >>> 0; }

// IN THE PAGE: a menu's node by its name, or -1. From the UI's own list, which a public build has too (game.ids needs a hook it
// leaves out); looked up again when the number it had is no longer that node's: a load gives the nodes new ones
const NODES = () => {
  const had = {}, name = e => UTF8ToString(Module._bliss_object_name(e));
  window.__node = n => {
    if (had[n] !== undefined && name(had[n]) === n) return had[n];
    delete had[n];
    for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0; i++) if (name(e) === n) return had[n] = e;
    return -1;
  };
  window.__shown = n => {
    const e = window.__node(n);
    if (e < 0) return false;
    for (let k = e; k > 0 && k !== 0xFFFFFFFF; k = Module._bliss_ui_parent(k)) if (Module._bliss_ui_get(k, 0) < 0.5) return false;
    return true;
  };
};

// IN THE PAGE: what the drawn rooms want and do not have yet. What has failed for good, or is in no index, is not counted
const WATCH = () => {
  const failed = k => { const s = STREAM.state.get(k); return !!(s && s.failed); };
  const lacksBase = name => {
    if (!STREAM.mats.has(name)) return false;
    if (!STREAM.defs.has(name)) return !failed('0:' + name);
    return !!BlissWebGPU.material(name) && !BlissWebGPU.materialBaseIn(name);
  };
  const missing = () => {
    const mesh = [], base = []; let wanted = 0, fine = 0;
    const advanced = typeof BlissLighting !== 'undefined' && BlissLighting.model === 'advanced';
    for (const w of streamWants()) {
      if (w.prio !== 0 || w.kind > 1) continue;
      wanted++;
      if (w.kind === 1) {
        const m = meshIds[w.name] === undefined ? null : GL.meshes[meshIds[w.name]];
        if ((!m || !m.vb || m.pendingUpload) && STREAM.known.has(w.name) && !failed('1:' + w.name)) mesh.push(w.name);
      } else if (advanced) {
        const d = STREAM.defs.get(w.name), also = d && Array.isArray(d.regions) ? d.regions.slice(0, 2).filter(x => typeof x === 'string') : [];
        if (lacksBase(w.name) || also.some(lacksBase)) base.push(w.name);
        if (STREAM.mats.has(w.name) && !failed('0:' + w.name) && !BlissWebGPU.materialReady(w.name)) fine++;          // (a finer map of it still to come)
      }
    }
    return { wanted, mesh, base, fine, advanced };
  };
  const W = window.__room = { gone: 0, lost: 0, first: null, line: [], says: [], back: false, missing };
  const row = window.__row;
  let last = 0;
  const f = () => {
    // (a frame with no node of that name, in the middle of a load, says nothing of the title)
    const now = performance.now(), there = window.__node('Title') >= 0, up = there && window.__shown('Title');
    if (!there) W.lost++;
    if (up && W.gone) W.back = true;
    const world = Module._bliss_view_world ? Module._bliss_view_world() : 0;
    // (gone only when hidden in two samples running, in one world: a load rebuilds the house between frames, its title node
    //  hidden until the game's next frame shows it again, and no frame is drawn so)
    if (there && !up && !W.gone) {
      if (W.cand && W.cand.world === world) { W.gone = W.cand.at; W.first = W.cand.first; W.packs = W.cand.packs; }
      else W.cand = { at: now, world, first: missing(), packs: window.BLISS_STATIC_STATS ? BLISS_STATIC_STATS.wholePacks : -1 };
    } else if (!W.gone) W.cand = null;
    if (up && !W.gone) {
      const e = window.__node(row + ' Note'), p = e < 0 ? 0 : Module._bliss_ui_text(e), t = p ? UTF8ToString(p) : '';
      if (/Loading/.test(t) && W.says[W.says.length - 1] !== t) W.says.push(t);
    }
    if (now - last > 200 && W.line.length < 600) { last = now; const m = missing(); W.line.push([Math.round(now), m.mesh.length, m.base.length, m.fine]); }
    requestAnimationFrame(f);
  };
  requestAnimationFrame(f);
};

(async () => {
  if (!fs.existsSync(path.join(BUNDLE, 'data'))) throw new Error(`no exported bundle in ${BUNDLE} (bliss/tools/export_static.js)`);
  fs.mkdirSync(SHOTS, { recursive: true });
  const entry = fs.existsSync(path.join(BUNDLE, 'play.html')) ? 'play.html' : 'index.html';
  const srv = await startStaticServer({ root: BUNDLE, port: 0, range: false });
  const browser = await L.launch(EDGE);

  const run = async (way, mbps) => {
    const tag = `${way}, ${mbps ? mbps + ' Mbps' : 'full speed'}`, file = `${way}_${mbps || 'full'}`;
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });
    await ctx.addInitScript(NODES);
    // (the first-visit notice, seen: its keys are the title's until Continue, and this run times the title's own presses)
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.notice.seen', '1'); } catch (e) {} });
    const H = await ctx.newPage();
    H.on('pageerror', e => r.fail(`${tag}: page error: ${e.message}`));
    H.on('console', m => { if (m.type() === 'error') r.fail(`${tag}: console error: ${m.text().slice(0, 240)}`); });
    H.on('response', q => { if (q.status() >= 400) r.fail(`${tag}: HTTP ${q.status()}: ${q.url()}`); });
    H.on('filechooser', () => {});                                    // (pickers are intercepted from the first one on)
    const cdp = await ctx.newCDPSession(H);
    let came = 0;                                                     // bytes the browser has received, as they come
    cdp.on('Network.dataReceived', e => { came += e.encodedDataLength || 0; });
    await cdp.send('Network.enable');
    try {
      const shown = n => H.evaluate(n => window.__shown(n), n);
      const until = async (f, frames) => { for (let k = 0; k < frames; k += 2) { if (await f()) return true; await game.frames(H, 2); } return false; };
      const titleUp = async () => {
        await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000, polling: 50 });
        if (!(await until(() => shown('Title'), 3600))) throw new Error('the title never showed' +
          await H.evaluate(() => window.__node('Title') < 0 ? ' (no node of that name)' : ' (its node is there, hidden)'));
      };
      const press = async n => {
        const at = await H.evaluate(n => { const e = window.__node(n), c = document.querySelector('canvas').getBoundingClientRect(), q = k => Module._bliss_ui_rect(e, k);
          return e < 0 ? null : [c.left + q(0) + q(2) / 2, c.top + q(1) + q(3) / 2]; }, n);
        if (!at) throw new Error('no node named ' + n);
        const [x, y] = at;
        await H.mouse.move(x, y); await game.frames(H, 2);
        await H.mouse.down(); await game.frames(H, 1); await H.mouse.up();
      };
      const begin = async () => {                                     // New Game, Normal: the press that begins it last
        await press('Title Row 1');
        if (!(await until(() => shown('Title Card'), 120))) throw new Error('the difficulty card never showed');
        await H.keyboard.press('Enter');
      };
      const url = `${srv.url}${entry}?nolock=1`;

      // ---- a save to go on from, made at full speed ----
      const fresh = way === 'new' || way === 'stalled';
      if (!fresh) {
        await H.goto(url); await titleUp(); await game.frames(H, 60);
        if (way === 'continue') await begin();
        else {
          const pick = H.waitForEvent('filechooser', { timeout: 30000 });
          await H.keyboard.press('KeyI');
          await (await pick).setFiles({ name: 'elsewhere.bsave', mimeType: 'application/octet-stream', buffer: exported(fs.readFileSync(SAVE), SAVE_VERSION) });
        }
        if (!(await until(async () => !(await shown('Title')), 1800))) throw new Error('the game to be saved never began');
        await H.waitForTimeout(4000);
        // (a card that came up with the game, as an older save's prompts do, takes an Escape first: press until Pause is up)
        let paused = false;
        for (let k = 0; k < 6 && !paused; k++) { await H.keyboard.press('Escape'); paused = await until(() => shown('HUD Pause Card'), 60); }
        if (!paused) throw new Error('no pause card after six presses of Escape');
        await press('HUD Pause Button 3');
        if (!(await until(() => shown('Title'), 300))) throw new Error('Save and quit did not come back to the title');
        await H.waitForTimeout(2500);                                 // (the browser's storage)
        await H.goto('about:blank');
      }

      // ---- nothing cached, the player's network, and the press as soon as the title is up ----
      await cdp.send('Network.clearBrowserCache');
      if (mbps) await cdp.send('Network.emulateNetworkConditions', { offline: false, latency: 40, downloadThroughput: mbps * 125000, uploadThroughput: mbps * 125000 });
      const bytes0 = came;
      let holds = way === 'stalled' ? [] : null;                       // the host stalled: the requests it has not answered
      // (stalled: from the page's first request the host answers only the packs that hold the boot's own files: the engine, the
      //  game's data, the index, the start scene, the fonts. The start room is read at boot now (196), so a later stall found it whole)
      const bootPacks = new Set();
      if (way === 'stalled') {
        const dirf = fs.readdirSync(path.join(BUNDLE, 'data')).find(f => /^dir-.*\.json$/.test(f));
        const dir = JSON.parse(fs.readFileSync(path.join(BUNDLE, 'data', dirf), 'utf8'));
        const boot = f => f === 'bliss.wasm' || f === 'game_data.bdp' || f === 'published/index.json' || /^published\/[^/]*\.bsb$/.test(f) || f.startsWith('published/fonts/');
        for (const [f, m] of Object.entries(dir.files)) if (boot(f)) bootPacks.add(dir.packs[m[0]].split('/').pop());
        await H.route('**/data/*.pack', q => { if (holds && !bootPacks.has(q.request().url().split('/').pop().split('?')[0])) holds.push(q); else q.continue(); });
      }
      await H.goto(url); await titleUp();
      const backend = await H.evaluate(() => GL.backend);
      if (backend !== 'webgpu') throw new Error(`the renderer is ${backend}: its textures do not stream, so this proves nothing`);
      await H.evaluate(n => { window.__row = n; }, fresh ? 'Title Row 1' : 'Title Row 0');
      await H.evaluate(WATCH);
      const titleAt = await H.evaluate(() => performance.now());
      if (fresh) await begin(); else await press('Title Row 0');
      const pressedAt = await H.evaluate(() => performance.now());
      await H.waitForFunction(() => window.__room.gone > 0, null, { timeout: 90000, polling: 'raf' }).catch(async () => {
        throw new Error(`the title never went (${await H.evaluate(() => window.__room.lost)} frames had no node of that name)`); });
      const bytes1 = came;
      if (way === 'stalled') {
        const s = await H.evaluate(() => { const W = window.__room, l = W.line.filter(x => x[0] <= W.gone); let at = l.length ? l[0][0] : 0;
          for (let k = 1; k < l.length; k++) if (l[k][1] !== l[k - 1][1] || l[k][2] !== l[k - 1][2]) at = l[k][0];
          return { left: W.first.mesh.length + W.first.base.length, quiet: W.gone - at, says: W.says }; });
        const held = await H.evaluate(p => window.__room.gone - p, pressedAt);
        if (!s.left) r.fail(`${tag}: everything had come before the host stalled, so this proves nothing`);
        else if (held > 32000 || s.quiet < 7000) r.fail(`${tag}: the title went ${Math.round(held)} ms after the press, ${Math.round(s.quiet)} ms after the last thing came, want 8 s of nothing new, 32 s at most`);
        else r.ok(`${tag}: with ${s.left} things still missing the title went ${Math.round(held)} ms after the press, ${Math.round(s.quiet)} ms after the last of them came`);
        const back = holds; holds = null;
        for (const q of back) q.continue().catch(() => {});
        await H.waitForFunction(() => { const m = window.__room.missing(); return !m.mesh.length && !m.base.length; }, null, { timeout: 120000, polling: 250 })
          .then(() => r.ok(`${tag}: the host answers again, and all of it comes`), async () => r.fail(`${tag}: the host answers again, still missing: ` + await H.evaluate(() => { const m = window.__room.missing(); return m.mesh.concat(m.base).slice(0, 6).join(', '); })));
        return;
      }

      // ---- through a door ----
      if (way === 'door') {
        const ids = await game.ids(H, ['Librarian', 'Bindery Back Door', 'Chandlery Door']), body = ids.Librarian;
        if (body === undefined || ids['Bindery Back Door'] === undefined || ids['Chandlery Door'] === undefined) throw new Error('no keeper, or no such door, in the scene');
        // the black: the HUD's one full-screen panel that is black
        const found = await H.evaluate(() => {
          for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0; i++) {
            const g = k => Module._bliss_ui_get(e, k);
            if (UTF8ToString(Module._bliss_object_name(e)) === 'Panel' && g(2) === 0 && g(3) === 0 && g(4) === 1 && g(5) === 1 && !g(12) && !g(13) && !g(14)) { window.__black = e; return true; }
          }
          return false;
        });
        if (!found) throw new Error("no full-screen black panel: the HUD's fade has another shape now");
        await H.waitForFunction(() => { const m = window.__room.missing(); return !m.mesh.length && !m.base.length; }, null, { timeout: 90000, polling: 250 });
        const through = async (door, name, middle) => {                  // middle: the x of the room stood in
          const at = await game.where(H, ids[door]);
          await game.standBy(H, body, ids[door], [middle, 0, at[2]]);
          const near = await game.where(H, body);
          if (Math.hypot(near[0] - at[0], near[2] - at[2]) > 1.4) throw new Error(`the keeper is not at the ${door}: a public build refuses the command, so this proves nothing`);
          await H.evaluate(() => {
            const D = window.__door = { from: 0, up: 0, missing: null };
            const f = () => {
              const now = performance.now(), a = Module._bliss_ui_get(window.__black, 15);
              if (!D.from && a >= 1) D.from = now;
              if (D.from && !D.up && a < 1) { D.up = now; D.missing = window.__room.missing(); }
              if (!D.up) requestAnimationFrame(f);
            };
            requestAnimationFrame(f);
          });
          await game.cmd(H, L.OP.GRAB, body, ids[door]);
          await H.waitForFunction(() => window.__door.up > 0, null, { timeout: 30000, polling: 'raf' })
            .catch(() => { throw new Error(`through the ${door}: the screen never went black, or never came up`); });
          await H.screenshot({ path: path.join(SHOTS, `${file}_${name}_as_it_lifts.png`) });
          const to = await game.where(H, body);
          if (Math.hypot(to[0] - at[0], to[2] - at[2]) < 50) throw new Error(`the keeper did not go through the ${door}`);
          return H.evaluate(() => { const D = window.__door; return { black: D.up - D.from, ...D.missing }; });
        };
        const went = await through('Bindery Back Door', 'first_visit', 1250), left = went.mesh.length + went.base.length;
        const what = `through a door into a room not visited before: black ${Math.round(went.black)} ms, ${left} of ${went.wanted} things missing as it lifts`;
        if (went.black > 4600) r.fail(`${tag}: ${what}; 4 s is the most`);
        else if (left && went.black < 3900) r.fail(`${tag}: ${what}: it lifted too soon (${went.mesh.concat(went.base).slice(0, 6).join(', ')})`);
        else if (left && !mbps) r.fail(`${tag}: ${what}, at full speed`);
        else r.ok(`${tag}: ${what}${left ? ' (the wait was given up: this line is too slow for it)' : ''}`);
        await H.waitForFunction(() => { const m = window.__room.missing(); return !m.mesh.length && !m.base.length; }, null, { timeout: 90000, polling: 250 });
        await H.waitForTimeout(2000);
        await H.screenshot({ path: path.join(SHOTS, `${file}_first_visit_settled.png`) });
        const back = await through('Chandlery Door', 'back', 500);
        if (back.black < 400 && !back.mesh.length && !back.base.length) r.ok(`${tag}: back into the room just left: black ${Math.round(back.black)} ms`);
        else r.fail(`${tag}: back into the room just left: black ${Math.round(back.black)} ms, ${back.mesh.length + back.base.length} things missing`);
        return;
      }

      // ---- all the way round, at once; then the same again when all has come ----
      const heading = () => H.evaluate(() => { const b = Module._bliss_camera_basis() >> 2, F = Module.HEAPF32; return Math.atan2(F[b + 6], F[b + 8]); });
      const wrap = a => Math.atan2(Math.sin(a), Math.cos(a));
      let perRad = 1 / 0.0035;                                        // CSS pixels a radian (measured as it turns)
      const drag = async px => {                                      // the right button held and the mouse moved: the game's own look
        while (Math.abs(px) > 2) {
          const d = Math.max(-900, Math.min(900, px));
          await H.mouse.move(640 - d / 2, 500); await H.mouse.down({ button: 'right' }); await game.frames(H, 1);
          await H.mouse.move(640 + d / 2, 500, { steps: 2 }); await game.frames(H, 1); await H.mouse.up({ button: 'right' });
          px -= d;
        }
        await game.frames(H, 1);
      };
      const hook = await H.evaluate(() => typeof Module._mm_debug_look === 'function');   // (not in a public build)
      const face = async goal => {                                    // turned to a heading, the view measured and put right
        if (hook) {                                                   // (the camera's yaw is the look's: the basis is (sin y, 0, cos y))
          await H.evaluate(g => Module._mm_debug_look(Math.round(Math.atan2(Math.sin(g), Math.cos(g)) * 1000), 0), goal);
          await game.frames(H, 3);
          return;
        }
        for (let t = 0; t < 6; t++) {
          const was = await heading(), off = wrap(was - goal), px = off * perRad;
          if (Math.abs(off) < 0.03) break;
          await drag(px); await game.frames(H, 3);
          const moved = wrap(was - (await heading()));
          if (Math.abs(moved) > 0.05 && Math.sign(moved) === Math.sign(px)) perRad = Math.max(50, Math.min(2000, px / moved));
        }
      };
      const from = await heading();
      const round = async (name) => {
        const shots = [], at = [];
        for (let k = 0; k < 8; k++) {
          const goal = from - k * Math.PI / 4;
          await face(goal);
          at.push(wrap((await heading()) - goal));
          shots.push(await H.screenshot({ path: path.join(SHOTS, `${file}_${k * 45}_${name}.png`) }));
        }
        return { shots, off: Math.max(...at.map(Math.abs)) };
      };
      const t0 = Date.now(), a = await round('a_at_once'), took = Date.now() - t0;
      await face(from);
      const soon = await H.evaluate(() => performance.now() - window.__room.gone);
      await H.screenshot({ path: path.join(SHOTS, `${file}_0_c_soon.png`) });
      await H.waitForFunction(() => { const m = window.__room.missing(); return !m.mesh.length && !m.base.length; }, null, { timeout: 90000, polling: 250 }).catch(() => {});
      await H.waitForTimeout(8000);
      const b = await round('b_settled');
      if (Math.max(a.off, b.off) < 0.1) r.ok(`${tag}: turned all the way round in ${(took / 1000).toFixed(1)} s`);
      else r.fail(`${tag}: the view did not turn as asked (${Math.max(a.off, b.off).toFixed(2)} rad off): the pictures do not show the room all round`);

      // ---- what was there ----
      const w = await H.evaluate(() => { const W = window.__room; return { gone: W.gone, packs: W.packs, first: W.first, line: W.line, says: W.says, back: W.back, now: W.missing() }; });
      const m = w.first, late = w.line.filter(x => x[1] || x[2]).pop(), fine = w.line.filter(x => x[3]).pop();
      const list = v => v.slice(0, 6).join(', ') + (v.length > 6 ? ', ...' : '');
      console.log(`  (${tag}: the title up at ${Math.round(titleAt)} ms, held ${Math.round(w.gone - pressedAt)} ms after the press; ${MB(bytes1 - bytes0)} received by then, ${w.packs} whole packs asked for;` +
                  ` ${late && late[0] > w.gone ? `the last of it in ${((late[0] - w.gone) / 1000).toFixed(1)} s after the title went` : 'all in before the title went'};` +
                  ` finer maps: ${m.fine} materials still waiting as it went, the last in ${fine && fine[0] > w.gone ? `${((fine[0] - w.gone) / 1000).toFixed(1)} s after` : 'before'}; c_soon at ${(soon / 1000).toFixed(1)} s)`);
      if (!m.advanced) r.fail(`${tag}: the simple lighting model: its materials are not looked at, so this proves nothing`);
      if (m.wanted < 50) r.fail(`${tag}: the rooms want only ${m.wanted} things: the list was not ready, so this proves nothing`);
      else if (!m.mesh.length && !m.base.length) r.ok(`${tag}: all ${m.wanted} things the room wants are there as the title goes`);
      else r.fail(`${tag}: as the title goes, of ${m.wanted} things the room wants ${m.base.length} have no base texture (${list(m.base)}) and ${m.mesh.length} no mesh (${list(m.mesh)})`);
      const pct = w.says.map(t => /(\d+)%/.exec(t)).filter(Boolean).map(x => +x[1]);
      console.log(`  (${tag}: the row said ${w.says.slice(0, 3).concat(w.says.length > 3 ? ['...', w.says[w.says.length - 1]] : []).map(t => `"${t}"`).join(' ') || 'nothing'})`);
      if (pct.some((p, i) => i && p < pct[i - 1])) r.fail(`${tag}: the percentage went back: ${pct.join(' ')}`);
      if (w.gone - pressedAt > 1000 && !pct.length) r.fail(`${tag}: the title held over a second and the row gave no percentage`);
      if (w.back) r.fail(`${tag}: the title came back`);
      if (w.now.mesh.length || w.now.base.length) r.fail(`${tag}: still missing at the end: ${list(w.now.mesh.concat(w.now.base))}`);
      // (the eye adapts to the light meanwhile: each point against its neighbours in proportion, as in e2e_continue_quick.js)
      const like = [];
      for (let k = 0; k < 8; k++) like.push(await H.evaluate(async ([a, b]) => {
        const W = 128, T = 52, read = async s => {
          const im = await createImageBitmap(await (await fetch('data:image/png;base64,' + s)).blob(), { resizeWidth: 160, resizeHeight: 90, resizeQuality: 'high' });
          const g = new OffscreenCanvas(160, 90).getContext('2d'); g.drawImage(im, 0, 0);
          const d = g.getImageData(16, 34, W, T).data, l = [], o = [];
          for (let i = 0; i < d.length; i += 4) l.push(0.299 * d[i] + 0.587 * d[i + 1] + 0.114 * d[i + 2]);
          for (let y = 1; y < T - 1; y++) for (let x = 1; x < W - 1; x++) { const q = y * W + x, n = (l[q - 1] + l[q + 1] + l[q - W] + l[q + W]) / 4; o.push((l[q] - n) / (n + 12)); }
          return o; };
        const p = await read(a), q = await read(b), mean = v => v.reduce((x, y) => x + y, 0) / v.length, mp = mean(p), mq = mean(q);
        let pq = 0, pp = 0, qq = 0; for (let i = 0; i < p.length; i++) { const x = p[i] - mp, y = q[i] - mq; pq += x * y; pp += x * x; qq += y * y; }
        return +(pq / (Math.sqrt(pp * qq) || 1)).toFixed(2);
      }, [a.shots[k].toString('base64'), b.shots[k].toString('base64')]));
      console.log(`  (${tag}: how alike the two rounds are, every 45 degrees: ${like.join(' ')})`);
    } catch (e) {
      r.fail(`${tag}: the run stopped: ${e && e.stack || e}`);
    } finally { await ctx.close(); }
  };

  try { for (const way of WAYS) for (const s of way === 'stalled' ? SPEEDS.slice(-1) : SPEEDS) await run(way, s); }
  finally { await browser.close(); await srv.close(); }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
