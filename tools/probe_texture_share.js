// PROBE: one file, one fetch and one decode (bliss shell/rhi_lighting.js ▸ shareRequest), A/B on the real game.
// Headless MICROSOFT EDGE on a running server of the published game. Each boot is a fresh browser context (an empty
// HTTP cache), with the page's rhi_lighting.js and rhi_webgpu.js served from folder A (before) or folder B (after);
// boots go A B, B A, A B ... (interleaved, so drift falls on both alike). Each boot is measured until it is quiet:
//   * map requests the network saw, distinct map files, and their bytes (content-length);
//   * the texture queue's own counts: asked, joined a request, joined a held image (B only), decodes;
//   * first view and start room (popIn.boot: first_view_ms, start_room_ms, from the first streamed frame);
//   * the peak of the renderer's own GPU texture accounting, sampled every 100 ms (material textures + mesh textures
//     + decoded images held for their copy + the copies' transient);
// then, in the first round only, a picture at each view; A and B's pictures are compared pixel by pixel.
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   node tools/probe_texture_share.js --a <folder: main's rhi_lighting.js + rhi_webgpu.js> --b <folder: the branch's>
//        [--base http://127.0.0.1:8315] [--out build/texshare-probe] [--rounds 3] [--boots-a N --boots-b M]
// --boots-a/--boots-b: that many boots of each, interleaved (6 B and 3 A: B A B B A B B A B) in place of --rounds.
// A STALL: a boot whose start room is not in 30 s after it is in the game. Its row says stalled, and carries the shell's
// stall dump (BlissLighting.shareDump(): every shared map still waiting, its users, its request's state and age, the
// queues, the hold) and the download pool's state (BlissDownloads.stats(), its entries still open). Exit 3 on any stall.
//        [--views '[["name", x, y, z, yaw, pitch], ...]']    (engine metres, degrees; "start": the boot's own view)
// Exit 0 measured; 1 a failure (the variant did not load, the game did not boot); 2 a page error.
'use strict';
const fs = require('fs');
const path = require('path');
require('../tests/lib/no_real_pointer_lock.js');   // no automated Edge ever takes a REAL pointer lock (the user's mouse)
const { chromium } = require('playwright');

const EDGE = process.env.BLISS_CHROMIUM;
if (!EDGE || !/msedge/i.test(EDGE)) throw new Error('set BLISS_CHROMIUM to msedge.exe (Edge only)');
const arg = (k, d) => { const i = process.argv.indexOf(k); return i > 0 ? process.argv[i + 1] : d; };
const BASE = arg('--base', 'http://127.0.0.1:8315');
const OUT = arg('--out', path.join(__dirname, '..', 'build', 'texshare-probe'));
const ROUNDS = +arg('--rounds', 3);
const BOOTS_A = arg('--boots-a', null), BOOTS_B = arg('--boots-b', null);
// the boots in order: A B, B A, ... by rounds; or nA and nB spread evenly through each other
function schedule() {
  if (BOOTS_A === null && BOOTS_B === null) {
    const out = []; for (let r = 0; r < ROUNDS; r++) for (const v of r % 2 === 0 ? ['A', 'B'] : ['B', 'A']) out.push([v, r]); return out;
  }
  const nA = +(BOOTS_A || 0), nB = +(BOOTS_B || 0), out = [];
  let a = 0, b = 0;
  while (a < nA || b < nB) {
    if (b < nB && (a >= nA || (b + 1) / nB <= (a + 1) / nA)) out.push(['B', out.length]), b++;
    else out.push(['A', out.length]), a++;
  }
  return out;
}
const DIRS = { A: arg('--a'), B: arg('--b') };
for (const k of ['A', 'B']) if (!DIRS[k] || !fs.existsSync(path.join(DIRS[k], 'rhi_lighting.js')) || !fs.existsSync(path.join(DIRS[k], 'rhi_webgpu.js')))
  throw new Error(`--${k.toLowerCase()} must be a folder holding rhi_lighting.js and rhi_webgpu.js`);
const VIEWS = JSON.parse(arg('--views', 'null')) || [
  ['start'],
  ['rm_mid', 8000.0, 0.0, -1.5, 0, 0],
  ['rm_wing', 7988.6, 0.0, -2.65, 270, 0],
];
const IMG = /\/published\/.*\.(png|jpe?g|webp|avif)(\?|$)/i;

async function boot(browser, variant, shots) {
  const ctx = await browser.newContext({ viewport: { width: 1600, height: 900 } });
  // straight into a game, past the title screen, as the game's own e2e tests do (tests/lib/e2e_game.js)
  await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
  await ctx.addInitScript(() => { window.BLISS_DOWNLOAD_LOG = true; });   // (the pool's per-request log: a stall dump lists what is still open)
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text().slice(0, 200)); });
  for (const f of ['rhi_lighting.js', 'rhi_webgpu.js'])
    await page.route('**/' + f + '*', r => r.fulfill({ status: 200, contentType: 'text/javascript', body: fs.readFileSync(path.join(DIRS[variant], f)) }));
  const net = { maps: 0, urls: new Set(), bytes: 0, inflight: 0, last: Date.now() };
  page.on('request', q => { net.inflight++; net.last = Date.now(); if (IMG.test(q.url())) { net.maps++; net.urls.add(q.url()); } });
  const done = () => { net.inflight--; net.last = Date.now(); };
  page.on('requestfinished', done); page.on('requestfailed', done);
  page.on('response', r => { if (IMG.test(r.url())) net.bytes += +(r.headers()['content-length'] || 0); });
  await page.addInitScript(() => {
    window.__gpuPeak = 0;
    setInterval(() => {
      try {
        const G = window.BlissWebGPU; if (!G || !G.texBytes) return;
        const mesh = G.meshTexStats ? (G.meshTexStats().bytes || 0) : 0;
        const b = G.texBytes() + mesh + (G.heldBytes ? G.heldBytes() : 0);
        if (b > window.__gpuPeak) window.__gpuPeak = b;
      } catch (e) {}
    }, 100);
  });
  const t0 = Date.now();
  await page.goto(BASE + '/game.html?nolock=1');
  await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
  const quiet = async (ms, cap) => { const s = Date.now(); while ((net.inflight > 0 || Date.now() - net.last < ms) && Date.now() - s < cap) await page.waitForTimeout(250); };
  // the start room within 30 s, or a stall: dump what the shell is still waiting on
  const tIn = Date.now();
  let stalled = false;
  while (!(await page.evaluate(() => { const b = (BlissLighting.streamStats().popIn || {}).boot || {}; return b.start_room_ms != null; }))) {
    if (Date.now() - tIn > 30000) { stalled = true; break; }
    await page.waitForTimeout(500);
  }
  let dump = null;
  if (stalled) {
    dump = await page.evaluate(() => {
      const d = {};
      try { d.share = BlissLighting.shareDump ? BlissLighting.shareDump() : null; } catch (e) { d.share = String(e); }
      try { const s = BlissLighting.streamStats(); d.stream = { inFlight: s.inFlight, queued: s.queued, sharing: s.sharing, failed: s.failed,
                                                               boot: (s.popIn || {}).boot || null }; } catch (e) { d.stream = String(e); }
      try { d.assets = BlissLighting.assetStats(); } catch (e) {}
      try { if (window.BlissDownloads) { d.downloads = BlissDownloads.stats();
            d.downloadsOpen = (BlissDownloads.entries ? BlissDownloads.entries() : []).filter(e => e.te == null).slice(0, 80);
            d.downloadsWaiting = BlissDownloads._queue ? BlissDownloads._queue().slice(0, 40) : null; } } catch (e) { d.downloads = String(e); }
      return d;
    });
    console.log(`STALL (${variant}): no start room 30 s in the game\n` + JSON.stringify(dump, null, 1));
  }
  await quiet(4000, 120000);
  const m = await page.evaluate(() => {
    const s = BlissLighting.streamStats(), p = s.popIn || {}, b = p.boot || {};
    return { variant_has_share: s.shared !== undefined, asked: s.requested, shared: s.shared ?? null, reused: s.reused ?? null,
             decoded: p.decodes ? p.decodes.decoded : null, first_view_ms: b.first_view_ms ?? null, start_room_ms: b.start_room_ms ?? null,
             gpu_peak_mb: +(window.__gpuPeak / 1048576).toFixed(1), held_left: s.sharing ?? null };
  });
  const row = { variant, stalled, stall_dump: dump, boot_s: +((Date.now() - t0) / 1000).toFixed(1), map_requests: net.maps, map_files: net.urls.size,
                map_mb: +(net.bytes / 1048576).toFixed(1), ...m };
  if (shots) {
    const pl = await page.evaluate(() => {
      for (let e = 0, n = Module._bliss_high_index(); e < n; e++) if (UTF8ToString(Module._bliss_object_name(e)) === 'Librarian') return e;
      return -1;
    });
    for (const [name, x, y, z, yaw, pitch] of VIEWS) {
      if (name !== 'start') {
        if (pl < 0) { errors.push('no Librarian: the view ' + name + ' was not taken'); continue; }
        await page.evaluate(([e, x, y, z, yw, pt]) => {
          Module._bliss_object_set_pos_milli(e, Math.round(x * 1000), Math.round(y * 1000), Math.round(z * 1000));
          if (Module._mm_debug_look) Module._mm_debug_look(Math.round(yw * Math.PI / 180 * 1000), Math.round(-pt * Math.PI / 180 * 1000));
        }, [pl, x, y, z, yaw, pitch]);
        await page.waitForTimeout(3000);
        await quiet(3000, 60000);
      }
      await page.waitForTimeout(1500);
      await page.screenshot({ path: path.join(OUT, `${name}_${variant}.png`) });
    }
    row.gpu_peak_after_views_mb = +(await page.evaluate(() => window.__gpuPeak / 1048576)).toFixed(1);
  }
  row.errors = errors;
  await ctx.close();
  return row;
}

// two pictures, pixel by pixel: the mean absolute difference (0-255) and the share of pixels off by more than 8
async function compare(browser, a, b) {
  const page = await browser.newPage();
  const r = await page.evaluate(async ([A, B]) => {
    const load = async s => { const i = await createImageBitmap(await (await fetch('data:image/png;base64,' + s)).blob());
      const c = new OffscreenCanvas(i.width, i.height).getContext('2d'); c.drawImage(i, 0, 0); return c.getImageData(0, 0, i.width, i.height).data; };
    const x = await load(A), y = await load(B);
    if (x.length !== y.length) return { size: 'differs' };
    let sum = 0, off = 0;
    for (let i = 0; i < x.length; i += 4) {
      const d = (Math.abs(x[i] - y[i]) + Math.abs(x[i + 1] - y[i + 1]) + Math.abs(x[i + 2] - y[i + 2])) / 3;
      sum += d; if (d > 8) off++;
    }
    return { mean: +(sum / (x.length / 4)).toFixed(3), off_pct: +(100 * off / (x.length / 4)).toFixed(3) };
  }, [fs.readFileSync(a).toString('base64'), fs.readFileSync(b).toString('base64')]);
  await page.close();
  return r;
}

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await chromium.launch({ executablePath: EDGE, headless: true,
    args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
  const rows = [];
  let fail = '';
  try {
    const shot = new Set();
    for (const [v, r] of schedule()) {
      const row = await boot(browser, v, !shot.has(v));
      shot.add(v);
      row.round = r;
      rows.push(row);
      console.log(JSON.stringify(Object.assign({}, row, { stall_dump: row.stall_dump ? '(above)' : null })));
      if (row.variant_has_share !== (v === 'B')) fail = `boot ${r} ${v}: the ${v === 'B' ? 'branch' : 'main'} shell did not load (served inline?)`;
    }
  } catch (e) { fail = String(e && e.stack || e); }
  const pics = {};
  for (const [name] of VIEWS) {
    const a = path.join(OUT, `${name}_A.png`), b = path.join(OUT, `${name}_B.png`);
    if (fs.existsSync(a) && fs.existsSync(b)) pics[name] = await compare(browser, a, b);
  }
  await browser.close();
  const med = (v, k) => { const s = rows.filter(x => x.variant === v && typeof x[k] === 'number').map(x => x[k]).sort((p, q) => p - q); return s.length ? s[s.length >> 1] : null; };
  const KEYS = ['map_requests', 'map_files', 'map_mb', 'asked', 'shared', 'reused', 'decoded', 'first_view_ms', 'start_room_ms', 'gpu_peak_mb', 'boot_s'];
  const lines = ['metric | A (main), median | B (shared), median | each boot A / B', '---|---|---|---'];
  for (const k of KEYS) lines.push(`${k} | ${med('A', k)} | ${med('B', k)} | ${rows.filter(x => x.variant === 'A').map(x => x[k]).join(' ')} / ${rows.filter(x => x.variant === 'B').map(x => x[k]).join(' ')}`);
  const stalls = v => rows.filter(x => x.variant === v && x.stalled).length, boots = v => rows.filter(x => x.variant === v).length;
  lines.push(`stalls (no start room in 30 s) | ${stalls('A')} of ${boots('A')} | ${stalls('B')} of ${boots('B')} |`);
  lines.push('', 'view | mean abs pixel difference (0-255) | pixels off by > 8 (%)', '---|---|---');
  for (const [n, p] of Object.entries(pics)) lines.push(`${n} | ${p.mean ?? p.size} | ${p.off_pct ?? ''}`);
  const errors = rows.flatMap(x => x.errors.map(e => `${x.variant}${x.round}: ${e}`));
  fs.writeFileSync(path.join(OUT, 'texture_share.json'), JSON.stringify({ when: new Date().toISOString(), rounds: ROUNDS, rows, pictures: pics, fail, errors }, null, 1) + '\n');
  fs.writeFileSync(path.join(OUT, 'texture_share.txt'), lines.join('\n') + '\n');
  console.log(lines.join('\n'));
  console.log(errors.length ? 'page errors:\n  ' + errors.join('\n  ') : 'page errors: none');
  if (fail) console.log('FAIL: ' + fail);
  const anyStall = rows.some(x => x.stalled);
  if (anyStall) console.log(`STALLS: A ${stalls('A')} of ${boots('A')}, B ${stalls('B')} of ${boots('B')} (dumps in texture_share.json)`);
  process.exit(fail ? 1 : errors.some(e => /pageerror/.test(e)) ? 2 : anyStall ? 3 : 0);
})();
