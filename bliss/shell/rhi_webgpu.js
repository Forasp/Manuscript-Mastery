// Bliss Engine — the WebGPU render backend.
//
// THE TARGET RENDERER. Bliss was always meant to render through WebGPU (design ruling,
// 2026-09-05; docs/decisions.md ▸ Foundation); WebGL2 was an interim. This
// file is the WebGPU half of the RHI: it walks the SAME binary draw list and
// instance buffer the C++ presentation layer emits (bliss_render_draw_list,
// bliss_render_instances) and draws exactly what the WebGL2 path draws — the
// sky, the instanced meshes, bloom, the composite — so a scene looks the
// same on either backend and the C++ side does not know which one is running.
//
// Both shells (game.html, editor.html) load this file and try it first;
// WebGL2 remains the fallback for a browser without WebGPU and for a page
// opened with ?gpu=webgl2. World sprites are drawn here too, one instanced
// pass after the composite (see "world sprites" below; game.html's GLSPR is
// the WebGL2 twin); BlissUI stays on the shells' 2D overlay canvas.
//
// WHAT DIFFERS FROM THE GL PATH, AND WHY
//   * Per-draw state ("does this mesh have a texture") is a bind group per mesh
//     made at registration, not a uniform poked per draw.
//   * MSAA is explicit: the scene pass renders 4x and resolves into the scene
//     texture the bloom chain reads.
//   * Device acquisition is async. Until the device exists render() is a no-op
//     and mesh registrations queue; nothing in the shells has to wait.
//
// The shells keep one `GL.meshes` array whichever backend is live, because
// glMeshFor() maps a DataTable mesh name to an index in it; a mesh registered
// here is pushed into that same array, carrying GPU buffers instead of a VAO.
'use strict';

const BlissWebGPU = (() => {
  const S = { device: null, ctx: null, format: null, ready: false, failed: false, org: [0, 0, 0],
              canvas: null, meshes: null, pending: [], width: 0, height: 0 };

  // VIEWS MADE ONCE (2026-12-06, walk E: 1.14 M texture views, ~430 a second, every pass's attachments
  // and every rebuilt bind group's defaults made anew each time). vw(texture, desc) keeps one view per
  // texture and descriptor; the cache dies with the texture (WeakMap). The swap chain's texture is new
  // each frame and keeps calling createView itself.
  const VIEWS = new WeakMap();
  const viewKey = d => d ? (d.dimension || '') + '|' + (d.format || '') + '|' + (d.baseMipLevel ?? '') + '|' + (d.mipLevelCount ?? '') +
    '|' + (d.baseArrayLayer ?? '') + '|' + (d.arrayLayerCount ?? '') + '|' + (d.aspect || '') : '';
  function vw(t, d) {
    let m = VIEWS.get(t);
    if (!m) VIEWS.set(t, m = new Map());
    const k = viewKey(d);
    let v = m.get(k);
    if (!v) { v = d ? t.createView(d) : t.createView(); m.set(k, v); S.viewsMade = (S.viewsMade || 0) + 1; }
    return v;
  }
  // the C++ record (bliss_render_instance_floats): pos3 quat4 scale1 col3 packed1 axis3 pad1
  const INST_FLOATS = 16, INST_STRIDE = INST_FLOATS * 4;
  const VERT_STRIDE = 32;           // pos3 nrm3 uv2
  // the passes a frame is made of, in order — the GPU timing names the editor
  // profiler shows (the sky and the meshes share one render pass here)
  const PASS_NAMES = ['gpu.scene', 'gpu.bright', 'gpu.blur_h', 'gpu.blur_v', 'gpu.composite', 'gpu.outline'];
  // profiler hook: set by the editor; called with (frameTag, {pass: ms})
  let g_onGpuTimes = null, g_frameTag = -1;

  // ---- FAR FROM THE ORIGIN (2026-12-20; rhi_lighting.js ▸ Far from the origin) ---------------------------
  // A vertex is projected relative to ORG, the eye snapped to 64 m: the CPU makes VP × translate(ORG) in float64 and
  // the shader projects (iPos − org) + the vertex's offset. A world position kilometres out, projected whole in
  // float32, loses the centimetres two faces' depth order turns on. The snap and the shift are rhi_lighting.js's own,
  // so the outlines, drawn over either model, land on the depth the scene wrote.
  const ORG_SNAP = 64;
  const originOf = (E, out = [0, 0, 0]) => { for (let k = 0; k < 3; k++) out[k] = Math.round(E[k] / ORG_SNAP) * ORG_SNAP; return out; };
  function shiftM(M, O, out) {                       // out = M × translate(O), in float64 (column-major)
    for (let r = 0; r < 4; r++) {
      out[r] = M[r]; out[4 + r] = M[4 + r]; out[8 + r] = M[8 + r];
      out[12 + r] = M[r] * O[0] + M[4 + r] * O[1] + M[8 + r] * O[2] + M[12 + r];
    }
    return out;
  }

  // ---- shaders ------------------------------------------------------------------
  const WGSL_MESH = /* wgsl */`
    // vp: the view-projection × translate(org), org a point near the eye (▸ FAR FROM THE ORIGIN, below)
    struct Frame { vp: mat4x4<f32>, eye: vec4<f32>, lightDir: vec4<f32>, lightCol: vec4<f32>, org: vec4<f32> };
    struct MeshU { useTex: f32, pad0: f32, pad1: f32, pad2: f32 };
    @group(0) @binding(0) var<uniform> F: Frame;
    @group(1) @binding(0) var<uniform> M: MeshU;
    @group(1) @binding(1) var tex: texture_2d<f32>;
    @group(1) @binding(2) var smp: sampler;
    struct VOut { @builtin(position) pos: vec4<f32>, @location(0) n: vec3<f32>,
                  @location(1) c: vec3<f32>, @location(2) w: vec3<f32>, @location(3) uv: vec2<f32> };
    fn qrot(q: vec4<f32>, v: vec3<f32>) -> vec3<f32> {
      return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
    }
    @vertex fn vs(@location(0) aPos: vec3<f32>, @location(1) aNrm: vec3<f32>, @location(2) aUV: vec2<f32>,
                  @location(3) iPos: vec3<f32>, @location(4) iQuat: vec4<f32>,
                  @location(5) iScale: f32, @location(6) iCol: vec3<f32>, @location(7) iAxis: vec3<f32>) -> VOut {
      var o: VOut;
      // per-axis scale (MeshRenderer.scale_x/y/z) on top of the uniform one; the normal takes the
      // inverse transpose of that scale, n / axis, so a 1 x 3 x 0.2 box lights as a box
      // relative to F.org, the position and the varying both (FAR FROM THE ORIGIN)
      let w = (iPos - F.org.xyz) + qrot(iQuat, aPos * iScale * iAxis);
      o.pos = F.vp * vec4<f32>(w, 1.0);
      // The engine's view-projection is OpenGL-convention: clip z runs -w..w. WebGPU clips z to
      // 0..w, so used as it is everything nearer than 2fn/(f+n) (about TWICE the near plane) was
      // cut away. Remapped here, the near plane is the near plane.
      o.pos.z = 0.5 * (o.pos.z + o.pos.w);
      o.n = qrot(iQuat, normalize(aNrm / iAxis)); o.c = iCol; o.w = w; o.uv = aUV;
      return o;
    }
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let n = normalize(i.n);
      let l = normalize(F.lightDir.xyz);
      let v = normalize((F.eye.xyz - F.org.xyz) - i.w);
      let t = textureSample(tex, smp, i.uv).rgb;
      let base = mix(i.c, t * (0.62 + 0.55 * i.c), M.useTex);
      let diff = max(dot(n, l), 0.0);
      let rim = pow(clamp(1.0 - dot(n, v), 0.0, 1.0), 2.5);
      let c = base * (0.25 + 0.9 * diff * F.lightCol.xyz) + base * rim * mix(1.6, 0.9, M.useTex);
      return vec4<f32>(c, 1.0);
    }`;
  // THE SKY: an equirectangular image around the camera, at infinity. One full-screen
  // triangle; each pixel turns its clip position back into a world direction (inverse VP)
  // and samples the panorama by longitude (x) and latitude (y). Drawn only when the scene's
  // Environment names a sky texture; otherwise the pass clears to the sky colour.
  const WGSL_SKY = /* wgsl */`
    struct SkyU { inv: mat4x4<f32>, eye: vec4<f32>, tint: vec4<f32> };
    @group(0) @binding(0) var<uniform> U: SkyU;
    @group(0) @binding(1) var tex: texture_2d<f32>;
    @group(0) @binding(2) var smp: sampler;
    struct VOut { @builtin(position) pos: vec4<f32>, @location(0) ndc: vec2<f32> };
    @vertex fn vs(@builtin(vertex_index) vi: u32) -> VOut {
      var p = array<vec2<f32>, 3>(vec2(-1.0,-1.0), vec2(3.0,-1.0), vec2(-1.0,3.0));
      var o: VOut; o.pos = vec4<f32>(p[vi], 0.0, 1.0); o.ndc = p[vi];
      return o;
    }
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let w = U.inv * vec4<f32>(i.ndc, 0.5, 1.0);
      let d = normalize(w.xyz / w.w - U.eye.xyz);
      let u = atan2(d.x, -d.z) * 0.15915494 + 0.5;
      let v = acos(clamp(d.y, -1.0, 1.0)) * 0.31830989;
      return vec4<f32>(textureSampleLevel(tex, smp, vec2<f32>(u, v), 0.0).rgb * U.tint.rgb, 1.0);
    }`;
  const WGSL_POST_VS = /* wgsl */`
    struct VOut { @builtin(position) pos: vec4<f32>, @location(0) uv: vec2<f32> };
    @vertex fn vs(@builtin(vertex_index) vi: u32) -> VOut {
      var p = array<vec2<f32>, 3>(vec2(-1.0,-1.0), vec2(3.0,-1.0), vec2(-1.0,3.0));
      var o: VOut; o.pos = vec4<f32>(p[vi], 0.0, 1.0);
      o.uv = vec2<f32>(p[vi].x * 0.5 + 0.5, 1.0 - (p[vi].y * 0.5 + 0.5));
      return o;
    }`;
  const WGSL_BRIGHT = WGSL_POST_VS + /* wgsl */`
    @group(0) @binding(0) var tex: texture_2d<f32>;
    @group(0) @binding(1) var smp: sampler;
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let c = textureSample(tex, smp, i.uv).rgb;
      return vec4<f32>(max(c - vec3<f32>(0.55), vec3<f32>(0.0)) * 1.7, 1.0);
    }`;
  const WGSL_BLUR = WGSL_POST_VS + /* wgsl */`
    struct BlurU { dir: vec2<f32>, pad: vec2<f32> };
    @group(0) @binding(0) var tex: texture_2d<f32>;
    @group(0) @binding(1) var smp: sampler;
    @group(0) @binding(2) var<uniform> B: BlurU;
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      var w = array<f32, 5>(0.227, 0.194, 0.121, 0.054, 0.016);
      var acc = textureSample(tex, smp, i.uv).rgb * w[0];
      for (var k = 1; k < 5; k++) {
        acc += textureSample(tex, smp, i.uv + B.dir * f32(k)).rgb * w[k];
        acc += textureSample(tex, smp, i.uv - B.dir * f32(k)).rgb * w[k];
      }
      return vec4<f32>(acc, 1.0);
    }`;
  const WGSL_COMPOSITE = WGSL_POST_VS + /* wgsl */`
    // THE GRADE (2026-11-28, render_moment.inc): a: saturation, exposure, edge, ghost; tint: rgb;
    // gh: the ghost's offset in uv
    struct GR { a: vec4<f32>, tint: vec4<f32>, gh: vec4<f32> };
    fn gradeEdge(uv: vec2<f32>, edge: f32) -> f32 {
      // the frame's edges darken: a rectangle with soft corners (a page's edges), never a circle
      let p = abs(uv - vec2<f32>(0.5)) * 2.0;
      let q = max(p - vec2<f32>(0.55), vec2<f32>(0.0)) / 0.45;
      let d = min(length(q), 1.0);
      return 1.0 - edge * 0.8 * d * d * (3.0 - 2.0 * d);
    }
    fn gradeSat(c: vec3<f32>, s: f32) -> vec3<f32> {
      let l = dot(c, vec3<f32>(0.2126, 0.7152, 0.0722));
      return max(mix(vec3<f32>(l), c, s), vec3<f32>(0.0));
    }
    @group(0) @binding(0) var scene: texture_2d<f32>;
    @group(0) @binding(1) var bloom: texture_2d<f32>;
    @group(0) @binding(2) var smp: sampler;
    @group(0) @binding(3) var<uniform> G: GR;
    @group(0) @binding(4) var<storage, read> AE: array<f32, 4>;   // auto-exposure (1 when off)
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      var c = textureSample(scene, smp, i.uv).rgb + textureSample(bloom, smp, i.uv).rgb * 1.15;
      if (G.a.w > 0.0) { let gc = textureSample(scene, smp, i.uv + G.gh.xy).rgb; c = mix(c, gc, 0.35 * G.a.w); }
      c = c * AE[0] * G.a.y * G.tint.rgb;
      c = c / (c + vec3<f32>(0.85));
      c = gradeSat(c, G.a.x) * gradeEdge(i.uv, G.a.z);
      return vec4<f32>(pow(c, vec3<f32>(0.85)), 1.0);
    }`;

  // ---- mipmaps -------------------------------------------------------------------
  // WebGPU generates no mipmaps; a textured mesh seen small would shimmer
  // without them (the GL path called generateMipmap). Each level is a blit of
  // the one above through a linear sampler, one tiny render pass per level.
  const WGSL_BLIT = WGSL_POST_VS + /* wgsl */`
    @group(0) @binding(0) var tex: texture_2d<f32>;
    @group(0) @binding(1) var smp: sampler;
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> { return textureSample(tex, smp, i.uv); }`;
  function mipLevels(w, h) { return 1 + Math.floor(Math.log2(Math.max(w, h))); }
  function blitPipe() {
    if (S.blitPipe) return;
    const mod = S.device.createShaderModule({ code: WGSL_BLIT });
    S.blitPipe = S.device.createRenderPipeline({
      layout: S.device.createPipelineLayout({ bindGroupLayouts: [S.postBGL] }),
      vertex: { module: mod, entryPoint: 'vs' },
      fragment: { module: mod, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] },
      primitive: { topology: 'triangle-list' } });
  }
  function generateMips(tex, w, h, levels) {
    blitPipe();
    const enc = S.device.createCommandEncoder();
    // one view per level, each the destination of one blit and the source of the next (GH3d: views per upload halved)
    let dst = tex.createView({ baseMipLevel: 0, mipLevelCount: 1 });
    for (let level = 1; level < levels; level++) {
      const src = dst;
      dst = tex.createView({ baseMipLevel: level, mipLevelCount: 1 });
      const bg = S.device.createBindGroup({ layout: S.postBGL, entries: [
        { binding: 0, resource: src }, { binding: 1, resource: S.sampler } ] });
      const pass = enc.beginRenderPass({ colorAttachments: [{ view: dst, loadOp: 'clear', storeOp: 'store',
        clearValue: { r: 0, g: 0, b: 0, a: 1 } }] });
      pass.setPipeline(S.blitPipe); pass.setBindGroup(0, bg); pass.draw(3); pass.end();
    }
    S.device.queue.submit([enc.finish()]);
  }

  // ---- THE UPLOAD QUEUE (2026-11-28, docs/lighting.md ▸ No one-time hitches) ------------
  // An image that lands is not copied to the GPU there and then: a room's covers arrive dozens at
  // a time, and each is a copy plus a render pass per mip level (per layer, for variants). That
  // ran in whatever task the image's promise resolved in, so a room's first visit could spend
  // tens of milliseconds of one frame on it. Each landing is a JOB here instead: render() runs
  // jobs for at most UQ.frameMs of each frame (at least one, so the queue always moves), and while
  // no frame is drawing (the boot's loading screen) a timer runs them in UQ.idleMs slices,
  // yielding between them.
  // ?uploadmb=N (2026-12-13, the lead's --cdp A/B of the in-flight burst): the transient cap in MB, over the project's
  // lighting.upload_transient_mb (setUploadCaps leaves it be); absent, nothing changes
  const UQ_Q = (m => m ? Math.max(8, +m[1]) : 0)(typeof location !== 'undefined' && /[?&]uploadmb=(\d+)(&|$)/.exec(location.search));
  const UQ = { jobs: [], head: 0, frameMs: 3, idleMs: 8, timer: 0, lastFrame: 0, transient: 0,
               transientMax: (UQ_Q || 128) << 20, heldMax: 192 << 20,   // loosened 2026-12-11 (GH3d: the GPU peak was not the burst; pop-in is the cost)
               stats: { done: 0, maxFrameJobs: 0, maxFrameMs: 0, idleSlices: 0, transientPeak: 0, transientWaits: 0 } };
  // AN IMAGE IS LET GO OF ONCE IT IS ON THE GPU (2026-12-06, the re-cut house's texture refusals): every
  // mesh texture and material map arrives as an ImageBitmap that is copied into a GPU texture once and
  // never read again, but was left for the collector, so thousands of decoded images (some 4-16 MB each)
  // stayed alive in the page and the GPU process at once. Closed after the copy, or when the copy is
  // skipped (the material was replaced while it waited). An <img> or canvas has no close(): left alone.
  // A SHARED IMAGE (rhi_lighting ▸ one file, one fetch and one decode) counts its users: each one's close takes one off,
  // and only the last lets it go
  const closeImg = x => {
    if (x && x.__blissRefs > 1) { x.__blissRefs--; return; }
    if (x && x.__blissOnClose) { const f = x.__blissOnClose; x.__blissOnClose = null; try { f(); } catch (e) {} }
    const h = x && HELD.map.get(x);
    if (h) { HELD.map.delete(x); HELD.bytes -= h.b; if (HELD.onRelease) HELD.onRelease(); }
    try { if (x && typeof x.close === 'function') x.close(); } catch (e) {}
  };
  // THE UPLOAD THROTTLE (2026-12-10, fp-memory GH3c): a room's arrival had ~450 MB more in the GPU process at
  // its peak than at the median, the burst of its maps landing at once. Two things are bounded now:
  //   HELD: material images decoded and waiting for their copy (rhi_lighting's fetch queue starts no new
  //         fetch while they pass UQ.heldMax; see trackImage);
  //   TRANSIENT: what the copies make and let go of a moment later: every map is built full size with its
  //         mip chain, then its tier copied out of it (dropTop), and the full one destroyed once the GPU
  //         is done. uploadRun starts no copy while these pass UQ.transientMax (one always runs when none are).
  const HELD = { bytes: 0, map: new Map(), peak: 0, onRelease: null };
  function trackImage(img, bytes) {
    if (!img || HELD.map.has(img)) return img;
    HELD.map.set(img, { b: bytes, t: performance.now() }); HELD.bytes += bytes; if (HELD.bytes > HELD.peak) HELD.peak = HELD.bytes;
    return img;
  }
  // what is held now; an image held past HELD_STALE_MS no longer counts (one a path forgot to close must not
  // shut the fetch gate for good; it is counted in stats.heldStale)
  const HELD_STALE_MS = 20000;
  function heldBytes() {
    const now = performance.now();
    if (HELD.bytes > 0 && now - (HELD.lastSweep || 0) > 1000) {
      HELD.lastSweep = now;
      for (const [img, h] of HELD.map) if (now - h.t > HELD_STALE_MS) { HELD.map.delete(img); HELD.bytes -= h.b; UQ.stats.heldStale = (UQ.stats.heldStale || 0) + 1; }
    }
    return HELD.bytes;
  }
  // a job's transient bytes: counted now, let go of once the GPU has done the work submitted so far
  function transient(bytes) {
    UQ.transient += bytes; if (UQ.transient > UQ.stats.transientPeak) UQ.stats.transientPeak = UQ.transient;
    S.device.queue.onSubmittedWorkDone().then(() => { UQ.transient -= bytes; });
  }
  // one image into a texture (dst: { texture, origin? }): a map from the pixel path (rhi_lighting ▸ decodeImage:
  // { width, height, data: RGBA bytes }) by writeTexture, anything else (ImageBitmap, canvas, img) as before
  const isPixels = img => !!(img && img.data instanceof Uint8Array);
  const isYuv = img => !!(img && img.yuv && img.yuv.data instanceof Uint8Array);
  function putImage(img, dst, w, h) {
    if (isYuv(img)) putYuv(img, dst, w, h);
    else if (isPixels(img)) S.device.queue.writeTexture(dst, img.data, { bytesPerRow: w * 4, rowsPerImage: h }, [w, h, 1]);
    else S.device.queue.copyExternalImageToTexture({ source: img }, dst, [w, h, 1]);
  }
  // JPEG MAPS AS THE DECODER'S PLANES (2026-12-11, fp-memory GH3e: copyTo's RGBA took each pixel's chroma from the
  // nearest sample, the ImageBitmap path filtered it; at colour edges the two were up to 47 apart in R and B). A
  // 4:2:0 frame comes as its own Y, U and V planes ({ width, height, yuv: { data, layout, cw, ch } }: 1.5 bytes a
  // pixel, not 4) and is made RGB here, on the GPU, into level 0 of the map: the chroma upsampled 9:3:3:1 (libyuv's
  // bilinear 2x filter), then the JPEG matrix (full-range BT.601) in libyuv's integers. YUV.mode is for the probe
  // (tools/diag/pixpath_probe.js): bit 0 takes the nearest chroma sample, bit 1 the matrix in floats, bit 2 the filtered
  // chroma unrounded (with the float matrix), bit 3 libjpeg's own rounding and matrix (its h2v2 fancy upsampling).
  // THE DEFAULT, mode 4 (bilinear chroma unrounded, the matrix in floats): the lead's bar is no byte more than 2 apart from
  // the ImageBitmap path on any file and mean |diff| <= 0.25 a file; GH3f's probe: mode 4 within 1 on all 12 JPEGs, mean
  // 0.016 (mode 2: max 2, 0.154). A limited-range frame (lossy WebP) adds bit 4 (img.yuv.limited).
  const YUV = { mode: 4, n: 0 };
  const WGSL_YUV = WGSL_POST_VS + /* wgsl */`
    @group(0) @binding(0) var ty: texture_2d<f32>;
    @group(0) @binding(1) var tu: texture_2d<f32>;
    @group(0) @binding(2) var tv: texture_2d<f32>;
    @group(0) @binding(3) var<uniform> P: vec4<u32>;            // chroma width, chroma height, mode
    fn ld(t: texture_2d<f32>, x: i32, y: i32) -> i32 { return i32(round(textureLoad(t, vec2<i32>(x, y), 0).r * 255.0)); }
    fn up(t: texture_2d<f32>, p: vec2<i32>) -> f32 {
      let c = p / 2;
      if ((P.z & 1u) != 0u) { return f32(ld(t, c.x, c.y)); }
      // the far neighbour: left/up of an even pixel, right/down of an odd one (chroma sits between two luma)
      let nx = clamp(select(c.x + 1, c.x - 1, (p.x & 1) == 0), 0, i32(P.x) - 1);
      let ny = clamp(select(c.y + 1, c.y - 1, (p.y & 1) == 0), 0, i32(P.y) - 1);
      let s = 9 * ld(t, c.x, c.y) + 3 * ld(t, nx, c.y) + 3 * ld(t, c.x, ny) + ld(t, nx, ny);
      if ((P.z & 4u) != 0u) { return f32(s) / 16.0; }            // bit 2: the filtered chroma kept unrounded
      if ((P.z & 8u) != 0u) { return f32((s + select(7, 8, (p.x & 1) == 0)) >> 4); }   // bit 3: libjpeg's 8/7 rounding
      return f32((s + 8) >> 4);
    }
    @fragment fn fs(@builtin(position) fc: vec4<f32>) -> @location(0) vec4<f32> {
      let p = vec2<i32>(fc.xy);
      let y = ld(ty, p.x, p.y);
      let uf = up(tu, p) - 128.0;
      let vf = up(tv, p) - 128.0;
      var rgb: vec3<f32>;
      let lim = (P.z & 16u) != 0u;                                // bit 4: a limited-range frame (a lossy WebP's)
      if ((P.z & 8u) != 0u && !lim) {                             // bit 3: libjpeg's matrix (16 fractional bits)
        let u = i32(uf); let v = i32(vf);
        rgb = vec3<f32>(vec3<i32>(y + ((91881 * v + 32768) >> 16), y + ((-22554 * u - 46802 * v + 32768) >> 16), y + ((116130 * u + 32768) >> 16)));
      } else if ((P.z & 22u) != 0u) {                             // the matrix in floats (bit 1; bits 2 and 4 too)
        var yf = f32(y); var u2 = uf; var v2 = vf;
        if (lim) { yf = (yf - 16.0) * (255.0 / 219.0); u2 = uf * (255.0 / 224.0); v2 = vf * (255.0 / 224.0); }
        rgb = round(vec3<f32>(yf + 1.402 * v2, yf - 0.344136 * u2 - 0.714136 * v2, yf + 1.772 * u2));
      } else {
        let u = i32(uf); let v = i32(vf);
        let y1 = (y * 257 * 16320) >> 16;                       // libyuv's JPEG constants (6 fractional bits)
        rgb = vec3<f32>(vec3<i32>((y1 + 90 * v + 32) >> 6, (y1 - 22 * u - 46 * v + 32) >> 6, (y1 + 113 * u + 32) >> 6));
      }
      return vec4<f32>(clamp(rgb, vec3<f32>(0.0), vec3<f32>(255.0)) / 255.0, 1.0);
    }`;
  function yuvPipe() {
    if (S.yuvPipe) return;
    const D = S.device;
    S.yuvBGL = D.createBindGroupLayout({ entries: [
      { binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: 'float' } },
      { binding: 1, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: 'float' } },
      { binding: 2, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: 'float' } },
      { binding: 3, visibility: GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } } ] });
    const mod = D.createShaderModule({ code: WGSL_YUV });
    S.yuvPipe = D.createRenderPipeline({ layout: D.createPipelineLayout({ bindGroupLayouts: [S.yuvBGL] }),
      vertex: { module: mod, entryPoint: 'vs' }, fragment: { module: mod, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] },
      primitive: { topology: 'triangle-list' } });
  }
  function putYuv(img, dst, w, h) {
    const D = S.device, { data, layout, cw, ch } = img.yuv;
    yuvPipe();
    const plane = (pw, ph, l) => {
      const t = D.createTexture({ size: [pw, ph, 1], format: 'r8unorm', usage: GPUTextureUsage.COPY_DST | GPUTextureUsage.TEXTURE_BINDING });
      D.queue.writeTexture({ texture: t }, data, { offset: l.offset, bytesPerRow: l.stride, rowsPerImage: ph }, [pw, ph, 1]);
      return t;
    };
    const ty = plane(w, h, layout[0]), tu = plane(cw, ch, layout[1]), tv = plane(cw, ch, layout[2]);
    const ub = D.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    D.queue.writeBuffer(ub, 0, new Uint32Array([cw, ch, YUV.mode | (img.yuv.limited ? 16 : 0), 0]));
    const bg = D.createBindGroup({ layout: S.yuvBGL, entries: [
      { binding: 0, resource: ty.createView() }, { binding: 1, resource: tu.createView() }, { binding: 2, resource: tv.createView() },
      { binding: 3, resource: { buffer: ub } } ] });
    const view = dst.texture.createView({ dimension: '2d', baseMipLevel: 0, mipLevelCount: 1,
                                          baseArrayLayer: (dst.origin && dst.origin[2]) || 0, arrayLayerCount: 1 });
    const enc = D.createCommandEncoder();
    const pass = enc.beginRenderPass({ colorAttachments: [{ view, loadOp: 'clear', storeOp: 'store', clearValue: { r: 0, g: 0, b: 0, a: 1 } }] });
    pass.setPipeline(S.yuvPipe); pass.setBindGroup(0, bg); pass.draw(3); pass.end();
    D.queue.submit([enc.finish()]);
    D.queue.onSubmittedWorkDone().then(() => { ty.destroy(); tu.destroy(); tv.destroy(); ub.destroy(); });
    YUV.n++;
  }
  // the same in the page, for the one place that needs RGBA bytes (a variant layer scaled to the first one's size)
  function yuvToRgba(img) {
    const { data, layout, cw, ch } = img.yuv, w = img.width, h = img.height, out = new Uint8Array(w * h * 4);
    const L = (k, x, y) => data[layout[k].offset + y * layout[k].stride + x];
    const up = (k, x, y) => {
      const cx = x >> 1, cy = y >> 1;
      const nx = Math.min(cw - 1, Math.max(0, x & 1 ? cx + 1 : cx - 1)), ny = Math.min(ch - 1, Math.max(0, y & 1 ? cy + 1 : cy - 1));
      return (9 * L(k, cx, cy) + 3 * L(k, nx, cy) + 3 * L(k, cx, ny) + L(k, nx, ny)) / 16;   // unrounded, as mode 4
    };
    const lim = !!img.yuv.limited;
    const c8 = v => v < 0 ? 0 : v > 255 ? 255 : v;
    for (let y = 0, o = 0; y < h; y++) for (let x = 0; x < w; x++, o += 4) {
      let yf = L(0, x, y), u = up(1, x, y) - 128, v = up(2, x, y) - 128;
      if (lim) { yf = (yf - 16) * 255 / 219; u *= 255 / 224; v *= 255 / 224; }
      out[o] = c8(Math.round(yf + 1.402 * v)); out[o + 1] = c8(Math.round(yf - 0.344136 * u - 0.714136 * v)); out[o + 2] = c8(Math.round(yf + 1.772 * u)); out[o + 3] = 255;
    }
    return out;
  }
  // THE TWO PATHS SIDE BY SIDE (a check, never in a frame): one image uploaded both ways (an ImageBitmap by
  // copyExternalImageToTexture, its pixel-path bytes by writeTexture), both read back from the GPU and compared
  // byte by byte: { w, h, max, mean, over2 (share of bytes more than 2 apart), ch: mean difference per channel }
  async function compareUpload(bmp, pix) {
    const D = S.device, w = pix.width, h = pix.height, bpr = Math.ceil(w * 4 / 256) * 256;
    const mk = () => D.createTexture({ size: [w, h, 1], format: 'rgba8unorm',
      usage: GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC | GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.RENDER_ATTACHMENT });
    const mb = () => D.createBuffer({ size: bpr * h, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const ta = mk(), tb = mk(), ba = mb(), bb = mb();
    try {
      D.queue.copyExternalImageToTexture({ source: bmp }, { texture: ta }, [w, h, 1]);
      putImage(pix, { texture: tb }, w, h);              // RGBA bytes or the decoder's planes, as the game uploads them
      const enc = D.createCommandEncoder();
      enc.copyTextureToBuffer({ texture: ta }, { buffer: ba, bytesPerRow: bpr }, [w, h, 1]);
      enc.copyTextureToBuffer({ texture: tb }, { buffer: bb, bytesPerRow: bpr }, [w, h, 1]);
      D.queue.submit([enc.finish()]);
      await Promise.all([ba.mapAsync(GPUMapMode.READ), bb.mapAsync(GPUMapMode.READ)]);
      const A = new Uint8Array(ba.getMappedRange()), B = new Uint8Array(bb.getMappedRange());
      let max = 0, sum = 0, over = 0; const ch = [0, 0, 0, 0];
      for (let y = 0; y < h; y++) for (let x = 0, i = y * bpr; x < w * 4; x++, i++) {
        const d = A[i] > B[i] ? A[i] - B[i] : B[i] - A[i];
        if (d > max) max = d; sum += d; if (d > 2) over++; ch[x & 3] += d;
      }
      const n = w * h * 4;
      return { w, h, max, mean: sum / n, over2: over / n, ch: ch.map(c => c / (n / 4)) };
    } finally { ba.destroy(); bb.destroy(); ta.destroy(); tb.destroy(); }
  }
  function uploadJob(fn, bytes) {
    if (bytes) fn.bytes = bytes;
    UQ.jobs.push(fn);
    if (!UQ.timer) UQ.timer = setTimeout(uploadIdle, 20);
  }
  function uploadRun(budgetMs) {
    const t0 = performance.now(); let n = 0;
    while (UQ.head < UQ.jobs.length && (n === 0 || performance.now() - t0 < budgetMs)) {
      const job = UQ.jobs[UQ.head];
      if (job.bytes && UQ.transient > 0 && UQ.transient + job.bytes > UQ.transientMax) { UQ.stats.transientWaits++; break; }
      UQ.jobs[UQ.head++] = null; n++;
      if (job.bytes) transient(job.bytes);
      try { job(); } catch (e) { console.warn('[bliss] texture upload failed: ' + (e && e.message)); }
    }
    if (UQ.head > 256 && UQ.head * 2 > UQ.jobs.length) { UQ.jobs = UQ.jobs.slice(UQ.head); UQ.head = 0; }
    UQ.stats.done += n;
    return [n, performance.now() - t0];
  }
  function uploadIdle() {
    UQ.timer = 0;
    if (UQ.head >= UQ.jobs.length) return;
    if (performance.now() - UQ.lastFrame > 100) { uploadRun(UQ.idleMs); UQ.stats.idleSlices++; }   // no frame is drawing
    UQ.timer = setTimeout(uploadIdle, UQ.head < UQ.jobs.length ? 4 : 20);
  }
  function uploadFrame() {
    UQ.lastFrame = performance.now();
    if (UQ.head >= UQ.jobs.length) return;
    const [n, ms] = uploadRun(UQ.frameMs);
    if (n > UQ.stats.maxFrameJobs) UQ.stats.maxFrameJobs = n;
    if (ms > UQ.stats.maxFrameMs) UQ.stats.maxFrameMs = ms;
  }

  // ---- AUTO-EXPOSURE (2026-11-28, docs/lighting.md ▸ Auto-exposure) ----------------------
  // The eye adapting, for both models. After the scene pass, one compute workgroup meters this
  // frame's scene (before any exposure): 64 × 64 points over the screen, the middle half counted
  // twice, into a 64-bin histogram of log2 luminance. The mean of the 40th–90th percentile (so a
  // lamp's flame or a window does not drag it) gives the target, key / average, clamped to the
  // project's min and max (so night stays lamp-lit, never daylight), with the compensation in
  // stops. The exposure eases toward it in log space: `up_s` (seconds) when it must brighten (the
  // eye opening to the dark: slow) and `down_s` when it must darken. It stays on the GPU (a
  // 16-byte buffer the composites read), so nothing waits for a readback. Off (the default), the
  // buffer holds 1. The composites multiply: the scene's own exposure (the day's, a region's grade)
  // × this × the grade's (world_grade "exposure"), so an ending's fade still reads.
  const WGSL_AE = /* wgsl */`
    struct AEU { dt: f32, key: f32, minE: f32, maxE: f32, upS: f32, downS: f32, reset: f32, comp: f32,
                 lo: f32, hi: f32, pLo: f32, pHi: f32, strength: f32, p0: f32, p1: f32, p2: f32 };
    @group(0) @binding(0) var scene: texture_2d<f32>;
    @group(0) @binding(1) var<uniform> U: AEU;
    @group(0) @binding(2) var<storage, read_write> st: array<f32, 4>;   // exposure, mean log2, target, frames
    var<workgroup> bins: array<atomic<u32>, 64>;
    @compute @workgroup_size(16, 16) fn main(@builtin(local_invocation_index) li: u32, @builtin(local_invocation_id) lid: vec3<u32>) {
      if (li < 64u) { atomicStore(&bins[li], 0u); }
      workgroupBarrier();
      let dims = vec2<f32>(textureDimensions(scene));
      for (var j = 0u; j < 4u; j++) {
        for (var i = 0u; i < 4u; i++) {
          let g = (vec2<f32>(f32(lid.x * 4u + i), f32(lid.y * 4u + j)) + 0.5) / 64.0;
          let c = textureLoad(scene, vec2<i32>(g * dims), 0).rgb;
          let l = max(dot(c, vec3<f32>(0.2126, 0.7152, 0.0722)), 1e-6);
          let b = u32(clamp((log2(l) - U.lo) / (U.hi - U.lo) * 64.0, 0.0, 63.0));
          let w = select(1u, 2u, abs(g.x - 0.5) < 0.25 && abs(g.y - 0.5) < 0.25);
          atomicAdd(&bins[b], w);
        }
      }
      workgroupBarrier();
      if (li == 0u) {
        var total = 0.0;
        for (var k = 0u; k < 64u; k++) { total += f32(atomicLoad(&bins[k])); }
        let a = total * U.pLo; let z = total * U.pHi;
        var acc = 0.0; var sum = 0.0; var n = 0.0;
        for (var k = 0u; k < 64u; k++) {
          let c = f32(atomicLoad(&bins[k]));
          let lo = max(acc, a); let hi = min(acc + c, z);
          if (hi > lo) { sum += (U.lo + (f32(k) + 0.5) / 64.0 * (U.hi - U.lo)) * (hi - lo); n += hi - lo; }
          acc += c;
        }
        let avg = select(U.lo, sum / max(n, 1e-6), n > 0.0);
        // partial adaptation (strength < 1): a darker scene still ends darker, only less so (the mood stays)
        let tgt = clamp(exp2((log2(U.key) - avg) * U.strength + U.comp), U.minE, U.maxE);
        var e = st[0];
        if (U.reset > 0.5 || !(e > 0.0)) { e = tgt; }
        else {
          let s = select(U.downS, U.upS, tgt > e);
          e = exp2(log2(e) + (log2(tgt) - log2(e)) * (1.0 - exp(-U.dt / max(s, 0.01))));
        }
        st[0] = e; st[1] = avg; st[2] = tgt; st[3] = st[3] + 1.0;
      }
    }`;
  const AE = { on: false, key: 0.18, min: 0.5, max: 4, upS: 3, downS: 1.2, comp: 0, pLo: 0.4, pHi: 0.9,
               strength: 1, reset: true, last: 0, bgs: new WeakMap(), U: new Float32Array(16) };
  function aeInit() {
    const dev = S.device;
    AE.buf = dev.createBuffer({ size: 16, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST | GPUBufferUsage.COPY_SRC });
    dev.queue.writeBuffer(AE.buf, 0, new Float32Array([1, 0, 1, 0]));
    AE.ub = dev.createBuffer({ size: 64, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    AE.bgl = dev.createBindGroupLayout({ entries: [
      { binding: 0, visibility: GPUShaderStage.COMPUTE, texture: { sampleType: 'unfilterable-float' } },
      { binding: 1, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'uniform' } },
      { binding: 2, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'storage' } } ] });
    dev.createComputePipelineAsync({ layout: dev.createPipelineLayout({ bindGroupLayouts: [AE.bgl] }),
      compute: { module: dev.createShaderModule({ code: WGSL_AE }), entryPoint: 'main' } }).then(p => { AE.pipe = p; });
  }
  // the project's lighting keys: auto_exposure (bool), ae_key, ae_min, ae_max, ae_up_s, ae_down_s, ae_comp (stops),
  // ae_strength (0..1: how far it adapts; 1 brings every scene to the key)
  function setAutoExposure(cfg) {
    cfg = cfg || {};
    const num = (v, d, lo, hi) => (typeof v === 'number' && isFinite(v) ? Math.min(hi, Math.max(lo, v)) : d);
    const was = AE.on;
    AE.on = !!cfg.auto_exposure;
    AE.key = num(cfg.ae_key, 0.18, 0.01, 2); AE.min = num(cfg.ae_min, 0.5, 0.05, 64); AE.max = Math.max(AE.min, num(cfg.ae_max, 4, 0.05, 64));
    AE.upS = num(cfg.ae_up_s, 3, 0, 60); AE.downS = num(cfg.ae_down_s, 1.2, 0, 60); AE.comp = num(cfg.ae_comp, 0, -8, 8);
    AE.strength = num(cfg.ae_strength, 1, 0, 1);
    if (AE.on !== was) AE.reset = true;
    if (!AE.on && AE.buf) S.device.queue.writeBuffer(AE.buf, 0, new Float32Array([1, 0, 1, 0]));
  }
  // after the scene pass, before the composite: meter `tex` (this frame's scene) and adapt.
  // keyScale: the simple model's scene is display-referred (an ordinary room averages ~0.45, not
  // middle grey), so it meters against 2.5 × the key; the advanced model's is linear (1).
  function aeRun(enc, tex, keyScale) {
    if (!AE.on || !AE.pipe) return;
    const now = performance.now(), dt = AE.last ? Math.min(0.25, (now - AE.last) / 1000) : 0;
    AE.last = now;
    let bg = AE.bgs.get(tex);
    if (!bg) { bg = S.device.createBindGroup({ layout: AE.bgl, entries: [{ binding: 0, resource: vw(tex) },
      { binding: 1, resource: { buffer: AE.ub } }, { binding: 2, resource: { buffer: AE.buf } }] }); AE.bgs.set(tex, bg); }
    const U = AE.U;
    U[0] = dt; U[1] = AE.key * (keyScale || 1); U[2] = AE.min; U[3] = AE.max; U[4] = AE.upS; U[5] = AE.downS; U[6] = AE.reset ? 1 : 0; U[7] = AE.comp;
    U[8] = -14; U[9] = 4; U[10] = AE.pLo; U[11] = AE.pHi; U[12] = AE.strength;
    S.device.queue.writeBuffer(AE.ub, 0, U);
    AE.reset = false;
    const p = enc.beginComputePass(); p.setPipeline(AE.pipe); p.setBindGroup(0, bg); p.dispatchWorkgroups(1); p.end();
  }
  // for tests and the profiler: { on, exposure, meanLog2, target, frames } (a readback, async)
  async function autoExposure() {
    if (!AE.buf) return null;
    const rb = S.device.createBuffer({ size: 16, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const enc = S.device.createCommandEncoder(); enc.copyBufferToBuffer(AE.buf, 0, rb, 0, 16);
    S.device.queue.submit([enc.finish()]);
    await rb.mapAsync(GPUMapMode.READ);
    const f = new Float32Array(rb.getMappedRange().slice(0)); rb.unmap(); rb.destroy();
    return { on: AE.on, exposure: f[0], meanLog2: f[1], target: f[2], frames: f[3],
             settings: { key: AE.key, min: AE.min, max: AE.max, up_s: AE.upS, down_s: AE.downS, comp: AE.comp, strength: AE.strength } };
  }

  // ---- helpers -----------------------------------------------------------------
  function buf(data, usage) {
    const b = S.device.createBuffer({ size: Math.max(16, (data.byteLength + 3) & ~3), usage: usage | GPUBufferUsage.COPY_DST });
    S.device.queue.writeBuffer(b, 0, data);
    return b;
  }
  // built-in meshes are 24-byte pos+nrm; widen to the 32-byte layout
  function widen24to32(f) {
    const n = f.length / 6, out = new Float32Array(n * 8);
    for (let i = 0; i < n; i++) { out.set(f.subarray(i * 6, i * 6 + 6), i * 8); }
    return out;
  }
  // ONE "textured?" FLAG BUFFER EACH WAY, SHARED (2026-12-11, fp-memory GH3f): a 16-byte uniform buffer per mesh was a
  // D3D12 placed resource of its own, 64 KB each (~900 meshes: ~57 MB for 14 KB). Two buffers serve every mesh, and a
  // mesh with no texture of its own shares one bind group.
  function flagUB(on) {
    const k = on ? 'flagOne' : 'flagZero';
    return S[k] || (S[k] = buf(new Float32Array([on ? 1 : 0, 0, 0, 0]), GPUBufferUsage.UNIFORM));
  }
  function meshBindGroup(texture) {
    if (!texture && S.meshBGNone) return S.meshBGNone;
    const bg = S.device.createBindGroup({ layout: S.meshBGL, entries: [
      { binding: 0, resource: { buffer: flagUB(!!texture) } },
      { binding: 1, resource: vw(texture || S.whiteTex) },
      { binding: 2, resource: S.sampler } ] });
    if (!texture) S.meshBGNone = bg;
    return bg;
  }
  function setMeshBG(m, texture) { m.bg = meshBindGroup(texture); }
  // MESH TEXTURE RESIDENCY (2026-12-06, walk E: the simple model's mesh textures were made and never
  // freed, 154 -> 552 MB over a walk). A mesh keeps its geometry (a few KB) for good; its own texture
  // can be released (releaseMeshTexture) and landed again (setMeshTexture) — the shell decides when
  // (game.html ▸ meshTexSweep: neither wanted by a room nor drawn for 30 s). Until it lands the mesh
  // draws untinted white, exactly as a mesh whose texture has not arrived yet.
  function texBytesOf(t) {
    let b = 0, w = t.width, h = t.height;
    for (let l = 0; l < t.mipLevelCount; l++) { b += w * h * 4; w = Math.max(1, w >> 1); h = Math.max(1, h >> 1); }
    return b * t.depthOrArrayLayers;
  }
  // SHARED MESH TEXTURES (2026-12-08, the web memory audit): 641 of the house's 875 streamed meshes
  // carry a texture byte-identical to another mesh's (the kit's trim sheets and atlases: the walls,
  // floors and furniture of a set share one), and each landed as its own GPU copy, ~850 MB of
  // duplicates at worst. The shell names a texture by its bytes (game.html ▸ bmeshTexture: .key);
  // meshes with the same key share ONE texture, counted by the meshes holding it, destroyed when the
  // last lets go. A shared hit is never decoded (the key's thenable decodes only when asked).
  const SHARED_TEX = new Map();                    // key -> { t, refs }
  function dropMeshTex(t, key) {
    if (!t) return 0;
    if (key) {
      const sh = SHARED_TEX.get(key);
      if (sh && sh.t === t) { if (--sh.refs > 0) return 0; SHARED_TEX.delete(key); }
    }
    const bytes = texBytesOf(t);
    S.device.queue.onSubmittedWorkDone().then(() => t.destroy());
    return bytes;
  }
  function holdMeshTex(stored, t, key) {
    const old = stored.tex, oldKey = stored.texKey;
    if (key) SHARED_TEX.get(key).refs++;
    stored.tex = t; stored.texKey = key || null; stored.texDue = false; setMeshBG(stored, t);
    if (old && old !== t) dropMeshTex(old, oldKey);
    else if (old) { const sh = oldKey && SHARED_TEX.get(oldKey); if (sh && sh.t === old) sh.refs--; }   // the same one again
    // (no shadow invalidation: a texture casts no different shadow)
  }
  function landMeshTex(stored, texBitmapPromise) {
    const gen = stored.texGen = (stored.texGen || 0) + 1;
    stored.texDue = true;                          // a texture of its own on its way (game.html > viewJudge)
    const gone = () => { if (stored.texGen === gen) stored.texDue = false; };      // ...or it failed: it will not come
    const key = texBitmapPromise.key || null;
    const hit = key && SHARED_TEX.get(key);
    if (hit) { holdMeshTex(stored, hit.t, key); return; }
    texBitmapPromise.then(bmp => uploadJob(() => { try {
      if (stored.texGen !== gen) return;           // released (or replaced) while it decoded
      const again = key && SHARED_TEX.get(key);    // another mesh with the same bytes landed meanwhile
      if (again) { holdMeshTex(stored, again.t, key); return; }
      const levels = mipLevels(bmp.width, bmp.height);
      // viewFormats: the advanced lighting model reads the same texture through an sRGB view
      const t = S.device.createTexture({ size: [bmp.width, bmp.height, 1], format: 'rgba8unorm', mipLevelCount: levels,
        viewFormats: ['rgba8unorm-srgb'],
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.RENDER_ATTACHMENT });
      S.device.queue.copyExternalImageToTexture({ source: bmp }, { texture: t }, [bmp.width, bmp.height]);
      generateMips(t, bmp.width, bmp.height, levels);
      if (key) SHARED_TEX.set(key, { t, refs: 0 });
      holdMeshTex(stored, t, key);
    } finally { closeImg(bmp); } })).catch(gone);
  }
  // returns the bytes actually freed: 0 while another mesh still holds a shared texture
  function releaseMeshTexture(slot) {
    const m = S.meshes && S.meshes[slot];
    if (!m || !m.gpu) return 0;
    m.texGen = (m.texGen || 0) + 1;                // a landing still on its way is dropped
    const t = m.tex, key = m.texKey;
    if (!t) return 0;
    m.tex = null; m.texKey = null; m.texDue = true; setMeshBG(m, null);      // due again once it is drawn
    return dropMeshTex(t, key);
  }
  function setMeshTexture(slot, texBitmapPromise) {
    const m = S.meshes && S.meshes[slot];
    if (!m || !m.gpu || !texBitmapPromise || m.pendingUpload) return false;
    landMeshTex(m, texBitmapPromise);
    return true;
  }
  // a released mesh whose texture another mesh still holds takes it again without a fetch
  function shareMeshTexture(slot, key) {
    const m = S.meshes && S.meshes[slot], sh = key && SHARED_TEX.get(key);
    if (!m || !m.gpu || !sh || m.pendingUpload) return false;
    m.texGen = (m.texGen || 0) + 1;
    holdMeshTex(m, sh.t, key);
    return true;
  }
  // the mesh textures resident now: { n, bytes } (the accounting and the shell's stats), each
  // texture once however many meshes share it; shared: the meshes holding one another also holds
  function meshTexStats() {
    let n = 0, bytes = 0, users = 0;
    const seen = new Set();
    for (const m of S.meshes || []) if (m && m.tex) { users++; if (seen.has(m.tex)) continue; seen.add(m.tex); n++; bytes += texBytesOf(m.tex); }
    return { n, bytes, users, shared: users - n };
  }
  // skin (optional, docs/animation.md): { jw: joints + weights, 8 bytes a vertex; skel; F } from
  // BlissLighting.readSkin. The advanced model skins it; every other path draws the bind pose.
  // GEOMETRY IN SHARED SLABS (2026-12-11, fp-memory GH3f): a vertex and an index buffer per mesh were each a D3D12
  // placed resource, 64 KB at least (913 index buffers held 4.4 MB and took 57 MB; vertex 50 MB took 92). A mesh small
  // enough now takes a range of a shared 8 MB slab (vertex) or 4 MB (index), at a 4-byte aligned offset (m.vbo, m.ibo);
  // a big one keeps a buffer of its own. Meshes are never freed (their geometry stays for good), so a slab only fills.
  const SLAB = { vertex: { size: 8 << 20, cur: null, used: 0, n: 0 }, index: { size: 4 << 20, cur: null, used: 0, n: 0 } };
  function slabPut(kind, data, usage) {
    const s = SLAB[kind], bytes = (data.byteLength + 3) & ~3;
    if (bytes > s.size >> 2) return { b: buf(data, usage), o: 0 };
    if (!s.cur || s.used + bytes > s.size) {
      s.cur = S.device.createBuffer({ size: s.size, usage: usage | GPUBufferUsage.COPY_DST }); s.used = 0; s.n++;
    }
    const o = s.used;
    S.device.queue.writeBuffer(s.cur, o, data.buffer, data.byteOffset, data.byteLength);
    s.used += bytes;
    return { b: s.cur, o };
  }
  function uploadMesh(interleaved, indices, texBitmapPromise, slot, skin) {
    const vs = slabPut('vertex', interleaved, GPUBufferUsage.VERTEX);
    const m = { gpu: true, vb: vs.b, vbo: vs.o, ib: null, ibo: 0,
                count: indices ? indices.length : interleaved.length / 8, indexed: !!indices,
                tex: null, bg: null, skin: skin || null, skinVB: skin ? buf(skin.jw, GPUBufferUsage.VERTEX) : null };
    if (indices) {
      // index buffers must be 4-byte multiples; pad an odd count
      const padded = indices.length % 2 ? new Uint16Array(indices.length + 1) : indices;
      if (padded !== indices) padded.set(indices);
      const is = slabPut('index', padded, GPUBufferUsage.INDEX);
      m.ib = is.b; m.ibo = is.o;
    }
    m.bg = meshBindGroup(null);
    // the mesh's reach from its origin, and its bounding sphere (bc: the centre of its box,
    // br: the radius about it) — the advanced model culls every instance with the sphere
    { let r2 = 0; const lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
      for (let i = 0; i + 2 < interleaved.length; i += 8) {
        const d = interleaved[i] * interleaved[i] + interleaved[i + 1] * interleaved[i + 1] + interleaved[i + 2] * interleaved[i + 2];
        if (d > r2) r2 = d;
        for (let k = 0; k < 3; k++) { const v = interleaved[i + k]; if (v < lo[k]) lo[k] = v; if (v > hi[k]) hi[k] = v; } }
      m.radius = Math.sqrt(r2) || 1;
      m.bc = isFinite(lo[0]) ? [0, 1, 2].map(k => (lo[k] + hi[k]) / 2) : [0, 0, 0];
      m.bh = isFinite(lo[0]) ? [0, 1, 2].map(k => (hi[k] - lo[k]) / 2) : [0, 0, 0];      // the box's half sizes
      let b2 = 0;
      for (let i = 0; i + 2 < interleaved.length; i += 8) {
        const dx = interleaved[i] - m.bc[0], dy = interleaved[i + 1] - m.bc[1], dz = interleaved[i + 2] - m.bc[2];
        const d = dx * dx + dy * dy + dz * dz; if (d > b2) b2 = d; }
      m.br = Math.sqrt(b2) || m.radius;
      // a skinned mesh is culled by the sphere around EVERY pose its clips reach (the importer's)
      const bd = skin && skin.skel && skin.skel.bound;
      if (bd) { m.bc = bd.c.slice(); m.br = bd.r; m.radius = Math.max(m.radius, Math.hypot(...bd.c) + bd.r);
                m.bh = [bd.r, bd.r, bd.r]; }
      m.tris = Math.floor(m.count / 3); }
    // THE STORED RECORD IS THE ONE THE TEXTURE LANDS ON. A slot reserved before
    // the device existed already holds an object the shell may be pointing at
    // (glMeshFor indexes into the shared array), so the GPU fields are copied
    // into that object and the texture promise writes to it — not to a local
    // that nothing reads. The first version did the latter, and every mesh
    // registered before the device came up stayed "pendingUpload" forever and
    // was never drawn; that is how it was found.
    let stored;
    if (slot !== undefined) { stored = S.meshes[slot] || (S.meshes[slot] = {}); Object.assign(stored, m); }
    else { stored = m; S.meshes.push(m); }
    stored.pendingUpload = false;
    if (texBitmapPromise) landMeshTex(stored, texBitmapPromise);
    // New geometry: no blanket redraw of every cube shadow any more. The mesh's bounds reach the
    // engine (bliss_render_mesh_bounds) and are part of what each light's map is drawn from, so
    // only the maps whose light reaches this mesh's instances redraw (render_lights.inc).
    return stored;
  }

  // ---- materials (2026-11-25; docs/decisions.md ▸ Materials) --------------------------
  // A MATERIAL ASSET is a .bmat (JSON) naming image maps and scalar factors. The shells
  // fetch it and its images and hand both here by name; the draw list says, per command,
  // which material name applies (0 = the mesh's own: a material named like the mesh, if one
  // was imported with it). ONLY THE ADVANCED LIGHTING MODEL READS MATERIALS. The simple model
  // draws exactly what it always drew — the mesh's own texture and tint.
  //
  // images: { base, normal, orm, emissive } — each an ImageBitmap/canvas/img or a promise of
  // one, or null. A material's maps may arrive after it does; each landing bumps `version`
  // so the advanced model rebuilds its bind group.
  //
  // MIP RESIDENCY (2026-12-06, docs/lighting.md ▸ Mip residency): opts.maxDim (a power of two; 0 =
  // all) keeps only the levels no larger than it: the top k dropped. The full chain is built as always (copy, then the blit chain), and levels
  // k.. are copied into a texture of their size, so a far tier holds exactly the pixels the full
  // chain's lower levels hold: what the sampler shows at a distance does not change. opts.keep: the
  // material's current textures stay drawn until each slot's new one lands (a tier change, no pop).
  // mat.bytes: what its textures take, by slot (texBytes() sums every material).
  const texSize = (w, h, n, levels) => { let b = 0; for (let l = 0; l < levels; l++) b += Math.max(1, w >> l) * Math.max(1, h >> l) * 4; return b * n; };
  const dropFor = (w, h, maxDim) => maxDim > 0 ? Math.max(0, Math.ceil(Math.log2(Math.max(w, h) / maxDim))) : 0;
  // a slot's own cap (opts.maxDimSlot: the DETAIL maps, normal and orm, on their own distances: rhi_lighting ▸ detail residency)
  const slotDim = (mat, slot) => mat.maxDimSlot && mat.maxDimSlot[slot] !== undefined ? mat.maxDimSlot[slot] | 0 : mat.maxDim;
  function dropTop(t, w, h, n, levels, k) {
    k = Math.min(k | 0, levels - 1);
    if (k <= 0) return { t, w, h, levels };
    const w2 = Math.max(1, w >> k), h2 = Math.max(1, h >> k), lv = levels - k;
    const t2 = S.device.createTexture({ size: [w2, h2, n], format: 'rgba8unorm', mipLevelCount: lv, viewFormats: ['rgba8unorm-srgb'],
      usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC | GPUTextureUsage.RENDER_ATTACHMENT });
    const enc = S.device.createCommandEncoder();
    for (let l = 0; l < lv; l++)
      enc.copyTextureToTexture({ texture: t, mipLevel: l + k }, { texture: t2, mipLevel: l }, [Math.max(1, w2 >> l), Math.max(1, h2 >> l), n]);
    S.device.queue.submit([enc.finish()]);
    S.device.queue.onSubmittedWorkDone().then(() => t.destroy());
    return { t: t2, w: w2, h: h2, levels: lv };
  }
  // ---- THE 512 CLASS PACKED (2026-12-13; design ruling: on by default; ?texpack=0 or setTexPack(false) turns it off) ---------
  // Dawn (D3D12) places every texture of 4 MB or less in pooled 4 MB heaps, rounded up to a power of two in a buddy
  // allocator; a heap lives while any block in it does, and a freed one is kept. A 512 map with its mips is 1.33 MB in a
  // 2 MB block. The suballocation-off pair (20261212-2236) put that at 250-460 MB of the GPU process with the same live
  // set. Packed, a 512 map (one layer, its 10 levels) is copied into a layer of a shared 16-layer array, a CHUNK (21.3 MB:
  // committed at its own size, no buddy, no pooled heap), and the material holds a SLOT: an object whose createView
  // gives a one-layer view of its chunk (rhi_lighting's views are all '2d-array': the shader reads layer 0 of it, as a
  // map without variants already is) and whose destroy() gives the layer back. A chunk left with no slots in use goes.
  // Variant arrays, and every other size, are as before.
  const PK = { on: !(typeof location !== 'undefined' && /[?&]texpack=0(&|$)/.test(location.search)),
               W: 512, LV: 10, PER: 16, chunks: [], free: [], used: 0, made: 0, gone: 0, packed: 0 };
  function packChunk() {
    const c = { t: S.device.createTexture({ size: [PK.W, PK.W, PK.PER], format: 'rgba8unorm', mipLevelCount: PK.LV,
                  viewFormats: ['rgba8unorm-srgb'], usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC }),
                used: 0 };
    PK.chunks.push(c); PK.made++;
    for (let l = PK.PER - 1; l >= 0; l--) PK.free.push({ c, l });
    return c;
  }
  function packSlotFree(sl) {
    const c = sl.c; c.used--; PK.used--;
    if (c.used === 0 && PK.chunks.length > 1) {            // an empty chunk goes (its slots with it); the last one stays
      PK.chunks.splice(PK.chunks.indexOf(c), 1); PK.free = PK.free.filter(f => f.c !== c); PK.gone++;
      c.t.destroy();                                       // (destroy() of a slot already waits for the GPU: landTex, setMaterial)
    } else PK.free.push({ c, l: sl.l });
  }
  // t (512 x 512, 10 levels, one layer, COPY_SRC) into a slot; t itself goes once the copy is done
  function packTex(t) {
    const f = PK.free.pop() || (packChunk(), PK.free.pop());
    f.c.used++; PK.used++; PK.packed++;
    if (PK.packed === 1) console.info('[bliss] texpack: 512 maps packed into shared 16-layer chunks (the first into layer ' + f.l + ')');
    const enc = S.device.createCommandEncoder();
    for (let l = 0; l < PK.LV; l++) {
      const d = Math.max(1, PK.W >> l);
      enc.copyTextureToTexture({ texture: t, mipLevel: l }, { texture: f.c.t, mipLevel: l, origin: [0, 0, f.l] }, [d, d, 1]);
    }
    S.device.queue.submit([enc.finish()]);
    S.device.queue.onSubmittedWorkDone().then(() => t.destroy());
    let dead = false;
    return { width: PK.W, height: PK.W, depthOrArrayLayers: 1, mipLevelCount: PK.LV, format: 'rgba8unorm', packed: true,
             createView: (d) => f.c.t.createView(Object.assign({}, d || {}, { dimension: '2d-array', baseArrayLayer: f.l, arrayLayerCount: 1 })),
             destroy() { if (!dead) { dead = true; packSlotFree(f); } } };
  }
  const packable = (w, h, levels) => PK.on && w === PK.W && h === PK.W && levels === PK.LV;
  function setTexPack(on) { PK.on = !!on; }
  const packStats = () => ({ on: PK.on, chunks: PK.chunks.length, used: PK.used, free: PK.free.length, made: PK.made, gone: PK.gone, packed: PK.packed,
                             mb: Math.round(PK.chunks.length * PK.PER * texSize(PK.W, PK.W, 1, PK.LV) / 1048576) });
  // a slot's texture lands: the one it replaces (kept while this loaded) goes once the GPU is done
  function landTex(mat, slot, t, bytes) {
    const old = mat.tex[slot];
    mat.tex[slot] = t; mat.bytes[slot] = bytes; mat.version++;
    if (mat.done) mat.done.add(slot);
    if (old && old !== t) S.device.queue.onSubmittedWorkDone().then(() => old.destroy());
  }
  function setMaterial(name, def, images, opts) {
    if (!S.materials) S.materials = new Map();
    const prev = S.materials.get(name);
    const keep = !!(opts && opts.keep && prev && images);
    const mat = { name, def: def || {}, tex: keep ? { ...prev.tex } : {}, bytes: keep ? { ...prev.bytes } : {},
                  maxDim: (opts && opts.maxDim) | 0, maxDimSlot: (opts && opts.maxDimSlot) || {}, version: (prev ? prev.version : 0) + 1,
                  want: new Set(), done: new Set() };             // the slots given maps, and those settled (materialReady)
    if (keep && prev.layers) mat.layers = { ...prev.layers };
    if (keep && prev.baseLayers) mat.baseLayers = prev.baseLayers;
    S.materials.set(name, mat);
    if (prev && !keep) for (const k in prev.tex) { const old = prev.tex[k]; if (old) S.device.queue.onSubmittedWorkDone().then(() => old.destroy()); }
    for (const slot of ['base', 'normal', 'orm', 'emissive']) {
      const src = images && images[slot];
      if (!src) continue;
      mat.want.add(slot);
      const settle = () => mat.done.add(slot);            // a map that failed counts as settled: it will not come
      Promise.resolve(src).then(img => {
        if (Array.isArray(img)) return setMaterialLayers(mat, name, slot, img).then(settle, settle);
        if (!img) { settle(); return; }                   // (kept: the old one stays)
        if (S.materials.get(name) !== mat || !S.device) { closeImg(img); return; }
        const w = img.width || img.naturalWidth, h = img.height || img.naturalHeight;
        if (!w || !h) { closeImg(img); settle(); return; }
        const full = texSize(w, h, 1, mipLevels(w, h));
        uploadJob(() => { try {
          if (S.materials.get(name) !== mat) return;          // replaced while it waited
          const levels = mipLevels(w, h);
          const t = S.device.createTexture({ size: [w, h, 1], format: 'rgba8unorm', mipLevelCount: levels,
            viewFormats: ['rgba8unorm-srgb'],
            usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC | GPUTextureUsage.RENDER_ATTACHMENT });
          putImage(img, { texture: t }, w, h);
          generateMips(t, w, h, levels);
          const d = dropTop(t, w, h, 1, levels, dropFor(w, h, slotDim(mat, slot)));
          landTex(mat, slot, packable(d.w, d.h, d.levels) ? packTex(d.t) : d.t, texSize(d.w, d.h, 1, d.levels));
        } finally { closeImg(img); } }, full);
      }).catch(settle);
    }
    return mat;
  }
  // ITS MAPS ARE IN (FP-12, 2026-12-13; world_material_ready): every map the last setMaterial was given has landed
  // (or failed for good). A material whose .bmat names no maps is in as soon as it is defined; one defined without
  // its maps yet (rhi_lighting's lazy load: its colours first) is not.
  const MAP_KEYS = ['base', 'normal', 'orm', 'emissive'];
  function materialReady(name) {
    const m = S.materials && S.materials.get(name);
    if (!m) return false;
    const d = m.def || {};
    if (!MAP_KEYS.some(k => d[k + '_map'] || (Array.isArray(d[k + '_maps']) && d[k + '_maps'].length))) return true;
    if (!m.want || !m.want.size) return false;
    for (const sl of m.want) if (!m.done.has(sl)) return false;
    return true;
  }
  // ITS BASE MAP ALONE (2026-12-15; world_view_ready): in, or it names none, or it was asked for and will not come
  function materialBaseIn(name) {
    const m = S.materials && S.materials.get(name);
    if (!m) return false;
    const d = m.def || {};
    return !(d.base_map || (Array.isArray(d.base_maps) && d.base_maps.length)) || !!m.tex.base || (m.want.has('base') && m.done.has('base'));
  }
  // VARIANTS: several images as the layers of one 2D-array texture (the first one's size;
  // the rest are scaled to it), each layer with its own mip chain. An object picks its layer
  // with MeshRenderer.variant, so one material and one draw bucket serve every variant.
  async function setMaterialLayers(mat, name, slot, imgs) {
    // A LAYER THAT FAILED TO LOAD KEEPS ITS PLACE (filled with the first good image): dropping
    // it would shift every later variant onto the next prop's image.
    const first = imgs.find(Boolean);
    // every image this call was given, and every resized copy it makes, closed once all its layer jobs
    // have run (or at once, if none will)
    // (a list, not a set: a file named for two layers is two uses of one shared image, and each closes it once)
    const owned = imgs.filter(Boolean);
    let t = null;
    // ...and the array texture itself destroyed if the material never took it (released or replaced
    // before its last layer landed): left for the collector, each one held GPU memory for minutes
    const release = () => { for (const x of owned) closeImg(x); owned.length = 0;
      if (t && mat.tex[slot] !== t) { const dead = t; S.device.queue.onSubmittedWorkDone().then(() => dead.destroy()); }
      t = null; };
    if (!first || S.materials.get(name) !== mat || !S.device) { release(); return; }
    const missing = imgs.filter(x => !x).length;
    if (missing) console.warn(`[bliss] material "${name}": ${missing} of ${imgs.length} ${slot} layers failed to load`);
    const list = imgs.map(x => x || first);
    const w = list[0].width, h = list[0].height;
    const n = Math.min(list.length, S.device.limits.maxTextureArrayLayers || 256);
    if (n < list.length) console.warn(`[bliss] material "${name}": ${list.length} ${slot} layers, more than the GPU's ${n}: only the first ${n} are kept`);
    const levels = mipLevels(w, h);
    t = S.device.createTexture({ size: [w, h, n], format: 'rgba8unorm', mipLevelCount: levels,
      viewFormats: ['rgba8unorm-srgb'],
      usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC | GPUTextureUsage.RENDER_ATTACHMENT });
    const srcs = [];
    try {
      for (let i = 0; i < n; i++) {
        let src = list[i];
        if (src.width !== w || src.height !== h) {
          // a pixel-path map is scaled through ImageData (its bytes as they are: no colour conversion, not premultiplied)
          const bytes = isYuv(src) ? yuvToRgba(src) : isPixels(src) ? src.data : null;
          const from = bytes ? new ImageData(new Uint8ClampedArray(bytes.buffer, bytes.byteOffset, bytes.byteLength), src.width, src.height) : src;
          src = await createImageBitmap(from, { resizeWidth: w, resizeHeight: h, resizeQuality: 'high',
                                               ...(bytes ? { premultiplyAlpha: 'none', colorSpaceConversion: 'none' } : {}) });
          owned.push(src);
        }
        srcs.push(src);
      }
    } catch (e) { release(); throw e; }
    // a job per layer (its copy and its mip chain); the material takes the texture with the last
    let left = n;
    const layerBytes = texSize(w, h, 1, levels);
    for (let i = 0; i < n; i++) uploadJob(() => { try {
      if (S.materials.get(name) !== mat) return;
      putImage(srcs[i], { texture: t, origin: [0, 0, i] }, w, h);
      layerMips(t, i, levels);
      if (i === n - 1) {                                  // the last layer: the tier, then the material takes it
        const d = dropTop(t, w, h, n, levels, dropFor(w, h, slotDim(mat, slot)));
        t = d.t;
        (mat.layers = mat.layers || {})[slot] = n; if (slot === 'base') mat.baseLayers = n;
        landTex(mat, slot, t, texSize(d.w, d.h, n, d.levels));
      }
    } finally { if (--left === 0) release(); } }, i === n - 1 ? layerBytes * (n + 1) : layerBytes);
  }
  function layerMips(tex, layer, levels) {
    blitPipe();
    const enc = S.device.createCommandEncoder();
    const v = l => tex.createView({ dimension: '2d', baseMipLevel: l, mipLevelCount: 1, baseArrayLayer: layer, arrayLayerCount: 1 });
    let dst = v(0);                                     // one view per level, as generateMips
    for (let level = 1; level < levels; level++) {
      const src = dst; dst = v(level);
      const bg = S.device.createBindGroup({ layout: S.postBGL, entries: [ { binding: 0, resource: src }, { binding: 1, resource: S.sampler } ] });
      const pass = enc.beginRenderPass({ colorAttachments: [{ view: dst, loadOp: 'clear', storeOp: 'store', clearValue: { r: 0, g: 0, b: 0, a: 1 } }] });
      pass.setPipeline(S.blitPipe); pass.setBindGroup(0, bg); pass.draw(3); pass.end();
    }
    S.device.queue.submit([enc.finish()]);
  }
  function removeMaterial(name) { if (S.materials) S.materials.delete(name); }
  // the bytes every material's textures take (mip residency's budget), and one material's
  function texBytes() { let b = 0; if (S.materials) for (const m of S.materials.values()) if (m.bytes) for (const k in m.bytes) b += m.bytes[k]; return b; }
  function materialBytes(name) { const m = S.materials && S.materials.get(name); let b = 0; if (m && m.bytes) for (const k in m.bytes) b += m.bytes[k]; return b; }
  function material(name) { return (S.materials && name && S.materials.get(name)) || null; }
  function materialNames() { return S.materials ? [...S.materials.keys()] : []; }
  function makeTarget(w, h, format, samples) {
    return S.device.createTexture({ size: [w, h, 1], format, sampleCount: samples || 1,
      usage: GPUTextureUsage.RENDER_ATTACHMENT | (samples ? 0 : GPUTextureUsage.TEXTURE_BINDING) });
  }

  // ---- init ----------------------------------------------------------------------
  // Returns true if WebGPU is available and the device is being acquired.
  // `meshes` is the shell's shared GL.meshes array; `builtins` are the 24-byte flat meshes
  // the shells define in the first slots (slot 0: the placeholder cube). A shell's meshFor says what a mesh that is
  // missing or not loaded yet draws as: slot 0 the cube (the editor), -1 nothing (the player).
  function init(canvas, meshes, builtins, onReady, onFail) {
    if (!navigator.gpu) { S.failed = true; S.failReason = 'this browser has no WebGPU (navigator.gpu)'; return false; }
    S.canvas = canvas; S.meshes = meshes;
    (async () => {
      try {
        // A browser may take a while to answer, or never answer (a headless
        // Chromium with no GPU process). Four seconds is the most a page waits
        // before it falls back to WebGL2 rather than showing nothing.
        const adapter = await Promise.race([
          navigator.gpu.requestAdapter({ powerPreference: 'high-performance' }),
          new Promise(r => setTimeout(() => r(null), 4000)) ]);
        if (!adapter) throw new Error('no adapter (WebGPU blocked, no compatible GPU, or it did not answer in 4 s)');
        // what the details report names (shell/bliss_diag.js): the adapter, never anything personal
        try {
          const ai = adapter.info || (adapter.requestAdapterInfo ? await adapter.requestAdapterInfo() : null);
          if (ai && typeof BlissDiag !== 'undefined')
            BlissDiag.setGpu({ vendor: ai.vendor, architecture: ai.architecture, device: ai.device, description: ai.description });
        } catch (e) { /* no info: fine */ }
        const wantTs = adapter.features.has('timestamp-query');
        // the adapter's whole texture-array depth (the default limit is 256 layers; a material's variant array past it
        // was cut to 256 without a word). Asking for what the adapter itself reports cannot fail.
        const maxLayers = (adapter.limits && adapter.limits.maxTextureArrayLayers) || 256;
        const device = await adapter.requestDevice({ requiredFeatures: wantTs ? ['timestamp-query'] : [],
                                                     requiredLimits: { maxTextureArrayLayers: maxLayers } });
        S.device = device;
        S.hasTimestamps = wantTs;
        // what the page may know of the GPU (vendor, architecture): the graphics auto-detect reads it
        try { const i = adapter.info || {}; S.adapterInfo = { vendor: i.vendor || '', architecture: i.architecture || '',
              description: i.description || '', isFallbackAdapter: !!(i.isFallbackAdapter || adapter.isFallbackAdapter),
              renderer: adapterRenderer(i.vendor) }; }
        catch (e) { S.adapterInfo = {}; }
        if (wantTs) {
          // GPU PASS TIMING for the editor's profiler: two timestamps per pass,
          // resolved after the frame and mapped back a frame or two later.
          S.qs = device.createQuerySet({ type: 'timestamp', count: 2 * PASS_NAMES.length });
          S.qsResolve = device.createBuffer({ size: 8 * 2 * PASS_NAMES.length,
            usage: GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC });
          S.qsPool = [];
        }
        // DEVICE LOST (2026-11-28): a driver reset, the GPU process restarting, memory pressure. The
        // shell is told (onDeviceLost) unless the page itself destroyed the device; it saves and says
        // so (shell/game.html). simulateDeviceLoss() is the tests' way to cause one.
        device.lost.then(info => {
          console.warn('[bliss] WebGPU device lost (' + info.reason + '): ' + info.message);
          S.ready = false;
          if ((info.reason !== 'destroyed' || S.simulatedLoss) && S.onLost) S.onLost(info);
        });
        device.addEventListener('uncapturederror', e => console.warn('[bliss] WebGPU error: ' + (e.error && e.error.message)));
        S.ctx = canvas.getContext('webgpu');
        S.format = navigator.gpu.getPreferredCanvasFormat();
        S.ctx.configure({ device, format: S.format, alphaMode: 'opaque' });
        S.sampler = device.createSampler({ magFilter: 'linear', minFilter: 'linear', mipmapFilter: 'linear',
                                           addressModeU: 'clamp-to-edge', addressModeV: 'clamp-to-edge' });
        S.whiteTex = device.createTexture({ size: [1, 1, 1], format: 'rgba8unorm',
          usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
        device.queue.writeTexture({ texture: S.whiteTex }, new Uint8Array([255, 255, 255, 255]), { bytesPerRow: 4 }, [1, 1, 1]);

        // layouts
        S.frameBGL = device.createBindGroupLayout({ entries: [
          { binding: 0, visibility: GPUShaderStage.VERTEX | GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } } ] });
        S.meshBGL = device.createBindGroupLayout({ entries: [
          { binding: 0, visibility: GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } },
          { binding: 1, visibility: GPUShaderStage.FRAGMENT, texture: {} },
          { binding: 2, visibility: GPUShaderStage.FRAGMENT, sampler: {} } ] });
        S.skyBGL = device.createBindGroupLayout({ entries: [
          { binding: 0, visibility: GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } },
          { binding: 1, visibility: GPUShaderStage.FRAGMENT, texture: {} },
          { binding: 2, visibility: GPUShaderStage.FRAGMENT, sampler: {} } ] });
        S.postBGL = device.createBindGroupLayout({ entries: [
          { binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: {} },
          { binding: 1, visibility: GPUShaderStage.FRAGMENT, sampler: {} } ] });
        S.blurBGL = device.createBindGroupLayout({ entries: [
          { binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: {} },
          { binding: 1, visibility: GPUShaderStage.FRAGMENT, sampler: {} },
          { binding: 2, visibility: GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } } ] });
        S.compBGL = device.createBindGroupLayout({ entries: [
          { binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: {} },
          { binding: 1, visibility: GPUShaderStage.FRAGMENT, texture: {} },
          { binding: 2, visibility: GPUShaderStage.FRAGMENT, sampler: {} },
          { binding: 3, visibility: GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } },
          { binding: 4, visibility: GPUShaderStage.FRAGMENT, buffer: { type: 'read-only-storage' } } ] });
        aeInit();
        S.gradeUB = device.createBuffer({ size: 48, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
        S.gradeF = new Float32Array(12);

        // uniforms
        S.frameUB = device.createBuffer({ size: 128, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
        S.skyUB = device.createBuffer({ size: 96, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
        S.skySampler = device.createSampler({ magFilter: 'linear', minFilter: 'linear',
                                              addressModeU: 'repeat', addressModeV: 'clamp-to-edge' });
        S.blurUB = [0, 1].map(() => device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }));
        S.frameBG = device.createBindGroup({ layout: S.frameBGL, entries: [{ binding: 0, resource: { buffer: S.frameUB } }] });

        // pipelines
        const vertexLayouts = [
          { arrayStride: VERT_STRIDE, attributes: [
            { shaderLocation: 0, offset: 0, format: 'float32x3' },
            { shaderLocation: 1, offset: 12, format: 'float32x3' },
            { shaderLocation: 2, offset: 24, format: 'float32x2' } ] },
          { arrayStride: INST_STRIDE, stepMode: 'instance', attributes: [
            { shaderLocation: 3, offset: 0, format: 'float32x3' },
            { shaderLocation: 4, offset: 12, format: 'float32x4' },
            { shaderLocation: 5, offset: 28, format: 'float32' },
            { shaderLocation: 6, offset: 32, format: 'float32x3' },
            { shaderLocation: 7, offset: 48, format: 'float32x3' } ] } ];
        const meshMod = device.createShaderModule({ code: WGSL_MESH });
        S.meshPipe = device.createRenderPipeline({
          layout: device.createPipelineLayout({ bindGroupLayouts: [S.frameBGL, S.meshBGL] }),
          vertex: { module: meshMod, entryPoint: 'vs', buffers: vertexLayouts },
          fragment: { module: meshMod, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] },
          primitive: { topology: 'triangle-list', cullMode: 'none' },
          depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less' },
          multisample: { count: 4 } });
        const skyMod = device.createShaderModule({ code: WGSL_SKY });
        S.skyPipe = device.createRenderPipeline({
          layout: device.createPipelineLayout({ bindGroupLayouts: [S.skyBGL] }),
          vertex: { module: skyMod, entryPoint: 'vs' },
          fragment: { module: skyMod, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] },
          primitive: { topology: 'triangle-list' },
          depthStencil: { format: 'depth24plus', depthWriteEnabled: false, depthCompare: 'always' },
          multisample: { count: 4 } });
        const post = (code, bgl, format) => {
          const mod = device.createShaderModule({ code });
          return device.createRenderPipeline({
            layout: device.createPipelineLayout({ bindGroupLayouts: [bgl] }),
            vertex: { module: mod, entryPoint: 'vs' },
            fragment: { module: mod, entryPoint: 'fs', targets: [{ format }] },
            primitive: { topology: 'triangle-list' } });
        };
        S.brightPipe = post(WGSL_BRIGHT, S.postBGL, 'rgba8unorm');
        S.blurPipe = post(WGSL_BLUR, S.blurBGL, 'rgba8unorm');
        S.compPipe = post(WGSL_COMPOSITE, S.compBGL, S.format);

        S.instBuf = device.createBuffer({ size: INST_STRIDE * 8192, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });

        // the built-in meshes, then anything registered while we were booting
        for (let i = 0; i < builtins.length; i++) uploadMesh(widen24to32(builtins[i]), null, null, i);
        for (const p of S.pending) uploadMesh(p.interleaved, p.indices, p.tex, p.slot, p.skin);
        S.pending.length = 0;
        resize(canvas.width, canvas.height);
        sprInit();
        blitPipe();          // the mip blit, before the first texture rather than on it
        S.ready = true;
        // the advanced model's pipelines (and the particles' and decals'), compiled now, under
        // the boot, rather than on the first frame that needs them (rhi_lighting.js ▸ init)
        if (typeof BlissLighting !== 'undefined' && BlissLighting.prewarm) BlissLighting.prewarm(S);
        if (onReady) onReady();
      } catch (e) {
        S.failed = true;
        S.failReason = (e && e.message) || String(e);
        console.warn('[bliss] WebGPU unavailable, falling back to WebGL2: ' + (e && e.message));
        if (onFail) onFail(e);
      }
    })();
    return true;
  }

  // Register a mesh into the shell's shared array; returns its index. Before
  // the device exists the slot is reserved and filled when init completes.
  function registerMesh(interleaved, indices, texBitmapPromise, skin) {
    const slot = S.meshes.push({ gpu: true, pendingUpload: true, count: 0, indexed: !!indices, tex: null }) - 1;
    if (S.ready) uploadMesh(interleaved, indices, texBitmapPromise, slot, skin);
    else S.pending.push({ interleaved, indices, tex: texBitmapPromise, slot, skin });
    return slot;
  }

  // THE SIMPLE MODEL'S TARGETS, MADE WHEN IT DRAWS (2026-12-11, fp-memory GH3f): an advanced game never draws with them
  // (rhi_lighting has its own), yet every resize made a set (~10 MB at 720p, ~25 at 1080p). resize() now only lets the
  // old set go (once the frames that used it are done, not at GC: GH3e) and the simple path builds them on first use.
  function freeSimpleTargets() {
    const dead = [S.sceneMS, S.depthMS, S.scene, S.bloomA, S.bloomB].filter(Boolean);
    if (dead.length) S.device.queue.onSubmittedWorkDone().then(() => { for (const t of dead) t.destroy(); });
    S.sceneMS = S.depthMS = S.scene = S.bloomA = S.bloomB = null; S.targetsFor = '';
  }
  function resize(w, h) {
    if (!S.device || w < 1 || h < 1) return;
    S.width = w; S.height = h;
    freeSimpleTargets();
  }
  function simpleTargets(w, h) {
    if (S.targetsFor === w + 'x' + h) return;
    freeSimpleTargets();
    S.targetsFor = w + 'x' + h;
    S.sceneMS = makeTarget(w, h, 'rgba8unorm', 4);
    S.depthMS = S.device.createTexture({ size: [w, h, 1], format: 'depth24plus', sampleCount: 4,    // (read back by the outlines)
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING });
    S.scene = makeTarget(w, h, 'rgba8unorm');
    const qw = Math.max(1, w >> 2), qh = Math.max(1, h >> 2);
    S.bloomA = makeTarget(qw, qh, 'rgba8unorm');
    S.bloomB = makeTarget(qw, qh, 'rgba8unorm');
    S.qw = qw; S.qh = qh;
    S.brightBG = S.device.createBindGroup({ layout: S.postBGL, entries: [
      { binding: 0, resource: vw(S.scene) }, { binding: 1, resource: S.sampler } ] });
    S.blurBG = [
      S.device.createBindGroup({ layout: S.blurBGL, entries: [
        { binding: 0, resource: vw(S.bloomA) }, { binding: 1, resource: S.sampler },
        { binding: 2, resource: { buffer: S.blurUB[0] } } ] }),
      S.device.createBindGroup({ layout: S.blurBGL, entries: [
        { binding: 0, resource: vw(S.bloomB) }, { binding: 1, resource: S.sampler },
        { binding: 2, resource: { buffer: S.blurUB[1] } } ] }) ];
    S.device.queue.writeBuffer(S.blurUB[0], 0, new Float32Array([1.6 / qw, 0, 0, 0]));
    S.device.queue.writeBuffer(S.blurUB[1], 0, new Float32Array([0, 1.6 / qh, 0, 0]));
    S.compBG = S.device.createBindGroup({ layout: S.compBGL, entries: [
      { binding: 0, resource: vw(S.scene) }, { binding: 1, resource: vw(S.bloomA) },
      { binding: 2, resource: S.sampler }, { binding: 3, resource: { buffer: S.gradeUB } },
      { binding: 4, resource: { buffer: AE.buf } } ] });
  }

  // ---- world sprites, instanced (2026-10-02, zoom-out performance) -------------
  //
  // THE WORLD-SPRITE PASS. The shells used to paint every world sprite on the 2D
  // overlay canvas, one drawImage / pattern fill / gradient at a time — ~16 ms of
  // CPU a frame for the ~700 sprites a ship's helm sees pulled back over a planet's
  // towns (a playtest: "1 frame per second when we zoom out"). Here the whole
  // list is ONE instanced draw: the shell writes one record per sprite (shell/
  // game.html ▸ SPRITE BATCH, SPR_FLOATS floats each) in draw order, and the
  // fragment shader does what the 2D painter did per sprite — the tinted art, a
  // repeating texture anchored at the object (tile), the clip to a circle (disc),
  // a planet's limb glow and halo (rim), a road's feathered shoulders, the terrain
  // anti-repeat layers, and the highlight outline's silhouette copies.
  //
  // TEXTURES are six 2D ARRAYS, one per power-of-two size class (64 .. 2048 px);
  // each image is resampled square into a layer of its class (the quad restores
  // its aspect), premultiplied, with its own mip chain, so ANY sprite can be drawn
  // in the same draw call as any other and draw order is kept exactly. An array
  // grows by doubling (layers copied on the GPU). Drawn after the composite, onto
  // the canvas itself, unbloomed and untonemapped — as the overlay was.
  //
  // SHARPNESS: the 2D painter drew a sprite with plain bilinear (Chrome's default
  // 'low' smoothing, no mips) and a tiled one from the mip at or above its size on
  // screen; trilinear at the true footprint is visibly softer up close (a roof went
  // soft). The sample gradients are scaled by 1/2 for sprites and 1/sqrt(2) for
  // tiled art (LOD bias -1 / -0.5): the old sharpness, still no shimmer far away.
  const SPR_CLASSES = [64, 128, 256, 512, 1024, 2048];
  const SPR_FLOATS = 20;
  const WGSL_SPRITE = /* wgsl */`
    struct SprU { viewport: vec2<f32>, noiseLayer: f32, pad: f32 };
    @group(0) @binding(0) var<uniform> U: SprU;
    @group(0) @binding(1) var sRep: sampler;
    @group(0) @binding(2) var sClamp: sampler;
    @group(0) @binding(3) var t0: texture_2d_array<f32>;
    @group(0) @binding(4) var t1: texture_2d_array<f32>;
    @group(0) @binding(5) var t2: texture_2d_array<f32>;
    @group(0) @binding(6) var t3: texture_2d_array<f32>;
    @group(0) @binding(7) var t4: texture_2d_array<f32>;
    @group(0) @binding(8) var t5: texture_2d_array<f32>;
    struct VOut {
      @builtin(position) pos: vec4<f32>,
      @location(0) local: vec2<f32>,
      @location(1) @interpolate(flat) wh: vec2<f32>,
      @location(2) @interpolate(flat) misc: vec4<f32>,
      @location(3) @interpolate(flat) tint: vec4<f32>,
      @location(4) @interpolate(flat) rim: vec4<f32>,
      @location(5) @interpolate(flat) rimc: vec4<f32>,
    };
    @vertex fn vs(@builtin(vertex_index) vi: u32, @location(0) a: vec4<f32>, @location(1) b: vec4<f32>,
                  @location(2) c: vec4<f32>, @location(3) d: vec4<f32>, @location(4) e: vec4<f32>) -> VOut {
      var corners = array<vec2<f32>, 6>(vec2(-1.0,-1.0), vec2(1.0,-1.0), vec2(-1.0,1.0),
                                        vec2(-1.0,1.0), vec2(1.0,-1.0), vec2(1.0,1.0));
      let k = corners[vi];
      let flags = u32(b.w);
      // the quad: the sprite plus a pixel for its anti-aliased edge; a disc with a rim reaches out to its halo
      var ex = a.z * 0.5 + 1.0;
      var ey = a.w * 0.5 + 1.0;
      if ((flags & 1u) != 0u && d.y > 0.0) {
        let R = a.z * 0.5;
        ex = R + min(d.y * 0.8, R * 0.2) + 1.0; ey = ex;
      }
      let l = k * vec2<f32>(ex, ey);
      let cs = cos(b.x); let sn = sin(b.x);
      let s = a.xy + vec2<f32>(l.x * cs - l.y * sn, l.x * sn + l.y * cs);
      var o: VOut;
      o.pos = vec4<f32>(s.x / U.viewport.x * 2.0 - 1.0, 1.0 - s.y / U.viewport.y * 2.0, 0.0, 1.0);
      o.local = l; o.wh = a.zw; o.misc = vec4<f32>(b.y, b.z, b.w, d.x); o.tint = c;
      o.rim = d; o.rimc = e;
      return o;
    }
    fn arr(cls: i32, sm: sampler, uv: vec2<f32>, layer: i32, gx: vec2<f32>, gy: vec2<f32>) -> vec4<f32> {
      switch cls {
        case 0: { return textureSampleGrad(t0, sm, uv, layer, gx, gy); }
        case 1: { return textureSampleGrad(t1, sm, uv, layer, gx, gy); }
        case 2: { return textureSampleGrad(t2, sm, uv, layer, gx, gy); }
        case 3: { return textureSampleGrad(t3, sm, uv, layer, gx, gy); }
        case 4: { return textureSampleGrad(t4, sm, uv, layer, gx, gy); }
        default: { return textureSampleGrad(t5, sm, uv, layer, gx, gy); }
      }
    }
    fn rot(v: vec2<f32>, c: f32, s: f32) -> vec2<f32> { return vec2<f32>(c * v.x - s * v.y, s * v.x + c * v.y); }
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let L = i.local;
      let gx = dpdx(L); let gy = dpdy(L);
      let w = i.wh.x; let h = i.wh.y; let hw = w * 0.5; let hh = h * 0.5;
      let cls = i32(i.misc.x + 0.5); let layer = i32(i.misc.y + 0.5); let flags = u32(i.misc.z + 0.5); let tile = i.misc.w;
      var col: vec4<f32>;
      if (tile > 0.0) {
        // a repeat every tile px, anchored at the object (the 2D pattern's origin was its centre)
        let iv = 1.0 / tile;
        col = arr(cls, sRep, L * iv, layer, gx * (iv * 0.7071), gy * (iv * 0.7071));
        col = vec4<f32>(col.rgb * i.tint.rgb, col.a);
        if ((flags & 2u) != 0u) {
          // TERRAIN: the art again 2.7x larger turned 31 degrees at 30% (no row of repeats survives) ...
          let i2 = 1.0 / (tile * 2.7);
          let c2r = arr(cls, sRep, rot(L, 0.857190, -0.515175) * i2, layer, rot(gx, 0.857190, -0.515175) * (i2 * 0.7071), rot(gy, 0.857190, -0.515175) * (i2 * 0.7071));
          let c2 = vec4<f32>(c2r.rgb * i.tint.rgb, c2r.a) * 0.3;
          col = c2 + col * (1.0 - c2.a);
          // ... and the macro noise multiplied in, stretched over about half the shape, turned the other way
          let i3 = 1.0 / max(tile * 7.3, w * 0.45);
          let n = arr(2, sRep, rot(L, 0.932327, 0.361615) * i3, i32(U.noiseLayer + 0.5), rot(gx, 0.932327, 0.361615) * i3, rot(gy, 0.932327, 0.361615) * i3);
          col = vec4<f32>(col.rgb * n.rgb, col.a);
        }
      } else {
        let sz = vec2<f32>(w, h);
        col = arr(cls, sClamp, (L + vec2<f32>(hw, hh)) / sz, layer, gx * (0.5 / sz), gy * (0.5 / sz));
        col = vec4<f32>(col.rgb * i.tint.rgb, col.a);
      }
      if ((flags & 8u) != 0u) { col = vec4<f32>(i.tint.rgb * col.a, col.a); }     // the outline's silhouette
      let r = length(L);
      let disc = (flags & 1u) != 0u;
      var cov: f32;
      if (disc) { cov = clamp(hw - r + 0.5, 0.0, 1.0); }
      else { cov = clamp(min(hw - abs(L.x), hh - abs(L.y)) + 0.5, 0.0, 1.0); }
      if ((flags & 4u) != 0u) {                       // a road's soft shoulders: the long sides fade out
        let t = (L.y + hh) / h;
        col = col * clamp(min(t, 1.0 - t) / max(i.rim.z, 0.0001), 0.0, 1.0);
      }
      col = col * (cov * i.tint.a);
      let rim = i.rim.y;
      if (disc && rim > 0.0) {
        // the limb glow inside the edge (0 -> 0.22 at 70% -> 0.6 at the edge) ...
        let r0 = max(0.0, hw - rim);
        let t = clamp((r - r0) / max(hw - r0, 0.0001), 0.0, 1.0);
        let ga = select(0.22 + 0.38 * (t - 0.7) / 0.3, 0.22 * t / 0.7, t < 0.7) * cov;
        col = vec4<f32>(i.rimc.rgb * ga, ga) + col * (1.0 - ga);
        // ... and the halo outside it: the atmosphere against space
        let halo = min(rim * 0.8, hw * 0.2);
        let th = clamp((r - hw) / max(halo, 0.0001), 0.0, 1.0);
        let ring = clamp(r - hw + 0.5, 0.0, 1.0) * clamp(hw + halo - r + 0.5, 0.0, 1.0);
        let ha = 0.45 * (1.0 - th) * ring;
        col = vec4<f32>(i.rimc.rgb * ha, ha) + col * (1.0 - ha);
      }
      return col;
    }`;
  const SPR = { ready: false, arrays: [null, null, null, null, null, null], placeholder: null,
                bg: null, ub: null, inst: null, pipe: null, bgl: null, sRep: null, sClamp: null, noiseLayer: 0 };
  function sprInit() {
    const dev = S.device;
    SPR.bgl = dev.createBindGroupLayout({ entries: [
      { binding: 0, visibility: GPUShaderStage.VERTEX | GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } },
      { binding: 1, visibility: GPUShaderStage.FRAGMENT, sampler: {} },
      { binding: 2, visibility: GPUShaderStage.FRAGMENT, sampler: {} },
      ...[0, 1, 2, 3, 4, 5].map(k => ({ binding: 3 + k, visibility: GPUShaderStage.FRAGMENT, texture: { viewDimension: '2d-array' } })) ] });
    const mod = dev.createShaderModule({ code: WGSL_SPRITE });
    const attrs = [0, 1, 2, 3, 4].map(k => ({ shaderLocation: k, offset: k * 16, format: 'float32x4' }));
    SPR.pipe = dev.createRenderPipeline({
      layout: dev.createPipelineLayout({ bindGroupLayouts: [SPR.bgl] }),
      vertex: { module: mod, entryPoint: 'vs', buffers: [{ arrayStride: SPR_FLOATS * 4, stepMode: 'instance', attributes: attrs }] },
      fragment: { module: mod, entryPoint: 'fs', targets: [{ format: S.format,
        blend: { color: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' }, alpha: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' } } }] },
      primitive: { topology: 'triangle-list' } });
    SPR.sRep = dev.createSampler({ magFilter: 'linear', minFilter: 'linear', mipmapFilter: 'linear',
                                   addressModeU: 'repeat', addressModeV: 'repeat', maxAnisotropy: 4 });
    SPR.sClamp = dev.createSampler({ magFilter: 'linear', minFilter: 'linear', mipmapFilter: 'linear',
                                     addressModeU: 'clamp-to-edge', addressModeV: 'clamp-to-edge', maxAnisotropy: 4 });
    SPR.ub = dev.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    SPR.inst = dev.createBuffer({ size: SPR_FLOATS * 4 * 2048, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
    SPR.placeholder = dev.createTexture({ size: [1, 1, 1], format: 'rgba8unorm', dimension: '2d',
      usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
    SPR.ready = true;
    SPR.bg = null;
  }
  function sprBindGroup() {
    if (SPR.bg) return SPR.bg;
    const view = k => vw(SPR.arrays[k] ? SPR.arrays[k].tex : SPR.placeholder, { dimension: '2d-array' });
    SPR.bg = S.device.createBindGroup({ layout: SPR.bgl, entries: [
      { binding: 0, resource: { buffer: SPR.ub } }, { binding: 1, resource: SPR.sRep }, { binding: 2, resource: SPR.sClamp },
      ...[0, 1, 2, 3, 4, 5].map(k => ({ binding: 3 + k, resource: view(k) })) ] });
    return SPR.bg;
  }
  function sprMakeArray(k, layers) {
    const levels = mipLevels(k, k);
    return { k, levels, cap: layers, used: 0,
      tex: S.device.createTexture({ size: [k, k, layers], format: 'rgba8unorm', mipLevelCount: levels,
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC | GPUTextureUsage.RENDER_ATTACHMENT }) };
  }
  // one layer's mip chain, each level a linear blit of the one above (premultiplied: an exact box filter)
  function sprMips(a, layer) {
    blitPipe();
    const enc = S.device.createCommandEncoder();
    const v = l => a.tex.createView({ dimension: '2d', baseMipLevel: l, mipLevelCount: 1, baseArrayLayer: layer, arrayLayerCount: 1 });
    let dst = v(0);                                     // one view per level, as generateMips
    for (let level = 1; level < a.levels; level++) {
      const src = dst; dst = v(level);
      const bg = S.device.createBindGroup({ layout: S.postBGL, entries: [ { binding: 0, resource: src }, { binding: 1, resource: S.sampler } ] });
      const pass = enc.beginRenderPass({ colorAttachments: [{ view: dst, loadOp: 'clear', storeOp: 'store', clearValue: { r: 0, g: 0, b: 0, a: 0 } }] });
      pass.setPipeline(S.blitPipe); pass.setBindGroup(0, bg); pass.draw(3); pass.end();
    }
    S.device.queue.submit([enc.finish()]);
  }
  // Upload one image (an ImageBitmap or canvas already k x k) into class `cls`; returns its layer.
  function sprUpload(cls, src) {
    if (!SPR.ready) return -1;
    const k = SPR_CLASSES[cls];
    let a = SPR.arrays[cls];
    if (!a) { a = SPR.arrays[cls] = sprMakeArray(k, 2); SPR.bg = null; }
    if (a.used >= a.cap) {                                       // grow: double, copy every layer and level across
      const b = sprMakeArray(k, a.cap * 2);
      const enc = S.device.createCommandEncoder();
      for (let m = 0; m < a.levels; m++) {
        const s = Math.max(1, k >> m);
        enc.copyTextureToTexture({ texture: a.tex, mipLevel: m }, { texture: b.tex, mipLevel: m }, [s, s, a.used]);
      }
      S.device.queue.submit([enc.finish()]);
      b.used = a.used;
      const old = a.tex; SPR.arrays[cls] = a = b; SPR.bg = null;
      S.device.queue.onSubmittedWorkDone().then(() => old.destroy());
    }
    const layer = a.used++;
    S.device.queue.copyExternalImageToTexture({ source: src }, { texture: a.tex, origin: [0, 0, layer], premultipliedAlpha: true }, [k, k, 1]);
    sprMips(a, layer);
    return layer;
  }
  function sprSetNoiseLayer(layer) { SPR.noiseLayer = layer; }

  // The sky panorama (an ImageBitmap, image or canvas), or null for none. Uploaded once; the
  // shells call this when the scene's Environment names a different texture.
  function setSky(src) {
    if (!S.ready) return false;
    if (S.skyTex) { const old = S.skyTex; S.device.queue.onSubmittedWorkDone().then(() => old.destroy()); }
    S.skyTex = null; S.skyBG = null;
    if (!src) return true;
    const w = src.width, h = src.height;
    if (!w || !h) return false;
    S.skyTex = S.device.createTexture({ size: [w, h, 1], format: 'rgba8unorm',
      usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.RENDER_ATTACHMENT });
    S.device.queue.copyExternalImageToTexture({ source: src }, { texture: S.skyTex }, [w, h, 1]);
    S.skyBG = S.device.createBindGroup({ layout: S.skyBGL, entries: [
      { binding: 0, resource: { buffer: S.skyUB } }, { binding: 1, resource: vw(S.skyTex) },
      { binding: 2, resource: S.skySampler } ] });
    return true;
  }
  // column-major 4x4 inverse (the sky turns clip positions back into directions)
  function invert4(m, o) {
    const a00 = m[0], a01 = m[1], a02 = m[2], a03 = m[3], a10 = m[4], a11 = m[5], a12 = m[6], a13 = m[7];
    const a20 = m[8], a21 = m[9], a22 = m[10], a23 = m[11], a30 = m[12], a31 = m[13], a32 = m[14], a33 = m[15];
    const b00 = a00 * a11 - a01 * a10, b01 = a00 * a12 - a02 * a10, b02 = a00 * a13 - a03 * a10;
    const b03 = a01 * a12 - a02 * a11, b04 = a01 * a13 - a03 * a11, b05 = a02 * a13 - a03 * a12;
    const b06 = a20 * a31 - a21 * a30, b07 = a20 * a32 - a22 * a30, b08 = a20 * a33 - a23 * a30;
    const b09 = a21 * a32 - a22 * a31, b10 = a21 * a33 - a23 * a31, b11 = a22 * a33 - a23 * a32;
    let det = b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;
    if (!det) return false;
    det = 1 / det;
    o[0] = (a11 * b11 - a12 * b10 + a13 * b09) * det; o[1] = (a02 * b10 - a01 * b11 - a03 * b09) * det;
    o[2] = (a31 * b05 - a32 * b04 + a33 * b03) * det; o[3] = (a22 * b04 - a21 * b05 - a23 * b03) * det;
    o[4] = (a12 * b08 - a10 * b11 - a13 * b07) * det; o[5] = (a00 * b11 - a02 * b08 + a03 * b07) * det;
    o[6] = (a32 * b02 - a30 * b05 - a33 * b01) * det; o[7] = (a20 * b05 - a22 * b02 + a23 * b01) * det;
    o[8] = (a10 * b10 - a11 * b08 + a13 * b06) * det; o[9] = (a01 * b08 - a00 * b10 - a03 * b06) * det;
    o[10] = (a30 * b04 - a31 * b02 + a33 * b00) * det; o[11] = (a21 * b02 - a20 * b04 - a23 * b00) * det;
    o[12] = (a11 * b07 - a10 * b09 - a12 * b06) * det; o[13] = (a00 * b09 - a01 * b07 + a02 * b06) * det;
    o[14] = (a31 * b01 - a30 * b03 - a32 * b00) * det; o[15] = (a20 * b03 - a21 * b01 + a22 * b00) * det;
    return true;
  }
  function sprDraw(enc, view, sprites) {
    if (!SPR.ready || !sprites || !sprites.n) return 0;
    const dev = S.device;
    const bytes = sprites.n * SPR_FLOATS * 4;
    if (bytes > SPR.inst.size) {
      SPR.inst.destroy();
      SPR.inst = dev.createBuffer({ size: bytes * 2, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
    }
    dev.queue.writeBuffer(SPR.inst, 0, sprites.buf.buffer, sprites.buf.byteOffset, bytes);
    // the sprites are laid out in the overlay's pixels; the 3D canvas may be drawn at a render scale
    SPR_U[0] = sprites.vw || S.width; SPR_U[1] = sprites.vh || S.height; SPR_U[2] = SPR.noiseLayer;
    dev.queue.writeBuffer(SPR.ub, 0, SPR_U);
    const p = enc.beginRenderPass({ colorAttachments: [{ view, loadOp: 'load', storeOp: 'store' }] });
    p.setPipeline(SPR.pipe); p.setBindGroup(0, sprBindGroup()); p.setVertexBuffer(0, SPR.inst);
    p.draw(6, sprites.n); p.end();
    return 1;
  }
  const SPR_U = new Float32Array(4);

  // ---- SILHOUETTE OUTLINES (2026-12-14; docs/lighting.md > Outlines) ---------------------------------
  // A bright line of constant pixel width round the objects world_outline_set names (render_outline.inc
  // lists their drawn instances). Screen space, over the finished picture, for both lighting models:
  //   1. the MASK: those instances again, the same mesh and level the view drew, writing their object's
  //      number into an r16uint target; a fragment behind the scene's depth is left out (OUTLINE_THROUGH
  //      keeps it), so what stands in front hides it;
  //   2. the EDGE: a pixel near another object's number, within that object's width, takes its colour. One
  //      line between two outlined neighbours (the higher number's). The line is drawn outside the shape.
  // Both are cut to the outlined objects' box on the screen. Nothing outlined: one check a frame. The
  // pipelines are made on first use, off the frame; the mask goes after OL_IDLE frames without an outline.
  const OL_STRIDE = 8, OL_IDLE = 240;
  const OL = { n: 0, recs: null, mask: null, maskFor: '', idle: 0, pipe: null, skinPipe: null, edgePipe: null, asked: false, skinAsked: false,
               ub: null, eub: null, ib: null, sb: null, bg: null, bgDepth: null, ebg: null, instF: null, recF: null, list: [], ids: new Map(),
               uf: new Float32Array(20), ef: new Float32Array(4), stats: { drawn: 0, box: 0 } };
  const WGSL_OL_MASK = skinFn => /* wgsl */`
    struct MU { vp: mat4x4<f32>, org: vec4<f32> };   // vp × translate(org), as the scene drew (FAR FROM THE ORIGIN)
    struct Rec { col: vec4<f32>, p: vec4<f32> };                 // p: the object's number, width px, through
    @group(0) @binding(0) var<uniform> U: MU;
    @group(0) @binding(1) var<storage, read> R: array<Rec>;
    @group(0) @binding(2) var depthMS: texture_depth_multisampled_2d;
    ${skinFn ? '@group(1) @binding(0) var<storage, read> PAL: array<mat4x4<f32>>;' + skinFn : ''}
    fn olRot(q: vec4<f32>, v: vec3<f32>) -> vec3<f32> { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
    struct VO { @builtin(position) pos: vec4<f32>, @location(0) @interpolate(flat) id: u32, @location(1) @interpolate(flat) through: u32 };
    @vertex fn vs(@location(0) aPos: vec3<f32>, @location(3) iPos: vec3<f32>, @location(4) iQuat: vec4<f32>,
                  @location(5) iScale: f32, @location(7) iExtra: f32, @location(10) iAxis: vec3<f32>,
                  ${skinFn ? '@location(8) aJ: vec4<u32>, @location(9) aW: vec4<f32>,' : ''}
                  @builtin(instance_index) ii: u32) -> VO {
      ${skinFn ? 'let p = (skinMat(u32(iExtra), aJ, aW) * vec4<f32>(aPos, 1.0)).xyz;' : 'let p = aPos;'}
      var o: VO;
      o.pos = U.vp * vec4<f32>((iPos - U.org.xyz) + olRot(iQuat, p * iScale * iAxis), 1.0);
      o.id = u32(R[ii].p.x); o.through = u32(R[ii].p.z);
      return o;
    }
    @fragment fn fs(i: VO) -> @location(0) u32 {
      let z = i.pos.z;
      let slope = fwidth(z);
      if (i.through == 0u) {
        // the farthest of the pixel's samples: an edge pixel that shows the object anywhere counts
        let px = vec2<i32>(i.pos.xy);
        var farZ = textureLoad(depthMS, px, 0);
        for (var s = 1; s < 4; s++) { farZ = max(farZ, textureLoad(depthMS, px, s)); }
        if (z > farZ + slope * 1.5 + 2e-6) { discard; }
      }
      return i.id;
    }`;
  const WGSL_OL_EDGE = WGSL_POST_VS + /* wgsl */`
    struct Rec { col: vec4<f32>, p: vec4<f32> };
    struct EU { e: vec4<f32> };                                  // px per CSS px, the widest reach, w, h
    @group(0) @binding(0) var mask: texture_2d<u32>;
    @group(0) @binding(1) var<storage, read> R: array<Rec>;
    @group(0) @binding(2) var<uniform> E: EU;
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let px = vec2<i32>(i.pos.xy);
      let size = vec2<i32>(E.e.zw);
      let own = textureLoad(mask, px, 0).r;
      let r = i32(E.e.y);
      var best = 0.0; var col = vec3<f32>(0.0);
      for (var y = -r; y <= r; y++) {
        for (var x = -r; x <= r; x++) {
          let d2 = x * x + y * y;
          if (d2 == 0 || d2 > r * r) { continue; }
          let q = px + vec2<i32>(x, y);
          if (q.x < 0 || q.y < 0 || q.x >= size.x || q.y >= size.y) { continue; }
          let id = textureLoad(mask, q, 0).r;
          if (id == 0u || id == own || (own != 0u && id < own)) { continue; }
          let rec = R[id - 1u];
          let a = clamp(max(rec.p.y * E.e.x, 1.0) + 1.0 - sqrt(f32(d2)), 0.0, 1.0) * rec.col.a;
          if (a > best) { best = a; col = rec.col.rgb; }
        }
      }
      if (best <= 0.0) { discard; }
      return vec4<f32>(col * best, best);
    }`;
  // the shells, each frame after _bliss_render_instances and just before render()
  function outlines(Module) {
    OL.n = 0;
    if (!Module._bliss_render_outline_set_count || !Module._bliss_render_outline_set_count()) return;
    const p = Module._bliss_render_outlines(performance.now()) >> 2;
    OL.n = Module._bliss_render_outline_count();
    OL.recs = Module.HEAPF32.subarray(p, p + OL.n * OL_STRIDE);
  }
  function olFree() {                       // (destroyed once the frames that used it are done, as every target)
    if (OL.mask) { const t = OL.mask; OL.mask = null; S.device.queue.onSubmittedWorkDone().then(() => t.destroy()); }
    OL.maskFor = ''; OL.bg = null; OL.ebg = null; OL.bgDepth = null; }
  function olIdle() { if (OL.n) OL.idle = 0; else if (OL.mask && ++OL.idle > OL_IDLE) olFree(); }
  function olBuffer(b, bytes, usage) {
    if (b && b.size >= bytes) return b;
    if (b) b.destroy();
    OL.bg = OL.ebg = null;
    return S.device.createBuffer({ size: Math.max(1024, bytes * 2), usage: usage | GPUBufferUsage.COPY_DST });
  }
  const OL_VTX = [
    { arrayStride: 32, attributes: [{ shaderLocation: 0, offset: 0, format: 'float32x3' }] },
    { arrayStride: INST_STRIDE, stepMode: 'instance', attributes: [
      { shaderLocation: 3, offset: 0, format: 'float32x3' }, { shaderLocation: 4, offset: 12, format: 'float32x4' },
      { shaderLocation: 5, offset: 28, format: 'float32' }, { shaderLocation: 7, offset: 44, format: 'float32' },
      { shaderLocation: 10, offset: 48, format: 'float32x3' }] }];
  function olPipes(skin) {
    const dev = S.device, V = GPUShaderStage.VERTEX, F = GPUShaderStage.FRAGMENT;
    const said = e => console.warn('[bliss] outlines: no pipeline: ' + (e && e.message || e));
    const mk = (layouts, code, buffers, targets) => {
      const module = dev.createShaderModule({ code });
      return dev.createRenderPipelineAsync({ layout: dev.createPipelineLayout({ bindGroupLayouts: layouts }),
        vertex: { module, entryPoint: 'vs', buffers }, fragment: { module, entryPoint: 'fs', targets },
        primitive: { topology: 'triangle-list', cullMode: 'none' } });
    };
    if (!OL.asked) {
      OL.asked = true;
      OL.bgl = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: V, buffer: { type: 'uniform' } },
        { binding: 1, visibility: V, buffer: { type: 'read-only-storage' } },
        { binding: 2, visibility: F, texture: { sampleType: 'depth', multisampled: true } }] });
      OL.ebgl = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: F, texture: { sampleType: 'uint' } },
        { binding: 1, visibility: F, buffer: { type: 'read-only-storage' } },
        { binding: 2, visibility: F, buffer: { type: 'uniform' } }] });
      OL.ub = dev.createBuffer({ size: 80, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      OL.eub = dev.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      mk([OL.bgl], WGSL_OL_MASK(''), OL_VTX, [{ format: 'r16uint' }]).then(p => { OL.pipe = p; }, said);
      mk([OL.ebgl], WGSL_OL_EDGE, [], [{ format: S.format, blend: {
        color: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' }, alpha: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' } } }])
        .then(p => { OL.edgePipe = p; }, said);
    }
    if (skin && !OL.skinAsked) {
      OL.skinAsked = true;
      mk([OL.bgl, skin.bgl], WGSL_OL_MASK(skin.fn), [...OL_VTX, { arrayStride: 8, attributes: [
        { shaderLocation: 8, offset: 0, format: 'uint8x4' }, { shaderLocation: 9, offset: 4, format: 'unorm8x4' }] }], [{ format: 'r16uint' }])
        .then(p => { OL.skinPipe = p; }, said);
    }
  }
  // Both passes into `enc`, onto the canvas. depthMS: the scene's 4x depth, kept this frame (outlineCount() says
  // when). meshOf(slot): the mesh the view drew for that instance, or null when it drew none. skin: the advanced
  // model's joint palettes ({ bgl, bg, fn }), or null. ts(pass, begin, end): the timestamps of `pass`. 0: nothing drawn.
  function outlineDraw(enc, canvasView, VP, inst, depthMS, meshOf, skin, ts, pass) {
    if (!OL.n) return 0;
    olPipes(skin);
    if (!OL.pipe || !OL.edgePipe) return 0;                      // still compiling: in a frame or two
    const dev = S.device, w = S.width, h = S.height, list = OL.list, ids = OL.ids;
    list.length = 0; ids.clear();
    if (!OL.instF || OL.instF.length < OL.n * INST_FLOATS) {
      OL.instF = new Float32Array(OL.n * 2 * INST_FLOATS); OL.recF = new Float32Array(OL.n * 2 * OL_STRIDE);
    }
    const F = OL.instF, R = OL.recF, Q = OL.recs;
    const scale = w / Math.max(1, S.canvas.clientWidth || w);     // the canvas may be drawn at a render scale
    let reach = 1, x0 = w, y0 = h, x1 = 0, y1 = 0;
    for (let k = 0; k < OL.n; k++) {
      const o = k * OL_STRIDE, slot = Q[o], m = meshOf(slot);
      if (!m || !m.vb || m.pendingUpload) continue;
      if (skin && m.skin && m.skinVB && !OL.skinPipe) continue;   // posed only: never its bind pose while that pipeline compiles
      const j = list.length, s = slot * INST_FLOATS, f = j * INST_FLOATS, r = j * OL_STRIDE;
      for (let q = 0; q < INST_FLOATS; q++) F[f + q] = inst[s + q];
      let id = ids.get(Q[o + 1]);
      if (id === undefined) ids.set(Q[o + 1], id = j + 1);       // an object's number: its first record's place + 1
      R[r] = Q[o + 2]; R[r + 1] = Q[o + 3]; R[r + 2] = Q[o + 4]; R[r + 3] = Q[o + 5];
      R[r + 4] = id; R[r + 5] = Q[o + 6]; R[r + 6] = Q[o + 7] & 2 ? 1 : 0; R[r + 7] = 0;
      reach = Math.max(reach, Q[o + 6] * scale);
      list.push(m);
      // its box on the screen, from its bounding sphere's (the whole screen when that reaches behind the eye)
      const bc = m.bc || [0, 0, 0], sc = inst[s + 7], ax = inst[s + 12], ay = inst[s + 13], az = inst[s + 14];
      const br = (m.br || 2.5) * sc * Math.max(ax, ay, az) * (m.skin ? 2 : 1);
      const vx = bc[0] * sc * ax, vy = bc[1] * sc * ay, vz = bc[2] * sc * az;
      const qx = inst[s + 3], qy = inst[s + 4], qz = inst[s + 5], qw = inst[s + 6];
      const tx = qy * vz - qz * vy + qw * vx, ty = qz * vx - qx * vz + qw * vy, tz = qx * vy - qy * vx + qw * vz;
      const cx = inst[s] + vx + 2 * (qy * tz - qz * ty), cy = inst[s + 1] + vy + 2 * (qz * tx - qx * tz), cz = inst[s + 2] + vz + 2 * (qx * ty - qy * tx);
      for (let c = 0; c < 8; c++) {
        const px = cx + (c & 1 ? br : -br), py = cy + (c & 2 ? br : -br), pz = cz + (c & 4 ? br : -br);
        const pw = VP[3] * px + VP[7] * py + VP[11] * pz + VP[15];
        if (pw < 0.01) { x0 = 0; y0 = 0; x1 = w; y1 = h; break; }
        const sx = ((VP[0] * px + VP[4] * py + VP[8] * pz + VP[12]) / pw * 0.5 + 0.5) * w;
        const sy = (0.5 - (VP[1] * px + VP[5] * py + VP[9] * pz + VP[13]) / pw * 0.5) * h;
        if (sx < x0) x0 = sx; if (sx > x1) x1 = sx; if (sy < y0) y0 = sy; if (sy > y1) y1 = sy;
      }
    }
    const n = list.length, pad = Math.ceil(reach) + 1;
    x0 = Math.max(0, Math.floor(x0) - pad); y0 = Math.max(0, Math.floor(y0) - pad);
    x1 = Math.min(w, Math.ceil(x1) + pad); y1 = Math.min(h, Math.ceil(y1) + pad);
    OL.stats.drawn = n; OL.stats.box = n && x1 > x0 && y1 > y0 ? (x1 - x0) * (y1 - y0) : 0;
    if (!OL.stats.box) return 0;
    const size = w + 'x' + h;
    if (!OL.mask || OL.maskFor !== size) {
      olFree();
      OL.mask = makeTarget(w, h, 'r16uint'); OL.maskFor = size;
    }
    OL.ib = olBuffer(OL.ib, n * INST_STRIDE, GPUBufferUsage.VERTEX);
    OL.sb = olBuffer(OL.sb, n * OL_STRIDE * 4, GPUBufferUsage.STORAGE);
    if (!OL.bg || OL.bgDepth !== depthMS) {
      OL.bg = dev.createBindGroup({ layout: OL.bgl, entries: [{ binding: 0, resource: { buffer: OL.ub } },
        { binding: 1, resource: { buffer: OL.sb } }, { binding: 2, resource: vw(depthMS) }] });
      OL.bgDepth = depthMS;
    }
    if (!OL.ebg) OL.ebg = dev.createBindGroup({ layout: OL.ebgl, entries: [{ binding: 0, resource: vw(OL.mask) },
      { binding: 1, resource: { buffer: OL.sb } }, { binding: 2, resource: { buffer: OL.eub } }] });
    // the engine's VP is GL-style (-1..1): to WebGPU's 0..1, z' = (z + w) / 2, as both models draw; and relative to
    // the scene's origin, so the mask's depth is the depth the scene wrote (FAR FROM THE ORIGIN)
    const O = S.org, vo = shiftM(VP, O, OL.vpo || (OL.vpo = new Float32Array(16)));
    for (let c = 0; c < 4; c++) {
      OL.uf[c * 4] = vo[c * 4]; OL.uf[c * 4 + 1] = vo[c * 4 + 1]; OL.uf[c * 4 + 3] = vo[c * 4 + 3];
      OL.uf[c * 4 + 2] = 0.5 * vo[c * 4 + 2] + 0.5 * vo[c * 4 + 3];
    }
    OL.uf[16] = O[0]; OL.uf[17] = O[1]; OL.uf[18] = O[2]; OL.uf[19] = 1;
    OL.ef[0] = scale; OL.ef[1] = Math.ceil(reach); OL.ef[2] = w; OL.ef[3] = h;
    dev.queue.writeBuffer(OL.ub, 0, OL.uf); dev.queue.writeBuffer(OL.eub, 0, OL.ef);
    dev.queue.writeBuffer(OL.ib, 0, F, 0, n * INST_FLOATS); dev.queue.writeBuffer(OL.sb, 0, R, 0, n * OL_STRIDE);
    let p = enc.beginRenderPass({ colorAttachments: [{ view: vw(OL.mask), clearValue: { r: 0, g: 0, b: 0, a: 0 }, loadOp: 'clear', storeOp: 'store' }],
      timestampWrites: ts ? ts(pass, true, false) : undefined });
    p.setScissorRect(x0, y0, x1 - x0, y1 - y0);
    p.setBindGroup(0, OL.bg); p.setVertexBuffer(1, OL.ib);
    let last = null;
    for (let k = 0; k < n; k++) {
      const m = list[k], sk = !!(skin && m.skin && m.skinVB && OL.skinPipe), pipe = sk ? OL.skinPipe : OL.pipe;
      if (pipe !== last) { p.setPipeline(pipe); last = pipe; if (sk) p.setBindGroup(1, skin.bg); }
      p.setVertexBuffer(0, m.vb, m.vbo || 0);
      if (sk) p.setVertexBuffer(2, m.skinVB);
      if (m.indexed) { p.setIndexBuffer(m.ib, 'uint16', m.ibo || 0); p.drawIndexed(m.count, 1, 0, 0, k); } else p.draw(m.count, 1, 0, k);
    }
    p.end();
    p = enc.beginRenderPass({ colorAttachments: [{ view: canvasView, loadOp: 'load', storeOp: 'store' }], timestampWrites: ts ? ts(pass, false, true) : undefined });
    p.setScissorRect(x0, y0, x1 - x0, y1 - y0);
    p.setPipeline(OL.edgePipe); p.setBindGroup(0, OL.ebg); p.draw(3); p.end();
    return n + 1;
  }

  // the simple model's mesh for an instance, and a timestamp span over more than one pass: for the outlines
  function simpleMesh(slot) {
    const D = S.drawList;
    for (let c = 0; c < D[0]; c++) {
      const first = D[2 + c * 3];
      if (slot >= first && slot < first + D[3 + c * 3]) return S.meshes[S.meshFor(D[1 + c * 3])] || null;
    }
    return null;
  }
  function simpleSpan(i, begin, end) {
    return Object.assign({ querySet: S.qs }, begin ? { beginningOfPassWriteIndex: 2 * i } : {}, end ? { endOfPassWriteIndex: 2 * i + 1 } : {});
  }
  // ---- the frame ------------------------------------------------------------------
  // VP: Float32Array(16) column-major; EYE: [x,y,z]; ENV: {sky, skyTint, lightDir,
  // lightCol}; inst: Float32Array view of the instance records; drawList:
  // Int32Array view (count, then mesh/first/count triples); meshFor(tableIdx)
  // -> index into the shared meshes array. Returns the draw-call count.
  // X (optional): the ADVANCED lighting model's inputs — { advanced: true, lights,
  // lightCount, lightStride, env, material(c), basis, fovY, time }. Without it, or when the
  // advanced path cannot run, this draws the simple model, exactly as it always has.
  function render(VP, EYE, ENV, inst, drawList, meshFor, dpr, sprites, X) {
    if (!S.ready) return 0;
    originOf(EYE, S.org);                   // this frame's origin, either model (FAR FROM THE ORIGIN)
    uploadFrame();                          // this frame's share of the landed images
    olIdle();
    const dev = S.device;
    if (S.canvas.width !== S.width || S.canvas.height !== S.height) resize(S.canvas.width, S.canvas.height);
    if (X && X.advanced && typeof BlissLighting !== 'undefined' && BlissLighting.init(S)) {
      // (no upload of `inst` here: the advanced model culls it per pass and uploads only what
      // the passes draw — rhi_lighting.js ▸ Big rooms)
      X.onGpuTimes = (g_onGpuTimes && S.hasTimestamps && g_frameTag >= 0) ? g_onGpuTimes : null;
      X.frameTag = g_frameTag;
      g_frameTag = -1;
      S.lastModel = 'advanced';
      return BlissLighting.render(S, VP, EYE, ENV, inst, drawList, meshFor, sprites, X, sprDraw, invert4);
    }
    S.lastModel = 'simple';
    simpleTargets(S.width, S.height);
    let draws = 0;
    // frame uniforms (one buffer kept across frames: a render loop allocates nothing)
    const fu = S.fu || (S.fu = new Float32Array(32));
    const O = S.org;
    fu.set(shiftM(VP, O, S.vpo || (S.vpo = new Float32Array(16))), 0);
    for (let k = 0; k < 3; k++) { fu[16 + k] = EYE[k]; fu[20 + k] = ENV.lightDir[k]; fu[24 + k] = ENV.lightCol[k]; fu[28 + k] = O[k]; }
    dev.queue.writeBuffer(S.frameUB, 0, fu);
    const sky = !!S.skyBG;
    if (sky) {
      const su = S.su || (S.su = new Float32Array(24));
      if (!invert4(VP, su)) su.fill(0, 0, 16);
      su[16] = EYE[0]; su[17] = EYE[1]; su[18] = EYE[2]; su[19] = 1;
      const t = ENV.skyTint || [1, 1, 1];
      su[20] = t[0]; su[21] = t[1]; su[22] = t[2]; su[23] = 1;
      dev.queue.writeBuffer(S.skyUB, 0, su);
    }
    if (inst.length) {
      if (inst.byteLength > S.instBuf.size) {
        S.instBuf.destroy();
        S.instBuf = dev.createBuffer({ size: inst.byteLength * 2, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
      }
      dev.queue.writeBuffer(S.instBuf, 0, inst);
    }

    const enc = dev.createCommandEncoder();
    S.drawList = drawList; S.meshFor = meshFor;              // (simpleMesh)
    const timing = !!(g_onGpuTimes && S.hasTimestamps && g_frameTag >= 0);
    const tsw = i => timing ? { querySet: S.qs, beginningOfPassWriteIndex: 2 * i, endOfPassWriteIndex: 2 * i + 1 } : undefined;
    // scene pass: the sky then the meshes, 4x MSAA resolved into S.scene
    const scenePass = enc.beginRenderPass({
      colorAttachments: [{ view: vw(S.sceneMS), resolveTarget: vw(S.scene),
        clearValue: { r: ENV.sky[0], g: ENV.sky[1], b: ENV.sky[2], a: 1 }, loadOp: 'clear', storeOp: 'store' }],
      depthStencilAttachment: { view: vw(S.depthMS), depthClearValue: 1, depthLoadOp: 'clear', depthStoreOp: 'store' },
      timestampWrites: tsw(0) });
    if (sky) { scenePass.setPipeline(S.skyPipe); scenePass.setBindGroup(0, S.skyBG); scenePass.draw(3); draws++; }
    scenePass.setPipeline(S.meshPipe);
    scenePass.setBindGroup(0, S.frameBG);
    const cmdCount = drawList[0];
    for (let c = 0; c < cmdCount; c++) {
      const meshIdx = drawList[1 + c * 3], first = drawList[2 + c * 3], count = drawList[3 + c * 3];
      const m = S.meshes[meshFor(meshIdx)];                     // (none: not here, not drawn)
      if (!m || !m.vb || m.pendingUpload) continue;
      scenePass.setBindGroup(1, m.bg);
      scenePass.setVertexBuffer(0, m.vb, m.vbo || 0);
      scenePass.setVertexBuffer(1, S.instBuf, first * INST_STRIDE);
      if (m.indexed) { scenePass.setIndexBuffer(m.ib, 'uint16', m.ibo || 0); scenePass.drawIndexed(m.count, count); }
      else scenePass.draw(m.count, count);
      draws++;
    }
    scenePass.end();
    aeRun(enc, S.scene, 2.5);               // the eye adapting (auto-exposure), metered from this scene
    // bloom: bright -> blur H -> blur V
    const post = (pipe, bg, target, idx, view) => {
      const p = enc.beginRenderPass({ colorAttachments: [{ view: view || vw(target),
        clearValue: { r: 0, g: 0, b: 0, a: 1 }, loadOp: 'clear', storeOp: 'store' }], timestampWrites: tsw(idx) });
      p.setPipeline(pipe); p.setBindGroup(0, bg); p.draw(3); p.end(); draws++;
    };
    post(S.brightPipe, S.brightBG, S.bloomA, 1);
    post(S.blurPipe, S.blurBG[0], S.bloomB, 2);
    post(S.blurPipe, S.blurBG[1], S.bloomA, 3);
    // composite to the canvas, through the grade (render_moment.inc; BlissLighting reads it each frame)
    if (typeof BlissLighting !== 'undefined' && BlissLighting.gradeInto) BlissLighting.gradeInto(S.gradeF, 0, S.width / Math.max(1, S.height));
    else S.gradeF.set([1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0]);
    dev.queue.writeBuffer(S.gradeUB, 0, S.gradeF);
    const canvasTex = S.ctx.getCurrentTexture();
    const canvasView = canvasTex.createView();
    post(S.compPipe, S.compBG, null, 4, canvasView);
    const outDraws = !OL.n ? 0 : outlineDraw(enc, canvasView, VP, inst, S.depthMS, simpleMesh, null, timing ? simpleSpan : null, 5);
    draws += outDraws;
    if (!outDraws && timing) enc.beginComputePass({ timestampWrites: tsw(5) }).end();   // no outline: the pass took nothing
    // the world sprites over it, as the 2D overlay used to lay them (one instanced draw)
    if (sprites && sprites.n) draws += sprDraw(enc, canvasView, sprites);
    let mapBuf = null;
    if (timing) {
      enc.resolveQuerySet(S.qs, 0, 2 * PASS_NAMES.length, S.qsResolve, 0);
      mapBuf = S.qsPool.pop() || dev.createBuffer({ size: S.qsResolve.size, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
      enc.copyBufferToBuffer(S.qsResolve, 0, mapBuf, 0, S.qsResolve.size);
    }
    dev.queue.submit([enc.finish()]);
    if (timing) {
      const tag = g_frameTag, cb = g_onGpuTimes, mb = mapBuf;
      mb.mapAsync(GPUMapMode.READ).then(() => {
        const t = new BigInt64Array(mb.getMappedRange().slice(0));
        mb.unmap();
        if (S.qsPool.length < 8) S.qsPool.push(mb); else mb.destroy();
        const out = {};
        for (let i = 0; i < PASS_NAMES.length; i++) out[PASS_NAMES[i]] = Number(t[2 * i + 1] - t[2 * i]) / 1e6;   // ns -> ms
        cb(tag, out);
      }).catch(() => {});
    }
    g_frameTag = -1;
    return draws;
  }

  // THE GPU'S NAME (2026-12-17): a WebGPU adapter tells only its vendor and architecture ("amd", "rdna-2"),
  // which a laptop's small built-in Radeon shares with a desktop card. The WebGL2 renderer string names the
  // model ("ANGLE (AMD, AMD Radeon(TM) 610M ...)"); the auto-detect reads it to tell a built-in GPU, and the
  // details report shows it. Kept only when it names the same vendor as the WebGPU adapter (a machine with
  // two GPUs could, in principle, give WebGL the other one); '' otherwise.
  function adapterRenderer(vendor) {
    let r = '';
    try { r = typeof BlissDiag !== 'undefined' && BlissDiag.renderer ? BlissDiag.renderer() : ''; } catch (e) { r = ''; }
    r = String(r || '');
    const v = String(vendor || '').toLowerCase();
    if (!r || !v || r === 'none' || r === 'unknown') return '';
    const names = { amd: /\b(amd|ati|radeon)\b/i, nvidia: /\bnvidia|geforce|quadro|rtx\b/i, intel: /\bintel\b/i, apple: /\bapple\b/i,
                    qualcomm: /qualcomm|adreno/i, arm: /\barm\b|mali/i };
    return names[v] && !names[v].test(r) ? '' : r;
  }
  // Editor profiler hooks. setGpuTiming(fn) turns pass timing on (fn receives
  // (frameTag, {pass: ms}) a frame or two later, like the GL path's queries);
  // null turns it off. beginGpuFrame(tag) names the frame about to render.
  function setGpuTiming(fn) { g_onGpuTimes = fn || null; }
  function beginGpuFrame(tag) { g_frameTag = tag; }
  // its caches, named for the memory accounting (BlissDiag.mem; bliss_diag.js)
  if (typeof BlissDiag !== 'undefined' && BlissDiag.cache) {
    const c = BlissDiag.cache;
    c('webgpu.materials', () => S.materials); c('webgpu.meshes', () => S.meshes); c('webgpu.pending', () => S.pending);
    c('webgpu.uploads', () => UQ.jobs.slice(UQ.head)); c('webgpu.qsPool', () => S.qsPool);
  }
  return { init, registerMesh, resize, render, outlines, outlineDraw, outlineCount: () => OL.n,
           get outlineStats() { return { listed: OL.n, drawn: OL.n ? OL.stats.drawn : 0, box: OL.n ? OL.stats.box : 0, mask: !!OL.mask }; },
            setGpuTiming, beginGpuFrame, setSky,
           setMaterial, removeMaterial, material, materialNames, texBytes, materialBytes, materialReady, materialBaseIn,
           // a frame whose 3D view is not drawn (game.html > renderGL): the landed images still go to the GPU
           landUploads: () => { if (S.ready) uploadFrame(); },
           releaseMeshTexture, setMeshTexture, shareMeshTexture, meshTexStats,
           get lastModel() { return S.lastModel || null; },
           // a registered mesh's bounds (bc centre, br radius, bh half sizes), or null; read-only
           meshBounds(slot) { const m = S.meshes && S.meshes[slot]; return m && m.br ? m : null; },
           get device() { return S.device; },        // for profilers and tests (queue timing); read-only
           get failReason() { return S.failReason || ''; },
           onDeviceLost(fn) { S.onLost = fn; },
           simulateDeviceLoss() { if (S.device) { S.simulatedLoss = true; S.device.destroy(); } },
           sprUpload, sprSetNoiseLayer, get sprReady() { return SPR.ready && S.ready; }, SPR_CLASSES, SPR_FLOATS,
           get hasTimestamps() { return !!S.hasTimestamps; },
           get adapterInfo() { return S.adapterInfo || null; },
           // auto-exposure (shared by both models): the project's keys, a reset, a readback for tests
           setAutoExposure, autoExposure, autoExposureReset() { AE.reset = true; }, aeRun,
           get autoExposureBuffer() { return AE.buf || null; },
           // the upload queue: waiting jobs, done, the most one frame ran (tests, the profiler)
           get uploads() { return Object.assign({ queued: UQ.jobs.length - UQ.head, frameMs: UQ.frameMs,
                                                  transientMB: Math.round(UQ.transient / 1048576), transientMaxMB: UQ.transientMax >> 20,
                                                  heldMB: Math.round(HELD.bytes / 1048576), heldPeakMB: Math.round(HELD.peak / 1048576),
                                                  held: HELD.map.size, heldMaxMB: UQ.heldMax >> 20, texpack: packStats() }, UQ.stats); },
           // the upload throttle: trackImage(img, bytes) counts a decoded image until closeImg; heldBytes()
           // and heldMax for the fetch queue; onImageRelease(fn) when one goes; setUploadCaps({ transientMB, heldMB })
           trackImage, heldBytes, putImage, compareUpload, yuvStats: () => ({ n: YUV.n, mode: YUV.mode }), setYuvMode: m => { YUV.mode = m | 0; }, get heldMax() { return UQ.heldMax; },
           onImageRelease(fn) { HELD.onRelease = fn; },
           setUploadCaps(o) { if (o && o.transientMB !== undefined && !UQ_Q) UQ.transientMax = Math.max(8, +o.transientMB || 0) * 1048576;
                              if (o && o.heldMB !== undefined) UQ.heldMax = Math.max(8, +o.heldMB || 0) * 1048576; },
           get texpack() { return packStats(); },
           setTexPack,
           resetUploadStats() { UQ.stats.maxFrameJobs = 0; UQ.stats.maxFrameMs = 0; },
           setUploadBudget(ms) { UQ.frameMs = Math.max(0, +ms || 0); },   // ms of a frame (tests, the profiler)
           // BOOT FOCUS (rhi_lighting ▸ BOOT): until the first view is textured, no transient cap and 12 ms of a frame
           // for the copies (the lead: lift the throttle at boot); off puts back what was there
           setBootFocus(on) {
             if (on && !UQ.boot) { UQ.boot = { t: UQ.transientMax, f: UQ.frameMs }; UQ.transientMax = Infinity; UQ.frameMs = Math.max(UQ.frameMs, 12); }
             else if (!on && UQ.boot) { UQ.transientMax = UQ.boot.t; UQ.frameMs = UQ.boot.f; UQ.boot = null; }
           },
           get ready() { return S.ready; }, get failed() { return S.failed; },
           get active() { return S.ready || (!S.failed && !!S.device) || (!S.failed && S.canvas !== null); } };
})();
if (typeof module !== 'undefined') module.exports = BlissWebGPU;
