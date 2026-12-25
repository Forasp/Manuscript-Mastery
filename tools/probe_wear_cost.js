// PROBE: what the materials' WEAR LAYER costs (bliss docs/lighting.md ▸ Wear), and before/after pictures of it.
// Headless MICROSOFT EDGE on the published game, WebGPU, vsync off. At each view and each preset the graphics key
// "wear" is switched ON, OFF, OFF, ON, ON, OFF ... (interleaved, so drift falls on both alike). Each time, after it
// has taken effect, 40 frames are drawn back to back with the GPU drained, every frame GPU-timed (the renderer's pass
// timestamps); the median of each pass and of their sum is kept.
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   node tools/probe_wear_cost.js [http://127.0.0.1:8315] [OUT_DIR] [--rounds 6] [--presets 2,1] [--dpr 2]
//
// OUT_DIR gets <view>_wear_on.png / _wear_off.png (High), and wear_cost.json, wear_cost.txt (the table).
'use strict';
const fs = require('fs');
const path = require('path');
require('../tests/lib/no_real_pointer_lock.js');   // no automated Edge ever takes a REAL pointer lock (the user's mouse)
const { chromium } = require('playwright');

const EDGE = process.env.BLISS_CHROMIUM;
if (!EDGE || !/msedge/i.test(EDGE)) throw new Error('set BLISS_CHROMIUM to msedge.exe (Edge only)');
const pos = process.argv.slice(2).filter((a, i, all) => !a.startsWith('--') && !(i > 0 && all[i - 1].startsWith('--')));
const arg = (k, d) => { const i = process.argv.indexOf(k); return i > 0 ? process.argv[i + 1] : d; };
const BASE = pos[0] || 'http://127.0.0.1:8315';
const OUT = pos[1] || path.join(__dirname, '..', 'build', 'wear-probe');
const ROUNDS = +arg('--rounds', 6);
const PRESETS = String(arg('--presets', '2,1')).split(',').map(Number);
const DPR = +arg('--dpr', 2);
const NAMES = ['Low', 'Medium', 'High', 'Ultra'];
// [name, x, y, z (engine metres), yaw, pitch (degrees)]: Reaction Mass (its hub at x = 8000): its walls, a wing, its ceiling
const VIEWS = JSON.parse(arg('--views', 'null')) || [
  ['rm_hub_north', 8000.0, 0.0, -5.5, 0, 0],
  ['rm_hub_east', 8000.0, 0.0, -3.75, 90, 0],
  ['rm_wing_west', 7996.0, 0.0, -3.75, 270, 0],
  ['rm_ceiling', 8000.0, 0.0, -3.75, 0, 45],
];

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await chromium.launch({
    executablePath: EDGE, headless: true,
    args: ['--allow-insecure-localhost', '--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
           '--disable-gpu-vsync', '--disable-frame-rate-limit', '--enable-dawn-features=allow_unsafe_apis'],
  });
  const errors = [];
  const rows = [];
  let maps = null;
  try {
    const ctx = await browser.newContext({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: DPR });
    // straight into a game, past the title screen, as the game's own e2e tests do (tests/lib/e2e_game.js): otherwise the
    // keeper's poses move nothing on screen and every view is the title's camera
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
    // captions off (the accessibility settings' mode 0): a spoken line's caption box sat over the lower walls in the pictures
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:a11y:' + location.pathname, JSON.stringify({ c: 0 })); } catch (e) {} });
    const page = await ctx.newPage();
    page.on('pageerror', e => errors.push('pageerror: ' + e.message));
    page.on('console', m => { if (m.type() === 'error' || /WGSL|pipeline|shader|advanced lighting unavailable/i.test(m.text())) errors.push(m.type() + ': ' + m.text()); });
    await page.goto(BASE + '/game.html?nolock=1');
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    await page.waitForTimeout(4000);
    const boot = await page.evaluate(() => ({ backend: GL.backend, timestamps: !!(BlissWebGPU && BlissWebGPU.hasTimestamps),
                                              advanced: !!(BlissLighting && BlissLighting.ready), passes: (BlissLighting && BlissLighting.PASS_NAMES) || null }));
    console.log('booted:', JSON.stringify(boot));
    if (boot.backend !== 'webgpu') throw new Error('not WebGPU: ' + boot.backend);
    if (!boot.advanced) { errors.push('the advanced lighting model is not running (its pipelines failed)'); throw new Error('advanced lighting not ready'); }
    if (!boot.timestamps) throw new Error('no GPU timestamps on this adapter: the cost cannot be measured here');
    const pl = await page.evaluate(() => {
      for (let e = 0, n = Module._bliss_high_index(); e < n; e++) if (UTF8ToString(Module._bliss_object_name(e)) === 'Librarian') return e;
      return -1;
    });
    if (pl < 0) throw new Error('no Librarian');
    // the new game starts with the letter of appointment in hand, held up in the middle of every picture: drop it here, at
    // the start, before the keeper is moved to the views
    await page.evaluate(() => { const c = document.querySelector('canvas'); if (c) { c.tabIndex = c.tabIndex >= 0 ? c.tabIndex : 0; c.focus(); } });
    await page.keyboard.press('KeyG');
    await page.waitForTimeout(1500);
    // the view must move with the keeper: a pose that changes nothing on screen (the title camera) is a failed probe
    await page.evaluate(e => Module._bliss_object_set_pos_milli(e, 8000000, 0, -5500), pl);
    await page.waitForTimeout(1500);
    const shot0 = await page.screenshot();
    await page.evaluate(e => Module._bliss_object_set_pos_milli(e, 7996000, 0, -3750), pl);
    await page.waitForTimeout(1500);
    const shot1 = await page.screenshot();
    if (shot0.equals(shot1)) throw new Error('two poses drew the same picture: the view does not follow the keeper (still on the title screen?)');
    // the GPU timing hook (this page's own: the game's dynamic-resolution hook is replaced while it runs)
    await page.evaluate(() => {
      window.__gpu = [];
      BlissWebGPU.setGpuTiming((tag, t) => { if (tag === 9) window.__gpu.push(t); });
    });
    const setWear = async on => {
      await page.evaluate(v => Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['wear', v]), on ? 1 : 0);
      await page.waitForFunction(v => BlissLighting.config && BlissLighting.config.wear === v, on ? 1 : 0, { timeout: 10000 });
      await page.waitForTimeout(400);
    };
    const measure = () => page.evaluate(async () => {
      const d = BlissWebGPU.device;
      for (let i = 0; i < 10; i++) { Module._bliss_frame(16.7); renderViewport(); }
      await d.queue.onSubmittedWorkDone();
      window.__gpu.length = 0;
      for (let f = 0; f < 40; f++) { BlissWebGPU.beginGpuFrame(9); Module._bliss_frame(16.7); renderViewport(); }
      await d.queue.onSubmittedWorkDone();
      await new Promise(r => setTimeout(r, 300));                  // (the timestamps read back)
      const med = a => { const s = a.slice().sort((x, y) => x - y); return s.length ? s[s.length >> 1] : null; };
      const keys = new Set(); window.__gpu.forEach(t => Object.keys(t).forEach(k => keys.add(k)));
      const out = { frames: window.__gpu.length, total: med(window.__gpu.map(t => Object.values(t).reduce((a, b) => a + b, 0))) };
      for (const k of keys) out[k] = med(window.__gpu.map(t => t[k] || 0));
      const st = BlissLighting.stats || {};
      out.drawn = st.visible ?? null; out.tris = st.viewTris ?? null;
      return out;
    });
    for (const [name, x, y, z, yaw, pitch] of VIEWS) {
      await page.evaluate(([e, x, y, z, yw, pt]) => {
        Module._bliss_object_set_pos_milli(e, Math.round(x * 1000), Math.round(y * 1000), Math.round(z * 1000));
        if (Module._mm_debug_look) Module._mm_debug_look(Math.round(yw * Math.PI / 180 * 1000), Math.round(-pt * Math.PI / 180 * 1000));
      }, [pl, x, y, z, yaw, pitch]);
      await page.waitForTimeout(3500);
      for (const p of PRESETS) {
        await page.evaluate(q => Module._bliss_graphics_preset(q), p);
        await page.waitForTimeout(7000);                             // a preset's switch settles (shadow maps, streaming)
        if (p === 2) {
          for (const on of [true, false]) {
            await setWear(on);
            await page.waitForTimeout(1500);
            await page.screenshot({ path: path.join(OUT, `${name}_wear_${on ? 'on' : 'off'}.png`) });
          }
          // THE TEXTURES AS DRAWN at this view: every material's maps, the GPU texture's size and the tier cap it was loaded
          // with, so a picture softer than another can be traced to a map drawn smaller (tex_<view>.json)
          const tex = await page.evaluate(() => {
            const G = BlissWebGPU, out = [];
            for (const n of G.materialNames()) {
              const m = G.material(n); if (!m || !m.tex) continue;
              const row = { name: n, maxDim: m.maxDim || 0, maxDimSlot: m.maxDimSlot || {}, version: m.version };
              for (const s of ['base', 'normal', 'orm', 'emissive']) if (m.tex[s]) row[s] = [m.tex[s].width, m.tex[s].height, m.tex[s].mipLevelCount];
              if (row.base || row.normal) out.push(row);
            }
            const ms = G.meshTexStats ? G.meshTexStats() : null;
            return { materials: out.sort((a, b) => a.name < b.name ? -1 : 1), meshTex: ms };
          });
          fs.writeFileSync(path.join(OUT, `tex_${name}.json`), JSON.stringify(tex, null, 1) + '\n');
        }
        const runs = { on: [], off: [] };
        for (let r = 0; r < ROUNDS; r++) {
          const order = r % 2 === 0 ? [true, false] : [false, true];
          for (const on of order) { await setWear(on); runs[on ? 'on' : 'off'].push(await measure()); }
        }
        const med = a => { const s = a.filter(v => typeof v === 'number').sort((x, y) => x - y); return s.length ? s[s.length >> 1] : null; };
        const row = { view: name, preset: NAMES[p], on_total: med(runs.on.map(m => m.total)), off_total: med(runs.off.map(m => m.total)) };
        row.cost_ms = row.on_total != null && row.off_total != null ? +(row.on_total - row.off_total).toFixed(3) : null;
        const passKeys = Object.keys(runs.on[0] || {}).filter(k => !['frames', 'total', 'drawn', 'tris'].includes(k));
        row.passes = {};
        for (const k of passKeys) row.passes[k] = { on: med(runs.on.map(m => m[k])), off: med(runs.off.map(m => m[k])) };
        row.all_on = runs.on.map(m => +m.total.toFixed(3)); row.all_off = runs.off.map(m => +m.total.toFixed(3));
        row.drawn = runs.on[0] && runs.on[0].drawn;
        rows.push(row);
        console.log(`${name} ${NAMES[p]}: wear on ${row.on_total?.toFixed(3)} ms, off ${row.off_total?.toFixed(3)} ms, cost ${row.cost_ms} ms`);
      }
    }
    // THE MAPS' FETCHES with wear on (texture sharing, docs/lighting.md ▸ One file, one fetch and one decode): every map file as it
    // arrived, how many arrivals each had, and the wear mask's own (it should arrive once however many materials name it)
    maps = await page.evaluate(() => {
      const arr = (BlissLighting.arrivals ? BlissLighting.arrivals() : []).filter(a => a[1] === 'map');
      const by = {};
      for (const a of arr) by[a[2]] = (by[a[2]] || 0) + 1;
      const s = BlissLighting.streamStats();
      return { arrivals: arr.length, files: Object.keys(by).length, repeats: arr.length - Object.keys(by).length,
               wear_mask: Object.entries(by).filter(([k]) => /wear_mask/.test(k)).map(([k, n]) => ({ file: k, arrivals: n })),
               asked: s.requested, shared: s.shared, reused: s.reused, sharing_left: s.sharing };
    });
    console.log('maps: ' + JSON.stringify(maps));
  } finally {
    await browser.close();
  }
  fs.writeFileSync(path.join(OUT, 'wear_cost.json'), JSON.stringify({ when: new Date().toISOString(), dpr: DPR, rounds: ROUNDS, rows, maps, errors }, null, 1) + '\n');
  const lines = ['view | preset | GPU frame, wear on (ms) | wear off (ms) | cost (ms) | each run on / off',
                 '---|---|---|---|---|---'];
  for (const r of rows) lines.push(`${r.view} | ${r.preset} | ${r.on_total?.toFixed(3)} | ${r.off_total?.toFixed(3)} | ${r.cost_ms} | ${r.all_on.join(' ')} / ${r.all_off.join(' ')}`);
  if (maps) lines.push('', `maps: ${maps.arrivals} arrivals of ${maps.files} files (${maps.repeats} repeats); wear mask: ` +
                       (maps.wear_mask.map(w => `${w.file} x${w.arrivals}`).join(', ') || 'none') + `; asked ${maps.asked}, shared ${maps.shared}, reused ${maps.reused}`);
  fs.writeFileSync(path.join(OUT, 'wear_cost.txt'), lines.join('\n') + '\n');
  console.log(lines.join('\n'));
  console.log(errors.length ? 'page errors:\n  ' + errors.join('\n  ') : 'page errors: none');
  process.exit(errors.some(e => /WGSL|pipeline|shader|pageerror|advanced lighting/i.test(e)) ? 2 : 0);
})().catch(e => { console.error(e); process.exit(/advanced lighting/.test(String(e)) ? 2 : 1); });
