// pixpath_probe.js <project assets dir> [per type, default 12]: the material maps' two upload paths side by side, in
// headless Edge (BLISS_CHROMIUM), on a blank page served from 127.0.0.1 (fp-memory, 2026-12-11; the lead: "a visible
// colour shift is a blocker"):
//   BITMAP (until bliss c9dca7e's parent): ImageDecoder frame -> createImageBitmap -> copyExternalImageToTexture
//   PIXELS (rhi_lighting ▸ decodeImage now): ImageDecoder frame -> VideoFrame.copyTo RGBA -> queue.writeTexture
// Both with the shell's options (colorSpaceConversion 'none', premultiplyAlpha 'none'), into rgba8unorm textures,
// read back from the GPU and compared byte by byte. Files: the maps the project's .bmat files name, the first N of
// each type (jpg, webp, png) in name order. Per file: max and mean difference, the share of bytes more than 2 apart,
// the mean per channel; per type, the worst. Exit 0 when every file decoded both ways (the numbers are the verdict),
// 1 when a file failed either way.
// YUV (2026-12-11, after GH3e: PIXELS took a JPEG's chroma nearest-neighbour, up to 47 apart at colour edges): a 4:2:0
// frame copied out as its Y, U, V planes and made RGB by the shell's own shader (WGSL_YUV, read from
// bliss/shell/rhi_webgpu.js), in its four modes: bilinear chroma + libyuv integers (the shell's default, mode 0),
// nearest chroma (1), float matrix (2), both (3), filtered chroma unrounded + float matrix (4), libjpeg's fancy
// upsampling rounding and integer matrix (8). Each against BITMAP; the frame's colorSpace printed. Also copyTo
// with colorSpace 'srgb' (the lead's first try). The lead's bar: within 1 level of BITMAP, else JPEGs stay bitmaps
// (lighting.image_jpeg 'bitmap').
'use strict';
const http = require('http'), fs = require('fs'), path = require('path');
require(path.join(__dirname, '..', '..', 'tests', 'lib', 'no_real_pointer_lock.js'));   // no automated Edge ever takes a real pointer lock
const { chromium } = require('playwright');
const [, , assetsDir, perArg, blissArg] = process.argv;
const BLISS = blissArg || path.join(__dirname, '..', '..', 'bliss');
const rhi = fs.readFileSync(path.join(BLISS, 'shell', 'rhi_webgpu.js'), 'utf8');
const wgsl = name => { const m = new RegExp('const ' + name + ' = (?:WGSL_POST_VS \\+ )?/\\* wgsl \\*/`([^`]*)`').exec(rhi); return m && m[1]; };
const POST_VS = wgsl('WGSL_POST_VS'), YUV_FS = wgsl('WGSL_YUV');
// the shell's default mode (const YUV = { mode: N }): the GUARD holds it to the lead's bar (2026-12-11): on every JPEG no
// byte more than 2 apart from the ImageBitmap path, and the mean |diff| <= 0.25; exit 1 when it does not
const DEF_MODE = +((/const YUV = \{ mode: (\d+)/.exec(rhi) || [, 0])[1]);   // the guard covers every 4:2:0 frame (JPEG, lossy WebP)
if (!POST_VS || !YUV_FS) { console.error('no WGSL_YUV in ' + BLISS + '/shell/rhi_webgpu.js (bliss before the YUV path?)'); process.exit(2); }
if (!assetsDir) { console.error('usage: node pixpath_probe.js <project assets dir> [per type]'); process.exit(2); }
const PER = +perArg || 12;
const TYPES = { jpg: 'image/jpeg', jpeg: 'image/jpeg', webp: 'image/webp', png: 'image/png' };

// the maps the .bmat files name, found in the assets tree by file name
const files = new Map();                                  // name -> path
(function walk(d) { for (const e of fs.readdirSync(d, { withFileTypes: true })) {
  const p = path.join(d, e.name);
  if (e.isDirectory()) walk(p); else if (/\.(jpe?g|webp|png)$/i.test(e.name) && !files.has(e.name)) files.set(e.name, p);
} })(assetsDir);
const named = new Set();
(function walk(d) { for (const e of fs.readdirSync(d, { withFileTypes: true })) {
  const p = path.join(d, e.name);
  if (e.isDirectory()) walk(p);
  else if (e.name.endsWith('.bmat')) for (const m of fs.readFileSync(p, 'utf8').matchAll(/"([^"\/\\]+\.(?:jpe?g|webp|png))"/gi)) named.add(m[1]);
} })(assetsDir);
const pick = {};
for (const n of [...named].sort()) {
  if (!files.has(n)) continue;
  let ext = n.split('.').pop().toLowerCase().replace('jpeg', 'jpg');
  // a lossy WebP (a 'VP8 ' chunk, not 'VP8L') decodes to a limited-range 4:2:0 frame: its own sample (GH3f: 776 of the
  // maps are lossy WebPs; the first 12 WebPs by name were all lossless)
  if (ext === 'webp') { const hb = Buffer.alloc(64), fd = fs.openSync(files.get(n), 'r'); fs.readSync(fd, hb, 0, 64, 0); fs.closeSync(fd);
                        if (!hb.toString('latin1').includes('VP8L')) ext = 'webp-lossy'; }
  (pick[ext] = pick[ext] || []);
  if (pick[ext].length < PER) pick[ext].push(n);
}
const list = Object.values(pick).flat();
if (!list.length) { console.error('no material maps found under ' + assetsDir); process.exit(2); }

const srv = http.createServer((q, r) => {
  const u = decodeURIComponent(q.url.split('?')[0]);
  if (u === '/favicon.ico') { r.writeHead(204); r.end(); return; }
  if (u === '/') { r.writeHead(200, { 'content-type': 'text/html' }); r.end('<!doctype html><title>pixel path probe</title>'); return; }
  const f = files.get(path.basename(u));
  if (u.startsWith('/maps/') && f) { r.writeHead(200, { 'content-type': TYPES[f.split('.').pop().toLowerCase()] || 'application/octet-stream' }); r.end(fs.readFileSync(f)); return; }
  r.writeHead(404); r.end();
});
srv.listen(0, '127.0.0.1', async () => {
  const base = `http://127.0.0.1:${srv.address().port}/`;
  const browser = await chromium.launch({ executablePath: process.env.BLISS_CHROMIUM, headless: true,
    args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
  let failed = 0;
  try {
    const page = await browser.newPage();
    page.on('console', m => { if (m.type() === 'error') console.log('  page:', m.text()); });
    await page.goto(base);
    const res = await page.evaluate(async ({ names, code }) => {
      const OPTS = { colorSpaceConversion: 'none', premultiplyAlpha: 'none' };
      const ad = await navigator.gpu.requestAdapter(); const D = await ad.requestDevice();
      const mod = D.createShaderModule({ code });
      const info = await mod.getCompilationInfo();
      const errs = info.messages.filter(m => m.type === 'error');
      if (errs.length) return { wgslError: errs.map(m => `${m.lineNum}:${m.linePos} ${m.message}`).join('; ') };
      const bgl = D.createBindGroupLayout({ entries: [0, 1, 2].map(i => ({ binding: i, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: 'float' } }))
        .concat([{ binding: 3, visibility: GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } }]) });
      const pipe = D.createRenderPipeline({ layout: D.createPipelineLayout({ bindGroupLayouts: [bgl] }),
        vertex: { module: mod, entryPoint: 'vs' }, fragment: { module: mod, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] },
        primitive: { topology: 'triangle-list' } });
      const out = [];
      for (const name of names) {
        const dead = [];
        try {
          const r = await fetch('maps/' + encodeURIComponent(name));
          const type = r.headers.get('content-type');
          const dec = new ImageDecoder({ data: await r.arrayBuffer(), type, ...OPTS });
          const { image } = await dec.decode();
          const w = image.visibleRect.width, h = image.visibleRect.height, bpr = Math.ceil(w * 4 / 256) * 256;
          const fmt = image.format, cs = image.colorSpace ? image.colorSpace.toJSON() : null;
          const rgba = new Uint8Array(w * h * 4);
          await image.copyTo(rgba, { format: 'RGBA' });
          // the lead's first try: copyTo told the colour space outright
          let srgb = new Uint8Array(w * h * 4), srgbErr = null;
          try { await image.copyTo(srgb, { format: 'RGBA', colorSpace: 'srgb' }); } catch (e) { srgb = null; srgbErr = String(e && e.message || e); }
          let planes = null, layout = null;
          if (fmt === 'I420') { planes = new Uint8Array(image.allocationSize()); layout = await image.copyTo(planes); }
          const bmp = await createImageBitmap(image, OPTS);
          image.close(); dec.close();
          const mk = () => { const t = D.createTexture({ size: [w, h, 1], format: 'rgba8unorm',
            usage: GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC | GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.RENDER_ATTACHMENT }); dead.push(t); return t; };
          const read = async t => {
            const b = D.createBuffer({ size: bpr * h, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ }); dead.push(b);
            const enc = D.createCommandEncoder();
            enc.copyTextureToBuffer({ texture: t }, { buffer: b, bytesPerRow: bpr }, [w, h, 1]);
            D.queue.submit([enc.finish()]);
            await b.mapAsync(GPUMapMode.READ);
            return new Uint8Array(b.getMappedRange());
          };
          const diff = (A, B) => {
            let max = 0, sum = 0, over = 0, sgn = 0; const ch = [0, 0, 0, 0];
            for (let y = 0; y < h; y++) for (let x = 0, i = y * bpr; x < w * 4; x++, i++) {
              const s = B[i] - A[i], d = s < 0 ? -s : s;
              if (d > max) max = d; sum += d; sgn += s; if (d > 2) over++; ch[x & 3] += d;
            }
            const n = w * h * 4;
            return { max, mean: sum / n, signed: sgn / n, over2: over / n, ch: ch.map(c => c / (n / 4)) };
          };
          const ta = mk(); D.queue.copyExternalImageToTexture({ source: bmp }, { texture: ta }, [w, h, 1]); bmp.close();
          const A = await read(ta);
          const tb = mk(); D.queue.writeTexture({ texture: tb }, rgba, { bytesPerRow: w * 4, rowsPerImage: h }, [w, h, 1]);
          const res = { name, type, format: fmt, cs, w, h, rgba: diff(A, await read(tb)) };
          if (srgb) { const ts = mk(); D.queue.writeTexture({ texture: ts }, srgb, { bytesPerRow: w * 4, rowsPerImage: h }, [w, h, 1]); res.srgb = diff(A, await read(ts)); }
          else res.srgbErr = srgbErr;
          if (planes) {
            const cw = (w + 1) >> 1, chh = (h + 1) >> 1;
            const plane = (pw, ph, l) => { const t = D.createTexture({ size: [pw, ph, 1], format: 'r8unorm', usage: GPUTextureUsage.COPY_DST | GPUTextureUsage.TEXTURE_BINDING });
              dead.push(t); D.queue.writeTexture({ texture: t }, planes, { offset: l.offset, bytesPerRow: l.stride, rowsPerImage: ph }, [pw, ph, 1]); return t; };
            const ty = plane(w, h, layout[0]), tu = plane(cw, chh, layout[1]), tv = plane(cw, chh, layout[2]);
            res.yuv = [];
            for (const mode of [0, 1, 2, 3, 4, 8]) {
              const ub = D.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }); dead.push(ub);
              D.queue.writeBuffer(ub, 0, new Uint32Array([cw, chh, mode | (cs && cs.fullRange === false ? 16 : 0), 0]));   // as putYuv
              const bg = D.createBindGroup({ layout: bgl, entries: [{ binding: 0, resource: ty.createView() }, { binding: 1, resource: tu.createView() },
                { binding: 2, resource: tv.createView() }, { binding: 3, resource: { buffer: ub } }] });
              const tc = mk(), enc = D.createCommandEncoder();
              const p = enc.beginRenderPass({ colorAttachments: [{ view: tc.createView(), loadOp: 'clear', storeOp: 'store', clearValue: { r: 0, g: 0, b: 0, a: 1 } }] });
              p.setPipeline(pipe); p.setBindGroup(0, bg); p.draw(3); p.end();
              D.queue.submit([enc.finish()]);
              res.yuv.push(diff(A, await read(tc)));
            }
          }
          out.push(res);
        } catch (e) { out.push({ name, err: String(e && e.message || e) }); }
        finally { for (const x of dead) x.destroy(); }
      }
      return out;
    }, { names: list, code: POST_VS + YUV_FS });
    if (res.wgslError) { console.log('FAIL the shell\'s WGSL_YUV does not compile: ' + res.wgslError); process.exitCode = 1; return; }
    const MODE_IDS = [0, 1, 2, 3, 4, 8];
    const MODES = ['yuv bilinear+libyuv', 'yuv nearest+libyuv', 'yuv bilinear+float', 'yuv nearest+float', 'yuv bilinear unrounded+float', 'yuv libjpeg fancy+matrix']
      .map((s, i) => MODE_IDS[i] === DEF_MODE ? s + ' (default)' : s);
    let guardBad = 0, guardN = 0;
    const fmtD = x => `max ${x.max}, mean ${x.mean.toFixed(3)}, signed ${x.signed >= 0 ? '+' : ''}${x.signed.toFixed(3)}, >2 apart ${(x.over2 * 100).toFixed(3)} %, per channel ${x.ch.map(v => v.toFixed(3)).join('/')}`;
    const byKey = {};
    const add = (key, name, d) => { const t = byKey[key] = byKey[key] || { n: 0, same: 0, max: 0, mean: 0, signed: 0, worst: null };
      t.n++; if (d.max === 0) t.same++; if (d.max <= 1) t.le1 = (t.le1 || 0) + 1; t.mean += d.mean; t.signed += d.signed; if (d.max > t.max) t.max = d.max;
      if (!t.worst || d.mean > t.worst.mean) t.worst = { name, ...d }; };
    for (const x of res) {
      if (x.err) { failed++; console.log(`FAIL ${x.name}: ${x.err}`); continue; }
      console.log(`${x.rgba.max === 0 ? 'same' : 'diff'} ${x.name} (${x.type}, frame ${x.format}, ${x.w}x${x.h}${x.cs ? ', colorSpace ' + JSON.stringify(x.cs) : ''})`);
      const T = x.type + (x.format === 'I420' ? (x.cs && x.cs.fullRange === false ? ' 4:2:0 limited' : ' 4:2:0') : '');
      console.log(`    rgba (copyTo): ${fmtD(x.rgba)}`); add(`${T} rgba (copyTo)`, x.name, x.rgba);
      if (x.srgb) { console.log(`    rgba (copyTo, colorSpace srgb): ${fmtD(x.srgb)}`); add(`${T} rgba (copyTo, colorSpace srgb)`, x.name, x.srgb); }
      else console.log(`    rgba (copyTo, colorSpace srgb): refused: ${x.srgbErr}`);
      if (x.yuv) x.yuv.forEach((d, m) => { console.log(`    ${MODES[m]}: ${fmtD(d)}`); add(`${T} ${MODES[m]}`, x.name, d);
        if (MODE_IDS[m] === DEF_MODE) { guardN++; if (d.max > 2 || d.mean > 0.25) { guardBad++; console.log(`    GUARD FAIL ${x.name}: max ${d.max}, mean ${d.mean.toFixed(3)}`); } } });
    }
    console.log('');
    for (const [key, t] of Object.entries(byKey))
      console.log(`${key}: ${t.n} files, ${t.same} identical, ${t.le1 || 0} within 1; max difference ${t.max}, mean ${(t.mean / t.n).toFixed(3)}, signed ${(t.signed / t.n).toFixed(3)} (worst ${t.worst.name}: mean ${t.worst.mean.toFixed(3)}, >2 apart ${(t.worst.over2 * 100).toFixed(2)} %)`);
    console.log(failed ? `\n${failed} file(s) failed` : '\nevery file decoded every way');
    console.log(`GUARD ${guardBad || !guardN ? 'FAIL' : 'PASS'}: the shell's default YUV mode ${DEF_MODE} on ${guardN} 4:2:0 maps (JPEG, lossy WebP), ${guardBad} past the bar (max <= 2, mean <= 0.25 a file)`);
    if (guardBad || !guardN) process.exitCode = 1;
  } finally { await browser.close(); srv.close(); }
  process.exit(process.exitCode || (failed ? 1 : 0));
});
