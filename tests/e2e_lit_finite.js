#!/usr/bin/env node
// EVERY PIXEL OF THE LIT IMAGE IS A NUMBER (2026-12-15: white glowing dots. One invalid pixel in the lit image is drawn
// black, and the bloom spreads it into a white disc some 60 pixels wide).
//
// Stands at every room's marker and looks four ways, reads the lit image back from the GPU (the HDR scene, after every
// scene pass and before the bloom and the tone curve) and FAILS on any pixel that is NaN, infinite, or brighter than --max.
// The default --max, 100, is ten times the brightest pixel measured (9.4, the Chapel of Rites) over 200 views on 2026-12-15.
// WebGPU and the advanced lighting only; on any other renderer it fails rather than pass without looking.
//
//   BLISS_CHROMIUM=<msedge> NODE_PATH=<playwright's node_modules> node tests/e2e_lit_finite.js
//        [--web build/web/bliss] [--no-publish] [--only "Vestibule,Long Stair"] [--max 100] [--out <dir>]
//        [--sweep "Vestibule"]      these rooms also in 24 directions at 3 pitches (a dot needs an exact alignment)
//        [--explain]                WHICH TERM: the lit shader is given checks as the page compiles it, and a bad pixel
//                                   says the term that went bad first, its material, its lamp and where it is
//        [--lighting <file>]        another rhi_lighting.js in place of the build's (the same build, before and after)
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const OUT = path.resolve(L.arg('out', path.join(L.ROOT, 'build', 'review-shots', 'lit_finite')));
const MAX = +L.arg('max', 100), EXPLAIN = L.flag('explain'), LIGHTING = L.arg('lighting', '');
const list = s => String(s || '').split(',').map(x => x.trim().toLowerCase()).filter(Boolean);
const ONLY = list(L.arg('only', '')), SWEEP = list(L.arg('sweep', ''));
const r = L.reporter();

// In the page before its first script: the scene texture made readable and remembered, the frame's and the lights' numbers
// kept, and with `explain` the lit shader's terms checked one by one
const HOOK = explain => {
  if (typeof GPUDevice === 'undefined') return;
  const P = window.__lit = { scene: null, ms: null, device: null, frame: null, lights: null, ids: new Map(), next: 1, edits: 0, missed: [] };
  const D = GPUDevice.prototype, Q = GPUQueue.prototype;
  const makeTexture = D.createTexture;
  D.createTexture = function (d) {
    const hdr = d.format === 'rgba16float', ms = (d.sampleCount || 1) > 1;
    const t = makeTexture.call(this, hdr && !ms ? Object.assign({}, d, { usage: d.usage | GPUTextureUsage.COPY_SRC }) : d);
    if (hdr && ms) P.ms = [t.width, t.height];
    // (the resolve target: the single-sampled one as large as the multisampled one made just before it)
    else if (hdr && P.ms && t.width === P.ms[0] && t.height === P.ms[1]) { P.scene = t; P.device = this; }
    return t;
  };
  const write = Q.writeBuffer;
  Q.writeBuffer = function (buf, at, data, from, size) {
    if (data instanceof Float32Array && at === 0) {
      if (size === 144) P.frame = data.slice(0, 144);                        // struct Frame
      else if (explain && data.length === 84 && from === undefined) {        // struct Mat: its spare float names it
        const id = P.next++; P.ids.set(buf, id);
        data = data.slice(); data[34] = id;
      } else if (size && size % 16 === 0 && data.length === 4096 && P.lightBuf === undefined && (data[7] === 1 || data[7] === 2))   // 256 lights x 16
        P.lightBuf = buf;
      if (buf === P.lightBuf && size) P.lights = data.slice(0, size);
    }
    return size !== undefined ? write.call(this, buf, at, data, from, size) : from !== undefined ? write.call(this, buf, at, data, from) : write.call(this, buf, at, data);
  };
  if (!explain) return;
  const makeModule = D.createShaderModule;
  D.createShaderModule = function (d) {
    let c = d.code;
    if (c.includes('fn ggx(') && c.includes('@fragment fn fs(')) {
      const edit = (name, re, to) => { if (re.test(c)) { c = c.replace(re, to); P.edits++; } else if (!P.missed.includes(name)) P.missed.push(name); };
      edit('helpers', /(\n\s*fn ggx\()/, '\n    var<private> BAD: u32 = 0u;\n    var<private> BADL: u32 = 0u;\n' +
        '    fn nf(x: f32) -> bool { return (bitcast<u32>(x) & 0x7f800000u) == 0x7f800000u; }$1');
      edit('half vector', /(fn ggx\([\s\S]*?let h = normalize\(v \+ l\);)/, '$1 if (nf(h.x + h.y + h.z)) { BAD |= 4u; }');
      edit('distribution', /(let d = a2 \/ [^\n]*;)/, '$1 if (nf(d)) { BAD |= 8u; }');
      edit('fresnel', /(let fr = f0 \+ [^\n]*;)/, '$1 if (nf(fr.x + fr.y + fr.z)) { BAD |= select(2u, 1u, dot(h, v) > 1.0); }');
      edit('coat', /(let fc = 0\.04 [^\n]*;)/, '$1 if (nf(fc)) { BAD |= 16u; }');
      edit('rim', /(let rim = pow[^\n]*;)/, '$1 if (nf(rim)) { BAD |= select(64u, 32u, dot(n, v) > 1.0); }');
      edit('normals', /(let dn1 = dpdx\(ng\);)/, 'if (nf(n.x + n.y + n.z)) { BAD |= 128u; } if (nf(ng.x + ng.y + ng.z)) { BAD |= 256u; }\n      $1');
      edit('shadow', /(let rad = L\.color\.rgb \* att;)/, 'if (nf(sh) || nf(att)) { BAD |= 512u; } $1');
      edit('before the lamps', /(for \(var k = 0u; k < cnt; k\+\+\) \{)/, 'let was = nf(col.x + col.y + col.z);      // the sun, not a lamp\n      $1');
      edit('lamp', /(fill \+= rad \* L\.misc\.z;)/, 'if (!was && BADL == 0u && nf(col.x + col.y + col.z)) { BADL = 1u + clusters[ci * CLSTRIDE + 1u + k]; } $1');
      const stride = /let cnt = min\(clusters\[ci \* (\d+u)\]/.exec(c);
      c = c.replace('CLSTRIDE', stride ? stride[1] : '1u');
      edit('result', /return vec4<f32>\(lit_f \* a \+ em \* \(1\.0 - fogT\), a\);/,
        'let res = lit_f * a + em * (1.0 - fogT);\n      if (nf(res.x + res.y + res.z) || nf(a)) { return vec4<f32>(1024.0 + f32(BAD), M.extra2.z, depth, 2.0 + f32(BADL)); }\n      return vec4<f32>(res, a);');
    }
    return makeModule.call(this, Object.assign({}, d, { code: c }));
  };
};

// The lit image of the last frame: its brightest finite value, the pixels that are no numbers, those over `max`, and (with
// the shader's checks in) those that say what went bad
const READ = async ({ max, explain }) => {
  const P = window.__lit;
  if (!P || !P.scene) return { none: true };
  const w = P.scene.width, h = P.scene.height, bpr = Math.ceil(w * 8 / 256) * 256, F = P.frame, Ls = P.lights;
  const rb = P.device.createBuffer({ size: bpr * h, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
  const enc = P.device.createCommandEncoder();
  enc.copyTextureToBuffer({ texture: P.scene }, { buffer: rb, bytesPerRow: bpr }, [w, h, 1]);
  P.device.queue.submit([enc.finish()]);
  await rb.mapAsync(GPUMapMode.READ);
  const u = new Uint16Array(rb.getMappedRange());
  const half = b => { const s = b & 0x8000 ? -1 : 1, e = b >> 10 & 31, m = b & 1023; return e === 31 ? (m ? NaN : s * Infinity) : e ? s * 2 ** (e - 15) * (1 + m / 1024) : s * 2 ** -14 * m / 1024; };
  const out = { w, h, peak: 0, invalid: 0, over: 0, at: [] };
  for (let y = 0; y < h; y++) for (let x = 0, i = y * bpr / 2; x < w; x++, i += 4) {
    const a = u[i], b = u[i + 1], c = u[i + 2];
    const inf = (a & 0x7c00) === 0x7c00 || (b & 0x7c00) === 0x7c00 || (c & 0x7c00) === 0x7c00;
    if (inf) { out.invalid++; if (out.at.length < 12) out.at.push({ x, y, v: [half(a), half(b), half(c)].map(String) }); continue; }
    const v = Math.max(half(a), half(b), half(c));
    const al = explain ? half(u[i + 3]) : 0;
    if (explain && al > 1.2) {                                            // the shader's own report (alpha is 2 + the lamp)
      out.invalid++;
      const R = half(a), clean = R === Math.floor(R) && R >= 1024;
      if (out.at.length < 12) out.at.push({ x, y, bits: clean ? R - 1024 : -1, mat: clean ? Math.floor(half(b) + 0.01) : 0, depth: half(c), lamp: clean ? Math.round(al) - 3 : -1 });
      continue;
    }
    if (v > out.peak) out.peak = v;
    if (v > max) { out.over++; if (out.at.length < 12) out.at.push({ x, y, v: [half(a), half(b), half(c)].map(n => n.toFixed(0)) }); }
  }
  rb.unmap(); rb.destroy();
  // where it is: along the pixel's ray at its depth; how far off the lamp's and the eye's directions are
  const names = new Map();
  if (explain && out.at.length) for (const n of BlissWebGPU.materialNames()) { const m = BlissWebGPU.material(n), g = m && m.advBG; if (g && g.bufs && P.ids.has(g.bufs[0])) names.set(P.ids.get(g.bufs[0]), n); }
  for (const p of out.at) if (p.bits >= 0 && F) {
    p.material = names.get(p.mat) || `(material record ${p.mat})`;
    const nx = ((p.x + 0.5) / w * 2 - 1) / F[60], ny = (1 - (p.y + 0.5) / h * 2) / F[61];
    const ray = [0, 1, 2].map(k => F[28 + k] + F[20 + k] * nx + F[24 + k] * ny);
    p.pos = ray.map((d, k) => +(F[16 + k] + d * p.depth).toFixed(2));
    if (p.lamp >= 0 && Ls && Ls.length > p.lamp * 16 + 3) {
      const unit = q => { const n = Math.hypot(...q); return q.map(z => z / n); };
      const l = unit([0, 1, 2].map(k => Ls[p.lamp * 16 + k] - p.pos[k])), v = unit([0, 1, 2].map(k => F[16 + k] - p.pos[k]));
      p.lampAt = [0, 1, 2].map(k => +Ls[p.lamp * 16 + k].toFixed(2));
      p.offDeg = +(Math.acos(Math.min(1, l[0] * v[0] + l[1] * v[1] + l[2] * v[2])) * 180 / Math.PI).toFixed(2);
    }
  }
  return out;
};
const TERMS = [[1, 'Fresnel: dot(h, v) over 1'], [2, 'Fresnel, dot(h, v) not over 1'], [4, 'half vector'], [8, 'distribution'], [16, 'clearcoat Fresnel'],
               [32, 'rim: dot(n, v) over 1'], [64, 'rim, dot(n, v) not over 1'], [128, 'bumped normal'], [256, 'surface normal'], [512, 'shadow or falloff']];
const say = p => {
  if (p.v) return `(${p.x}, ${p.y}) = ${p.v.join(' ')}${EXPLAIN ? ' (not from the lit surface shader: another pass)' : ''}`;
  if (p.bits < 0) return `(${p.x}, ${p.y}): on an edge, its report mixed with its neighbour's`;
  const t = TERMS.filter(([b]) => p.bits & b).map(x => x[1]).join(' + ') || 'none of the checked terms';
  return `(${p.x}, ${p.y}) ${t}; ${p.material} at ${p.pos}${p.lampAt ? `; lamp ${p.lamp} at ${p.lampAt}, ${p.offDeg} deg off the eye's direction` : '; after the lamps'}`;
};

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(L.edge());
  const rows = [];
  try {
    const open = browser.newContext.bind(browser);
    browser.newContext = async o => {
      const c = await open(o);
      await c.addInitScript(HOOK, EXPLAIN);
      if (LIGHTING) await c.route(u => u.pathname.endsWith('/rhi_lighting.js'), q => q.fulfill({ contentType: 'text/javascript; charset=utf-8', body: fs.readFileSync(path.resolve(LIGHTING), 'utf8') }));
      return c;
    };
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    if (!await game.waitHud(page, /teja/, 60)) r.fail('no HUD after 60 s');
    const how = await page.evaluate(() => ({ backend: GL.backend, model: typeof BlissLighting !== 'undefined' && BlissLighting.model, ready: BlissLighting.ready, scene: !!(window.__lit && __lit.scene), edits: window.__lit && __lit.edits, missed: window.__lit && __lit.missed }));
    if (how.backend !== 'webgpu' || !how.ready || !how.scene) throw new Error('this needs WebGPU and the advanced lighting: ' + JSON.stringify(how));
    r.ok(`the lit image can be read (${how.model}${LIGHTING ? ', shader from ' + path.basename(LIGHTING) : ''}${EXPLAIN ? `, ${how.edits} checks in the shader` : ''})`);
    if (EXPLAIN && (how.missed.length || !how.edits)) r.fail('--explain no longer fits the shader: ' + (how.missed.join(', ') || 'no check went in'));
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    const rooms = (await page.evaluate(() => { const o = []; for (let e = 1, hi = Module._bliss_high_index(); e <= hi; e++) { const n = UTF8ToString(Module._bliss_object_name(e)); if (/^Room: /.test(n)) o.push([n.slice(6), e]); } return o; }))
      .filter(([n]) => !ONLY.length || ONLY.includes(n.toLowerCase()));
    if (!rooms.length) r.fail('no room to look at');
    const look = (yaw, pitch) => page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    const read = async (name, tag, yaw, pitch) => {
      const v = await page.evaluate(READ, { max: MAX, explain: EXPLAIN });
      if (v.none) { r.fail(`${name}: the lit image is gone`); return; }
      rows.push({ room: name, view: tag, yaw, pitch, ...v });
      if (v.invalid || v.over) {
        r.fail(`${name} ${tag}: ${v.invalid} invalid, ${v.over} over ${MAX}: ${v.at.slice(0, 4).map(say).join(' | ')}`);
        await page.screenshot({ path: path.join(OUT, `${name.replace(/[^\w]+/g, '_')}_${tag}.png`) });
      }
    };
    for (const [name, e] of rooms) {
      const c = await game.where(page, e);
      await game.cmd(page, OP.GOTO, pl, Math.round(c[0] * 1000), Math.round((c[1] > 2 ? c[1] : 0) * 1000) + 50, Math.round(c[2] * 1000));
      await page.waitForTimeout(6000);                                     // (the room wakes, its maps land)
      for (let k = 0; k < 4; k++) { const y = k * Math.PI / 2 + 0.4; await look(y, 0.12); await page.waitForTimeout(700); await read(name, String(k), y, 0.12); }
      if (SWEEP.includes(name.toLowerCase())) for (const q of [-0.2, 0.35, 0.8]) for (let k = 0; k < 24; k++) {
        const y = k * Math.PI / 12; await look(y, q); await game.frames(page, 6); await read(name, `sweep_${q}_${k}`, y, q);
      }
      const mine = rows.filter(x => x.room === name);
      console.log(`  ${name.padEnd(24)} ${mine.length} views, the brightest ${Math.max(0, ...mine.map(x => x.peak)).toFixed(1)}, invalid ${mine.reduce((s, x) => s + x.invalid, 0)}, over ${MAX}: ${mine.reduce((s, x) => s + x.over, 0)}`);
    }
  } catch (e) {
    r.fail('error: ' + (e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  fs.writeFileSync(path.join(OUT, 'lit_finite.json'), JSON.stringify(rows, null, 1));
  if (EXPLAIN) {
    const by = {};
    for (const p of rows.flatMap(x => x.at)) { const k = p.v ? 'another pass' : p.bits < 0 ? 'an edge (unread)' : TERMS.filter(([b]) => p.bits & b).map(x => x[1]).join(' + ') || 'none of the checked terms'; by[k] = (by[k] || 0) + 1; }
    console.log('  the causes: ' + (Object.entries(by).map(([k, n]) => `${n} x ${k}`).join('; ') || 'no bad pixel seen'));
  }
  console.log(r.failures.length ? `E2E LIT FINITE: ${r.failures.length} FAILURE(S)` : `E2E LIT FINITE: PASS (${rows.length} views)`);
  process.exit(r.failures.length ? 1 : 0);
})();
