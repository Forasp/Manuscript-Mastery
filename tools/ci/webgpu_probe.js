// WHICH WEBGPU ADAPTER DOES THIS BROWSER GIVE A PAGE? (CI: .github/workflows/e2e.yml)
//
// A GPU-less runner has only a software adapter (Dawn on SwiftShader's Vulkan, or Mesa's lavapipe). This opens
// a blank page on 127.0.0.1 (a secure context) in headless Edge (BLISS_CHROMIUM) once per flag set and prints
// what navigator.gpu hands it: the adapter's vendor, architecture and description, whether it is a fallback
// adapter, its limits against WebGPU's defaults, and WebGL2's renderer string. Exit 0 when the first flag set
// (or BLISS_CHROMIUM_ARGS when none are given) yields an adapter, a device, and a screenshot of a WebGPU
// canvas within 20 s; 1 otherwise.
//
//   node tools/ci/webgpu_probe.js ["--flag-a --flag-b" ["--flag-c" ...]]
// NODE_PATH must reach playwright (bliss/node_modules). No browser is downloaded: Edge only.
'use strict';
const http = require('http');

const EDGE = process.env.BLISS_CHROMIUM;
if (!EDGE) { console.error('FAIL: set BLISS_CHROMIUM to Microsoft Edge'); process.exit(1); }
const sets = process.argv.slice(2);
if (!sets.length) sets.push(process.env.BLISS_CHROMIUM_ARGS || '');

// a WebGPU canvas cleared to a colour every frame, as the game's is: then a screenshot (the e2e suites take
// them, and a compositor that cannot read a WebGPU canvas back hangs there)
const PAGE = '<!doctype html><title>probe</title><canvas id=c width=640 height=360></canvas>';
// the e2e suites' own defaults (tests/lib/e2e_game.js launch), less any flag the set names
const BASE = ['--allow-insecure-localhost', '--enable-gpu', '--ignore-gpu-blocklist',
              '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows'];

async function probe(chromium, base, flags) {
  const extra = flags.split(/\s+/).filter(Boolean), name = a => a.split('=')[0];
  const args = BASE.filter(a => !extra.some(x => name(x) === name(a))).concat(extra);
  const browser = await chromium.launch({ executablePath: EDGE, headless: true, args });
  try {
    const page = await browser.newPage();
    const logs = [];
    page.on('console', m => logs.push(m.type() + ': ' + m.text()));
    await page.goto(base);
    const info = await page.evaluate(async () => {
      const out = { gpu: !!navigator.gpu };
      try {
        const gl = document.createElement('canvas').getContext('webgl2');
        const ext = gl && gl.getExtension('WEBGL_debug_renderer_info');
        out.webgl2 = gl ? (ext ? gl.getParameter(ext.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER)) : null;
      } catch (e) { out.webgl2 = 'error: ' + e.message; }
      if (!navigator.gpu) return out;
      const a = await navigator.gpu.requestAdapter();
      if (!a) { out.adapter = null; return out; }
      const i = a.info || (a.requestAdapterInfo ? await a.requestAdapterInfo() : {});
      out.adapter = { vendor: i.vendor, architecture: i.architecture, device: i.device, description: i.description,
                      fallback: a.isFallbackAdapter === undefined ? (i.isFallbackAdapter || false) : a.isFallbackAdapter };
      out.features = [...a.features].sort();
      out.limits = { maxTextureDimension2D: a.limits.maxTextureDimension2D, maxTextureArrayLayers: a.limits.maxTextureArrayLayers,
                     maxStorageBufferBindingSize: a.limits.maxStorageBufferBindingSize, maxBufferSize: a.limits.maxBufferSize,
                     maxBindGroups: a.limits.maxBindGroups, maxComputeWorkgroupStorageSize: a.limits.maxComputeWorkgroupStorageSize };
      try {
        const d = await a.requestDevice();
        out.device = !!d;
        const ctx = document.getElementById('c').getContext('webgpu');
        const format = navigator.gpu.getPreferredCanvasFormat();
        ctx.configure({ device: d, format, alphaMode: 'opaque' });
        let n = 0;
        const t0 = performance.now();
        await new Promise(res => {
          const f = () => {
            const e = d.createCommandEncoder();
            const p = e.beginRenderPass({ colorAttachments: [{ view: ctx.getCurrentTexture().createView(), loadOp: 'clear', storeOp: 'store',
                                                              clearValue: { r: 0.8, g: 0.3, b: 0.1, a: 1 } }] });
            p.end(); d.queue.submit([e.finish()]);
            if (++n >= 30) res(); else requestAnimationFrame(f);
          };
          requestAnimationFrame(f);
        });
        out.msPerFrame = Math.round((performance.now() - t0) / n);
        window.__dev = d; window.__ctx = ctx;
        // keep drawing, as the game does
        const g = () => { const e = d.createCommandEncoder();
          const p = e.beginRenderPass({ colorAttachments: [{ view: ctx.getCurrentTexture().createView(), loadOp: 'clear', storeOp: 'store',
                                                            clearValue: { r: 0.8, g: 0.3, b: 0.1, a: 1 } }] });
          p.end(); d.queue.submit([e.finish()]); requestAnimationFrame(g); };
        requestAnimationFrame(g);
      } catch (e) { out.device = 'error: ' + e.message; }
      return out;
    });
    if (info.device === true) {
      const t = Date.now();
      try {
        const png = await page.screenshot({ timeout: 20000 });
        info.screenshot = `${Date.now() - t} ms, ${png.length} bytes`;
        // the canvas's colour came through (not a blank or black page)
        info.screenshotPixel = await page.evaluate(async b64 => {
          const img = await createImageBitmap(await (await fetch('data:image/png;base64,' + b64)).blob());
          const c = new OffscreenCanvas(img.width, img.height), g = c.getContext('2d');
          g.drawImage(img, 0, 0);
          return [...g.getImageData(100, 100, 1, 1).data];
        }, png.toString('base64'));
      } catch (e) { info.screenshot = 'FAILED: ' + e.message.split('\n')[0]; }
    }
    return { info, logs };
  } finally {
    await browser.close().catch(() => {});
  }
}

(async () => {
  const { chromium } = require('playwright');
  const srv = http.createServer((q, s) => { s.writeHead(200, { 'content-type': 'text/html' }); s.end(PAGE); });
  await new Promise(res => srv.listen(0, '127.0.0.1', res));
  const base = `http://127.0.0.1:${srv.address().port}/`;
  let firstOk = false;
  for (let k = 0; k < sets.length; k++) {
    console.log(`\n== flags: ${sets[k] || '(none)'}`);
    try {
      const { info, logs } = await probe(chromium, base, sets[k]);
      console.log(JSON.stringify(info, null, 2));
      for (const l of logs.slice(0, 10)) console.log('  [page] ' + l);
      const ok = !!(info.adapter && info.device === true && /^\d+ ms/.test(info.screenshot || ''));
      console.log(ok ? 'ADAPTER OK' : 'NO ADAPTER/DEVICE');
      if (k === 0) firstOk = ok;
    } catch (e) {
      console.log('launch failed: ' + e.message.split('\n')[0]);
    }
  }
  srv.close();
  process.exit(firstOk ? 0 : 1);
})();
