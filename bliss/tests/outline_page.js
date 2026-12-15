// SILHOUETTE OUTLINES, DRAWN AND READ BACK (2026-12-14; docs/lighting.md > Outlines).
//
// The renderer alone (shell/rhi_webgpu.js, shell/rhi_lighting.js; no engine, no game) draws a few boxes in
// headless Edge under both lighting models, with the list bliss_render_outlines would give it, and the
// picture's pixels are read back:
//   * a near box and a far one have a line of the SAME width, the one asked for, in the exact colour;
//   * a box half behind another is outlined where it shows, and nothing is drawn over the middle of the one
//     in front; with OUTLINE_THROUGH a hidden box's line shows through;
//   * two touching outlined boxes have a line between them; a box and its part (one object) have none;
//   * nothing outlined: the picture is the one drawn without the feature, and the mask is let go.
// Then the GPU cost (timestamps): 0, 1 and 50 outlined boxes at 1920 x 1080, printed.
//
//   BLISS_CHROMIUM=<msedge.exe> node tests/outline_page.js [--shots <dir>] [--no-perf]
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { startStaticServer } = require('../tools/static_server.js');
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };

const PAGE = `<!DOCTYPE html><body style="margin:0;background:#000"><canvas id="c" style="display:block"></canvas>
<script src="/shell/rhi_webgpu.js"></script><script src="/shell/rhi_lighting.js"></script><script>
const N = 16;
function cube() {
  const v = [], F = [[0,0,1],[0,0,-1],[1,0,0],[-1,0,0],[0,1,0],[0,-1,0]];
  for (const n of F) {
    const a = n[0] ? [0,1,0] : [1,0,0], b = [n[1]*a[2]-n[2]*a[1], n[2]*a[0]-n[0]*a[2], n[0]*a[1]-n[1]*a[0]];
    const p = (s, t) => [0,1,2].map(k => (n[k] + a[k]*s + b[k]*t) * 0.5);
    for (const [s, t] of [[-1,-1],[1,-1],[1,1],[-1,-1],[1,1],[-1,1]]) v.push(...p(s, t), ...n, 0, 0);
  }
  return new Float32Array(v);
}
// boxes: [x, y, z, size]; outlines: [box, object, r, g, b, a, width, flags]
window.setup = (w, h) => new Promise((ok, no) => {
  const c = document.getElementById('c'); c.width = w; c.height = h; c.style.width = w + 'px'; c.style.height = h + 'px';
  if (!BlissWebGPU.init(c, [], [], () => ok(true), () => no(new Error(BlissWebGPU.failReason)))) no(new Error('no WebGPU'));
});
window.draw = (model, boxes, outs) => {
  const c = document.getElementById('c');
  window.mesh = window.mesh || { slot: BlissWebGPU.registerMesh(cube(), null, null) };
  const inst = new Float32Array(boxes.length * N);
  boxes.forEach((b, k) => inst.set([b[0], b[1], b[2], 0, 0, 0, 1, b[3], 0.35, 0.3, 0.28, 0, 1, 1, 1, 0], k * N));
  const f = 1 / Math.tan(Math.PI / 6), n = 0.05, r = 300, asp = c.width / c.height;
  const VP = new Float32Array([f / asp,0,0,0, 0,f,0,0, 0,0,(r+n)/(n-r),-1, 0,0,2*r*n/(n-r),0]);
  const recs = new Float32Array(Math.max(1, outs.length) * 8);
  outs.forEach((o, k) => recs.set(o, k * 8));
  BlissWebGPU.outlines({ HEAPF32: recs, _bliss_render_outline_set_count: () => outs.length, _bliss_render_outline_count: () => outs.length, _bliss_render_outlines: () => 0 });
  const env = new Float32Array(24).fill(0); env[0] = env[1] = env[2] = env[3] = 0.4;
  const X = model !== 'advanced' ? null : { advanced: true, lights: new Float32Array(21), lightCount: 0, lightStride: 21, env,
    material: () => null, lods: null, basis: new Float32Array([1,0,0, 0,1,0, 0,0,-1]), fovY: Math.PI / 3, time: 1, dt: 0.016,
    emitterCount: 0, decalCount: 0, shimmerCount: 0, animCount: 0, attachCount: 0, particleTime: 1 };
  BlissWebGPU.render(VP, [0,0,0], { sky: [0.02,0.02,0.04], lightDir: [0.3,-0.8,-0.5], lightCol: [1,1,1] },
                     inst, new Int32Array([1, 0, 0, boxes.length]), () => window.mesh.slot, 1, null, X);
  return BlissWebGPU.lastModel;
};
window.frames = async (n, ...a) => { let m; for (let k = 0; k < n; k++) { await new Promise(r => requestAnimationFrame(r)); m = draw(...a); } return m; };
</script></body>`;

const Y = [1, 0.8, 0.2], C = [0.2, 0.9, 1], G = [0.3, 1, 0.3];
const THROUGH = 2;
(async () => {
  const srv = await startStaticServer({ root: path.join(__dirname, '..'), port: 0 });
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), headless: true,
    args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11', '--disable-dawn-features=timestamp_quantization'] });
  let bad = 0;
  const ok = (c, m) => { console.log((c ? '  ok   ' : '  FAIL ') + m); if (!c) bad++; };
  const shots = arg('shots', null);
  if (shots) fs.mkdirSync(shots, { recursive: true });
  try {
    const page = await browser.newPage({ viewport: { width: 1280, height: 720 } });
    const said = [];
    page.on('console', m => { if (m.type() === 'error' || /WebGPU error|outlines:|not valid|invalid/i.test(m.text())) said.push(m.text()); });
    page.on('pageerror', e => said.push(e.message));
    await page.route('**/outline_page.html', r => r.fulfill({ contentType: 'text/html', body: PAGE }));
    await page.goto(srv.url + 'outline_page.html');
    await page.evaluate(() => setup(1280, 720));
    // the picture's pixels, and: how many on a row / column from..to are (nearly) a colour
    const grab = async name => {
      const png = await page.screenshot(shots ? { path: path.join(shots, name + '.png') } : {});
      await page.evaluate(async b64 => {
        const img = await createImageBitmap(await (await fetch('data:image/png;base64,' + b64)).blob());
        const g = new OffscreenCanvas(img.width, img.height).getContext('2d'); g.drawImage(img, 0, 0);
        window.px = g.getImageData(0, 0, img.width, img.height);
      }, png.toString('base64'));
    };
    const runs = (col, x0, y0, x1, y1) => page.evaluate(([col, x0, y0, x1, y1]) => {
      // the lengths of the runs of that colour along a straight row or column
      const out = []; let n = 0;
      const len = Math.max(x1 - x0, y1 - y0);
      for (let k = 0; k <= len; k++) {
        const x = x1 > x0 ? x0 + k : x0, y = y1 > y0 ? y0 + k : y0, o = (y * px.width + x) * 4;
        const hit = [0, 1, 2].every(c => Math.abs(px.data[o + c] - col[c] * 255) < 14);
        if (hit) n++; else if (n) { out.push(n); n = 0; }
      }
      if (n) out.push(n);
      return out;
    }, [col, x0, y0, x1, y1]);
    const count = (col, x0, y0, x1, y1) => page.evaluate(([col, x0, y0, x1, y1]) => {
      let n = 0;
      for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) { const o = (y * px.width + x) * 4; if ([0, 1, 2].every(c => Math.abs(px.data[o + c] - col[c] * 255) < 14)) n++; }
      return n;
    }, [col, x0, y0, x1, y1]);
    // where a world point lands: f = 1 / tan 30, 1280 x 720
    const at = (x, y, z) => [Math.round(640 + x / -z * 623.54), Math.round(360 - y / -z * 623.54)];
    for (const model of ['simple', 'advanced']) {
      const boxes = [
        [-2.6, 0.6, -5, 1], [-9, 11, -40, 2],              // 0 near, 1 far: the same line
        [0, 0.6, -7, 1.2], [0.5, 0.6, -5, 0.8],             // 2 half behind 3
        [2.2, 0.6, -9, 1], [1.5, 0.4, -6, 1.6],             // 4 hidden behind 5
        [-1, -1.5, -5, 0.8], [-0.2, -1.5, -5, 0.8],         // 6 and 7 touch: two objects
        [1.4, -1.5, -5, 0.8], [2.2, -1.5, -5, 0.8] ];       // 8 and 9 touch: one object
      const o = (box, id, c, w, f) => [box, id, c[0], c[1], c[2], 1, w, f || 0];
      const outs = [o(0, 1, Y, 3), o(1, 2, Y, 3), o(2, 3, C, 3), o(4, 4, G, 3, THROUGH), o(6, 5, Y, 3), o(7, 6, C, 3), o(8, 7, Y, 3), o(9, 7, Y, 3)];
      const got = await page.evaluate(a => frames(60, ...a), [model, boxes, []]);
      ok(got === model, `${model}: the ${got} model drew`);
      await grab(model + '_none');
      ok(await count(Y, 0, 0, 1280, 720) === 0 && await count(C, 0, 0, 1280, 720) === 0, `${model}: nothing outlined, no line`);
      ok(!(await page.evaluate(() => BlissWebGPU.outlineStats.mask)), `${model}: nothing outlined, no mask made`);
      await page.evaluate(a => frames(90, ...a), [model, boxes, outs]);
      await grab(model + '_outlines');
      const near = at(-2.6, 0.6, -4.5), far = at(-9, 11, -39);
      const rn = await runs(Y, near[0] - 140, near[1], near[0] + 150, near[1]), rf = await runs(Y, far[0] - 40, far[1], far[0] + 40, far[1]);
      ok(rn.length === 2 && rn.every(v => v === 3), `${model}: the near box's line is 3 px on both sides (${rn})`);
      ok(rf.length === 2 && rf.every(v => v === 3), `${model}: the far box's line is 3 px too (${rf})`);
      // the box behind: outlined at its left and top, and the middle of the one in front is clean
      const l = at(-0.6, 0.6, -6.4), front = at(0.5, 0.6, -4.6);
      const rl = await runs(C, l[0] - 25, l[1], l[0] + 25, l[1]);
      ok(rl.length === 1 && rl[0] === 3, `${model}: a half-hidden box is outlined where it shows (${rl})`);
      ok(await count(C, front[0] - 40, front[1] - 40, front[0] + 40, front[1] + 40) === 0, `${model}: no line across the box in front of it`);
      const thr = at(2.2, 0.6, -8.5);
      const rt = await runs(G, thr[0] - 70, thr[1], thr[0] + 70, thr[1]);
      ok(rt.length === 2, `${model}: OUTLINE_THROUGH shows a hidden box's line (${rt})`);
      const t2 = at(-0.6, -1.5, -4.6), t1 = at(1.8, -1.5, -4.6);
      const two = await runs(C, t2[0] - 20, t2[1], t2[0] + 20, t2[1]);
      ok(two.length === 1 && two[0] >= 3, `${model}: two touching objects have a line between them (${two})`);
      ok(await count(Y, t1[0] - 20, t1[1] - 10, t1[0] + 20, t1[1] + 10) === 0, `${model}: one object of two boxes has none inside`);
      // hidden, not THROUGH: nothing
      await page.evaluate(a => frames(5, ...a), [model, boxes, [o(4, 1, G, 3)]]);
      await grab(model + '_hidden');
      ok(await count(G, 0, 0, 1280, 720) === 0, `${model}: a fully hidden box has no line without OUTLINE_THROUGH`);
      await page.evaluate(a => frames(300, ...a), [model, boxes, []]);
      await grab(model + '_after');
      ok(await count(Y, 0, 0, 1280, 720) === 0, `${model}: cleared, the lines are gone`);
      ok(!(await page.evaluate(() => BlissWebGPU.outlineStats.mask)), `${model}: idle, the mask is let go`);
    }
    if (!process.argv.includes('--no-perf')) {
      await page.setViewportSize({ width: 1920, height: 1080 });
      await page.evaluate(() => { const c = document.getElementById('c'); c.width = 1920; c.height = 1080; c.style.width = '1920px'; c.style.height = '1080px'; });
      if (!(await page.evaluate(() => BlissWebGPU.hasTimestamps))) console.log('  (no GPU timestamps here: no cost measured)');
      else {
        const boxes = [];
        for (let k = 0; k < 50; k++) boxes.push([(k % 10 - 4.5) * 0.62, (Math.floor(k / 10) - 2) * 0.62, -4.5, 0.5]);
        for (const [n, w] of [[0, 3], [1, 3], [50, 2], [50, 3], [50, 4], [50, 8], [0, 3]]) {
          const outs = boxes.slice(0, n).map((b, k) => [k, k + 1, ...Y, 1, w, 0]);
          const r = await page.evaluate(async a => {
            const got = [], tot = []; let cpu = 0;
            BlissWebGPU.setGpuTiming((tag, t) => { got.push(t['gpu.outline'] || 0); let s = 0; for (const k in t) s += t[k]; tot.push(s); });
            for (let k = 0; k < 150; k++) { await new Promise(r => requestAnimationFrame(r)); BlissWebGPU.beginGpuFrame(k); const t0 = performance.now(); draw(...a); cpu += performance.now() - t0; }
            await new Promise(r => setTimeout(r, 300)); BlissWebGPU.setGpuTiming(null);
            const med = v => v.slice(20).sort((x, y) => x - y)[Math.floor((v.length - 20) / 2)];
            return { outline: med(got), total: med(tot), cpu: cpu / 150, box: BlissWebGPU.outlineStats.box, gpu: BlissWebGPU.adapterInfo };
          }, ['advanced', boxes, outs]);
          console.log(`  cost: ${String(n).padStart(2)} outlined, ${w} px, 1920x1080: gpu.outline ${r.outline.toFixed(3)} ms of ${r.total.toFixed(2)}, cpu ${r.cpu.toFixed(2)} ms a frame, box ${(r.box / 2073600 * 100).toFixed(0)} % of the screen (${r.gpu && r.gpu.vendor})`);
          if (!n) ok(r.outline < 0.02, 'nothing outlined costs nothing');
        }
        // what a frame leaves for the garbage collector, and its CPU time: none outlined and one, alternated
        const cdp = await page.context().newCDPSession(page);
        await cdp.send('HeapProfiler.enable');
        const used = async () => (await cdp.send('Runtime.getHeapUsage')).usedSize;
        const tot = { 0: [], 1: [] };
        for (let rep = 0; rep < 4; rep++) for (const n of [0, 1]) {
          const outs = boxes.slice(0, n).map((b, k) => [k, k + 1, ...Y, 1, 3, 0]);
          await page.evaluate(a => frames(20, ...a), ['advanced', boxes, outs]);
          await cdp.send('HeapProfiler.collectGarbage');
          const h0 = await used(), cpu = await page.evaluate(async a => {
            let t = 0; for (let k = 0; k < 120; k++) { await new Promise(r => requestAnimationFrame(r)); const t0 = performance.now(); draw(...a); t += performance.now() - t0; }
            return t / 120;
          }, ['advanced', boxes, outs]);
          tot[n].push([(await used() - h0) / 120, cpu]);
        }
        const mid = (v, k) => v.map(x => x[k]).sort((x, y) => x - y)[v.length >> 1];
        console.log(`  garbage a frame (this page's own inputs included): none ${(mid(tot[0], 0) / 1024).toFixed(1)} KB, one outlined ${(mid(tot[1], 0) / 1024).toFixed(1)} KB; ` +
                    `cpu ${mid(tot[0], 1).toFixed(3)} and ${mid(tot[1], 1).toFixed(3)} ms`);
      }
    }
    ok(!said.length, 'no WebGPU error or warning' + (said.length ? ': ' + said.slice(0, 4).join(' | ').slice(0, 900) : ''));
  } finally { await browser.close(); await srv.close(); }
  console.log(bad ? `outline_page: ${bad} FAILED` : 'outline_page: OK');
  process.exit(bad ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
