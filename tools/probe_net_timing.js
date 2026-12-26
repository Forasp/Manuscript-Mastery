// PROBE: what the browser itself says is open, against the downloads pool's own slots, during a boot. Headless MICROSOFT
// EDGE on a running server of the published game. Every request is timed from the browser's own network events (the DevTools
// protocol: requestWillBeSent, dataReceived, loadingFinished / loadingFailed, each with the browser's own monotonic
// timestamp, not the time the event reached this script), and matched to the pool's record of its slot (BlissDownloads
// entries(): slot taken, slot released, page clock). Reported:
//   * the most requests open at once by the browser's timestamps (requestWillBeSent .. loadingFinished), and when;
//   * the most open at once by the times the events ARRIVED here (what tests/lib/e2e_game.js counts today);
//   * per request: the pool's release minus the browser's loadingFinished, and the last dataReceived minus loadingFinished
//     (bytes still arriving after the network said done?), p5 / p50 / p95 / max;
//   * requests the browser saw that no pool slot covers (by URL and start time), with their initiator.
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   node tools/probe_net_timing.js [http://127.0.0.1:8315] [OUT_DIR] [--seconds 60] [--tiers [--tier-view JSON --tier-away JSON]]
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
const OUT = pos[1] || path.join(__dirname, '..', 'build', 'net-timing');
const SECONDS = +arg('--seconds', 60);
const TIERS = process.argv.includes('--tiers');

const pct = (a, p) => { if (!a.length) return null; const s = a.slice().sort((x, y) => x - y); return +s[Math.min(s.length - 1, Math.floor(p * s.length))].toFixed(1); };
function peakOf(list, s, e) {           // the most intervals open at once (an end at the same instant as a start closes first)
  const ev = [];
  for (const x of list) if (x[s] != null) { ev.push([x[s], 1, x]); ev.push([x[e] != null ? x[e] : Infinity, -1, x]); }
  ev.sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  let c = 0, best = 0, at = null;
  for (const [t, d] of ev) { c += d; if (c > best) { best = c; at = t; } }
  const open = at == null ? [] : list.filter(x => x[s] != null && x[s] <= at && (x[e] == null || x[e] > at)).map(x => x.url);
  return { peak: best, at, open };
}

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await chromium.launch({ executablePath: EDGE, headless: true,
    args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
  const ctx = await browser.newContext({ viewport: { width: 1600, height: 900 } });
  await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} window.BLISS_DOWNLOAD_LOG = true; });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  const cdp = await ctx.newCDPSession(page);
  await cdp.send('Network.enable');
  const T0 = Date.now();
  const R = new Map();            // requestId -> record
  const rec = id => { let r = R.get(id); if (!r) R.set(id, r = { id, bytes: 0 }); return r; };
  let mono2wall = null;           // wall ms = monotonic s * 1000 + offset (from requestWillBeSent's timestamp and wallTime)
  cdp.on('Network.requestWillBeSent', e => {
    if (mono2wall == null && e.wallTime) mono2wall = e.wallTime * 1000 - e.timestamp * 1000;
    const r = rec(e.requestId);
    if (r.start != null && e.redirectResponse) r.redirects = (r.redirects || 0) + 1;
    r.url = e.request.url; r.type = e.type; r.start = r.start != null ? r.start : e.timestamp * 1000; r.seenStart = Date.now() - T0;
    r.initiator = e.initiator && (e.initiator.type + (e.initiator.url ? ' ' + e.initiator.url.replace(BASE, '') : '') +
                                  (e.initiator.stack && e.initiator.stack.callFrames && e.initiator.stack.callFrames[0] ?
                                   ' ' + e.initiator.stack.callFrames[0].functionName + '@' + (e.initiator.stack.callFrames[0].url || '').replace(BASE, '') : ''));
  });
  cdp.on('Network.requestServedFromCache', e => { rec(e.requestId).cache = true; });
  cdp.on('Network.responseReceived', e => { const r = rec(e.requestId); r.status = e.response.status; r.headers = e.timestamp * 1000; r.fromDisk = !!e.response.fromDiskCache; });
  cdp.on('Network.dataReceived', e => { const r = rec(e.requestId); r.lastData = e.timestamp * 1000; r.bytes += e.encodedDataLength || 0; });
  cdp.on('Network.loadingFinished', e => { const r = rec(e.requestId); r.end = e.timestamp * 1000; r.seenEnd = Date.now() - T0; r.encoded = e.encodedDataLength; });
  cdp.on('Network.loadingFailed', e => { const r = rec(e.requestId); r.end = e.timestamp * 1000; r.seenEnd = Date.now() - T0; r.failed = e.errorText; });

  await page.goto(BASE + '/game.html?nolock=1');
  await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
  await page.waitForTimeout(SECONDS * 1000);
  // TIER-UPS LAND? (--tiers: after the network part) three dumps of every material's textures as drawn: at a view 10 s after
  // arriving, 20 s later, and after going to another room and back. A material whose texture stays smaller than its own
  // cap (maxDim, 0: none) while it is resident, the same in every dump, is one a player would see soft for good.
  let tiers = null;
  if (TIERS) {
    const pl = await page.evaluate(() => { for (let e = 0, n = Module._bliss_high_index(); e < n; e++) if (UTF8ToString(Module._bliss_object_name(e)) === 'Librarian') return e; return -1; });
    const go = ([x, y, z, yaw, pitch]) => page.evaluate(([e, x, y, z, yw, pt]) => {
      Module._bliss_object_set_pos_milli(e, Math.round(x * 1000), Math.round(y * 1000), Math.round(z * 1000));
      if (Module._mm_debug_look) Module._mm_debug_look(Math.round(yw * Math.PI / 180 * 1000), Math.round(-pt * Math.PI / 180 * 1000));
    }, [pl, x, y, z, yaw, pitch]);
    const dump = () => page.evaluate(() => {
      const G = BlissWebGPU, s = BlissLighting.streamStats(), res = new Set(s.resident || []), out = {};
      for (const n of G.materialNames()) {
        const m = G.material(n); if (!m || !m.tex) continue;
        const row = { cap: m.maxDim || 0, capSlot: m.maxDimSlot || {}, resident: res.has(n) };
        for (const sl of ['base', 'normal', 'orm']) if (m.tex[sl]) row[sl] = Math.max(m.tex[sl].width, m.tex[sl].height);
        if (row.base || row.normal) out[n] = row;
      }
      return { materials: out, waiting: (s.view && s.view.names) || [], waitingN: s.view ? s.view.waiting : null, inView: s.view ? s.view.n : null };
    });
    if (pl < 0) tiers = { error: 'no Librarian' };
    else {
      const VIEW = JSON.parse(arg('--tier-view', '[8009.5, 0, -5.85, 90, 0]')), AWAY = JSON.parse(arg('--tier-away', '[0, 0, -4, 0, 0]'));
      await go(VIEW); await page.waitForTimeout(10000); const d1 = await dump();
      await page.waitForTimeout(20000); const d2 = await dump();
      await go(AWAY); await page.waitForTimeout(15000); await go(VIEW); await page.waitForTimeout(15000); const d3 = await dump();
      // under its cap: a slot drawn smaller than the cap that applies to it (the native size is the most a cap-0 texture can be,
      // so only capped slots can be told apart here: drawn below a non-zero cap)
      const under = d => Object.entries(d.materials).flatMap(([n, r]) => ['base', 'normal', 'orm'].filter(sl => r[sl]).map(sl => {
        const cap = sl === 'base' ? r.cap : (r.capSlot[sl] || r.cap); return cap > 0 && r[sl] < cap ? `${n}.${sl} ${r[sl]}<${cap}${r.resident ? '' : ' (loading)'}` : null; }).filter(Boolean));
      const u1 = under(d1), u2 = under(d2), u3 = under(d3);
      tiers = { view: VIEW, away: AWAY, in_view: [d1.inView, d2.inView, d3.inView], waiting: [d1.waitingN, d2.waitingN, d3.waitingN],
                under_cap: { at_10s: u1, at_30s: u2, after_return: u3 },
                stuck: u3.filter(x => u1.includes(x) && u2.includes(x) && !/loading/.test(x)), dumps: { d1, d2, d3 } };
    }
  }
  const pool = await page.evaluate(() => ({ origin: performance.timeOrigin, log: BlissDownloads.entries(), stats: BlissDownloads.stats() }));
  await browser.close();

  // the browser's records on the wall clock; the pool's too (page clock + timeOrigin)
  const net = [...R.values()].filter(r => r.url && r.start != null && !/^(data|blob):/.test(r.url));
  for (const r of net) { r.ws = r.start + mono2wall; r.we = r.end != null ? r.end + mono2wall : null; r.wd = r.lastData != null ? r.lastData + mono2wall : null; }
  // (the pool logs a URL as its caller spelled it, often relative: resolved against the page, as the browser does)
  const abs = u => { try { return new URL(u, BASE + '/game.html').href; } catch (e) { return u; } };
  const P = pool.log.map(p => Object.assign({}, p, { url: abs(p.url), ws: pool.origin + p.ts, we: p.te != null ? pool.origin + p.te : null }));
  // match each network request to the pool slot for the same URL that was taken before it and is not yet matched
  const byUrl = new Map(); for (const p of P) { if (!byUrl.has(p.url)) byUrl.set(p.url, []); byUrl.get(p.url).push(p); }
  const unmatched = [];
  // (the nearest unused slot for that URL within 3 s either way: the page's and the browser's clocks need not agree to the ms)
  const skew = [];
  for (const r of net.sort((a, b) => a.ws - b.ws)) {
    let c = null;
    for (const p of byUrl.get(r.url) || []) if (!p.used && Math.abs(r.ws - p.ws) < 3000 && (!c || Math.abs(r.ws - p.ws) < Math.abs(r.ws - c.ws))) c = p;
    if (c) { c.used = true; r.slot = c; skew.push(r.ws - c.ws); } else unmatched.push(r);
  }
  const m = net.filter(r => r.slot && r.we != null && r.slot.we != null);
  const relMinusEnd = m.map(r => r.slot.we - r.we);           // > 0: the pool released after the browser's own end
  const dataMinusEnd = m.filter(r => r.wd != null).map(r => r.wd - r.we);
  const seenLag = net.filter(r => r.seenEnd != null && r.end != null).map(r => (r.seenEnd + T0) - r.we);   // event arrival minus its timestamp
  const browserPeak = peakOf(net, 'ws', 'we');
  const seenPeak = peakOf(net.map(r => ({ url: r.url, s: r.seenStart, e: r.seenEnd })), 's', 'e');
  const out = {
    pool: pool.stats,
    browser_peak: { peak: browserPeak.peak, open_by_kind: kinds(browserPeak.open) },
    arrival_peak: { peak: seenPeak.peak, open_by_kind: kinds(seenPeak.open) },
    requests: net.length, matched: m.length, pool_slots: P.length,
    browser_start_minus_slot_ms: { p5: pct(skew, 0.05), p50: pct(skew, 0.5), p95: pct(skew, 0.95) },
    pool_release_minus_browser_end_ms: { p5: pct(relMinusEnd, 0.05), p50: pct(relMinusEnd, 0.5), p95: pct(relMinusEnd, 0.95), max: pct(relMinusEnd, 1), released_before_end: relMinusEnd.filter(x => x < 0).length },
    last_data_minus_browser_end_ms: { p50: pct(dataMinusEnd, 0.5), max: pct(dataMinusEnd, 1), data_after_end: dataMinusEnd.filter(x => x > 0).length },
    event_arrival_lag_ms: { p50: pct(seenLag, 0.5), p95: pct(seenLag, 0.95), max: pct(seenLag, 1) },
    outside_pool: unmatched.map(r => ({ url: r.url.replace(BASE, ''), type: r.type, initiator: r.initiator, start_s: +((r.ws - pool.origin) / 1000).toFixed(2) })),
    tiers: tiers ? Object.assign({}, tiers, { dumps: '(in tiers.json)' }) : null,
    errors,
  };
  if (tiers && tiers.dumps) fs.writeFileSync(path.join(OUT, 'tiers.json'), JSON.stringify(tiers.dumps, null, 1) + '\n');
  function kinds(urls) { const k = {}; for (const u of urls) { const x = u.replace(BASE, '').replace(/[^/]*$/, s => (s.match(/\.[a-z0-9]+(?=$|\?)/i) || [s])[0]); k[x] = (k[x] || 0) + 1; } return k; }
  fs.writeFileSync(path.join(OUT, 'net_timing.json'), JSON.stringify(out, null, 1) + '\n');
  console.log(JSON.stringify(out, null, 1).slice(0, 6000));
  process.exit(errors.length ? 2 : 0);
})().catch(e => { console.error(e); process.exit(1); });
