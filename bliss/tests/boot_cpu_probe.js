#!/usr/bin/env node
// PROBE: a CPU profile of one cold boot of a static bundle in Edge (CDP Profiler), to the first frame + 1.5 s;
// prints the top self-time functions inside each boot window (between BLISS_BOOT marks).
//   node tests/boot_cpu_probe.js <bundle dir> [--top 12]
'use strict';
const { chromium } = require('playwright');
const { startStaticServer } = require('../tools/static_server.js');
(async () => {
  const dir = process.argv[2];
  const top = +(process.argv[process.argv.indexOf('--top') + 1] || 12) || 12;
  const srv = await startStaticServer({ root: dir, port: 0, range: true });
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist'] });
  try {
    const ctx = await require('./lib/no_pointer_lock.js').noPointerLock(await browser.newContext({ viewport: { width: 1280, height: 720 } }));
    const page = await ctx.newPage();
    const cdp = await ctx.newCDPSession(page);
    await cdp.send('Profiler.enable');
    await cdp.send('Profiler.setSamplingInterval', { interval: 200 });
    await cdp.send('Profiler.start');
    await page.goto(srv.url + 'index.html?nolock=1');
    await page.waitForFunction(() => window.BLISS_BOOT && window.BLISS_BOOT.first_frame !== undefined, null, { timeout: 180000 });
    await page.waitForTimeout(1500);
    const { profile } = await cdp.send('Profiler.stop');
    const boot = await page.evaluate(() => ({ ...window.BLISS_BOOT, origin: performance.timeOrigin }));
    // sample times (µs, profile clock) → page ms: the profile's startTime matches navigation within a few ms
    const byId = new Map(profile.nodes.map(n => [n.id, n]));
    const t0 = profile.startTime;
    const windows = [['wasm', boot.script, boot.runtime], ['engine', boot.runtime, boot.engine_ready], ['scene', boot.config, boot.scene],
                     ['assets', boot.scene, boot.assets], ['to first frame', boot.assets, boot.first_frame], ['after', boot.first_frame, boot.first_frame + 1500]];
    // the profile's clock vs the page's: the navigation started at the first sample, roughly
    let t = t0;
    const samples = profile.samples.map((id, k) => { t += profile.timeDeltas[k]; return [id, (t - t0) / 1000]; });
    const name = n => { const f = n.callFrame; return `${f.functionName || '(anon)'} ${(f.url || '').split('/').pop()}:${f.lineNumber + 1}`; };
    for (const [w, a, b] of windows) {
      const self = new Map();
      let total = 0;
      for (const [id, ms] of samples) if (ms >= a && ms < b) { const n = byId.get(id); const k = name(n); self.set(k, (self.get(k) || 0) + 1); total++; }
      const rows = [...self.entries()].sort((x, y) => y[1] - x[1]).slice(0, top);
      console.log(`\n== ${w}: ${Math.round(b - a)} ms (${total} samples)`);
      for (const [k, c] of rows) console.log(`  ${(c * 0.2).toFixed(1).padStart(7)} ms  ${k}`);
    }
    console.log('\nboot marks:', JSON.stringify(Object.fromEntries(Object.entries(boot).map(([k, v]) => [k, Math.round(v)]))));
  } finally { await browser.close(); await srv.close(); }
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
