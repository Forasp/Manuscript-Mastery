// E2E: SAVES THAT SURVIVE (2026-11-28; docs/saves.md), in Edge — the player shell's IndexedDB.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_saves.js     (a -DBLISS_TEST_FIXTURES=ON build)
//
// A scratch copy of `sample` with its own scene: a Crate the test moves (a move is a change
// world_serialize keeps), the fixture's TestSave (a save-and-quit screen on keys: tests/fixtures/
// game) and a button. Against the real IndexedDB of a real page:
//   1. a save lands as saves/slot1.bsv, no .tmp left; a second keeps the first as the .bak; a load
//      puts the Crate back where it was saved;
//   2. A RELOAD IN THE MIDDLE OF A SAVE — before anything reached storage (the flush held): the old
//      save loads; between the .tmp landing and the swap (one flush allowed): the next boot
//      finishes the swap, the NEW save loads and says it was recovered; with no hold at all, a
//      reload the instant after the save: whichever save is there is whole;
//   3. a full store (IndexedDB failing with QuotaExceededError): status -1 and the sentence, the
//      stored save untouched; when the store frees up the retry completes it;
//   4. a damaged save in IndexedDB: the load falls back to the one before, and says so;
//   5. export: a download "my_save.bsave" that is a save file; import: the file chooser takes it
//      into slot2, and a file that is not a save is refused with a reason;
//   6. the autosave is its own slot; the slot list counts them;
//   7. the player's UI scale: the button grows 1.5x, kept across a reload, back to 1;
//   8. THE FULL HOUSE'S SIZE: a 1.6 MB save-shaped payload (the 41k-object house saves 0.7–1.1 MB;
//      47k+ objects and a long game, more) through the same write-verify-swap into the real
//      IndexedDB, timed; a reload reads it back byte for byte; the packed file's size.
// Every wait is on a condition, never on a clock.
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'saves');
process.on('exit', () => scratch.cleanup());
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
fs.writeFileSync(path.join(scratch.dir, 'scenes', 'saves.bscene'), `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Saves" speed_milli="1000">
  <o name="Saver" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="TestSave" enabled="1000"/>
  </o>
  <o name="Crate" pos="1000 0 0" rot="0 0 0 1000" scale="1000">
    <c n="SpriteRenderer" sprite="tile" tint_r="1000" tint_g="1000" tint_b="1000" size="40000" visible="1000" world_size="0" order="0" tile="0" disc="0" rim="0" rim_r="0" rim_g="0" rim_b="0" aspect="0"/>
  </o>
  <o name="Canvas" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="Canvas" ref_w="1600000" ref_h="900000" scale_mode="0"/>
    <c n="RectTransform" visible="1000" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="1000" anchor_max_y="1000" offset_l="0" offset_t="0" offset_r="0" offset_b="0" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>
    <o name="Btn" pos="0 0 0" rot="0 0 0 1000" scale="1000">
      <c n="RectTransform" visible="1000" interactive="1000" anchor_min_x="0" anchor_min_y="0" anchor_max_x="0" anchor_max_y="0" offset_l="40000" offset_t="40000" offset_r="-200000" offset_b="-100000" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>
      <c n="UiImage" bg_r="50" bg_g="90" bg_b="160" bg_a="850" border_r="230" border_g="360" border_b="580" border_a="1000" border_w="1000" radius="3000" sprite="" img_fit="0" img_r="1000" img_g="1000" img_b="1000" img_a="1000"/>
      <c n="UiText" text="Save" fg_r="810" fg_g="890" fg_b="1000" fg_a="1000" text_size="20000" align="1000" text_weight="400000"/>
      <c n="UiButton" event="saves.btn"/>
    </o>
  </o>
</scene>
`);
pj.scenes.push('saves.bscene');
pj.default_scene = 'saves.bscene';
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

(async () => {
  const ok = m => console.log('  ok — ' + m);
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); await browser.close().catch(() => {}); process.exit(1); };
  const ctx = await browser.newContext({ viewport: { width: 1200, height: 760 }, acceptDownloads: true });
  await login(ctx.request);
  const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: scratch.name } });
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300));
  ok(`published ${scratch.name}: a Crate, a save screen (TestSave), a button`);

  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const until = async (fn, arg, what, timeout = 20000) => {
    try { await page.waitForFunction(fn, arg, { timeout, polling: 40 }); }
    catch (e) {
      const st = await page.evaluate(() => { try { return { s1: Module.ccall('bliss_save_status', 'number', ['string'], ['slot1']),
        err: UTF8ToString(Module.ccall('bliss_save_error', 'number', ['string'], ['slot1'])), store: Module._bliss_store_status(),
        des: Module._bliss_deserialize_status(), x: window.__x ? __x() : null, ser: Module._bliss_serial_error ? UTF8ToString(Module._bliss_serial_error()) : null,
        scene: Module._bliss_scene_name ? UTF8ToString(Module._bliss_scene_name()) : null }; } catch (e) { return String(e); } }).catch(() => null);
      await fail(`${what}: ${e.message.split('\n')[0]} — ${JSON.stringify(st)}`);
    }
  };
  const helpers = () => page.evaluate(() => {
    window.__crate = () => { for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Crate') return e; return -1; };
    window.__btnE = () => { for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Btn') return e; return -1; };
    window.__x = () => Module._bliss_object_get_pos_milli(__crate(), 0);
    window.__setX = x => Module._bliss_object_set_pos_milli(__crate(), x, 0, 0);
    window.__st = s => Module.ccall('bliss_save_status', 'number', ['string'], [s]);
    window.__err = s => UTF8ToString(Module.ccall('bliss_save_error', 'number', ['string'], [s]));
    window.__rec = s => Module.ccall('bliss_save_recovered', 'number', ['string'], [s]);
    // what IndexedDB holds for this page: { name: Uint8Array }
    window.__idb = () => new Promise((ok, bad) => {
      const r = indexedDB.open('bliss_files', 1);
      r.onupgradeneeded = () => r.result.createObjectStore('files');
      r.onerror = () => bad(r.error);
      r.onsuccess = () => {
        const out = {}, tx = r.result.transaction('files', 'readonly'), c = tx.objectStore('files').openCursor();
        c.onsuccess = () => { const k = c.result; if (!k) return; const key = String(k.key);
          if (key.startsWith(location.pathname + '|')) out[key.slice(location.pathname.length + 1)] = new Uint8Array(k.value); k.continue(); };
        tx.oncomplete = () => { r.result.close(); ok(out); };
      };
    });
    window.__idbNames = async () => Object.keys(await __idb()).sort().join(',');
    window.__idbPut = (name, u8) => new Promise(ok => { const r = indexedDB.open('bliss_files', 1);
      r.onsuccess = () => { const tx = r.result.transaction('files', 'readwrite'); tx.objectStore('files').put(u8.buffer, location.pathname + '|' + name);
        tx.oncomplete = () => { r.result.close(); ok(); }; }; });
    window.__idbClear = () => new Promise(ok => { const r = indexedDB.open('bliss_files', 1);
      r.onupgradeneeded = () => r.result.createObjectStore('files');
      r.onsuccess = () => { const tx = r.result.transaction('files', 'readwrite'), st = tx.objectStore('files'), c = st.openCursor();
        c.onsuccess = () => { const k = c.result; if (!k) return; if (String(k.key).startsWith(location.pathname + '|')) k.delete(); k.continue(); };
        tx.oncomplete = () => { r.result.close(); ok(); }; }; });
  });
  const boot = async () => {
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && typeof Module !== 'undefined' && Module._bliss_current_tick() > 2, null, { timeout: 60000 });
    await helpers();
    await until(() => __crate() >= 0, null, 'the Crate in the scene');
    await page.mouse.click(1150, 720);               // the keyboard's focus, on no button
  };
  const key = async (code, cond, arg, what) => { await page.keyboard.down(code); await until(cond, arg, what); await page.keyboard.up(code); };
  // a key held for eight display frames (the save screen reads keys in its frame)
  const tap = async code => { await page.keyboard.down(code);
    await page.evaluate(() => new Promise(r => { let k = 0; const f = () => (++k >= 8 ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }));
    await page.keyboard.up(code); };
  // KeyS held until the save screen has acted (its `saves` count moved)
  const saves = () => page.evaluate(() => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestSave']);
    for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Module._bliss_comp_get(t, e, 1);
    return -1; });
  const save = async (x, what) => { await page.evaluate(x => __setX(x), x); const n0 = await saves();
    await page.keyboard.down('KeyS');
    await until(n0 => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestSave']);
      for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Module._bliss_comp_get(t, e, 1) > n0;
      return false; }, n0, what + ' (asked)');
    await page.keyboard.up('KeyS'); };
  const loadAndCheck = async (want, what) => {
    await page.evaluate(() => __setX(-777000));
    await key('KeyL', w => Module._bliss_deserialize_status() === 1 && __x() === w, want, what);
  };

  await page.goto(BASE + '/game.html');
  await boot();
  await page.evaluate(() => __idbClear());
  await page.reload();
  await boot();
  ok('booted with nothing stored');

  // ---- 1. save, save again, load ----
  await save(5000, 'the first save');
  await until(() => __st('slot1') === 2, null, 'the first save SAVED');
  if (await page.evaluate(() => __idbNames()) !== 'saves/slot1.bsv') await fail('IndexedDB after one save: ' + await page.evaluate(() => __idbNames()));
  await save(7000, 'the second save');
  await until(() => __st('slot1') === 2, null, 'the second save SAVED');
  await until(async () => (await __idbNames()) === 'saves/slot1.bak,saves/slot1.bsv', null, 'the first kept as the .bak');
  await loadAndCheck(7000, 'the load putting the Crate back at 7000');
  ok('a save lands as slot1.bsv (no .tmp left), the next keeps it as slot1.bak, a load restores the Crate');

  // ---- 2. a reload in the middle of a save ----
  await page.evaluate(() => { window.__filesHold = true; });
  await save(9000, 'a save that never reaches storage');
  await page.reload();
  await boot();
  await loadAndCheck(7000, 'after a reload before the flush: the old save (7000)');
  if (await page.evaluate(() => __idbNames()) !== 'saves/slot1.bak,saves/slot1.bsv') await fail('a .tmp appeared from a save that never flushed');
  ok('a reload before the save reached storage: the old save loads, nothing half-written');
  await page.evaluate(() => { window.__filesBudget = 1; });
  await save(9000, 'a save whose swap never runs');
  await until(async () => (await __idbNames()).includes('saves/slot1.tmp') && __st('slot1') === 1, null, 'the .tmp on storage, the swap waiting');
  await page.reload();
  await boot();
  await until(() => __rec('slot1') === 1, null, 'the boot finishing the interrupted save');
  await until(() => __st('slot1') === 2, null, 'the finished swap SAVED');
  await until(async () => (await __idbNames()) === 'saves/slot1.bak,saves/slot1.bsv', null, 'the .tmp swapped in and gone');
  await loadAndCheck(9000, 'after a reload between the .tmp and the swap: the NEW save (9000)');
  ok('a reload between the .tmp landing and the swap: the next boot finishes it, the new save loads (recovered)');
  await save(11000, 'a save with a reload the instant after');
  await page.reload();
  await boot();
  await page.evaluate(() => __setX(-777000));
  await key('KeyL', () => Module._bliss_deserialize_status() === 1 && (__x() === 9000 || __x() === 11000), null, 'a whole save after an immediate reload');
  const raced = await page.evaluate(() => __x());
  ok(`a reload the instant after a save: a whole save loads (${raced === 11000 ? 'the new one had landed' : 'the previous one'})`);

  // ---- 3. a full store ----
  const before = await page.evaluate(async () => { const o = await __idb(); return Object.fromEntries(Object.entries(o).map(([k, v]) => [k, v.length + ':' + v.slice(-4).join('.')])); });
  await page.evaluate(() => { window.__filesFail = 'QuotaExceededError'; });
  await save(13000, 'a save into a full store');
  await until(() => __st('slot1') === -1 && /Not enough browser storage/.test(__err('slot1')), null, 'the quota failure reported');
  const sentence = await page.evaluate(() => __err('slot1'));
  const after = await page.evaluate(async () => { const o = await __idb(); return Object.fromEntries(Object.entries(o).map(([k, v]) => [k, v.length + ':' + v.slice(-4).join('.')])); });
  if (JSON.stringify(after) !== JSON.stringify(before)) await fail('a failed save changed IndexedDB: ' + JSON.stringify([before, after]));
  await page.evaluate(() => { window.__filesFail = null; });
  await until(() => __st('slot1') === 2, null, 'the retry completing once the store has room', 60000);
  await loadAndCheck(13000, 'the retried save loading');
  ok(`a full store: "${sentence.slice(0, 80)}…", storage untouched, the retry completed`);

  // ---- 4. a damaged save in IndexedDB ----
  await page.evaluate(async () => { const o = await __idb(); const b = o['saves/slot1.bsv']; b[Math.floor(b.length / 2)] ^= 0x55; await __idbPut('saves/slot1.bsv', b); });
  await page.reload();
  await boot();
  await loadAndCheck(raced === 11000 ? 11000 : 9000, 'a damaged save falling back to the one before');
  if (!(await page.evaluate(() => __rec('slot1') === 1 && /damaged/.test(__err('slot1'))))) await fail('the fallback did not say so');
  ok('a damaged slot1.bsv: the load falls back to slot1.bak and says the latest was damaged');

  // ---- 5. export and import ----
  // THE KEY HELD UNTIL THE BROWSER ACTS (2026-12-04, rounds 10 and 13: "waiting for event download" timed
  // out on and off, in builds before and after the save format changed). The export starts in the save
  // screen's FRAME, on KeyE going down; a tap held for eight display frames can end before the engine runs
  // a frame (right after a reload, on a loaded machine), and then nothing was exported at all. Now the key
  // stays down until the download (or the file chooser) arrives, and a timeout says which side stalled: the
  // game never asked (no export request), the shell had nothing (prepare 0), or the browser gave no event.
  await page.evaluate(() => {
    window.__exp = { calls: 0, size: -1, imports: 0 };
    const ex = window.saveExport, im = window.saveImport;
    window.saveExport = t => { __exp.calls++; __exp.size = Module.ccall('bliss_save_export_prepare', 'number', ['string'], [t.split('\t')[0]]); return ex(t); };
    window.saveImport = t => { __exp.imports++; return im(t); };
  });
  const held = async (code, event, what) => {
    const ev = page.waitForEvent(event, { timeout: 20000 });
    await page.keyboard.down(code);
    try { return await ev; }
    catch (e) {
      const st = await page.evaluate(() => JSON.stringify(window.__exp)).catch(() => null);
      await fail(`${what}: ${e.message.split('\n')[0]} — ${st} (calls 0: the game never asked; size 0: nothing to export; else the browser gave no ${event} event)`);
    } finally { await page.keyboard.up(code); }
  };
  const d = await held('KeyE', 'download', 'the export');
  const file = path.join(os.tmpdir(), 'e2e_saves_' + process.pid + '.bsave');
  await d.saveAs(file);
  const bytes = fs.readFileSync(file);
  if (d.suggestedFilename() !== 'my_save.bsave' || bytes.slice(0, 4).toString() !== 'BSV1') await fail(`the export: ${d.suggestedFilename()}, ${bytes.slice(0, 4)}`);
  await (await held('KeyI', 'filechooser', 'the import')).setFiles(file);
  await until(() => Module._bliss_save_import_status() === 1, null, 'the import accepted');
  await until(() => __st('slot2') === 2, null, 'the imported save SAVED in slot2');
  const junk = path.join(os.tmpdir(), 'e2e_saves_junk_' + process.pid + '.bsave');
  fs.writeFileSync(junk, 'this is a text file, not a save at all');
  await (await held('KeyI', 'filechooser', 'the second import')).setFiles(junk);
  await until(() => Module._bliss_save_import_status() === -1 && /not a save/.test(UTF8ToString(Module._bliss_save_import_error())), null, 'junk refused');
  fs.unlinkSync(file); fs.unlinkSync(junk);
  ok(`export: my_save.bsave (${bytes.length} bytes, a save file); import into slot2: kept; a text file refused ("not a save file")`);

  // ---- 6. the autosave ----
  await tap('KeyA');
  await until(() => __st('autosave') === 2 && Module._bliss_save_count() === 3, null, 'the autosave in its own slot (3 slots)');
  ok('the autosave is its own slot; slot1, slot2, autosave are listed');

  // ---- 7. the UI scale ----
  const w0 = await page.evaluate(() => Module._bliss_ui_rect(__btnE(), 2));
  await key('KeyU', w0 => Math.abs(Module._bliss_ui_rect(__btnE(), 2) - w0 * 1.5) < 0.5, w0, 'the button 1.5x as wide');
  await until(() => { try { return JSON.parse(localStorage.getItem('bliss:ui:' + location.pathname)).scale === 1.5; } catch (e) { return false; } }, null, 'the UI scale kept');
  await page.reload();
  await boot();
  await until(w0 => Module._bliss_ui_player_scale() === 1.5 && Math.abs(Module._bliss_ui_rect(__btnE(), 2) - w0 * 1.5) < 0.5, w0, 'the UI scale after a reload');
  await key('KeyO', w0 => Math.abs(Module._bliss_ui_rect(__btnE(), 2) - w0) < 0.5, w0, 'the UI scale back to 1');
  ok(`the UI scale: the button ${w0.toFixed(0)} -> ${(w0 * 1.5).toFixed(0)} px wide, kept across a reload, back to 1`);

  // ---- 8. the full house's size ----
  const BIG = 1600 * 1024;
  const big = await page.evaluate(BIG => {
    // save-shaped: records that repeat with small differences (names, ids, positions), as
    // world_serialize's are, with some noise
    const u8 = new Uint8Array(BIG);
    let x = 2463534242, o = 0, rec = 0;
    const enc = new TextEncoder();
    while (o < BIG) {
      const name = enc.encode(`Region ${rec % 32} rack ${(rec >> 5) % 40} body ${rec % 50}`);
      for (let i = 0; i < name.length && o < BIG; i++) u8[o++] = name[i];
      for (let i = 0; i < 28 && o < BIG; i++) { x ^= x << 13; x ^= x >>> 17; x ^= x << 5; u8[o++] = i < 12 ? (rec * 7 + i) & 0xff : (i < 20 ? 0 : (x >>> 24) & 0x0f); }
      rec++;
    }
    let h = 0x811c9dc5 >>> 0; for (let i = 0; i < u8.length; i++) h = Math.imul(h ^ u8[i], 16777619) >>> 0;
    const p = Module._bliss_save_io_buffer(u8.length);
    Module.HEAPU8.set(u8, p);
    const t0 = performance.now();
    const ok = Module.ccall('bliss_save_write_buffer', 'number', ['string', 'string'], ['scene', 'The whole scene']);
    window.__bigT0 = t0;
    return { ok, hash: h, packMs: performance.now() - t0 };
  }, BIG);
  if (!big.ok) await fail('the full-size save was refused');
  await until(() => __st('scene') === 2, null, 'the full-size save SAVED (on IndexedDB, read back, swapped)', 60000);
  const bigMs = await page.evaluate(() => performance.now() - __bigT0);
  const stored = await page.evaluate(async () => { const o = await __idb(); return o['saves/scene.bsv'] ? o['saves/scene.bsv'].length : -1; });
  await page.reload();
  await boot();
  const back = await page.evaluate(() => {
    const n = Module.ccall('bliss_save_read_buffer', 'number', ['string'], ['scene']);
    if (n <= 0) return { n };
    const u8 = Module.HEAPU8.subarray(Module._bliss_save_io_data(), Module._bliss_save_io_data() + n);
    let h = 0x811c9dc5 >>> 0; for (let i = 0; i < u8.length; i++) h = Math.imul(h ^ u8[i], 16777619) >>> 0;
    return { n, hash: h };
  });
  if (back.n !== BIG || back.hash !== big.hash) await fail(`the full-size save after a reload: ${back.n} bytes, hash ${back.hash} (want ${BIG}, ${big.hash})`);
  ok(`the full scene's size: ${(BIG / 1048576).toFixed(2)} MB packed to ${(stored / 1048576).toFixed(2)} MB on IndexedDB (pack + check ${big.packMs.toFixed(0)} ms, ` +
     `SAVED after ${bigMs.toFixed(0)} ms), read back byte for byte after a reload`);

  const real = errors.filter(e => !/favicon|404/.test(e));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no page errors');
  await browser.close();
  console.log('e2e_saves: PASS');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
