// DOES WEBGPU DRAW, AND DOES WHAT IT DRAWS REACH THE PAGE? (CI: .github/workflows/e2e.yml, docs/ci-e2e.md)
//
// A GPU-less runner has only a software adapter. An adapter and a device are not enough: a WebGPU canvas can render
// correctly and still never be composited. So this clears a canvas to orange every frame on a 127.0.0.1 page in Edge
// (BLISS_CHROMIUM) and checks the colour three ways, per flag set:
//   texture  a render target copied to a buffer and mapped (WebGPU itself, no page)
//   canvas   the WebGPU canvas drawn into a 2D canvas in the page
//   shot     page.screenshot (the compositor: what the suites' screenshots see)
// and prints the adapter, WebGL2's renderer and the browser's own graphics feature status.
// Exit 0 when the FIRST flag set is orange in all three; 1 otherwise.
//   node tools/ci/webgpu_probe.js [--headed] ["--flag-a --flag-b" ...]     (none: BLISS_CHROMIUM_ARGS)
// NODE_PATH must reach playwright (bliss/node_modules). No browser is downloaded: Edge only. --headed needs a display.
'use strict';
const http = require('http');

const EDGE = process.env.BLISS_CHROMIUM;
if (!EDGE) { console.error('FAIL: set BLISS_CHROMIUM to Microsoft Edge'); process.exit(1); }
const HEADED = process.argv.includes('--headed');
const sets = process.argv.slice(2).filter(a => a !== '--headed');
if (!sets.length) sets.push(process.env.BLISS_CHROMIUM_ARGS || '');

const PAGE = '<!doctype html><title>probe</title><body style="margin:0;background:#fff"><canvas id=c width=640 height=360></canvas>';
// the e2e suites' own defaults (tests/lib/e2e_game.js launch), less any flag the set names
const BASE = ['--allow-insecure-localhost', '--enable-gpu', '--ignore-gpu-blocklist',
              '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows'];
const WANT = [204, 77, 26];                                    // the clear colour, 0-255
const orange = p => Array.isArray(p) && WANT.every((v, k) => Math.abs(p[k] - v) <= 3);
const say = p => `${orange(p) ? 'ORANGE' : 'WRONG'} ${JSON.stringify(p)}`;

async function probe(chromium, base, flags) {
  const extra = flags.split(/\s+/).filter(Boolean), name = a => a.split('=')[0];
  const args = BASE.filter(a => !extra.some(x => name(x) === name(a))).concat(extra);
  const browser = await chromium.launch({ executablePath: EDGE, headless: !HEADED, args });
  try {
    const page = await browser.newPage();
    page.setDefaultTimeout(30000);
    await page.goto(base);
    const info = await page.evaluate(async () => {
      const out = {};
      const gl = document.createElement('canvas').getContext('webgl2');
      const ext = gl && gl.getExtension('WEBGL_debug_renderer_info');
      out.webgl2 = gl ? gl.getParameter(ext ? ext.UNMASKED_RENDERER_WEBGL : gl.RENDERER) : null;
      const a = navigator.gpu && await navigator.gpu.requestAdapter();
      if (!a) { out.adapter = null; return out; }
      const i = a.info || {};
      out.adapter = `${i.vendor} / ${i.architecture} / ${i.device} / ${i.description} (fallback ${!!i.isFallbackAdapter})`;
      out.errors = [];
      try {
        const d = await a.requestDevice();
        d.addEventListener('uncapturederror', e => out.errors.push(e.error.message.slice(0, 200)));
        const clear = view => { const e = d.createCommandEncoder();
          e.beginRenderPass({ colorAttachments: [{ view, loadOp: 'clear', storeOp: 'store', clearValue: { r: 0.8, g: 0.3, b: 0.1, a: 1 } }] }).end();
          return e; };
        const tex = d.createTexture({ size: [64, 64], format: 'rgba8unorm', usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
        const b = d.createBuffer({ size: 256 * 64, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
        const e = clear(tex.createView());
        e.copyTextureToBuffer({ texture: tex }, { buffer: b, bytesPerRow: 256 }, [64, 64]);
        d.queue.submit([e.finish()]);
        await b.mapAsync(GPUMapMode.READ);
        out.texture = [...new Uint8Array(b.getMappedRange()).slice(0, 4)];
        const c = document.getElementById('c'), ctx = c.getContext('webgpu');
        ctx.configure({ device: d, format: navigator.gpu.getPreferredCanvasFormat(), alphaMode: 'opaque' });
        const draw = () => d.queue.submit([clear(ctx.getCurrentTexture().createView()).finish()]);
        const two = new OffscreenCanvas(640, 360).getContext('2d', { willReadFrequently: true });
        draw(); two.drawImage(c, 0, 0);                        // in the same task, while the frame's texture is current
        out.canvas = [...two.getImageData(100, 100, 1, 1).data];
        let n = 0; const t0 = performance.now();
        await new Promise(res => { const f = () => { draw(); if (++n === 30) res(); requestAnimationFrame(f); }; requestAnimationFrame(f); });
        out.msPerFrame = Math.round((performance.now() - t0) / 30);
      } catch (e) { out.errors.push('threw: ' + e.message); }
      return out;
    });
    try {
      const png = await page.screenshot({ timeout: 20000 });
      info.shot = await page.evaluate(async b64 => {
        const img = await createImageBitmap(await (await fetch('data:image/png;base64,' + b64)).blob());
        const g = new OffscreenCanvas(img.width, img.height).getContext('2d'); g.drawImage(img, 0, 0);
        return [...g.getImageData(100, 100, 1, 1).data];
      }, png.toString('base64'));
    } catch (e) { info.shot = 'FAILED: ' + e.message.split('\n')[0]; }
    try {
      await page.goto('chrome://gpu'); await page.waitForTimeout(1500);
      const t = await page.evaluate(() => { const out = []; const walk = n => { if (n.shadowRoot) walk(n.shadowRoot); for (const c of n.childNodes) c.nodeType === 3 ? out.push(c.data) : walk(c); }; walk(document.body); return out.join(' ').replace(/\s+/g, ' '); });
      info.status = (/Graphics Feature Status(.{0,900}?)(Problems|Driver Bug|Version Info)/.exec(t) || [, t.slice(0, 300)])[1].trim();
    } catch (e) { info.status = 'unread: ' + e.message.split('\n')[0]; }
    return info;
  } finally { await browser.close().catch(() => {}); }
}

(async () => {
  const { chromium } = require('playwright');
  const srv = http.createServer((q, s) => { s.writeHead(200, { 'content-type': 'text/html' }); s.end(PAGE); });
  await new Promise(res => srv.listen(0, '127.0.0.1', res));
  const base = `http://127.0.0.1:${srv.address().port}/`;
  let firstOk = false;
  for (let k = 0; k < sets.length; k++) {
    console.log(`\n== ${HEADED ? 'headed' : 'headless'}: ${sets[k] || '(no flags)'}`);
    let ok = false;
    try {
      const i = await probe(chromium, base, sets[k]);
      ok = orange(i.texture) && orange(i.canvas) && orange(i.shot);
      console.log(`  adapter ${i.adapter}; webgl2 ${i.webgl2}`);
      console.log(`  texture ${say(i.texture)}; canvas ${say(i.canvas)}; shot ${say(i.shot)}; ${i.msPerFrame} ms a frame; errors ${JSON.stringify(i.errors || [])}`);
      console.log(`  status ${i.status}`);
    } catch (e) { console.log('  launch or page failed: ' + e.message.split('\n')[0]); }
    console.log(ok ? '  WEBGPU REACHES THE PAGE' : '  WEBGPU DOES NOT REACH THE PAGE');
    if (k === 0) firstOk = ok;
  }
  srv.close();
  process.exit(firstOk ? 0 : 1);
})();
