// Bliss Engine — the ADVANCED lighting model (WebGPU only). 2026-11-25.
//
// the design ruling (docs/decisions.md ▸ Lighting models): the engine renders one of two
// models, chosen per project in project.json — "lighting_model": "simple" | "advanced".
// SIMPLE is the renderer Bliss always had (rhi_webgpu.js / the shells' WebGL2 path): one
// sun, Lambert + rim, a base texture, tint, bloom. It is untouched, and it is the default.
// ADVANCED is this file. It walks the SAME draw list and instance buffer, plus three more
// things the C++ side emits (shell/render_lights.inc): the light list, the scene's
// ambient / fog / exposure, and a material per draw command.
//
// WHAT A FRAME IS
//   1. shadow passes, depth only:
//        the sun's cascades (CASCADES ortho slices of the view, texel-snapped so they
//        do not shimmer as the camera moves), and
//        a cube for each point/spot light that holds a SHADOW SLOT (the C++ side gives
//        out at most `shadow_lights` of them, nearest first, and keeps a light in the
//        same slot while it stays chosen). A slot is redrawn only when the C++ side says
//        it is dirty — the light or a shadow caster in its reach moved — so a still room
//        of candles costs no cube passes at all after its first frame.
//   2. clustering (compute): the view split into CL_X × CL_Y × CL_Z froxels, each with the
//        list of lights whose sphere touches it. Forward+ / clustered forward.
//   3. the scene pass, 4× MSAA into an rgba16float target: the sky, then every mesh
//        shaded with its material — base colour, normal, roughness/metal (+ occlusion),
//        emissive maps, the sun with its cascades, the cluster's lights with their cube
//        shadows, a hemisphere ambient, a cheap per-light bounce fill, distance fog.
//   4. bloom from the HDR image (a candle's flame blooms; a lit wall does not), then the
//        composite: exposure, a filmic curve, sRGB out.
//   5. world sprites over it, exactly as the simple model draws them.
//
// THE LOOK. The ship style is stylised painterly, so this is "physically motivated", not
// physically exact: wrapped diffuse (a softer terminator), a GGX lobe kept modest, the
// simple model's rim kept as a soft sheen, an artist-friendly light falloff that reaches
// exactly zero at `range`, and a bounce term that lets a candle warm its whole corner.
//
// NEVER HASHED, NEVER SIM. Everything here is presentation floats on the GPU.
'use strict';

const BlissLighting = (() => {
  // a froxel holds up to 127 lights (63 until 2026-11-26: a hall of 100 candles overflowed the
  // deep slices, and a froxel that overflows drops lights by list order — they pop)
  const CL_X = 16, CL_Y = 9, CL_Z = 24, CL_STRIDE = 128;
  const CL_N = CL_X * CL_Y * CL_Z;
  const MAX_LIGHTS = 256;
  const CASCADES = 3;
  const LIGHT_F32 = 16;                                       // the GPU record: 4 × vec4
  const CUBE_NEAR = 0.05;
  const BEAM_MAX = 8;                                         // spot lights with a visible beam, per frame
  // the C++ instance record (bliss_render_instance_floats): pos3 quat4 scale1 col3 packed1, then
  // the per-axis scale (MeshRenderer.scale_x/y/z, 1 = none) and a pad: 16 floats (12 before 2026-11-27)
  const INST_FLOATS = 16, INST_STRIDE = INST_FLOATS * 4, VERT_STRIDE = 32;
  const PASS_NAMES = ['gpu.shadow_sun', 'gpu.shadow_cube', 'gpu.cluster', 'gpu.scene',
                      'gpu.bright', 'gpu.blur_h', 'gpu.blur_v', 'gpu.composite', 'gpu.shafts',
                      'gpu.ao',                // the AO's depth prepass, AO pass and blur (▸ Ambient occlusion)
                      'gpu.outline'];          // the silhouette outlines' mask and edge (rhi_webgpu.js)
  const OUTLINE_PASS = PASS_NAMES.indexOf('gpu.outline');
  // project.json "lighting": { cascade_size, cube_size, shadow_lights } — the shell passes it
  // through configure(); the shadow budget itself is enforced on the C++ side.
  // and (2026-11-26, big rooms) { lod_bias, cull_pixels, region_fit (was room_fit), shadow_updates }
  const CFG = { cascadeSize: 1024, cubeSize: 512, cubes: 4, shaftSteps: 16, lodBias: 1, cullPixels: 1, regionFit: true };
  const SHADOW_SLOTS_MAX = 32;                                // render_lights.inc's SHADOW_SLOTS_MAX
  const A = { ready: false, failed: false, dev: null, S: null, stats: {} };

  // VIEWS MADE ONCE (2026-12-06, walk E: 1.14 M texture views, ~430 a second, every pass's attachments
  // and every rebuilt bind group's defaults made anew each time). vw(texture, desc) keeps one view per
  // texture and descriptor; the cache dies with the texture (WeakMap). The swap chain's texture is new
  // each frame and keeps calling createView itself.
  const VIEWS = new WeakMap();
  const ARRAY_2D = { dimension: '2d-array' }, SRGB_ARRAY = { dimension: '2d-array', format: 'rgba8unorm-srgb' };
  const viewKey = d => d ? (d.dimension || '') + '|' + (d.format || '') + '|' + (d.baseMipLevel ?? '') + '|' + (d.mipLevelCount ?? '') +
    '|' + (d.baseArrayLayer ?? '') + '|' + (d.arrayLayerCount ?? '') + '|' + (d.aspect || '') : '';
  function vw(t, d) {
    let m = VIEWS.get(t);
    if (!m) VIEWS.set(t, m = new Map());
    const k = viewKey(d);
    let v = m.get(k);
    if (!v) { v = d ? t.createView(d) : t.createView(); m.set(k, v); A.viewsMade = (A.viewsMade || 0) + 1; }
    return v;
  }

  // ---- shaders ------------------------------------------------------------------
  const WGSL_COMMON = /* wgsl */`
    fn qrot(q: vec4<f32>, v: vec3<f32>) -> vec3<f32> {
      return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
    }`;
  const FRAME_STRUCT = /* wgsl */`
    struct Frame {
      vp: mat4x4<f32>,
      eye: vec4<f32>,          // w: time (s)
      right: vec4<f32>, up: vec4<f32>, fwd: vec4<f32>,
      sunDir: vec4<f32>,       // TOWARD the sun; w: 1 = there is a sun
      sunCol: vec4<f32>,       // w: 1 = the sun casts cascades
      ambSky: vec4<f32>,       // w: exposure
      ambGround: vec4<f32>,
      fog: vec4<f32>,          // rgb, w: density per metre
      clus: vec4<f32>,         // x fog start, y cluster near, z cluster far, w log(far/near)
      screen: vec4<f32>,       // w h 1/w 1/h
      proj: vec4<f32>,         // P00 P11, z: light count, w: cascade count
      split: vec4<f32>,        // cascade far edges (view depth), w: cube shadow map size
      casc: array<mat4x4<f32>, ${CASCADES}>,
      cascTexel: vec4<f32>,    // world size of one texel, per cascade
      atmo: vec4<f32>,         // x light shafts, y time (s), z shaft steps, w how far to march them (the room)
      sky: vec4<f32>,          // the sky's colour now (linear): a .bmat "emissive_sky" glows with it
      ao: vec4<f32>,           // rgb the room's floor (never occluded), w 1: ambient occlusion on (aoT)
      aa: vec4<f32>,           // x 1: specular anti-aliasing (lighting.specular_aa); y 1: the wear layer (graphics key wear)
      shd: vec4<f32>,          // cube shadow receiver (▸ Shadow acne): x normal offset (texels), y 1: the face's own
                               // normal, z slope: extra offset texels × tan(light angle), w depth bias (NDC)
      shd2: vec4<f32>,         // x terminator fade (0 off: the face's n·l under which its own shadow fades out),
                               // y 1: the normal maps' cotangent frame with WGSL's y-down sign (0: the old, inverted)
      // CAMERA-RELATIVE PROJECTION (▸ Far from the origin): vpo = vp × translate(org), made in float64 on the CPU, and
      // org a point near the eye (snapped). A vertex is projected as vpo × (iPos − org + its offset), never vp × its
      // world position: float32 loses a world position's last millimetres kilometres out, and the depth order of two
      // faces a centimetre apart flickered there. Shading (o.w, the lights, fog) stays in world space
      vpo: mat4x4<f32>,
      org: vec4<f32>,
    };
    struct Light { posRange: vec4<f32>, color: vec4<f32>, dir: vec4<f32>, misc: vec4<f32> };`;

  const WGSL_CLUSTER = FRAME_STRUCT + /* wgsl */`
    @group(0) @binding(0) var<uniform> F: Frame;
    @group(0) @binding(1) var<storage, read> lights: array<Light>;
    @group(0) @binding(2) var<storage, read_write> clusters: array<u32>;
    @compute @workgroup_size(64) fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
      let c = gid.x;
      if (c >= ${CL_N}u) { return; }
      let tx = c % ${CL_X}u; let ty = (c / ${CL_X}u) % ${CL_Y}u; let tz = c / ${CL_X * CL_Y}u;
      let x0 = -1.0 + 2.0 * f32(tx) / ${CL_X}.0; let x1 = -1.0 + 2.0 * f32(tx + 1u) / ${CL_X}.0;
      let y0 = 1.0 - 2.0 * f32(ty + 1u) / ${CL_Y}.0; let y1 = 1.0 - 2.0 * f32(ty) / ${CL_Y}.0;
      let nr = F.clus.y; let ratio = F.clus.z / F.clus.y;
      var dn = nr * pow(ratio, f32(tz) / ${CL_Z}.0);
      var df = nr * pow(ratio, f32(tz + 1u) / ${CL_Z}.0);
      if (tz == 0u) { dn = 0.0; }
      if (tz == ${CL_Z - 1}u) { df = 1.0e6; }
      // the froxel's box in view space (x right, y up, z = depth along the view)
      let ax = vec4<f32>(x0 * dn, x1 * dn, x0 * df, x1 * df) / F.proj.x;
      let ay = vec4<f32>(y0 * dn, y1 * dn, y0 * df, y1 * df) / F.proj.y;
      let mn = vec3<f32>(min(min(ax.x, ax.y), min(ax.z, ax.w)), min(min(ay.x, ay.y), min(ay.z, ay.w)), dn);
      let mx = vec3<f32>(max(max(ax.x, ax.y), max(ax.z, ax.w)), max(max(ay.x, ay.y), max(ay.z, ay.w)), df);
      let n = u32(F.proj.z);
      var cnt = 0u;
      for (var i = 0u; i < n; i++) {
        let L = lights[i];
        if (L.color.w < 0.5) { continue; }                     // the sun is not clustered
        let p = L.posRange.xyz - F.eye.xyz;
        let v = vec3<f32>(dot(p, F.right.xyz), dot(p, F.up.xyz), dot(p, F.fwd.xyz));
        let q = clamp(v, mn, mx) - v;
        let r = L.posRange.w;
        if (dot(q, q) <= r * r && cnt < ${CL_STRIDE - 1}u) {
          clusters[c * ${CL_STRIDE}u + 1u + cnt] = i;
          cnt++;
        }
      }
      clusters[c * ${CL_STRIDE}u] = cnt;
    }`;

  // depth only: the sun's cascades and the cube faces
  const WGSL_SHADOW = WGSL_COMMON + /* wgsl */`
    struct SU { vp: mat4x4<f32>, org: vec4<f32> };   // vp: the light's matrix × translate(org) (▸ Far from the origin)
    @group(0) @binding(0) var<uniform> U: SU;
    @vertex fn vs(@location(0) aPos: vec3<f32>, @location(3) iPos: vec3<f32>, @location(4) iQuat: vec4<f32>,
                  @location(5) iScale: f32, @location(7) iCast: f32, @location(10) iAxis: vec3<f32>) -> @builtin(position) vec4<f32> {
      if ((u32(iCast) & 1u) == 0u) { return vec4<f32>(0.0, 0.0, -2.0, 1.0); }   // bit 0: not a caster, clipped away
      return U.vp * vec4<f32>((iPos - U.org.xyz) + qrot(iQuat, aPos * iScale * iAxis), 1.0);
    }`;
  // ---- SKINNING (2026-11-26, docs/animation.md) --------------------------------------------
  // A skinned mesh carries a second vertex stream: four joints (uint8x4) and four weights
  // (unorm8x4) per vertex. Its instance record's spare float holds 2048 × (palette + 1) above the
  // shadow bit and the variant (render_anim.inc); palette p's joint matrices are PAL[p * 64 ..].
  // Palette 0 (no Animator, or no clip yet): the bind pose, exactly the mesh as it was modelled.
  const JOINT_MAX = 64, ANIM_MAX = 256;
  const WGSL_SKIN_FN = /* wgsl */`
    fn skinMat(packed: u32, j: vec4<u32>, w: vec4<f32>) -> mat4x4<f32> {
      let pal = packed >> 11u;
      let ws = w.x + w.y + w.z + w.w;
      if (pal == 0u || ws < 0.001) {
        return mat4x4<f32>(vec4<f32>(1.0, 0.0, 0.0, 0.0), vec4<f32>(0.0, 1.0, 0.0, 0.0),
                           vec4<f32>(0.0, 0.0, 1.0, 0.0), vec4<f32>(0.0, 0.0, 0.0, 1.0));
      }
      let b = (pal - 1u) * ${JOINT_MAX}u;
      return (PAL[b + j.x] * w.x + PAL[b + j.y] * w.y + PAL[b + j.z] * w.z + PAL[b + j.w] * w.w) * (1.0 / ws);
    }`;
  const WGSL_SHADOW_SKIN = WGSL_COMMON + /* wgsl */`
    struct SU { vp: mat4x4<f32>, org: vec4<f32> };   // vp: the light's matrix × translate(org) (▸ Far from the origin)
    @group(0) @binding(0) var<uniform> U: SU;
    @group(1) @binding(0) var<storage, read> PAL: array<mat4x4<f32>>;
    ` + WGSL_SKIN_FN + /* wgsl */`
    @vertex fn vs(@location(0) aPos: vec3<f32>, @location(3) iPos: vec3<f32>, @location(4) iQuat: vec4<f32>,
                  @location(5) iScale: f32, @location(7) iCast: f32,
                  @location(8) aJ: vec4<u32>, @location(9) aW: vec4<f32>, @location(10) iAxis: vec3<f32>) -> @builtin(position) vec4<f32> {
      let packed = u32(iCast);
      if ((packed & 1u) == 0u) { return vec4<f32>(0.0, 0.0, -2.0, 1.0); }
      let p = (skinMat(packed, aJ, aW) * vec4<f32>(aPos, 1.0)).xyz;
      return U.vp * vec4<f32>((iPos - U.org.xyz) + qrot(iQuat, p * iScale * iAxis), 1.0);
    }`;

  // one tap of the sun's cascades (no normal offset): the ray march and the particles use it
  const SUN_VIS = /* wgsl */`
    fn sunVis(wp: vec3<f32>, depth: f32) -> f32 {
      var ci = 0;
      if (depth > F.split.x) { ci = 1; }
      if (depth > F.split.y) { ci = 2; }
      if (depth > F.split.z) { return 1.0; }
      let lp = F.casc[ci] * vec4<f32>(wp - F.org.xyz, 1.0);
      let uv = vec2<f32>(lp.x * 0.5 + 0.5, 0.5 - lp.y * 0.5);
      if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || lp.z > 1.0) { return 1.0; }
      return textureSampleCompareLevel(sunShadow, cmp, uv, ci, lp.z - 0.002);
    }`;
  const WGSL_MESH = WGSL_COMMON + FRAME_STRUCT + /* wgsl */`
    @group(0) @binding(0) var<uniform> F: Frame;
    @group(0) @binding(1) var<storage, read> lights: array<Light>;
    @group(0) @binding(2) var<storage, read> clusters: array<u32>;
    @group(0) @binding(3) var sunShadow: texture_depth_2d_array;
    @group(0) @binding(4) var cubeShadow: texture_depth_cube_array;
    @group(0) @binding(5) var cmp: sampler_comparison;
    // layers: how many variant layers the normal / ORM / emissive arrays hold, and how many
    // per-variant emissive colours there are (VE). Base's count is uv.z. atlas: columns, rows
    // and padding (texels) of a tile atlas in every layer (.bmat "atlas"; 0 0 = none).
    // extra: emissive_sky, sheen (-1: the default), sheen_tint, clearcoat; extra2: clearcoat_roughness
    @group(0) @binding(6) var aoT: texture_2d<f32>;              // ambient occlusion (▸ Ambient occlusion)
    // the ambient x the occlusion, never below the room's floor (F.ao.rgb) and never raised
    fn occA(x: vec3<f32>, a: f32) -> vec3<f32> { let f = min(F.ao.rgb, x); return f + (x - f) * a; }
    // MATERIAL REGIONS (2026-11-28, docs/lighting.md ▸ Material regions): per region (1, 2) a: atlas cols, rows,
    // pad, on; b: layers base, orm, emissive, per-variant emissive count; c: roughness, metallic, occlusion,
    // the VE offset; d: base colour (linear), sheen (-1 unset); e: emissive (linear), strength;
    // f: has base, ORM, emissive maps, sheen tint
    struct Mat { base: vec4<f32>, emissive: vec4<f32>, params: vec4<f32>, uv: vec4<f32>, flags: vec4<f32>, layers: vec4<f32>,
                 atlas: vec4<f32>, extra: vec4<f32>, extra2: vec4<f32>,
                 r1a: vec4<f32>, r1b: vec4<f32>, r1c: vec4<f32>, r1d: vec4<f32>, r1e: vec4<f32>, r1f: vec4<f32>,
                 r2a: vec4<f32>, r2b: vec4<f32>, r2c: vec4<f32>, r2d: vec4<f32>, r2e: vec4<f32>, r2f: vec4<f32>,
                 w0: vec4<f32>, w1: vec4<f32>, w2: vec4<f32>, w3: vec4<f32>, w4: vec4<f32>, w5: vec4<f32>, w6: vec4<f32> };   // the wear layer: wearParams
    @group(1) @binding(0) var<uniform> M: Mat;
    // AN ATLAS (2026-11-26, docs/lighting.md ▸ Atlases): each layer is cols x rows tiles, so a
    // variant v is tile v % (cols·rows) of layer v / (cols·rows): a thousand variants (tiles) in one
    // material, one draw. The mesh's 0..1 UVs map into the tile's inner rectangle (inset by the
    // padding), wrapping inside it, and the mip level is chosen here and capped so that a
    // sample never reaches the neighbouring tile (a padding of p texels allows level log2(2p)).
    fn atlasUV(uv: vec2<f32>, tile: u32, dims: vec2<f32>, at: vec4<f32>) -> vec2<f32> {
      let cols = u32(at.x);
      let cell = vec2<f32>(1.0 / at.x, 1.0 / at.y);
      let inset = vec2<f32>(at.z) / dims;
      let org = vec2<f32>(f32(tile % cols), f32(tile / cols)) * cell + inset;
      // 0..1 maps straight in (an image's edge at u = 1 stays at the tile's edge); a tiled
      // uv_scale wraps inside the tile
      let inside = all(uv >= vec2<f32>(0.0)) && all(uv <= vec2<f32>(1.0));
      let l = select(fract(uv), uv, inside);
      return org + l * (cell - 2.0 * inset);
    }
    fn atlasLod(gx: vec2<f32>, gy: vec2<f32>, dims: vec2<f32>, levels: u32, at: vec4<f32>) -> f32 {
      let k = (vec2<f32>(1.0 / at.x, 1.0 / at.y) - 2.0 * vec2<f32>(at.z) / dims) * dims;
      let ax = gx * k; let ay = gy * k;
      let lod = 0.5 * log2(max(max(dot(ax, ax), dot(ay, ay)), 1e-12));
      var top = f32(levels) - 1.0;
      if (at.z > 0.0) { top = min(top, log2(2.0 * at.z)); }
      return clamp(lod, 0.0, top);
    }
    fn atlasReadA(t: texture_2d_array<f32>, uv: vec2<f32>, gx: vec2<f32>, gy: vec2<f32>, v: u32, nLayers: f32, at: vec4<f32>) -> vec4<f32> {
      let per = u32(at.x) * u32(at.y);
      let dims = vec2<f32>(textureDimensions(t));
      let layer = i32(min(v / per, u32(max(nLayers, 1.0)) - 1u));
      return textureSampleLevel(t, smp, atlasUV(uv, v % per, dims, at), layer, atlasLod(gx, gy, dims, textureNumLevels(t), at));
    }
    fn atlasRead(t: texture_2d_array<f32>, uv: vec2<f32>, gx: vec2<f32>, gy: vec2<f32>, v: u32, nLayers: f32) -> vec4<f32> {
      return atlasReadA(t, uv, gx, gy, v, nLayers, M.atlas);
    }
    // a region's map: its atlas, or its layer (explicit gradients: a region is chosen per face)
    fn regionRead(t: texture_2d_array<f32>, uv: vec2<f32>, gx: vec2<f32>, gy: vec2<f32>, v: u32, nLayers: f32, at: vec4<f32>) -> vec4<f32> {
      if (at.x * at.y > 1.5) { return atlasReadA(t, uv, gx, gy, v, nLayers, at); }
      return textureSampleGrad(t, smp, uv, i32(min(v, u32(max(nLayers, 1.0)) - 1u)), gx, gy);
    }
    @group(1) @binding(1) var tBase: texture_2d_array<f32>;      // layer = the object's variant
    @group(1) @binding(2) var tNormal: texture_2d_array<f32>;    // …and in every map that has variants
    @group(1) @binding(3) var tOrm: texture_2d_array<f32>;
    @group(1) @binding(4) var tEmis: texture_2d_array<f32>;
    @group(1) @binding(5) var smp: sampler;
    @group(1) @binding(6) var<storage, read> VE: array<vec4<f32>>;   // per-variant emissive: rgb (linear), strength
    @group(1) @binding(7) var tR1Base: texture_2d_array<f32>;    // region 1's base, ORM and emissive maps
    @group(1) @binding(8) var tR1Orm: texture_2d_array<f32>;
    @group(1) @binding(9) var tR1Emis: texture_2d_array<f32>;
    @group(1) @binding(10) var tR2Base: texture_2d_array<f32>;   // ...and region 2's
    @group(1) @binding(11) var tR2Orm: texture_2d_array<f32>;
    @group(1) @binding(12) var tR2Emis: texture_2d_array<f32>;
    @group(1) @binding(13) var tWear: texture_2d_array<f32>;     // the wear mask (▸ Wear): R grime, G scratches, B stains, A chips
    @group(1) @binding(14) var smpW: sampler;                     // ...repeating
    // a plane's wear coordinates (▸ Wear): p the position relative to F.org, o F.org, on the plane's two axes; inv repeats a
    // metre, v stretched by st (drips), offset by the object's seed and turned by its half-turn (if any)
    fn wearCoord(p: vec2<f32>, o: vec2<f32>, inv: f32, st: f32, off: vec2<f32>, turn: u32) -> vec2<f32> {
      let k = vec2<f32>(inv, inv * st);
      var c = p * k + fract(o * k) + off;
      c = vec2<f32>(c.x, -c.y);                                 // (v runs down the world: a drip's head at the top)
      if (turn == 1u) { c = vec2<f32>(-c.y, c.x); } else if (turn == 2u) { c = -c; } else if (turn == 3u) { c = vec2<f32>(c.y, -c.x); }
      return c;
    }
    struct MeshU { useTex: vec4<f32> };
    @group(2) @binding(0) var<uniform> MU: MeshU;
    @group(2) @binding(1) var tMesh: texture_2d<f32>;
    struct VOut { @builtin(position) @invariant pos: vec4<f32>, @location(0) n: vec3<f32>,
                  @location(1) c: vec3<f32>, @location(2) w: vec3<f32>, @location(3) uv: vec2<f32>,
                  @location(4) @interpolate(flat) variant: u32, @location(5) @interpolate(flat) rvar: u32,
                  @location(6) @interpolate(flat) seed: vec3<f32> };   // the wear's per-object offset (xy) and turn (z: 0 or 2 quarter-turns)
    @vertex fn vs(@location(0) aPos: vec3<f32>, @location(1) aNrm: vec3<f32>, @location(2) aUV: vec2<f32>,
                  @location(3) iPos: vec3<f32>, @location(4) iQuat: vec4<f32>,
                  @location(5) iScale: f32, @location(6) iCol: vec3<f32>, @location(10) iAxis: vec3<f32>,
                  @location(11) iRegion: f32, @location(7) iExtra: f32) -> VOut {
      var o: VOut;
      // the packed record: bit 0 casts, bits 1..10 the variant, above 2048 the joint palette
      o.variant = (u32(iExtra) >> 1u) & 1023u;
      o.rvar = u32(iRegion);           // the regions' variants + 1 (0 none), base 4096: region 1, then region 2
      // THE WEAR'S SEED (▸ Wear): a hash of where the object stands (a quarter-metre grid), so two copies of one panel wear apart
      let wq = vec3<i32>(floor(iPos * 4.0));
      var wh = ((bitcast<u32>(wq.x) * 73856093u) ^ (bitcast<u32>(wq.y) * 19349663u)) ^ (bitcast<u32>(wq.z) * 83492791u);   // (WGSL: no ^ beside * unparenthesised)
      wh = (wh ^ (wh >> 13u)) * 0x5bd1e995u; wh = wh ^ (wh >> 15u);
      o.seed = vec3<f32>(f32(wh & 1023u) / 1024.0, f32((wh >> 10u) & 1023u) / 1024.0, f32(((wh >> 20u) & 1u) * 2u));   // a half-turn or none: a quarter-turn stood the mask's level scratches upright
      /*SKIN_VS*/
      // per-axis scale (MeshRenderer.scale_x/y/z) on top of the uniform one; the normal takes the
      // inverse transpose of that scale (n / axis), so a box drawn 1 x 3 x 0.2 lights as that box
      let lw = qrot(iQuat, aPos * iScale * iAxis);
      // camera-relative (▸ Far from the origin): the position and the varying both, so its screen derivatives (the
      // face's normal, the normal map's frame) are not of a position rounded to half a millimetre
      let w = (iPos - F.org.xyz) + lw;
      o.pos = F.vpo * vec4<f32>(w, 1.0);
      o.n = qrot(iQuat, normalize(aNrm / iAxis));
      o.c = pow(max(iCol, vec3<f32>(0.0)), vec3<f32>(2.2));     // the tint is authored in display space
      o.w = w; o.uv = aUV;
      return o;
    }
    // 1 - a cosine, never below 0. Two unit vectors that coincide can have a dot product just OVER 1 (rounding), and
    // pow() of a negative number is undefined in WGSL: NaN, one black pixel where a lamp or a wall lines up exactly
    // with the eye, which the bloom then spread into a white disc (2026-12-15)
    fn oneLess(c: f32) -> f32 { return clamp(1.0 - c, 0.0, 1.0); }
    fn ggx(n: vec3<f32>, v: vec3<f32>, l: vec3<f32>, rough: f32, f0: vec3<f32>) -> vec3<f32> {
      let h = normalize(v + l);
      let nh = max(dot(n, h), 0.0); let nl = max(dot(n, l), 0.0); let nv = max(dot(n, v), 1e-3);
      let a = rough * rough; let a2 = a * a;
      let d = a2 / (3.14159265 * pow(nh * nh * (a2 - 1.0) + 1.0, 2.0));
      let k = (rough + 1.0) * (rough + 1.0) / 8.0;
      let g = (nl / (nl * (1.0 - k) + k)) * (nv / (nv * (1.0 - k) + k));
      let fr = f0 + (vec3<f32>(1.0) - f0) * pow(oneLess(max(dot(h, v), 0.0)), 5.0);
      return d * g * fr / max(4.0 * nl * nv, 1e-3) * nl;
    }
    // wrapped diffuse: a softer terminator than Lambert, for the painterly look
    fn wrapd(n: vec3<f32>, l: vec3<f32>) -> f32 { return clamp((dot(n, l) + 0.3) / 1.3, 0.0, 1.0); }
    // THE MATERIAL POLISH (2026-11-28, docs/lighting.md ▸ The material asset ▸ Sheen, clearcoat, the
    // ambient's reflection). SHEEN: cloth and leather's soft grazing glow, a Charlie distribution
    // with Ashikhmin's visibility (Estevez & Kulla), times n·l.
    fn sheenL(n: vec3<f32>, v: vec3<f32>, l: vec3<f32>, r: f32) -> f32 {
      let h = normalize(v + l);
      let nh = max(dot(n, h), 0.0); let nl = max(dot(n, l), 0.0); let nv = max(dot(n, v), 1e-3);
      let ir = 1.0 / r; let s2 = max(1.0 - nh * nh, 1e-4);
      let d = (2.0 + ir) * pow(s2, ir * 0.5) / 6.2831853;
      return d / max(4.0 * (nl + nv - nl * nv), 1e-3) * nl;
    }
    // the split-sum's DFG term, analytic (Karis, mobile): what an environment's reflection is scaled by
    fn envBRDF(f0: vec3<f32>, rough: f32, nv: f32) -> vec3<f32> {
      let r = rough * vec4<f32>(-1.0, -0.0275, -0.572, 0.022) + vec4<f32>(1.0, 0.0425, 1.04, -0.04);
      let a = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
      let ab = vec2<f32>(-1.04, 1.04) * a + r.zw;
      return f0 * ab.x + vec3<f32>(ab.y);
    }
    // one light's response: diffuse, the base's specular, sheen, and a clearcoat over them all (on
    // the geometric normal: a coat of wax lies smooth over the grain the normal map carves)
    fn shade(n: vec3<f32>, ng: vec3<f32>, v: vec3<f32>, l: vec3<f32>, diffC: vec3<f32>, rough: f32, f0: vec3<f32>,
             sheenC: vec3<f32>, sheenR: f32, cc: f32, ccR: f32) -> vec3<f32> {
      var c = diffC * wrapd(n, l) + ggx(n, v, l, rough, f0);
      if (sheenC.r + sheenC.g + sheenC.b > 0.0) { c += sheenC * sheenL(n, v, l, sheenR); }
      if (cc > 0.0) {
        let fc = 0.04 + 0.96 * pow(oneLess(max(dot(ng, v), 0.0)), 5.0);
        c = c * (1.0 - cc * fc) + ggx(ng, v, l, ccR, vec3<f32>(0.04)) * cc;
      }
      return c;
    }
    fn sunShadowAt(wp: vec3<f32>, ng: vec3<f32>, depth: f32) -> f32 {   // wp: relative to F.org
      var ci = 0;
      if (depth > F.split.x) { ci = 1; }
      if (depth > F.split.y) { ci = 2; }
      if (depth > F.split.z) { return 1.0; }
      let texel = F.cascTexel[ci];
      let lp = F.casc[ci] * vec4<f32>(wp + ng * texel * 1.5, 1.0);
      let uv = vec2<f32>(lp.x * 0.5 + 0.5, 0.5 - lp.y * 0.5);
      if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || lp.z > 1.0) { return 1.0; }
      let o = 1.0 / vec2<f32>(textureDimensions(sunShadow).xy);
      let z = lp.z - 0.0015;
      var s = 0.0;
      s += textureSampleCompareLevel(sunShadow, cmp, uv + vec2<f32>(-0.6, -0.6) * o, ci, z);
      s += textureSampleCompareLevel(sunShadow, cmp, uv + vec2<f32>( 0.6, -0.6) * o, ci, z);
      s += textureSampleCompareLevel(sunShadow, cmp, uv + vec2<f32>(-0.6,  0.6) * o, ci, z);
      s += textureSampleCompareLevel(sunShadow, cmp, uv + vec2<f32>( 0.6,  0.6) * o, ci, z);
      return s * 0.25;
    }
    ` + SUN_VIS + /* wgsl */`
    // SHADOW ACNE (2026-12-07, the Keeper's bed): the receiver is moved off its surface before the lookup, along the
    // FACE's own normal (gn: the triangle's, from the position's screen derivatives), not the interpolated one (ng).
    // On a low-poly rounded surface lit at a slant the two disagree by many degrees, and offsetting along the smooth
    // normal pushed whole triangles' samples back into the neighbouring faces' depth: dark wedges along the triangle
    // edges. The offset grows with the light's slant (tan of its angle to the face, capped), as a slope bias does.
    fn cubeShadowAt(slot: i32, toFrag: vec3<f32>, ng: vec3<f32>, gn: vec3<f32>, range: f32) -> f32 {
      let dist = length(toFrag);
      let texelWorld = 2.0 * dist / F.split.w;
      let l = -toFrag / max(dist, 1e-4);                      // toward the light
      var on = ng;
      if (F.shd.y > 0.5) { on = gn; if (dot(on, l) < 0.0) { on = -on; } }
      let c = clamp(abs(dot(on, l)), 0.05, 1.0);
      let tanA = min(sqrt(1.0 - c * c) / c, 4.0);
      let p = toFrag + on * texelWorld * (F.shd.x + F.shd.z * tanA);
      let a = abs(p);
      let zmax = max(max(a.x, a.y), a.z);
      let f = range; let nr = ${CUBE_NEAR};
      let z = (f / (f - nr)) * (1.0 - nr / zmax) - F.shd.w;
      // four taps in the plane across the direction
      var t = cross(p, vec3<f32>(0.0, 1.0, 0.0));
      if (dot(t, t) < 1e-6) { t = cross(p, vec3<f32>(1.0, 0.0, 0.0)); }
      t = normalize(t) * texelWorld;
      let b = normalize(cross(p, t)) * texelWorld;
      var s = 0.0;
      s += textureSampleCompareLevel(cubeShadow, cmp, p + t + b, slot, z);
      s += textureSampleCompareLevel(cubeShadow, cmp, p - t + b, slot, z);
      s += textureSampleCompareLevel(cubeShadow, cmp, p + t - b, slot, z);
      s += textureSampleCompareLevel(cubeShadow, cmp, p - t - b, slot, z);
      return s * 0.25;
    }
    @fragment fn fs(i: VOut, @builtin(front_facing) ff: bool) -> @location(0) vec4<f32> {
      let uv = i.uv * M.uv.xy;
      // every texture is read up front, in uniform control flow
      // a variant past a map's last layer draws that map's last layer (a map with no variants
      // is one layer: every variant shares it)
      let du1 = dpdx(uv); let du2 = dpdy(uv);
      let rg1 = dpdx(i.uv); let rg2 = dpdy(i.uv);            // a region's UVs (fract of the raw U), in uniform flow
      var sBase: vec4<f32>; var sNorm: vec4<f32>; var sOrm: vec4<f32>; var sEmis: vec4<f32>;
      if (M.atlas.x * M.atlas.y > 1.5) {                     // an atlas (a uniform: the branch is uniform)
        sBase = atlasRead(tBase, uv, du1, du2, i.variant, M.uv.z);
        sNorm = atlasRead(tNormal, uv, du1, du2, i.variant, M.layers.x);
        sOrm = atlasRead(tOrm, uv, du1, du2, i.variant, M.layers.y);
        sEmis = atlasRead(tEmis, uv, du1, du2, i.variant, M.layers.z);
      } else {
        let layer = i32(min(i.variant, u32(max(M.uv.z, 1.0)) - 1u));
        sBase = textureSample(tBase, smp, uv, layer);
        sNorm = textureSample(tNormal, smp, uv, i32(min(i.variant, u32(max(M.layers.x, 1.0)) - 1u)));
        sOrm = textureSample(tOrm, smp, uv, i32(min(i.variant, u32(max(M.layers.y, 1.0)) - 1u)));
        sEmis = textureSample(tEmis, smp, uv, i32(min(i.variant, u32(max(M.layers.z, 1.0)) - 1u)));
      }
      let sMesh = textureSample(tMesh, smp, uv);
      let dp1 = dpdx(i.w); let dp2 = dpdy(i.w);

      var base = i.c * M.base.rgb;
      if (M.flags.x > 0.5) { base = base * sBase.rgb; }
      else if (MU.useTex.x > 0.5) { base = base * sMesh.rgb; }
      var ng = normalize(i.n);
      if (!ff) { ng = -ng; }                                    // the meshes are double-sided
      let gc = cross(dp1, dp2);                                 // the triangle's own normal, on ng's side
      var gn = ng;
      if (dot(gc, gc) > 1e-24) { gn = normalize(gc); if (dot(gn, ng) < 0.0) { gn = -gn; } }
      // THE WEAR LAYER (2026-12-23, docs/lighting.md ▸ Wear): one shared mask, in WORLD space so it never lines up with the
      // material's own tile, at two scales: L (grime R, stains B) and S (scratches G, chips A). Planar: along the surface's main
      // axis (a wall, a ceiling); triplanar: the three, blended by the normal. A uniform branch: a material without wear, or the
      // graphics key off, pays nothing. The coordinates are i.w (relative to F.org: small) plus F.org's own fraction of a
      // repeat, so they stay exact kilometres out. On a wall the L layer is stretched down (drips)
      var wL = vec4<f32>(0.0); var wS = vec4<f32>(0.0);
      let wearOn = M.w0.x > 0.0 && F.aa.y > 0.5;
      if (wearOn) {
        let an = abs(ng);
        let sOff = select(vec2<f32>(0.0), i.seed.xy, M.w5.z > 0.5);
        let turn = select(0u, u32(i.seed.z), M.w5.z > 0.5);
        let drip = 1.0 / (1.0 + 3.0 * M.w4.w);
        if (M.w0.w > 0.5) {                                     // TRIPLANAR: three planes, blended by the normal (to the 4th)
          var bw = an * an; bw = bw * bw; bw = bw / max(bw.x + bw.y + bw.z, 1e-5);
          let lx = wearCoord(i.w.zy, F.org.zy, M.w0.y, drip, sOff, turn); let sx = wearCoord(i.w.zy, F.org.zy, M.w0.z, 1.0, sOff, turn);
          let ly = wearCoord(i.w.xz, F.org.xz, M.w0.y, 1.0, sOff, turn);  let sy = wearCoord(i.w.xz, F.org.xz, M.w0.z, 1.0, sOff, turn);
          let lz = wearCoord(i.w.xy, F.org.xy, M.w0.y, drip, sOff, turn); let sz = wearCoord(i.w.xy, F.org.xy, M.w0.z, 1.0, sOff, turn);
          wL = textureSampleGrad(tWear, smpW, lx, 0, dpdx(lx), dpdy(lx)) * bw.x + textureSampleGrad(tWear, smpW, ly, 0, dpdx(ly), dpdy(ly)) * bw.y
             + textureSampleGrad(tWear, smpW, lz, 0, dpdx(lz), dpdy(lz)) * bw.z;
          wS = textureSampleGrad(tWear, smpW, sx, 0, dpdx(sx), dpdy(sx)) * bw.x + textureSampleGrad(tWear, smpW, sy, 0, dpdx(sy), dpdy(sy)) * bw.y
             + textureSampleGrad(tWear, smpW, sz, 0, dpdx(sz), dpdy(sz)) * bw.z;
        } else {                                                // PLANAR: the main axis's plane (y: a ceiling, a floor)
          let isY = an.y > max(an.x, an.z); let isX = !isY && an.x > an.z;
          let pr = select(select(i.w.xy, i.w.zy, isX), i.w.xz, isY);
          let po = select(select(F.org.xy, F.org.zy, isX), F.org.xz, isY);
          let cl = wearCoord(pr, po, M.w0.y, select(drip, 1.0, isY), sOff, turn);
          let cs = wearCoord(pr, po, M.w0.z, 1.0, sOff, turn);
          wL = textureSampleGrad(tWear, smpW, cl, 0, dpdx(cl), dpdy(cl));
          wS = textureSampleGrad(tWear, smpW, cs, 0, dpdx(cs), dpdy(cs));
        }
      }
      var n = ng;
      var nmVar = 0.0;                                          // the normal map's spread inside this pixel (Toksvig)
      if (M.flags.y > 0.5) {
        // a cotangent frame from screen derivatives (no tangents in .bmesh). glTF's normal
        // maps are +Y up with V running down the image, hence the flipped green.
        // THE FRAME'S SIGN (2026-12-07, art's bed facets): this frame is det × (grad u, grad v) with det = ng · (dp1 × dp2),
        // positive only where screen y runs UP. WGSL's dpdy runs down (line ~787 knows: cross(dpdy, dpdx)), so with ng
        // toward the eye det < 0 and T, B came out negated: every normal map's tangent-plane tilt inverted (median 7.6°,
        // p90 42° off Blender's decode on the Keeper's bed). Negated back (F.shd2.y 1; 0: the old sign, for a diagnostic).
        let tsg = select(1.0, -1.0, F.shd2.y > 0.5);
        let p2 = cross(dp2, ng); let p1 = cross(ng, dp1);
        let T = (p2 * du1.x + p1 * du2.x) * tsg;
        let B = (p2 * du1.y + p1 * du2.y) * tsg;
        let im = inverseSqrt(max(max(dot(T, T), dot(B, B)), 1e-20));
        var tn = sNorm.xyz * 2.0 - vec3<f32>(1.0);
        // a mip-filtered normal map averages the bumps a distant pixel covers: the shorter that average, the more
        // they spread (Toksvig 2005). Steady from frame to frame, unlike derivatives of the bumped normal.
        let tl = length(tn);
        nmVar = max(0.0, 1.0 - tl - 0.01) / max(tl, 0.05) * max(M.params.z * M.params.z, 0.25);
        tn = vec3<f32>(tn.x * M.params.z, -tn.y * M.params.z, tn.z);
        n = normalize(T * im * tn.x + B * im * tn.y + ng * tn.z);
      }
      // SPECULAR ANTI-ALIASING (2026-11-28, docs/lighting.md ▸ Specular anti-aliasing): how fast the surface's own
      // normal turns across this pixel (screen derivatives of the smooth one, in uniform control flow: a brass rim,
      // a gilt spine's curve), plus the normal map's spread above
      let dn1 = dpdx(ng); let dn2 = dpdy(ng);
      let nVar = 0.25 * (dot(dn1, dn1) + dot(dn2, dn2)) + nmVar;
      var rough = M.params.x; var metal = M.params.y; var ao = 1.0;
      if (M.flags.z > 0.5) {
        rough = rough * sOrm.g; metal = metal * sOrm.b;
        ao = mix(1.0, sOrm.r, M.params.w);
      }
      // MATERIAL REGIONS (2026-11-28, docs/lighting.md ▸ Material regions): a face whose U is in [1, 2) or
      // [2, 3) draws with the material's region 1 or 2 (another material's maps and values, at fract(U)),
      // at the instance's own variant there; a region variant of -1 (none) keeps the body's look
      var reg = 0u;
      var regEm = vec3<f32>(0.0);
      var shY = M.extra.y; var shT = M.extra.z; var ccV = M.extra.w;
      let ru = floor(i.uv.x);
      if (ru >= 1.0 && ru < 3.0) {
        let two = ru >= 2.0;
        let rv = select(i.rvar % 4096u, i.rvar / 4096u, two);
        let RA = select(M.r1a, M.r2a, two); let RB = select(M.r1b, M.r2b, two); let RC = select(M.r1c, M.r2c, two);
        let RD = select(M.r1d, M.r2d, two); let RE = select(M.r1e, M.r2e, two); let RF = select(M.r1f, M.r2f, two);
        if (RA.w > 0.5 && rv > 0u) {
          reg = select(1u, 2u, two);
          let vr = rv - 1u;
          let ruv = vec2<f32>(fract(i.uv.x), i.uv.y);
          var rb: vec4<f32>; var ro: vec4<f32>; var re: vec4<f32>;
          if (two) {
            rb = regionRead(tR2Base, ruv, rg1, rg2, vr, RB.x, RA); ro = regionRead(tR2Orm, ruv, rg1, rg2, vr, RB.y, RA);
            re = regionRead(tR2Emis, ruv, rg1, rg2, vr, RB.z, RA);
          } else {
            rb = regionRead(tR1Base, ruv, rg1, rg2, vr, RB.x, RA); ro = regionRead(tR1Orm, ruv, rg1, rg2, vr, RB.y, RA);
            re = regionRead(tR1Emis, ruv, rg1, rg2, vr, RB.z, RA);
          }
          base = RD.rgb;
          if (RF.x > 0.5) { base = base * rb.rgb; }
          n = ng;                                               // the body's normal map is not the region's
          rough = RC.x; metal = RC.y; ao = 1.0;
          if (RF.y > 0.5) { rough = rough * ro.g; metal = metal * ro.b; ao = mix(1.0, ro.r, RC.z); }
          shY = RD.w; shT = RF.w; ccV = 0.0;
          var e = RE.rgb * RE.w;
          if (vr < u32(RB.w)) { let x = VE[u32(RC.w) + vr]; e = x.rgb * x.w; }
          if (RF.z > 0.5) { e = e * re.rgb; }
          regEm = e;
        }
      }
      // THE WEAR, laid over the body (not a region's face): grime where the mask's R is above 1 - amount and in the crevices
      // (the material's occlusion and the ambient occlusion here), stains tinting, scratches and chips at the edges (where the
      // surface bends: the curvature from the same screen derivatives as the specular anti-aliasing) showing bare metal
      if (wearOn && reg == 0u) {
        var amt = M.w0.x;
        if (M.w6.x > 0.5) { amt = amt * VE[u32(M.w5.w) + min(i.variant, u32(M.w6.x) - 1u)].x; }   // by the object's variant
        if (M.w6.y > 0.5) {                                     // along a line in the world (wear.along): from A's amount to B's
          let gA = VE[u32(M.w5.w + M.w6.x)]; let gB = VE[u32(M.w5.w + M.w6.x) + 1u];
          let ab = gB.xyz - gA.xyz;
          let t = clamp(dot(i.w + (F.org.xyz - gA.xyz), ab) / max(dot(ab, ab), 1e-6), 0.0, 1.0);
          amt = amt * mix(gA.w, gB.w, t);
        }
        let aoW = select(1.0, textureSampleLevel(aoT, smp, i.pos.xy * F.screen.zw, 0.0).r, F.ao.w > 0.5);
        let cav = clamp((1.0 - ao * aoW) * 1.5, 0.0, 1.0) * M.w5.x;
        let cover = 1.0 - amt;
        let g = clamp(smoothstep(cover - 0.4, cover + 0.4, wL.r) * M.w1.w + cav * amt, 0.0, 1.0);
        base = mix(base, M.w1.rgb, g * 0.65);
        rough = mix(rough, M.w4.x, g); metal = metal * (1.0 - 0.6 * g);
        // stains, and corrosion in the crevices (the seams, round the rivets: the same occlusion as the cavity grime)
        let stn = clamp(max(smoothstep(0.05, 0.6, wL.b), cav) * M.w2.w * amt, 0.0, 1.0);
        base = mix(base, M.w2.rgb, stn * 0.75);                   // (laid on, as a rust or water stain is: a multiply only darkened)
        var scr = smoothstep(0.35, 0.7, wS.g) * M.w3.w * clamp(amt * 1.5, 0.0, 1.0);
        // SCUFFS low on a wall (wear.scuffs, under wear.scuff_height in world y): more scrapes, and scuff marks of dirt
        if (M.w6.w > 0.0) {
          let low = M.w6.w * amt * (1.0 - smoothstep(M.w6.z - 0.3, M.w6.z + 0.3, i.w.y + F.org.y));
          scr = max(scr, smoothstep(0.15, 0.5, wS.g) * low);
          base = mix(base, M.w1.rgb, smoothstep(0.45, 0.75, wS.a) * low * 0.6);
        }
        let curv = sqrt(dot(dn1, dn1) + dot(dn2, dn2)) * inverseSqrt(max(dot(dp1, dp1) + dot(dp2, dp2), 1e-12));
        let edge = smoothstep(2.0, 20.0, curv) * M.w5.y * amt;
        let chip = select(0.0, step(1.0 - edge, wS.a), edge > 0.0);
        let bare = max(scr, chip);
        base = mix(base, M.w3.rgb, bare); rough = mix(rough, M.w4.y, bare); metal = mix(metal, M.w4.z, bare);
      }
      rough = clamp(rough, 0.05, 1.0);
      // ...widens the roughness by it (Kaplanyan, Hill, Patney & Lefohn 2016): a gilt title, a brass edge or a
      // bumpy glaze stops sparkling at a distance; a surface seen close and flat keeps its own roughness
      if (F.aa.x > 0.5) { rough = clamp(sqrt(sqrt(rough * rough * rough * rough + min(2.0 * nVar, 0.18))), 0.05, 1.0); }
      let diffC = base * (1.0 - metal);
      let f0 = mix(vec3<f32>(0.04), base, metal);
      // sheen: set (.bmat "sheen") it is a lobe per light and the ambient rim; unset (-1) only the
      // ambient rim the simple model always had, and none on a metal (its reflection is below)
      // SIMPLE SHADING (F.sky.w 0, the graphics settings' Low): no sheen lobe, no clearcoat, the old ambient
      let full = F.sky.w > 0.5;
      let sheenSet = shY >= 0.0 && full;
      let sheenAmt = select(select(1.0, 1.0 - metal, full), shY, sheenSet);
      let sheenTint = mix(vec3<f32>(1.0), base, shT);
      let sheenC = select(vec3<f32>(0.0), sheenTint * sheenAmt, sheenSet);
      let sheenR = mix(0.3, 0.7, rough);
      let cc = select(0.0, ccV, full); let ccR = clamp(M.extra2.x, 0.03, 1.0);
      // (i.w is relative to F.org: ▸ Far from the origin)
      let eyeR = F.eye.xyz - F.org.xyz;
      let toEye = eyeR - i.w;
      let v = normalize(toEye);
      let depth = dot(i.w - eyeR, F.fwd.xyz);
      var col = vec3<f32>(0.0);
      var fill = vec3<f32>(0.0);
      var lit = vec3<f32>(0.0);       // the light arriving here, direction-less: what the room around it is lit by
      if (F.sunDir.w > 0.5) {
        let l = normalize(F.sunDir.xyz);
        var sh = 1.0;
        if (F.sunCol.w > 0.5) { sh = sunShadowAt(i.w, ng, depth); }
        col += shade(n, ng, v, l, diffC, rough, f0, sheenC, sheenR, cc, ccR) * F.sunCol.rgb * sh;
        lit += F.sunCol.rgb * sh;
      }
      // THE CLUSTER: only the lights whose reach touches this froxel
      let tx = u32(clamp(i.pos.x * F.screen.z * ${CL_X}.0, 0.0, ${CL_X - 1}.0));
      let ty = u32(clamp(i.pos.y * F.screen.w * ${CL_Y}.0, 0.0, ${CL_Y - 1}.0));
      let tz = u32(clamp(log(max(depth, 1e-4) / F.clus.y) / F.clus.w * ${CL_Z}.0, 0.0, ${CL_Z - 1}.0));
      let ci = (tz * ${CL_Y}u + ty) * ${CL_X}u + tx;
      let cnt = min(clusters[ci * ${CL_STRIDE}u], ${CL_STRIDE - 1}u);
      for (var k = 0u; k < cnt; k++) {
        let L = lights[clusters[ci * ${CL_STRIDE}u + 1u + k]];
        let toL = (L.posRange.xyz - F.org.xyz) - i.w;
        let d = length(toL);
        let r = L.posRange.w;
        if (d >= r) { continue; }
        let l = toL / max(d, 1e-4);
        let x = d / r;
        let win = clamp(1.0 - x * x * x * x, 0.0, 1.0);
        var att = win * win / (1.0 + d * d);
        if (L.color.w > 1.5) {                                  // a spot's cone
          let cd = dot(-l, normalize(L.dir.xyz));
          att = att * smoothstep(L.dir.w, L.misc.x, cd);
        }
        if (att <= 0.0) { continue; }
        var sh = 1.0;
        let slot = i32(L.misc.y);
        if (slot >= 0) {
          sh = cubeShadowAt(slot, -toL, ng, gn, r);
          if (F.shd2.x > 0.0) { sh = mix(1.0, sh, smoothstep(0.0, F.shd2.x, dot(gn, l))); }   // terminator fade
        }
        let rad = L.color.rgb * att;
        col += shade(n, ng, v, l, diffC, rough, f0, sheenC, sheenR, cc, ccR) * rad * sh;
        fill += rad * L.misc.z;                                 // bounce: direction-less, unshadowed
        lit += rad;
      }
      // AMBIENT OCCLUSION (2026-11-28, docs/lighting.md ▸ Ambient occlusion): the ambient and the bounce fill
      // are occluded (a book in its bay, a shelf's underside), never the lamps, never below the room's floor
      let aoS = select(1.0, textureSampleLevel(aoT, smp, i.pos.xy * F.screen.zw, 0.0).r, F.ao.w > 0.5);
      let hemi = occA(mix(F.ambGround.rgb, F.ambSky.rgb, n.y * 0.5 + 0.5), aoS);
      let fillO = fill * aoS;
      // THE AMBIENT'S REFLECTION (2026-11-28). There is no environment map, so the ambient's two
      // colours stand in for one, looked up ALONG THE REFLECTION (an upturned face of brass catches
      // the bright sky colour, a downturned one the floor's), blurred toward their mean as the
      // surface roughens, and scaled by the split-sum's DFG: a metal reads as polished metal (bright
      // at the top and the grazing edges, as the HUD's brass is drawn) instead of a dim diffuse.
      let nv = max(dot(n, v), 1e-3);
      let rv = reflect(-v, n);
      // ...and, for a metal, the lamps' light on the room around it, which it mirrors: a share of the
      // light arriving here stands in for the lit walls and shelves (a dielectric's dim reflection of
      // them would only grey its colour, so it keeps the ambient alone)
      let envS = occA(mix(mix(F.ambGround.rgb, F.ambSky.rgb, rv.y * 0.5 + 0.5), (F.ambGround.rgb + F.ambSky.rgb) * 0.5, rough * rough), aoS) + fillO + lit * (0.3 * metal);
      // a dielectric keeps the ambient specular it always had (its colours stay as authored); the
      // reflection model above comes in with metalness
      var specA = f0 * mix(0.25, 0.9, metal) * (hemi + fillO);             // the ambient as it was (simple)
      if (full) { specA = mix(f0 * 0.25 * (hemi + fillO), envS * envBRDF(f0, rough, nv), metal); }
      col += (diffC * (hemi + fillO) + specA) * ao;
      if (cc > 0.0) {
        let rc = reflect(-v, ng);
        let envC = occA(mix(mix(F.ambGround.rgb, F.ambSky.rgb, rc.y * 0.5 + 0.5), (F.ambGround.rgb + F.ambSky.rgb) * 0.5, ccR * ccR), aoS) + fillO;
        col += envC * envBRDF(vec3<f32>(0.04), ccR, max(dot(ng, v), 1e-3)) * cc * ao;
      }
      // the rim: the simple model's soft sheen, following the ambient (the sheen's own share when set)
      let rim = pow(oneLess(nv), 3.0);
      col += select(base * sheenAmt, sheenC, sheenSet) * rim * (hemi + fillO) * 0.6 * ao;
      var em = M.emissive.rgb * M.emissive.w;
      // a variant with its own emissive colour (a band that glows on this prop and not on that)
      if (i.variant < u32(M.layers.w)) { let ve = VE[i.variant]; em = ve.rgb * ve.w; }
      if (M.flags.w > 0.5) { em = em * sEmis.rgb; }
      // paper-light: a window pane's glow follows the sky (.bmat "emissive_sky", 0..1)
      em = em * mix(vec3<f32>(1.0), F.sky.rgb, M.extra.x);
      if (reg > 0u) { em = regEm; }                             // a region glows as its own material does
      let fd = max(length(toEye) - F.clus.x, 0.0);
      let fogT = 1.0 - exp(-F.fog.w * fd);
      // GLASS (2026-11-28, docs/lighting.md ▸ Glass): a material's opacity under 1 draws in the blended
      // pass, premultiplied: its lit surface at its opacity, more opaque at a grazing angle (Fresnel), and
      // its glow at full strength (a glowing pane still glows). Opaque materials: alpha 1, as before.
      let op = M.extra2.y;
      let fr = 0.04 + 0.96 * pow(oneLess(nv), 5.0);
      let a = select(1.0, clamp(op + (1.0 - op) * fr, 0.0, 1.0), op < 0.999);
      let lit_f = mix(col, F.fog.rgb, fogT);
      // LIGHT SHAFTS are added after this pass, from the depth buffer (WGSL_SHAFT_MARCH below)
      return vec4<f32>(lit_f * a + em * (1.0 - fogT), a);
    }`;
  // the SKINNED twin of the mesh shader: the same lighting, the vertex skinned first
  const WGSL_MESH_SKIN = (() => {
    let w = WGSL_MESH;
    const swap = (a, b) => { if (!w.includes(a)) throw new Error('WGSL_MESH_SKIN: no ' + a); w = w.replace(a, b); };
    swap('@location(0) aPos: vec3<f32>, @location(1) aNrm: vec3<f32>,', '@location(0) bPos: vec3<f32>, @location(1) bNrm: vec3<f32>,');
    swap('@location(7) iExtra: f32) -> VOut {',
         '@location(7) iExtra: f32,\n                  @location(8) aJ: vec4<u32>, @location(9) aW: vec4<f32>) -> VOut {');
    swap('/*SKIN_VS*/', 'let sm = skinMat(u32(iExtra), aJ, aW);\n      let aPos = (sm * vec4<f32>(bPos, 1.0)).xyz;\n' +
                     '      let aNrm = normalize((sm * vec4<f32>(bNrm, 0.0)).xyz);');
    swap('    struct VOut {', '    @group(3) @binding(0) var<storage, read> PAL: array<mat4x4<f32>>;\n' + WGSL_SKIN_FN + '\n    struct VOut {');
    return w;
  })();

  // ---- PARTICLES (2026-11-25, docs/atmosphere.md) ----------------------------------------
  // A pool of POOL slots. Each emitter owns a stable RING of them ([base, base + max)); a
  // frame's spawn re-initialises the next `spawn` slots after the ring's cursor. One compute
  // pass spawns and integrates every slot; one instanced draw billboards the live ones.
  const POOL = 32768, EMITTERS = 256, EM_F32 = 36;
  const WGSL_PSTRUCT = /* wgsl */`
    struct Particle { pos: vec4<f32>, vel: vec4<f32>, misc: vec4<f32> };  // pos.w age, vel.w life, misc.x alive
    struct Emitter { d: array<vec4<f32>, 9> };
    // d[0] pos.xyz, spawn | d[1] quat | d[2] life, speed, spread, gravity | d[3] drag, turb, size, size_end
    // d[4] col.rgb, alpha | d[5] col_end.rgb, alpha_end | d[6] shape, extent, blend, lit
    // d[7] max, emissive, on, base | d[8] cursor, stamp, _, _
    struct PU { dt: f32, time: f32, frame: f32, pad: f32 };`;
  const WGSL_PSIM = WGSL_PSTRUCT + /* wgsl */`
    @group(0) @binding(0) var<uniform> U: PU;
    @group(0) @binding(1) var<storage, read_write> parts: array<Particle>;
    @group(0) @binding(2) var<storage, read> ems: array<Emitter>;
    @group(0) @binding(3) var<storage, read> owner: array<u32>;
    fn hash(x: u32) -> u32 { var h = x * 747796405u + 2891336453u; h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u; return (h >> 22u) ^ h; }
    fn rnd(s: ptr<function, u32>) -> f32 { *s = hash(*s); return f32(*s & 0xffffffu) / 16777216.0; }
    fn qrot(q: vec4<f32>, v: vec3<f32>) -> vec3<f32> { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
    // a cheap curling drift: three phase-shifted sines of position and time
    fn curl(p: vec3<f32>, t: f32) -> vec3<f32> {
      return vec3<f32>(sin(p.y * 1.7 + t * 0.9) + sin(p.z * 2.3 - t * 0.6),
                       sin(p.z * 1.3 + t * 0.7) * 0.6 + 0.4 * sin(p.x * 2.1 + t),
                       sin(p.x * 1.9 - t * 0.8) + sin(p.y * 1.1 + t * 0.5)) * 0.5;
    }
    @compute @workgroup_size(64) fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
      let i = gid.x;
      if (i >= ${POOL}u) { return; }
      let o = owner[i];
      if (o == 0xffffffffu) { return; }
      let E = ems[o].d;
      var p = parts[i];
      let maxp = u32(E[7].x); let base = u32(E[7].w); let cursor = u32(E[8].x); let spawn = u32(E[0].w);
      let local = i - base;
      let d = (local + maxp - (cursor % maxp)) % maxp;
      if (E[7].z > -0.5 && d < spawn) {
        var s = hash(i * 9781u + u32(U.frame) * 6271u + 17u);
        var lp = vec3<f32>(0.0);
        let shape = E[6].x; let ext = E[6].y;
        if (shape > 1.5) { lp = (vec3<f32>(rnd(&s), rnd(&s), rnd(&s)) * 2.0 - 1.0) * ext; }
        else if (shape > 0.5) {
          let z = rnd(&s) * 2.0 - 1.0; let a = rnd(&s) * 6.2831853; let r = pow(rnd(&s), 0.3333) * ext;
          lp = vec3<f32>(sqrt(1.0 - z * z) * cos(a), z, sqrt(1.0 - z * z) * sin(a)) * r;
        }
        // a direction inside the cone of half-angle "spread" around the object +Y
        let ct = mix(1.0, cos(E[2].z), rnd(&s)); let st = sqrt(max(0.0, 1.0 - ct * ct)); let ph = rnd(&s) * 6.2831853;
        let dir = vec3<f32>(st * cos(ph), ct, st * sin(ph));
        p.pos = vec4<f32>(E[0].xyz + qrot(E[1], lp), 0.0);
        p.vel = vec4<f32>(qrot(E[1], dir) * E[2].y * (0.8 + 0.4 * rnd(&s)), E[2].x * (0.8 + 0.4 * rnd(&s)));
        p.misc = vec4<f32>(1.0, rnd(&s), 0.0, 0.0);
        parts[i] = p;
        return;
      }
      if (p.misc.x < 0.5) { return; }
      p.pos.w += U.dt;
      if (p.pos.w >= p.vel.w) { p.misc.x = 0.0; parts[i] = p; return; }
      var v = p.vel.xyz;
      v.y += E[2].w * U.dt;
      v *= exp(-E[3].x * U.dt);
      v += curl(p.pos.xyz * 1.3 + p.misc.y * 10.0, U.time + p.misc.y * 7.0) * E[3].y * U.dt * 3.0;
      p.vel = vec4<f32>(v, p.vel.w);
      p.pos = vec4<f32>(p.pos.xyz + v * U.dt, p.pos.w);
      parts[i] = p;
    }`;
  const WGSL_PDRAW = (blend) => WGSL_COMMON + FRAME_STRUCT + WGSL_PSTRUCT + /* wgsl */`
    @group(0) @binding(0) var<uniform> F: Frame;
    @group(0) @binding(1) var<storage, read> lights: array<Light>;
    @group(0) @binding(2) var<storage, read> clusters: array<u32>;
    @group(0) @binding(3) var sunShadow: texture_depth_2d_array;
    @group(0) @binding(4) var cubeShadow: texture_depth_cube_array;
    @group(0) @binding(5) var cmp: sampler_comparison;
    @group(1) @binding(0) var<storage, read> parts: array<Particle>;
    @group(1) @binding(1) var<storage, read> ems: array<Emitter>;
    @group(1) @binding(2) var<storage, read> owner: array<u32>;
    @group(2) @binding(0) var depthMS: texture_depth_multisampled_2d;
    @group(2) @binding(1) var<uniform> SH: SHU;
    @group(2) @binding(2) var glassD: texture_depth_multisampled_2d;   // the nearest glass pane (▸ Glass)
    @group(2) @binding(3) var<uniform> PM: vec4<f32>;                 // x: 0 all, 1 behind the glass only, 2 the rest
    // soft: x the billboard's depth along the view, y how deep it fades into what is behind it
    struct VOut { @builtin(position) pos: vec4<f32>, @location(0) uv: vec2<f32>, @location(1) col: vec4<f32>,
                  @location(2) soft: vec2<f32> };
    ` + WGSL_SHAFT_HEAD + SUN_VIS + /* wgsl */`
    @vertex fn vs(@builtin(vertex_index) vi: u32, @builtin(instance_index) ii: u32) -> VOut {
      var o: VOut;
      o.pos = vec4<f32>(0.0, 0.0, -2.0, 1.0);
      let ow = owner[ii];
      if (ow == 0xffffffffu) { return o; }
      let p = parts[ii];
      let E = ems[ow].d;
      if (p.misc.x < 0.5 || E[6].z != ${blend}.0) { return o; }
      let t = clamp(p.pos.w / max(p.vel.w, 1e-3), 0.0, 1.0);
      var corners = array<vec2<f32>, 6>(vec2(-1.0,-1.0), vec2(1.0,-1.0), vec2(-1.0,1.0), vec2(-1.0,1.0), vec2(1.0,-1.0), vec2(1.0,1.0));
      let k = corners[vi];
      let size = mix(E[3].z, E[3].w, t) * 0.5;
      let lw = (F.right.xyz * k.x + F.up.xyz * k.y) * size;
      let w = p.pos.xyz + lw;
      o.pos = F.vpo * vec4<f32>((p.pos.xyz - F.org.xyz) + lw, 1.0);
      o.uv = k;
      var c = pow(max(mix(E[4].rgb, E[5].rgb, t), vec3<f32>(0.0)), vec3<f32>(2.2));
      let a = mix(E[4].w, E[5].w, t);
      if (E[6].w > 0.5) {
        // LIT: what reaches this point — the sky, the sun (shadowed: dust shows in a beam), the
        // froxel's lights — and a forward-scattering boost looking toward the sun
        let depth = dot(p.pos.xyz - F.eye.xyz, F.fwd.xyz);
        var light = (F.ambSky.rgb + F.ambGround.rgb) * 0.5;
        if (F.sunDir.w > 0.5) {
          var vis = 1.0;
          if (F.sunCol.w > 0.5) { vis = sunVis(p.pos.xyz, depth); }
          let fwdScatter = 1.0 + 2.0 * pow(max(dot(normalize(p.pos.xyz - F.eye.xyz), -normalize(F.sunDir.xyz)), 0.0), 6.0);
          light += F.sunCol.rgb * vis * (0.6 + F.atmo.x) * fwdScatter;
        }
        let ndc = o.pos.xy / max(o.pos.w, 1e-4);
        let tx = u32(clamp((ndc.x * 0.5 + 0.5) * ${CL_X}.0, 0.0, ${CL_X - 1}.0));
        let ty = u32(clamp((0.5 - ndc.y * 0.5) * ${CL_Y}.0, 0.0, ${CL_Y - 1}.0));
        let tz = u32(clamp(log(max(depth, 1e-4) / F.clus.y) / F.clus.w * ${CL_Z}.0, 0.0, ${CL_Z - 1}.0));
        let ci = (tz * ${CL_Y}u + ty) * ${CL_X}u + tx;
        let cnt = min(clusters[ci * ${CL_STRIDE}u], 16u);
        for (var j = 0u; j < cnt; j++) {
          let L = lights[clusters[ci * ${CL_STRIDE}u + 1u + j]];
          let dd = length(L.posRange.xyz - p.pos.xyz);
          let x = dd / L.posRange.w;
          let win = clamp(1.0 - x * x * x * x, 0.0, 1.0);
          light += L.color.rgb * win * win / (1.0 + dd * dd);
        }
        c *= light;
      }
      c += pow(max(mix(E[4].rgb, E[5].rgb, t), vec3<f32>(0.0)), vec3<f32>(2.2)) * E[7].y;
      let fd = max(length(p.pos.xyz - F.eye.xyz) - F.clus.x, 0.0);
      let fogT = 1.0 - exp(-F.fog.w * fd);
      c = mix(c, F.fog.rgb * select(1.0, 0.0, ${blend}.0 > 0.5), fogT);
      // NEAR THE EYE (2026-11-28): a mote a hand's length from the camera is a 40-100 px blob
      // over whatever the player looks at (a held item). Particles fade out as they near
      // the eye: gone within 0.25 m (plus their size), whole from 0.6 m (plus twice their size).
      let eyeD = length(p.pos.xyz - F.eye.xyz);
      let near = smoothstep(0.25 + size * 2.0, 0.6 + size * 4.0, eyeD);
      o.col = vec4<f32>(c, a * near);
      o.soft = vec2<f32>(dot(w - F.eye.xyz, F.fwd.xyz), max(size, 0.02));
      return o;
    }
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let r = length(i.uv);
      var a = i.col.a * (1.0 - smoothstep(0.35, 1.0, r));
      if (a <= 0.002) { discard; }
      // SOFT PARTICLES (2026-11-26): a billboard fades out over its own half-size as it nears the
      // surface behind it, so smoke and dust meet a floor or a ledge without a hard line
      let px = vec2<i32>(i.pos.xy);
      // GLASS (2026-11-28): drawn in two halves around the glass, the half behind the nearest pane first
      if (PM.x > 0.5) {
        let behindGlass = i.pos.z > textureLoad(glassD, px, 0);
        if ((PM.x < 1.5) != behindGlass) { discard; }
      }
      let z = textureLoad(depthMS, px, 0);
      if (z < 1.0) {
        let behind = dot(worldAt(px, z) - F.eye.xyz, F.fwd.xyz) - i.soft.x;
        a *= clamp(behind / i.soft.y, 0.0, 1.0);
        if (a <= 0.002) { discard; }
      }
      return vec4<f32>(i.col.rgb * a, ${blend === 1 ? '0.0' : 'a'});
    }`;

  // ---- DECALS (2026-11-25) ---------------------------------------------------------------
  // A box per decal, drawn after the opaque pass with no depth attachment: each pixel the box
  // covers reads the scene's depth there, rebuilds the world point, and paints it if it falls
  // inside the box. Projection is along the object's -Y; the material supplies the art.
  const WGSL_DECAL = (mode) => WGSL_COMMON + FRAME_STRUCT + /* wgsl */`
    @group(0) @binding(0) var<uniform> F: Frame;
    @group(0) @binding(1) var<storage, read> lights: array<Light>;
    @group(0) @binding(2) var<storage, read> clusters: array<u32>;
    @group(0) @binding(3) var sunShadow: texture_depth_2d_array;
    @group(0) @binding(4) var cubeShadow: texture_depth_cube_array;
    @group(0) @binding(5) var cmp: sampler_comparison;
    struct Mat { base: vec4<f32>, emissive: vec4<f32>, params: vec4<f32>, uv: vec4<f32>, flags: vec4<f32> };
    @group(1) @binding(0) var<uniform> M: Mat;
    @group(1) @binding(1) var tBase: texture_2d_array<f32>;
    @group(1) @binding(5) var smp: sampler;
    struct Decal { a: vec4<f32>, q: vec4<f32>, b: vec4<f32>, c: vec4<f32>, t: vec4<f32> };   // pos+opacity, quat, size+mode, variant+fade, tint
    struct DU { inv: mat4x4<f32> };
    @group(2) @binding(0) var<storage, read> decals: array<Decal>;
    @group(2) @binding(1) var depthMS: texture_depth_multisampled_2d;
    @group(2) @binding(2) var<uniform> D: DU;
    ` + SUN_VIS + /* wgsl */`
    struct VOut { @builtin(position) pos: vec4<f32>, @location(0) @interpolate(flat) id: u32 };
    @vertex fn vs(@builtin(vertex_index) vi: u32, @builtin(instance_index) ii: u32) -> VOut {
      // 36 vertices of a unit box, from the index
      var tri = array<u32, 36>(0u,2u,1u, 0u,3u,2u, 4u,5u,6u, 4u,6u,7u, 0u,1u,5u, 0u,5u,4u,
                               3u,6u,2u, 3u,7u,6u, 0u,4u,7u, 0u,7u,3u, 1u,2u,6u, 1u,6u,5u);
      let c = tri[vi];
      let corner = vec3<f32>(select(-0.5, 0.5, ((c & 1u) ^ ((c & 2u) >> 1u)) != 0u), select(-0.5, 0.5, (c & 2u) != 0u),
                             select(-0.5, 0.5, (c & 4u) != 0u));
      let d = decals[ii];
      var o: VOut; o.pos = F.vpo * vec4<f32>((d.a.xyz - F.org.xyz) + qrot(d.q, corner * d.b.xyz), 1.0); o.id = ii;
      return o;
    }
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let d = decals[i.id];
      let px = vec2<i32>(i.pos.xy);
      let z = textureLoad(depthMS, px, 0);
      let ndc = vec4<f32>(i.pos.x * F.screen.z * 2.0 - 1.0, 1.0 - i.pos.y * F.screen.w * 2.0, z, 1.0);
      let h = D.inv * ndc;
      let wp = h.xyz / h.w;
      let n = normalize(cross(dpdy(wp), dpdx(wp)));
      let iq = vec4<f32>(-d.q.xyz, d.q.w);
      let lp = qrot(iq, wp - d.a.xyz) / d.b.xyz;
      let uv = vec2<f32>(lp.x + 0.5, lp.z + 0.5) * M.uv.xy;
      let layer = i32(min(u32(d.c.x), u32(max(M.uv.z, 1.0)) - 1u));
      let tex = textureSample(tBase, smp, uv, layer);
      if (any(abs(lp) > vec3<f32>(0.5)) || z >= 1.0) { discard; }
      let up = qrot(d.q, vec3<f32>(0.0, 1.0, 0.0));
      let facing = abs(dot(n, up));
      let th = 1.0 - d.c.y;
      let fadeA = smoothstep(th - 0.1, th + 0.1, facing);
      let fadeY = 1.0 - smoothstep(0.35, 0.5, abs(lp.y));
      // no base map: a soft round mark (so a decal needs no art to be a smudge of soot)
      let disc = 1.0 - smoothstep(0.25, 0.5, length(lp.xz));
      let art = select(vec4<f32>(1.0, 1.0, 1.0, disc), tex, M.flags.x > 0.5);
      let albedo = M.base.rgb * art.rgb * pow(max(d.t.rgb, vec3<f32>(0.0)), vec3<f32>(2.2));
      let a = art.a * d.a.w * fadeA * fadeY;
      ${mode === 0 ? `
      // MULTIPLY: soot, water, stains — darkens what is there, keeps its lighting
      return vec4<f32>(mix(vec3<f32>(1.0), albedo, a), 1.0);` : `
      // LIT PAINT: dust, chalk, colour — lit like the surface it lies on
      var nn = n;
      if (dot(nn, F.eye.xyz - wp) < 0.0) { nn = -nn; }
      let depth = dot(wp - F.eye.xyz, F.fwd.xyz);
      var light = mix(F.ambGround.rgb, F.ambSky.rgb, nn.y * 0.5 + 0.5);
      if (F.sunDir.w > 0.5) {
        var vis = 1.0;
        if (F.sunCol.w > 0.5) { vis = sunVis(wp + nn * 0.02, depth); }
        light += F.sunCol.rgb * vis * clamp((dot(nn, normalize(F.sunDir.xyz)) + 0.3) / 1.3, 0.0, 1.0);
      }
      let tx = u32(clamp(i.pos.x * F.screen.z * ${CL_X}.0, 0.0, ${CL_X - 1}.0));
      let ty = u32(clamp(i.pos.y * F.screen.w * ${CL_Y}.0, 0.0, ${CL_Y - 1}.0));
      let tz = u32(clamp(log(max(depth, 1e-4) / F.clus.y) / F.clus.w * ${CL_Z}.0, 0.0, ${CL_Z - 1}.0));
      let ci = (tz * ${CL_Y}u + ty) * ${CL_X}u + tx;
      let cnt = min(clusters[ci * ${CL_STRIDE}u], ${CL_STRIDE - 1}u);
      for (var j = 0u; j < cnt; j++) {
        let L = lights[clusters[ci * ${CL_STRIDE}u + 1u + j]];
        let toL = L.posRange.xyz - wp; let dd = length(toL); let x = dd / L.posRange.w;
        let win = clamp(1.0 - x * x * x * x, 0.0, 1.0);
        light += L.color.rgb * win * win / (1.0 + dd * dd) * clamp((dot(nn, toL / max(dd, 1e-4)) + 0.3) / 1.3, 0.0, 1.0);
      }
      var c = albedo * light;
      let fd = max(length(F.eye.xyz - wp) - F.clus.x, 0.0);
      c = mix(c, F.fog.rgb, 1.0 - exp(-F.fog.w * fd));
      return vec4<f32>(c * a, a);`}
    }`;

  const WGSL_SKY = /* wgsl */`
    struct SkyU { inv: mat4x4<f32>, eye: vec4<f32>, tint: vec4<f32> };
    @group(0) @binding(0) var<uniform> U: SkyU;
    @group(0) @binding(1) var tex: texture_2d<f32>;
    @group(0) @binding(2) var smp: sampler;
    struct VOut { @builtin(position) pos: vec4<f32>, @location(0) ndc: vec2<f32> };
    @vertex fn vs(@builtin(vertex_index) vi: u32) -> VOut {
      var p = array<vec2<f32>, 3>(vec2(-1.0,-1.0), vec2(3.0,-1.0), vec2(-1.0,3.0));
      var o: VOut; o.pos = vec4<f32>(p[vi], 1.0, 1.0); o.ndc = p[vi];
      return o;
    }
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let w = U.inv * vec4<f32>(i.ndc, 0.5, 1.0);
      let d = normalize(w.xyz / w.w - U.eye.xyz);
      let u = atan2(d.x, -d.z) * 0.15915494 + 0.5;
      let v = acos(clamp(d.y, -1.0, 1.0)) * 0.31830989;
      let c = textureSampleLevel(tex, smp, vec2<f32>(u, v), 0.0).rgb * U.tint.rgb;
      return vec4<f32>(pow(c, vec3<f32>(2.2)), 1.0);
    }`;
  const WGSL_POST_VS = /* wgsl */`
    struct VOut { @builtin(position) pos: vec4<f32>, @location(0) uv: vec2<f32> };
    @vertex fn vs(@builtin(vertex_index) vi: u32) -> VOut {
      var p = array<vec2<f32>, 3>(vec2(-1.0,-1.0), vec2(3.0,-1.0), vec2(-1.0,3.0));
      var o: VOut; o.pos = vec4<f32>(p[vi], 0.0, 1.0);
      o.uv = vec2<f32>(p[vi].x * 0.5 + 0.5, 1.0 - (p[vi].y * 0.5 + 0.5));
      return o;
    }`;
  // HDR bright pass: what is brighter than white blooms (a flame, an emissive rune)
  const WGSL_BRIGHT = WGSL_POST_VS + /* wgsl */`
    @group(0) @binding(0) var tex: texture_2d<f32>;
    @group(0) @binding(1) var smp: sampler;
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let c = textureSample(tex, smp, i.uv).rgb;
      // an infinite or NaN pixel does not bloom: min() below would make it 16 and the blur a white disc. By its bits
      // (the exponent all ones), as a compiler may take c != c to be false
      if (any((bitcast<vec3<u32>>(c) & vec3<u32>(0x7f800000u)) == vec3<u32>(0x7f800000u))) { return vec4<f32>(0.0, 0.0, 0.0, 1.0); }
      let l = max(max(c.r, c.g), c.b);
      let k = max(l - 0.9, 0.0) / max(l, 1e-4);
      return vec4<f32>(min(c * k, vec3<f32>(16.0)), 1.0);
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
  // exposure, a filmic shoulder (ACES fit), sRGB out
  const WGSL_COMPOSITE = WGSL_POST_VS + /* wgsl */`
    // shim: count, time (s), aspect (w / h); sh[k]: centre (uv), radius and strength (both as a
    // share of the screen's height); sp: each one's speed (HEAT SHIMMER, render_fx.inc)
    struct CU { exposure: vec4<f32>, shim: vec4<f32>, sh: array<vec4<f32>, 8>, sp: array<vec4<f32>, 2>, g: GR };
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
    @group(0) @binding(3) var<uniform> C: CU;
    @group(0) @binding(4) var<storage, read> AE: array<f32, 4>;   // auto-exposure (rhi_webgpu.js; 1 when off)
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      // HEAT SHIMMER: inside each circle the picture wavers, most at its heart and nothing at its
      // edge; the ripples are in the circle's own frame, so they keep their size with distance,
      // and they climb (heat rises)
      var uv = i.uv;
      let ns = min(i32(C.shim.x), 8);
      for (var k = 0; k < ns; k++) {
        let s = C.sh[k];
        let d = vec2<f32>((i.uv.x - s.x) * C.shim.z, i.uv.y - s.y) / max(s.z, 1e-5);
        let r2 = dot(d, d);
        if (r2 >= 1.0) { continue; }
        let f = (1.0 - r2) * (1.0 - r2) * s.w;
        let ph = C.shim.y * C.sp[k / 4][k % 4] * 6.2831853;
        uv += vec2<f32>(sin(d.y * 11.0 + ph * 1.3 + f32(k)) / C.shim.z, sin(d.x * 7.0 + d.y * 9.0 + ph)) * f;
      }
      let ex = C.exposure.x * AE[0] * C.g.a.y;
      var c = (textureSample(scene, smp, uv).rgb + textureSample(bloom, smp, i.uv).rgb * 0.8) * ex;
      // the ghost: a fainter second image, offset (two turns on one page)
      if (C.g.a.w > 0.0) {                   // the ghost's second sample, only when there is one
        let gc = textureSample(scene, smp, uv + C.g.gh.xy).rgb * ex;
        c = mix(c, gc, 0.35 * C.g.a.w);
      }
      c = c * C.g.tint.rgb;
      c = clamp((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14), vec3<f32>(0.0), vec3<f32>(1.0));
      c = gradeSat(c, C.g.a.x) * gradeEdge(i.uv, C.g.a.z);
      return vec4<f32>(pow(c, vec3<f32>(1.0 / 2.2)), 1.0);
    }`;

  // ---- LIGHT SHAFTS (2026-11-26: their own passes) ---------------------------------------
  // The directional light seen in the air between the eye and each surface, where its cascades
  // say it reaches: the beam through a window at dusk. Until 2026-11-26 the mesh shader marched
  // it per pixel with an interleaved-gradient jitter and nothing filtered the result, so the
  // jitter showed as a fine grid on every sunlit surface (docs/status.md ▸ Big rooms ▸ Open).
  // Now: (1) a HALF-RESOLUTION march from the scene's depth, jittered by a 4×4 Bayer matrix, so
  // every 4×4 block of half pixels holds all 16 sub-step offsets; (2) a full-resolution
  // composite that averages the 4×4 block around each pixel, weighted by how near each sample's
  // distance is to the pixel's own (a shaft never bleeds across a silhouette), and adds it to
  // the scene. The 16 offsets average out, so the grid is gone; and a quarter of the pixels are
  // marched. Sky pixels get none, as before (the mesh shader never ran on them).
  const WGSL_SHAFT_HEAD = /* wgsl */`
    // size: full w h, half w h; beams: the lights (indices into the light list) whose cone shows
    // in the air (SpotLight.beam), nbeam.x how many
    // invO, eyeO: the same, relative to F.org (▸ Far from the origin): the ambient occlusion's world points
    struct SHU { inv: mat4x4<f32>, eye: vec4<f32>, size: vec4<f32>, beams: array<vec4<u32>, 2>, nbeam: vec4<f32>,
                 invO: mat4x4<f32>, eyeO: vec4<f32> };
    fn worldAt(px: vec2<i32>, z: f32) -> vec3<f32> {
      let ndc = vec4<f32>((f32(px.x) + 0.5) / SH.size.x * 2.0 - 1.0, 1.0 - (f32(px.y) + 0.5) / SH.size.y * 2.0, z, 1.0);
      let h = SH.inv * ndc;
      return h.xyz / h.w;
    }
    // the same point relative to F.org, so it stays exact far from the origin: vp's inverse holds the eye's kilometres,
    // and in float32 its points come back rounded to millimetres, a step that stood in the occlusion as vertical bands
    fn relAt(px: vec2<i32>, z: f32) -> vec3<f32> {
      let ndc = vec4<f32>((f32(px.x) + 0.5) / SH.size.x * 2.0 - 1.0, 1.0 - (f32(px.y) + 0.5) / SH.size.y * 2.0, z, 1.0);
      let h = SH.invO * ndc;
      return h.xyz / h.w;
    }`;

  // ---- AMBIENT OCCLUSION (2026-11-28, docs/lighting.md ▸ Ambient occlusion) -------------------------
  // Half resolution, from the depth prepass: each pixel's world point and normal (from its neighbours'
  // depths), then 12 taps on a spiral within ao_radius metres around it, each counted by how far it
  // rises above the surface; then a depth-aware 5 x 5 blur. The mesh shader multiplies only the
  // ambient and the bounce fill by it, and never below the room's floor.
  const WGSL_AO = WGSL_POST_VS + WGSL_SHAFT_HEAD + /* wgsl */`
    @group(0) @binding(0) var depthMS: texture_depth_multisampled_2d;
    @group(0) @binding(1) var<uniform> SH: SHU;
    @group(0) @binding(2) var<uniform> AOU: vec4<f32>;          // radius m, strength, pixels per metre at 1 m
    fn hash2(p: vec2<f32>) -> f32 { return fract(sin(dot(p, vec2<f32>(12.9898, 78.233))) * 43758.5453); }
    fn wAt(px: vec2<i32>) -> vec4<f32> {                         // the world point there (w 0: the sky)
      let q = clamp(px, vec2<i32>(0), vec2<i32>(SH.size.xy) - 1);
      let z = textureLoad(depthMS, q, 0);
      return vec4<f32>(relAt(q, z), select(1.0, 0.0, z >= 1.0));
    }
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let full = vec2<i32>(i.pos.xy) * 2;
      let C = wAt(full);
      if (C.w < 0.5) { return vec4<f32>(1.0); }
      let P = C.xyz;
      let xa = wAt(full + vec2<i32>(2, 0)).xyz; let xb = wAt(full - vec2<i32>(2, 0)).xyz;
      let ya = wAt(full + vec2<i32>(0, 2)).xyz; let yb = wAt(full - vec2<i32>(0, 2)).xyz;
      let dx = select(P - xb, xa - P, length(xa - P) < length(P - xb));
      let dy = select(P - yb, ya - P, length(ya - P) < length(P - yb));
      var n = normalize(cross(dx, dy));
      let toEye = SH.eyeO.xyz - P;
      if (dot(n, toEye) < 0.0) { n = -n; }
      let R = AOU.x;
      let rpx = min(R * AOU.z / max(length(toEye), 0.1), 64.0);
      let a0 = hash2(i.pos.xy) * 6.2831853;
      var occ = 0.0;
      for (var k = 0; k < 12; k++) {
        let t = (f32(k) + 0.5) / 12.0;
        let a = a0 + f32(k) * 2.39996;
        let Q = wAt(full + vec2<i32>(vec2<f32>(cos(a), sin(a)) * rpx * t));
        if (Q.w < 0.5) { continue; }
        let v = Q.xyz - P; let vv = dot(v, v);
        if (vv > R * R || vv < 1e-6) { continue; }
        occ += max(dot(v, n) * inverseSqrt(vv) - 0.15, 0.0) * (1.0 - vv / (R * R));
      }
      let ao = clamp(1.0 - AOU.y * occ / 6.0, 0.0, 1.0);
      return vec4<f32>(ao, ao, ao, 1.0);
    }`;
  const WGSL_AOBLUR = WGSL_POST_VS + WGSL_SHAFT_HEAD + /* wgsl */`
    @group(0) @binding(0) var depthMS: texture_depth_multisampled_2d;
    @group(0) @binding(1) var<uniform> SH: SHU;
    @group(0) @binding(2) var aoIn: texture_2d<f32>;
    fn distAt(h: vec2<i32>) -> f32 {
      let f = min(h * 2, vec2<i32>(SH.size.xy) - 1);
      let z = textureLoad(depthMS, f, 0);
      return select(length(relAt(f, z) - SH.eyeO.xyz), 1e9, z >= 1.0);
    }
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let h = vec2<i32>(i.pos.xy);
      let dims = vec2<i32>(textureDimensions(aoIn));
      let dc = distAt(h);
      if (dc > 1e8) { return vec4<f32>(1.0); }
      var s = 0.0; var w = 0.0;
      for (var y = -2; y <= 2; y++) {
        for (var x = -2; x <= 2; x++) {
          let q = clamp(h + vec2<i32>(x, y), vec2<i32>(0), dims - 1);
          let wq = select(0.0, 1.0, abs(distAt(q) - dc) < 0.04 * dc + 0.03);
          s += textureLoad(aoIn, q, 0).r * wq; w += wq;
        }
      }
      let ao = s / max(w, 1.0);
      return vec4<f32>(ao, ao, ao, 1.0);
    }`;
  const WGSL_SHAFT_MARCH = WGSL_POST_VS + FRAME_STRUCT + /* wgsl */`
    @group(0) @binding(0) var<uniform> F: Frame;
    @group(0) @binding(1) var<storage, read> lights: array<Light>;
    @group(0) @binding(2) var<storage, read> clusters: array<u32>;
    @group(0) @binding(3) var sunShadow: texture_depth_2d_array;
    @group(0) @binding(4) var cubeShadow: texture_depth_cube_array;
    @group(0) @binding(5) var cmp: sampler_comparison;
    @group(1) @binding(0) var depthMS: texture_depth_multisampled_2d;
    @group(1) @binding(1) var<uniform> SH: SHU;
    ` + WGSL_SHAFT_HEAD + SUN_VIS + /* wgsl */`
    // a point of the air in a light's cube shadow: one tap (the march's steps and the composite's
    // blur do the softening)
    fn airLit(slot: i32, toL: vec3<f32>, range: f32) -> f32 {
      if (slot < 0) { return 1.0; }
      let a = abs(toL);
      let zmax = max(max(a.x, a.y), a.z);
      let z = (range / (range - ${CUBE_NEAR})) * (1.0 - ${CUBE_NEAR} / zmax) - 0.0008;
      return textureSampleCompareLevel(cubeShadow, cmp, toL, slot, z);
    }
    // BEAMS (2026-11-26, docs/lighting.md ▸ Beams): each listed spot light's cone through the air,
    // marched over the stretch of the ray inside its reach (and in front of the surface): the
    // light's own falloff and cone, its cube shadow, a forward-scattering phase, its density
    fn beams(dir: vec3<f32>, dist: f32, jit: f32) -> vec3<f32> {
      var sum = vec3<f32>(0.0);
      let nb = min(i32(SH.nbeam.x), ${BEAM_MAX});
      let steps = max(i32(F.atmo.z), 8);
      let g = 0.35;
      for (var b = 0; b < nb; b++) {
        let L = lights[SH.beams[b / 4][b % 4]];
        let lp = L.posRange.xyz; let range = L.posRange.w;
        let oc = F.eye.xyz - lp;
        let hb = dot(oc, dir); let disc = hb * hb - (dot(oc, oc) - range * range);
        if (disc <= 0.0) { continue; }
        let sq = sqrt(disc);
        let t0 = max(-hb - sq, 0.0); let t1 = min(-hb + sq, dist);
        if (t1 <= t0) { continue; }
        let dt = (t1 - t0) / f32(steps);
        var acc = 0.0;
        for (var k = 0; k < steps; k++) {
          let p = F.eye.xyz + dir * (t0 + (f32(k) + jit) * dt);
          let toL = p - lp; let d = max(length(toL), 1e-3); let ld = toL / d;
          let cone = smoothstep(L.dir.w, L.misc.x, dot(ld, L.dir.xyz));
          if (cone <= 0.0) { continue; }
          let q = d / range; let w = clamp(1.0 - q * q * q * q, 0.0, 1.0);
          let att = w * w / (1.0 + d * d);
          let ph = (1.0 - g * g) / (12.566 * pow(1.0 + g * g - 2.0 * g * dot(ld, -dir), 1.5));
          acc += cone * att * ph * airLit(i32(L.misc.y), toL, range);
        }
        sum += L.color.rgb * (acc * dt * L.misc.w);
      }
      return sum;
    }
    // rgb: the shafts' and beams' light; a: the surface's distance from the eye (-1: the sky)
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let hp = vec2<i32>(i.pos.xy);
      let px = min(hp * 2, vec2<i32>(SH.size.xy) - vec2<i32>(1, 1));
      let z = textureLoad(depthMS, px, 0);
      var bayer = array<f32, 16>(0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
      let jit = (bayer[(hp.y & 3) * 4 + (hp.x & 3)] + 0.5) / 16.0;
      if (z >= 1.0) {                                     // the sky: only a beam (it may cross it)
        let far = worldAt(px, 0.9999999) - F.eye.xyz;
        return vec4<f32>(beams(far / max(length(far), 1e-4), 1.0e5, jit), -1.0);
      }
      let toEye = F.eye.xyz - worldAt(px, z);
      let dist = length(toEye);
      let dir = -toEye / max(dist, 1e-4);
      var c = beams(dir, dist, jit);
      // the sun's shafts: a sun with cascades and the scene (or the hour) asking for them
      if (F.atmo.x > 0.0 && F.sunCol.w > 0.5) {
        let steps = i32(F.atmo.z);
        let len = min(min(dist, F.split.z), F.atmo.w);
        let fd2 = dot(dir, F.fwd.xyz);
        var acc = 0.0;
        for (var k = 0; k < steps; k++) {
          let t = (f32(k) + jit) * len / f32(steps);
          acc += sunVis(F.eye.xyz + dir * t, t * fd2);
        }
        let mu = dot(dir, -normalize(F.sunDir.xyz));
        let g = 0.6;
        let hg = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5);
        c += F.sunCol.rgb * (acc / f32(steps)) * (1.0 - exp(-0.05 * len)) * (0.15 + 0.35 * hg) * F.atmo.x;
      }
      return vec4<f32>(c, dist);
    }`;
  const WGSL_SHAFT_COMP = WGSL_POST_VS + /* wgsl */`
    @group(0) @binding(0) var depthMS: texture_depth_multisampled_2d;
    @group(0) @binding(1) var shafts: texture_2d<f32>;
    @group(0) @binding(2) var<uniform> SH: SHU;
    ` + WGSL_SHAFT_HEAD + /* wgsl */`
    @fragment fn fs(i: VOut) -> @location(0) vec4<f32> {
      let px = vec2<i32>(i.pos.xy);
      let z = textureLoad(depthMS, px, 0);
      let hmax0 = vec2<i32>(SH.size.zw) - vec2<i32>(1, 1);
      if (z >= 1.0) {
        // the sky (a beam may cross it): the mean of the sky half pixels around it, 4 x 4, one
        // period of the march's dither, so the pattern does not show
        var ss = vec3<f32>(0.0);
        var sn = 0.0;
        for (var oy = -2; oy < 2; oy++) {
          for (var ox = -2; ox < 2; ox++) {
            let s = textureLoad(shafts, clamp(px / 2 + vec2<i32>(ox, oy), vec2<i32>(0, 0), hmax0), 0);
            if (s.a < 0.0) { ss += max(s.rgb, vec3<f32>(0.0)); sn += 1.0; }
          }
        }
        return vec4<f32>(ss / max(sn, 1.0), 0.0);
      }
      let d0 = length(SH.eye.xyz - worldAt(px, z));
      let tol = 0.03 * d0 + 0.05;                          // how far apart two samples may lie
      let hc = px / 2;
      let hmax = vec2<i32>(SH.size.zw) - vec2<i32>(1, 1);
      var sum = vec3<f32>(0.0);
      var wsum = 0.0;
      for (var oy = -2; oy < 2; oy++) {
        for (var ox = -2; ox < 2; ox++) {
          let s = textureLoad(shafts, clamp(hc + vec2<i32>(ox, oy), vec2<i32>(0, 0), hmax), 0);
          if (s.a < 0.0) { continue; }
          let w = exp(-abs(s.a - d0) / tol);
          sum += s.rgb * w; wsum += w;
        }
      }
      if (wsum < 1e-3) {                                   // nothing near this distance: its own half pixel
        let s = textureLoad(shafts, clamp(hc, vec2<i32>(0, 0), hmax), 0);
        return vec4<f32>(max(s.rgb, vec3<f32>(0.0)), 0.0);
      }
      return vec4<f32>(sum / wsum, 0.0);
    }`;

  // ---- small matrix kit (column-major, like the engine's VP) ---------------------
  const m4 = () => new Float32Array(16);
  function mul(a, b, o) {                                       // o = a · b
    for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) {
      o[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
    }
    return o;
  }
  // a view matrix looking along `f` from `e`, with `u` as up (orthonormalised here)
  function lookDir(e, f, u, o) {
    const fl = Math.hypot(f[0], f[1], f[2]); const F = [f[0] / fl, f[1] / fl, f[2] / fl];
    let R = [F[1] * u[2] - F[2] * u[1], F[2] * u[0] - F[0] * u[2], F[0] * u[1] - F[1] * u[0]];
    const rl = Math.hypot(R[0], R[1], R[2]); R = R.map(x => x / rl);
    const U = [R[1] * F[2] - R[2] * F[1], R[2] * F[0] - R[0] * F[2], R[0] * F[1] - R[1] * F[0]];
    o[0] = R[0]; o[4] = R[1]; o[8] = R[2];   o[12] = -(R[0] * e[0] + R[1] * e[1] + R[2] * e[2]);
    o[1] = U[0]; o[5] = U[1]; o[9] = U[2];   o[13] = -(U[0] * e[0] + U[1] * e[1] + U[2] * e[2]);
    o[2] = -F[0]; o[6] = -F[1]; o[10] = -F[2]; o[14] = (F[0] * e[0] + F[1] * e[1] + F[2] * e[2]);
    o[3] = 0; o[7] = 0; o[11] = 0; o[15] = 1;
    return o;
  }
  // WebGPU clip space: depth 0..1
  function ortho(l, r, b, t, n, f, o) {
    o.fill(0);
    o[0] = 2 / (r - l); o[5] = 2 / (t - b); o[10] = 1 / (n - f);
    o[12] = -(r + l) / (r - l); o[13] = -(t + b) / (t - b); o[14] = n / (n - f); o[15] = 1;
    return o;
  }
  function persp90(n, f, o) {                                   // a cube face: 90°, square
    o.fill(0);
    o[0] = 1; o[5] = 1; o[10] = f / (n - f); o[11] = -1; o[14] = n * f / (n - f);
    return o;
  }
  // the cube faces in the order a cube texture holds them (+X -X +Y -Y +Z -Z), with the
  // up vectors that make a sampled direction land on the texel that was rendered there
  const CUBE_DIRS = [[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]];
  const CUBE_UPS = [[0, -1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1], [0, -1, 0], [0, -1, 0]];

  // ---- init ----------------------------------------------------------------------
  // THE PIPELINES COMPILE ASYNCHRONOUSLY, AT DEVICE START (2026-11-28, docs/lighting.md ▸ No
  // one-time hitches). init() makes every resource at once and asks for every pipeline with
  // create*PipelineAsync — the particles' and decals' too, which used to compile the first time
  // anything emitted. It returns false until all of them are in, and the shell draws the simple
  // model meanwhile. rhi_webgpu.js calls prewarm() when the device comes up, so for an advanced
  // project the compiles run under the boot's loading screen, off the frame.
  function prewarm(S) {
    A.S0 = S;
    if (MODEL === 'advanced' && S && S.device) init(S);
  }
  function init(S) {
    if (A.ready || A.failed || A.starting) return A.ready;
    try {
      const dev = S.device;
      A.dev = dev; A.S = S;
      A.starting = true;
      const t0 = performance.now(), pend = [];
      const RP = (set, desc) => pend.push(dev.createRenderPipelineAsync(desc).then(set));
      const CPL = (set, desc) => pend.push(dev.createComputePipelineAsync(desc).then(set));
      A.pipeAsync = { RP, CPL };
      const V = GPUShaderStage.VERTEX, FR = GPUShaderStage.FRAGMENT, CP = GPUShaderStage.COMPUTE;
      A.frameBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: V | FR | CP, buffer: { type: 'uniform' } },
        // VERTEX too: a lit particle is lit per vertex (rhi_lighting.js ▸ particles)
        { binding: 1, visibility: V | FR | CP, buffer: { type: 'read-only-storage' } },
        { binding: 2, visibility: V | FR, buffer: { type: 'read-only-storage' } },
        { binding: 3, visibility: V | FR, texture: { sampleType: 'depth', viewDimension: '2d-array' } },
        { binding: 4, visibility: V | FR, texture: { sampleType: 'depth', viewDimension: 'cube-array' } },
        { binding: 5, visibility: V | FR, sampler: { type: 'comparison' } },
        // the ambient occlusion (half resolution, ▸ Ambient occlusion)
        { binding: 6, visibility: FR, texture: { sampleType: 'float' } } ] });
      A.clusterBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: CP, buffer: { type: 'uniform' } },
        { binding: 1, visibility: CP, buffer: { type: 'read-only-storage' } },
        { binding: 2, visibility: CP, buffer: { type: 'storage' } } ] });
      A.matBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, buffer: { type: 'uniform' } },
        ...[1, 2, 3, 4].map(b => ({ binding: b, visibility: FR, texture: { viewDimension: '2d-array' } })),
        { binding: 5, visibility: FR, sampler: {} },
        { binding: 6, visibility: FR, buffer: { type: 'read-only-storage' } },
        // material regions: region 1's base, ORM, emissive, then region 2's
        ...[7, 8, 9, 10, 11, 12].map(b => ({ binding: b, visibility: FR, texture: { viewDimension: '2d-array' } })),
        // the wear layer (▸ Wear): its mask, and a repeating sampler whatever the material's own wrap
        { binding: 13, visibility: FR, texture: { viewDimension: '2d-array' } },
        { binding: 14, visibility: FR, sampler: {} } ] });
      A.meshBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, buffer: { type: 'uniform' } },
        { binding: 1, visibility: FR, texture: {} } ] });
      A.shadowBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: V, buffer: { type: 'uniform', hasDynamicOffset: true } } ] });
      A.postBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, texture: {} }, { binding: 1, visibility: FR, sampler: {} } ] });
      A.blurBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, texture: {} }, { binding: 1, visibility: FR, sampler: {} },
        { binding: 2, visibility: FR, buffer: { type: 'uniform' } } ] });
      A.compBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, texture: {} }, { binding: 1, visibility: FR, texture: {} },
        { binding: 2, visibility: FR, sampler: {} }, { binding: 3, visibility: FR, buffer: { type: 'uniform' } },
        { binding: 4, visibility: FR, buffer: { type: 'read-only-storage' } } ] });
      A.skyBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, buffer: { type: 'uniform' } },
        { binding: 1, visibility: FR, texture: {} }, { binding: 2, visibility: FR, sampler: {} } ] });

      A.frameUB = dev.createBuffer({ size: 768, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      A.lightSB = dev.createBuffer({ size: MAX_LIGHTS * LIGHT_F32 * 4, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST });
      A.clusterSB = dev.createBuffer({ size: CL_N * CL_STRIDE * 4, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC });
      A.shadowUB = dev.createBuffer({ size: 256 * (CASCADES + 6 * SHADOW_SLOTS_MAX), usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      A.shadowBG = dev.createBindGroup({ layout: A.shadowBGL, entries: [
        { binding: 0, resource: { buffer: A.shadowUB, size: 80 } } ] });
      A.compUB = dev.createBuffer({ size: 240, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      A.skyUB = dev.createBuffer({ size: 96, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      A.blurUB = [0, 1].map(() => dev.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }));
      A.cmpSampler = dev.createSampler({ compare: 'less', magFilter: 'linear', minFilter: 'linear' });
      // a material's WRAP mode picks one of these (.bmat "wrap"; glTF's sampler on import)
      const wrapSampler = mode => dev.createSampler({ magFilter: 'linear', minFilter: 'linear', mipmapFilter: 'linear',
        addressModeU: mode, addressModeV: mode, maxAnisotropy: 8 });
      A.samplers = { repeat: wrapSampler('repeat'), clamp: wrapSampler('clamp-to-edge'), mirror: wrapSampler('mirror-repeat') };
      A.repSampler = A.samplers.repeat;
      A.linSampler = dev.createSampler({ magFilter: 'linear', minFilter: 'linear',
        addressModeU: 'clamp-to-edge', addressModeV: 'clamp-to-edge' });
      A.skySampler = dev.createSampler({ magFilter: 'linear', minFilter: 'linear',
        addressModeU: 'repeat', addressModeV: 'clamp-to-edge' });
      // 1×1 stand-ins: white (base, orm, emissive) and the flat normal
      const one = (rgba, fmt) => {
        const t = dev.createTexture({ size: [1, 1, 1], format: fmt || 'rgba8unorm',
          usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
        dev.queue.writeTexture({ texture: t }, new Uint8Array(rgba), { bytesPerRow: 4 }, [1, 1, 1]);
        return t;
      };
      A.white = one([255, 255, 255, 255]); A.flat = one([128, 128, 255, 255]);
      A.whiteSrgb = one([255, 255, 255, 255], 'rgba8unorm-srgb');

      const vtx = [
        { arrayStride: VERT_STRIDE, attributes: [
          { shaderLocation: 0, offset: 0, format: 'float32x3' },
          { shaderLocation: 1, offset: 12, format: 'float32x3' },
          { shaderLocation: 2, offset: 24, format: 'float32x2' } ] },
        { arrayStride: INST_STRIDE, stepMode: 'instance', attributes: [
          { shaderLocation: 3, offset: 0, format: 'float32x3' },
          { shaderLocation: 4, offset: 12, format: 'float32x4' },
          { shaderLocation: 5, offset: 28, format: 'float32' },
          { shaderLocation: 6, offset: 32, format: 'float32x3' },
          { shaderLocation: 7, offset: 44, format: 'float32' },
          { shaderLocation: 10, offset: 48, format: 'float32x3' },
          { shaderLocation: 11, offset: 60, format: 'float32' } ] } ];     // the regions' variants (record float 15)
      const meshMod = dev.createShaderModule({ code: WGSL_MESH });
      RP(p => { A.meshPipe = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.meshBGL] }),
        vertex: { module: meshMod, entryPoint: 'vs', buffers: vtx },
        fragment: { module: meshMod, entryPoint: 'fs', targets: [{ format: 'rgba16float' }] },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less' },
        multisample: { count: 4 } });
      // GLASS: the mesh shader again, premultiplied blending, depth tested but not written
      RP(p => { A.glassPipe = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.meshBGL] }),
        vertex: { module: meshMod, entryPoint: 'vs', buffers: vtx },
        fragment: { module: meshMod, entryPoint: 'fs', targets: [{ format: 'rgba16float',
          blend: { color: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' },
                   alpha: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' } } }] },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: false, depthCompare: 'less' },
        multisample: { count: 4 } });
      // the occlusion probe's: the mesh's vertex stage, tested against the scene's depth, writing nothing
      // (an empty fragment stage: some backends count no samples without one)
      const occMod = dev.createShaderModule({ code: WGSL_MESH + '\n    @fragment fn fsNone() { }\n' });
      A.occDesc = {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.meshBGL] }),
        vertex: { module: occMod, entryPoint: 'vs', buffers: vtx },
        fragment: { module: occMod, entryPoint: 'fsNone', targets: [] },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: false, depthCompare: 'less-equal' },
        multisample: { count: 4 } };
      RP(p => { A.occPipe = p; }, A.occDesc);
      // the scene pass after the AO's depth prepass: the same, tested less-equal (each pixel shaded once)
      RP(p => { A.meshPipeLE = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.meshBGL] }),
        vertex: { module: meshMod, entryPoint: 'vs', buffers: vtx },
        fragment: { module: meshMod, entryPoint: 'fs', targets: [{ format: 'rgba16float' }] },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less-equal' },
        multisample: { count: 4 } });
      // AMBIENT OCCLUSION (▸ Ambient occlusion): half resolution, then its blur
      A.aoBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, texture: { sampleType: 'depth', multisampled: true } },
        { binding: 1, visibility: FR, buffer: { type: 'uniform' } },
        { binding: 2, visibility: FR, buffer: { type: 'uniform' } } ] });
      A.aoBlurBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, texture: { sampleType: 'depth', multisampled: true } },
        { binding: 1, visibility: FR, buffer: { type: 'uniform' } },
        { binding: 2, visibility: FR, texture: { sampleType: 'unfilterable-float' } } ] });
      A.aoUB = dev.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      { const m1 = dev.createShaderModule({ code: WGSL_AO }), m2 = dev.createShaderModule({ code: WGSL_AOBLUR });
        RP(p => { A.aoPipe = p; }, { layout: dev.createPipelineLayout({ bindGroupLayouts: [A.aoBGL] }),
          vertex: { module: m1, entryPoint: 'vs' }, fragment: { module: m1, entryPoint: 'fs', targets: [{ format: 'r8unorm' }] },
          primitive: { topology: 'triangle-list' } });
        RP(p => { A.aoBlurPipe = p; }, { layout: dev.createPipelineLayout({ bindGroupLayouts: [A.aoBlurBGL] }),
          vertex: { module: m2, entryPoint: 'vs' }, fragment: { module: m2, entryPoint: 'fs', targets: [{ format: 'r8unorm' }] },
          primitive: { topology: 'triangle-list' } }); }
      // ...and its depth alone: the nearest pane per pixel, which the particles split around
      RP(p => { A.glassDepthPipe = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.meshBGL] }),
        vertex: { module: meshMod, entryPoint: 'vs', buffers: vtx },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less' },
        multisample: { count: 4 } });
      const shMod = dev.createShaderModule({ code: WGSL_SHADOW });
      const shVtx = [
        { arrayStride: VERT_STRIDE, attributes: [{ shaderLocation: 0, offset: 0, format: 'float32x3' }] },
        { arrayStride: INST_STRIDE, stepMode: 'instance', attributes: [
          { shaderLocation: 3, offset: 0, format: 'float32x3' },
          { shaderLocation: 4, offset: 12, format: 'float32x4' },
          { shaderLocation: 5, offset: 28, format: 'float32' },
          { shaderLocation: 7, offset: 44, format: 'float32' },
          { shaderLocation: 10, offset: 48, format: 'float32x3' } ] } ];
      const shadowPipe = (set, bias, slope) => RP(set, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.shadowBGL] }),
        vertex: { module: shMod, entryPoint: 'vs', buffers: shVtx },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'less',
                        depthBias: bias, depthBiasSlopeScale: slope, depthBiasClamp: 0.01 } });
      shadowPipe(p => { A.sunShadowPipe = p; }, 2, 2.0);
      // the cube faces' casters; rebuilt by shadowDiag (bias, slope, which faces cast)
      A.cubeShadowBuild = (bias, slope, cull) => {
        const mk = (set, mod, buffers, bgls) => RP(set, {
          layout: dev.createPipelineLayout({ bindGroupLayouts: bgls }),
          vertex: { module: mod, entryPoint: 'vs', buffers },
          primitive: { topology: 'triangle-list', cullMode: cull },
          depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'less',
                          depthBias: bias, depthBiasSlopeScale: slope, depthBiasClamp: 0.01 } });
        mk(p => { A.cubeShadowPipe = p; }, shMod, shVtx, [A.shadowBGL]);
        if (A.cubeShadowSkin) A.cubeShadowSkin(mk);
      };
      { const D = A.shadowDiag; A.cubeShadowBuild(D.bias, D.slope, D.cull); }
      // SKINNED twins (docs/animation.md): a third vertex stream (joints, weights) and the palettes
      A.palBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: V, buffer: { type: 'read-only-storage' } } ] });
      A.palSB = dev.createBuffer({ size: ANIM_MAX * JOINT_MAX * 64, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST });
      A.palBG = dev.createBindGroup({ layout: A.palBGL, entries: [{ binding: 0, resource: { buffer: A.palSB } }] });
      A.palF = new Float32Array(ANIM_MAX * JOINT_MAX * 16);
      const skinVtx = { arrayStride: 8, attributes: [
        { shaderLocation: 8, offset: 0, format: 'uint8x4' }, { shaderLocation: 9, offset: 4, format: 'unorm8x4' } ] };
      const meshSkinMod = dev.createShaderModule({ code: WGSL_MESH_SKIN });
      RP(p => { A.meshPipeSkin = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.meshBGL, A.palBGL] }),
        vertex: { module: meshSkinMod, entryPoint: 'vs', buffers: [...vtx, skinVtx] },
        fragment: { module: meshSkinMod, entryPoint: 'fs', targets: [{ format: 'rgba16float' }] },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less' },
        multisample: { count: 4 } });
      // ...its depth alone, for the DEPTH PREPASS (FP-13, 2026-12-13: the director's hands looked see-through; the prepass skipped
      // skinned chains, so the AO and the other screen-space passes read the floor's depth through the hands), and the
      // scene pass's twin of meshPipeLE that then loads that depth (the same vertex stage, so the same depths)
      RP(p => { A.preDepthPipeSkin = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.meshBGL, A.palBGL] }),
        vertex: { module: meshSkinMod, entryPoint: 'vs', buffers: [...vtx, skinVtx] },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less' },
        multisample: { count: 4 } });
      RP(p => { A.meshPipeSkinLE = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.meshBGL, A.palBGL] }),
        vertex: { module: meshSkinMod, entryPoint: 'vs', buffers: [...vtx, skinVtx] },
        fragment: { module: meshSkinMod, entryPoint: 'fs', targets: [{ format: 'rgba16float' }] },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less-equal' },
        multisample: { count: 4 } });
      const shSkinMod = dev.createShaderModule({ code: WGSL_SHADOW_SKIN });
      const shadowPipeSkin = (set, bias, slope) => RP(set, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.shadowBGL, A.palBGL] }),
        vertex: { module: shSkinMod, entryPoint: 'vs', buffers: [...shVtx, skinVtx] },
        primitive: { topology: 'triangle-list', cullMode: 'none' },
        depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'less',
                        depthBias: bias, depthBiasSlopeScale: slope, depthBiasClamp: 0.01 } });
      shadowPipeSkin(p => { A.sunShadowPipeSkin = p; }, 2, 2.0);
      A.cubeShadowSkin = mk => mk(p => { A.cubeShadowPipeSkin = p; }, shSkinMod, [...shVtx, skinVtx], [A.shadowBGL, A.palBGL]);
      A.cubeShadowSkin((set, mod, buffers, bgls) => { const D = A.shadowDiag; return RP(set, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: bgls }), vertex: { module: mod, entryPoint: 'vs', buffers },
        primitive: { topology: 'triangle-list', cullMode: D.cull },
        depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'less',
                        depthBias: D.bias, depthBiasSlopeScale: D.slope, depthBiasClamp: 0.01 } }); });
      CPL(p => { A.clusterPipe = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.clusterBGL] }),
        compute: { module: dev.createShaderModule({ code: WGSL_CLUSTER }), entryPoint: 'main' } });
      const skyMod = dev.createShaderModule({ code: WGSL_SKY });
      RP(p => { A.skyPipe = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.skyBGL] }),
        vertex: { module: skyMod, entryPoint: 'vs' },
        fragment: { module: skyMod, entryPoint: 'fs', targets: [{ format: 'rgba16float' }] },
        primitive: { topology: 'triangle-list' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: false, depthCompare: 'always' },
        multisample: { count: 4 } });
      const post = (set, code, bgl, format) => {
        const mod = dev.createShaderModule({ code });
        return RP(set, {
          layout: dev.createPipelineLayout({ bindGroupLayouts: [bgl] }),
          vertex: { module: mod, entryPoint: 'vs' },
          fragment: { module: mod, entryPoint: 'fs', targets: [{ format }] },
          primitive: { topology: 'triangle-list' } });
      };
      post(p => { A.brightPipe = p; }, WGSL_BRIGHT, A.postBGL, 'rgba16float');
      post(p => { A.blurPipe = p; }, WGSL_BLUR, A.blurBGL, 'rgba16float');
      post(p => { A.compPipe = p; }, WGSL_COMPOSITE, A.compBGL, S.format);
      // light shafts: the half-resolution march, then the depth-aware composite added to the scene
      A.depthBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, texture: { sampleType: 'depth', multisampled: true } },
        { binding: 1, visibility: FR, buffer: { type: 'uniform' } } ] });
      A.shaftCompBGL = dev.createBindGroupLayout({ entries: [
        { binding: 0, visibility: FR, texture: { sampleType: 'depth', multisampled: true } },
        { binding: 1, visibility: FR, texture: { sampleType: 'unfilterable-float' } },
        { binding: 2, visibility: FR, buffer: { type: 'uniform' } } ] });
      A.depthUB = dev.createBuffer({ size: 224, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      const marchMod = dev.createShaderModule({ code: WGSL_SHAFT_MARCH });
      RP(p => { A.shaftPipe = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.depthBGL] }),
        vertex: { module: marchMod, entryPoint: 'vs' },
        fragment: { module: marchMod, entryPoint: 'fs', targets: [{ format: 'rgba16float' }] },
        primitive: { topology: 'triangle-list' } });
      const scMod = dev.createShaderModule({ code: WGSL_SHAFT_COMP });
      RP(p => { A.shaftCompPipe = p; }, {
        layout: dev.createPipelineLayout({ bindGroupLayouts: [A.shaftCompBGL] }),
        vertex: { module: scMod, entryPoint: 'vs' },
        fragment: { module: scMod, entryPoint: 'fs', targets: [{ format: 'rgba16float',
          blend: { color: { srcFactor: 'one', dstFactor: 'one' }, alpha: { srcFactor: 'zero', dstFactor: 'one' } } }] },
        primitive: { topology: 'triangle-list' } });
      A.clusterBG = dev.createBindGroup({ layout: A.clusterBGL, entries: [
        { binding: 0, resource: { buffer: A.frameUB } }, { binding: 1, resource: { buffer: A.lightSB } },
        { binding: 2, resource: { buffer: A.clusterSB } } ] });
      makeShadowMaps();
      if (S.hasTimestamps) {
        A.qs = dev.createQuerySet({ type: 'timestamp', count: 2 * PASS_NAMES.length });
        A.qsResolve = dev.createBuffer({ size: 8 * 2 * PASS_NAMES.length,
          usage: GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC });
        A.qsPool = [];
      }
      A.lightF = new Float32Array(MAX_LIGHTS * LIGHT_F32);
      A.fu = new Float32Array(192);
      A.matDefault = materialBindGroup(null);
      A.meshBG = new Map();
      atmoInit();                          // the particles' and decals' resources, and their pipelines
      A.pipesAsked = pend.length;
      Promise.all(pend).then(() => {
        A.ready = true; A.starting = false;
        A.pipesMs = performance.now() - t0;
      }).catch(e => {
        A.failed = true; A.starting = false;
        console.warn('[bliss] advanced lighting unavailable, drawing the simple model: ' + (e && e.message));
      });
    } catch (e) {
      A.failed = true; A.starting = false;
      console.warn('[bliss] advanced lighting unavailable, drawing the simple model: ' + (e && e.message));
    }
    return A.ready;
  }

  function makeShadowMaps() {
    const dev = A.dev;
    if (A.sunMap) A.sunMap.destroy();
    if (A.cubeMap) A.cubeMap.destroy();
    A.sunMap = dev.createTexture({ size: [CFG.cascadeSize, CFG.cascadeSize, CASCADES], format: 'depth32float',
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING });
    const slots = Math.max(1, CFG.cubes);
    A.cubeMap = dev.createTexture({ size: [CFG.cubeSize, CFG.cubeSize, 6 * slots], format: 'depth32float',
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING });
    A.sunLayers = [...Array(CASCADES).keys()].map(i =>
      vw(A.sunMap, { dimension: '2d', baseArrayLayer: i, arrayLayerCount: 1 }));
    A.cubeLayers = [...Array(6 * slots).keys()].map(i =>
      vw(A.cubeMap, { dimension: '2d', baseArrayLayer: i, arrayLayerCount: 1 }));
    A.cubeSlots = slots;
    A.cubeDrawn = new Array(slots).fill(-1);                    // which light each slot holds
    A.frameBG = null;
  }
  function configure(cfg) {
    if (!cfg) return;
    // MIP RESIDENCY (▸ Mip residency): lighting.mip_near metres (6; 0 = off, every material whole) and
    // lighting.texture_budget_mb (1024; 0 = no budget)
    if (cfg.mip_near !== undefined) ST.mipNear = Math.max(0, Math.min(100, +cfg.mip_near || 0));
    // DETAIL RESIDENCY (▸ Detail residency): lighting.mip_detail_near metres (2.5; 0 = off: the detail maps follow
    // the material's tier) and lighting.mip_detail_mid (3 x near): normal and orm whole within near, 512 within mid
    if (cfg.mip_detail_near !== undefined) ST.detailNear = Math.max(0, Math.min(100, +cfg.mip_detail_near || 0));
    if (cfg.mip_detail_mid !== undefined) ST.detailMid = Math.max(0, Math.min(200, +cfg.mip_detail_mid || 0));
    if (cfg.texture_budget_mb !== undefined) ST.budget = Math.max(0, +cfg.texture_budget_mb || 0) * 1048576;
    ST.detailCap = cfg.detail_cap > 0 ? +cfg.detail_cap : 0;
    try { const q = /[?&]detailcap=(\d+)/.exec(location.search || ''); if (q) ST.detailCap = +q[1]; } catch (e) {}
    // ?texbudget=MB overrides it for one run (the lead's budget A/B, 2026-12-13)
    try { const q = /[?&]texbudget=(\d+)/.exec(location.search || ''); if (q) ST.budget = Math.max(0, +q[1]) * 1048576; } catch (e) {}
    // THE PIXEL PATH (▸ decodeImage): lighting.image_pixels (true; false = every map an ImageBitmap, as before)
    if (cfg.image_pixels !== undefined) PIX.on = !!cfg.image_pixels;
    if (cfg.image_yuv !== undefined) PIX.yuvOn = !!cfg.image_yuv;
    // a JPEG's path: 'yuv' (its planes, made RGB on the GPU; the default), 'rgba' (copyTo's bytes), 'bitmap' (an ImageBitmap)
    if (typeof cfg.image_jpeg === 'string') { PIX.jpeg = cfg.image_jpeg; PIX.yuvOn = cfg.image_jpeg === 'yuv'; }
    // THE DECODE WORKER (▸ wkDecode): lighting.decode_worker (true; false = maps decoded on the page, as before)
    if (cfg.decode_worker !== undefined && !cfg.decode_worker) WK.on = false;
    // THE UPLOAD THROTTLE (rhi_webgpu ▸ the upload throttle): lighting.upload_held_mb (96) decoded maps waiting for
    // their copy before the fetch queue pauses, lighting.upload_transient_mb (64) full-size copies in flight
    // THE IN-FLIGHT UPLOAD BUDGET, ONE SWITCH (the lead, 2026-12-13: the GPU peak follows a room change's upload burst):
    // lighting.upload_budget_mb B (or ?uploadmb=B, for an A/B) sets both: B of copies in flight (transient) and 1.5 B of
    // decoded maps waiting for one (held). Unset: rhi_webgpu's own (128 / 192) or the two settings above. Boot is
    // unchanged (setBootFocus lifts the transient cap until the first view is textured).
    { let B = cfg.upload_budget_mb > 0 ? +cfg.upload_budget_mb : 0;
      try { const q = /[?&]uploadmb=(\d+)/.exec(location.search || ''); if (q) B = +q[1]; } catch (e) {}
      const caps = B > 0 ? { transientMB: B, heldMB: Math.round(B * 1.5) }
                         : { heldMB: cfg.upload_held_mb, transientMB: cfg.upload_transient_mb };
      if (typeof BlissWebGPU !== 'undefined' && BlissWebGPU.setUploadCaps && (caps.heldMB !== undefined || caps.transientMB !== undefined)) BlissWebGPU.setUploadCaps(caps);
      ST.uploadBudget = B || null; }
    if (typeof BlissWebGPU !== 'undefined' && BlissWebGPU.setAutoExposure) BlissWebGPU.setAutoExposure(cfg);
    const pow2 = (v, lo, hi, d) => { v = +v; if (!(v > 0)) return d; return Math.min(hi, Math.max(lo, 1 << Math.round(Math.log2(v)))); };
    const want = { cascadeSize: pow2(cfg.cascade_size, 256, 4096, CFG.cascadeSize),
                   cubeSize: pow2(cfg.cube_size, 64, 2048, CFG.cubeSize),
                   cubes: cfg.shadow_lights === undefined ? 4 : Math.max(0, Math.min(SHADOW_SLOTS_MAX, cfg.shadow_lights | 0)),
                   // light shafts' march: 0 = none (a slow GPU), 16 the default, 32 the most
                   shaftSteps: cfg.shaft_steps === undefined ? 16 : Math.max(0, Math.min(32, cfg.shaft_steps | 0)),
                   // big rooms: > 1 keeps the detailed levels further out, < 1 drops them sooner
                   lodBias: cfg.lod_bias > 0 ? Math.min(8, Math.max(0.125, +cfg.lod_bias)) : 1,
                   // an object smaller than this many pixels on screen is not drawn (0 = never culled for size)
                   cullPixels: cfg.cull_pixels === undefined ? 1 : Math.max(0, Math.min(16, +cfg.cull_pixels || 0)),
                   // the sun's last cascade covers the drawn room when the room is the smaller
                   regionFit: (v => v === undefined ? true : !!v)(cfg.region_fit === undefined ? cfg.room_fit : cfg.region_fit),   // (room_fit: its old name)
                   // 1 full shading (metals reflect the room, sheen, clearcoat), 0 simple (the graphics settings' Low)
                   shading: cfg.shading === 0 ? 0 : 1,
                   // SMALL CASTERS (2026-11-28, docs/lighting.md ▸ Small props at scale): a caster whose bounding
                   // radius is under small_caster metres (0 = off: every caster casts everywhere) casts no
                   // sun shadow, and into a lamp's cube only within small_caster_reach metres of the lamp
                   smallCaster: cfg.small_caster > 0 ? Math.min(2, +cfg.small_caster) : 0,
                   smallReach: cfg.small_caster_reach >= 0 && cfg.small_caster_reach !== undefined ? Math.min(20, +cfg.small_caster_reach) : 1.5,
                   // AMBIENT OCCLUSION (▸ Ambient occlusion): the graphics settings' ssao (0 on Low), and the
                   // project's lighting.ao_strength (0 off; 0.8 the default) and ao_radius (metres)
                   ssao: cfg.ssao === 0 ? 0 : 1,
                   aoStrength: cfg.ao_strength >= 0 && cfg.ao_strength !== undefined ? Math.min(2, +cfg.ao_strength) : 0.8,
                   aoRadius: cfg.ao_radius > 0 ? Math.min(2, Math.max(0.05, +cfg.ao_radius)) : 0.4,
                   // SPECULAR ANTI-ALIASING (▸ Specular anti-aliasing): on at every preset; false turns it off
                   specAA: cfg.specular_aa === false || cfg.specular_aa === 0 ? 0 : 1,
                   // THE WEAR LAYER (▸ Wear): the graphics settings' wear (0 none)
                   wear: cfg.wear === 0 ? 0 : 1,
                   // THE DEPTH PREPASS (▸ Depth prepass): true always, false never (unless the AO needs it),
                   // "auto" (the default) when the view holds at least prepass_instances instances
                   prepass: cfg.depth_prepass === true || cfg.depth_prepass === 1 ? 1 : cfg.depth_prepass === false || cfg.depth_prepass === 0 ? 0 : 2,
                   prepassAuto: cfg.prepass_instances > 0 ? Math.min(1e6, Math.max(1, cfg.prepass_instances | 0)) : 1000 };
    // texture streaming: images in flight at once, and how long an unused material stays resident
    TQ.max = cfg.texture_fetches > 0 ? Math.min(32, Math.max(1, cfg.texture_fetches | 0)) : 6;
    ST.firstSight = cfg.near_rooms === 'first_sight';                    // (▸ Rooms ahead)
    AQ.max = assetFetches(cfg, typeof location !== 'undefined' ? location.search : '');
    DQ.max = cfg.texture_decodes > 0 ? Math.min(32, Math.max(1, cfg.texture_decodes | 0)) : 6;
    ST.releaseMs = (cfg.texture_release_s >= 0 && cfg.texture_release_s !== undefined ? +cfg.texture_release_s : 30) * 1000;
    const changed = want.cascadeSize !== CFG.cascadeSize || want.cubeSize !== CFG.cubeSize || want.cubes !== CFG.cubes;
    Object.assign(CFG, want);
    // the maps are made when the device comes up (init), before the pipelines finish compiling: a change in
    // that window (the graphics preset applied at boot) must remake them too, or the cube array keeps the
    // boot-time slot count while the budget asks for more (lights past it drew unshadowed). 2026-11-30.
    if (changed && A.sunMap) makeShadowMaps();
  }
  function frameBindGroup() {
    if (A.frameBG) return A.frameBG;
    A.frameBG = A.dev.createBindGroup({ layout: A.frameBGL, entries: [
      { binding: 0, resource: { buffer: A.frameUB } }, { binding: 1, resource: { buffer: A.lightSB } },
      { binding: 2, resource: { buffer: A.clusterSB } },
      { binding: 3, resource: vw(A.sunMap, { dimension: '2d-array' }) },
      { binding: 4, resource: vw(A.cubeMap, { dimension: 'cube-array' }) },
      { binding: 5, resource: A.cmpSampler },
      { binding: 6, resource: vw(A.aoT2 || A.white, { dimension: '2d' }) } ] });
    return A.frameBG;
  }

  // ---- materials ------------------------------------------------------------------
  // A material is the record rhi_webgpu.js keeps (setMaterial): its parsed .bmat and the
  // GPU textures of its maps. The bind group is made here, once per version of it.
  // A GLOW WAITS FOR ITS MAP (2026-12-16): the map says WHERE a material glows, so without it the whole surface did, a solid
  // white wall until the map landed. One that names a glow map which is not in (or never will be) does not glow; one that
  // names none glows all over, as it says.
  const glowWaits = (def, tex) => !(tex && tex.emissive) &&
    !!(def.emissive_map || (Array.isArray(def.emissive_maps) && def.emissive_maps.some(Boolean)));
  function materialBindGroup(mat) {
    const d = (mat && mat.def) || {};
    const t = (mat && mat.tex) || {};
    const num = (v, dflt) => (typeof v === 'number' && isFinite(v) ? v : dflt);
    const c3 = (v, dflt) => Array.isArray(v) ? [0, 1, 2].map(k => num(v[k], dflt[k])) : dflt;
    const base = c3(d.base_color, [1, 1, 1]).map(x => Math.pow(Math.max(0, x), 2.2));
    const em = c3(d.emissive, [0, 0, 0]).map(x => Math.pow(Math.max(0, x), 2.2));
    const uvs = Array.isArray(d.uv_scale) ? d.uv_scale : [1, 1];
    const L = (mat && mat.layers) || {};
    // per-variant emissive colours: [[r, g, b, strength], …] in display space, as `emissive`
    const ve = Array.isArray(d.emissive_variants) ? d.emissive_variants.slice(0, 4096) : [];
    // MATERIAL REGIONS (docs/lighting.md ▸ Material regions): the materials this one's regions draw with
    const R = regionMats(mat);
    const rve = R.map(r => r && Array.isArray(r.def.emissive_variants) ? r.def.emissive_variants.slice(0, 4096) : []);
    const W = wearParams(d);
    const wearTex = W.map ? wearMask(W.map) : null;
    if (!wearTex) W.u[0] = 0;                            // (its mask not in yet: no wear until it is)
    W.u[23] = ve.length + rve[0].length + rve[1].length;      // the by-variant amounts after the emissive colours
    const veF = new Float32Array(Math.max(1, ve.length + rve[0].length + rve[1].length + W.byVariant.length + (W.along ? 2 : 0)) * 4);
    W.byVariant.forEach((a, k) => { veF[(W.u[23] + k) * 4] = a; });
    if (W.along) veF.set(W.along, (W.u[23] + W.byVariant.length) * 4);   // wear.along's two ends, after them
    const veInto = (list, strength, at, waits) => list.forEach((v, k) => {
      const c = waits ? [0, 0, 0] : c3(v, [0, 0, 0]).map(x => Math.pow(Math.max(0, x), 2.2));
      veF.set([c[0], c[1], c[2], num(Array.isArray(v) ? v[3] : undefined, strength)], (at + k) * 4);
    });
    const waits = glowWaits(d, t);
    veInto(ve, num(d.emissive_strength, 1), 0, waits);
    R.forEach((r, j) => { if (r) veInto(rve[j], num(r.def.emissive_strength, 1), ve.length + (j ? rve[0].length : 0), glowWaits(r.def, r.tex)); });
    const regionU = (r, j) => {
      if (!r) return new Array(24).fill(0);
      const rd = r.def, rt = r.tex || {}, rl = r.layers || {};
      const at = Array.isArray(rd.atlas) && rd.atlas.length >= 2
        ? [Math.max(1, Math.min(64, num(rd.atlas[0], 1) | 0)), Math.max(1, Math.min(64, num(rd.atlas[1], 1) | 0)), Math.max(0, num(rd.atlas_pad, 0))]
        : [0, 0, 0];
      const rb = c3(rd.base_color, [1, 1, 1]).map(x => Math.pow(Math.max(0, x), 2.2));
      const re = c3(rd.emissive, [0, 0, 0]).map(x => Math.pow(Math.max(0, x), 2.2));
      return [at[0], at[1], at[2], 1,
              rl.base || 1, rl.orm || 1, rl.emissive || 1, rve[j].length,
              num(rd.roughness, 0.85), num(rd.metallic, 0), num(rd.occlusion_strength, 1), ve.length + (j ? rve[0].length : 0),
              rb[0], rb[1], rb[2], typeof rd.sheen === 'number' && isFinite(rd.sheen) ? Math.max(0, Math.min(1, rd.sheen)) : -1,
              re[0], re[1], re[2], glowWaits(rd, rt) ? 0 : num(rd.emissive_strength, 1),
              rt.base ? 1 : 0, rt.orm ? 1 : 0, rt.emissive ? 1 : 0, Math.max(0, Math.min(1, num(rd.sheen_tint, 1)))];
    };
    const u = new Float32Array([
      base[0], base[1], base[2], 1,
      em[0], em[1], em[2], waits ? 0 : num(d.emissive_strength, 1),
      num(d.roughness, 0.85), num(d.metallic, 0), num(d.normal_scale, 1), num(d.occlusion_strength, 1),
      num(uvs[0], 1), num(uvs[1], 1), L.base || 1, 0,
      t.base ? 1 : 0, t.normal ? 1 : 0, t.orm ? 1 : 0, t.emissive ? 1 : 0,
      L.normal || 1, L.orm || 1, L.emissive || 1, ve.length,
      // an atlas: [cols, rows] and atlas_pad (texels); anything else is none
      ...(Array.isArray(d.atlas) && d.atlas.length >= 2
        ? [Math.max(1, Math.min(64, num(d.atlas[0], 1) | 0)), Math.max(1, Math.min(64, num(d.atlas[1], 1) | 0)),
           Math.max(0, num(d.atlas_pad, 0)), 0]
        : [0, 0, 0, 0]),
      // EMISSIVE FROM THE SKY (2026-11-28): 0 a fixed glow; 1 the glow times the sky's colour now
      // SHEEN (-1 unset: the default rim), its tint toward the base colour, CLEARCOAT (2026-11-28)
      Math.max(0, Math.min(1, num(d.emissive_sky, 0))),
      typeof d.sheen === 'number' && isFinite(d.sheen) ? Math.max(0, Math.min(1, d.sheen)) : -1,
      Math.max(0, Math.min(1, num(d.sheen_tint, 1))), Math.max(0, Math.min(1, num(d.clearcoat, 0))),
      Math.max(0.03, Math.min(1, num(d.clearcoat_roughness, 0.1))), glassOpacity(d), 0, 0,
      ...regionU(R[0], 0), ...regionU(R[1], 1), ...W.u ]);
    const ub = A.dev.createBuffer({ size: u.byteLength, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    A.dev.queue.writeBuffer(ub, 0, u);
    const vb = A.dev.createBuffer({ size: veF.byteLength, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST });
    A.dev.queue.writeBuffer(vb, 0, veF);
    const view = (tx, srgb, dflt) => vw(tx || dflt, tx && srgb ? SRGB_ARRAY : ARRAY_2D);
    const bg = A.dev.createBindGroup({ layout: A.matBGL, entries: [
      { binding: 0, resource: { buffer: ub } },
      { binding: 1, resource: view(t.base, true, A.whiteSrgb) },
      { binding: 2, resource: view(t.normal, false, A.flat) },
      { binding: 3, resource: view(t.orm, false, A.white) },
      { binding: 4, resource: view(t.emissive, true, A.whiteSrgb) },
      { binding: 5, resource: A.samplers[d.wrap === 'clamp' || d.wrap === 'mirror' ? d.wrap : 'repeat'] },
      { binding: 6, resource: { buffer: vb } },
      ...R.flatMap((r, j) => { const rt = (r && r.tex) || {};
        return [{ binding: 7 + 3 * j, resource: view(rt.base, true, A.whiteSrgb) },
                { binding: 8 + 3 * j, resource: view(rt.orm, false, A.white) },
                { binding: 9 + 3 * j, resource: view(rt.emissive, true, A.whiteSrgb) }]; }),
      { binding: 13, resource: view(wearTex, false, A.white) },          // the wear mask (linear: its channels are masks)
      { binding: 14, resource: A.samplers.repeat } ] });
    bg.bufs = [ub, vb];                                 // destroyed when a newer version replaces it (materialBG)
    return bg;
  }
  // WEAR (2026-12-23, docs/lighting.md ▸ Wear): a .bmat's "wear" block, read into the material's uniform: 7 vec4s
  //   A amount, 1 / scale, 1 / detail_scale, projection (0 planar, 1 triplanar)
  //   B grime colour (linear), grime;  C stain colour, stains;  D scratch colour, scratches
  //   E grime roughness, scratch roughness, scratch metal, drips (0 off, else how much a wall's stains run down)
  //   F cavity, edges, seed (1 by object), the by-variant amounts' offset in VE;  G their count, along (1: set), scuff height, scuffs
  // and the by-variant amounts themselves (wear.by_variant: an object's MeshRenderer.variant picks its amount), then
  // wear.along's two ends as [x, y, z, amount] (the amount runs from one to the other along the line between them). No
  // block, an amount of 0 or no map: amount 0, and the shader skips the whole layer (a uniform branch: no cost)
  const WEAR_DEFAULTS = { scale: 3, detail_scale: 0.5, amount: 0.6, grime: 0.7, grime_color: [0.11, 0.095, 0.075], grime_rough: 0.95,
                          stains: 0.5, stain_color: [0.32, 0.17, 0.08], drips: 0, scratches: 0.4, scratch_color: [0.62, 0.62, 0.6],
                          scratch_rough: 0.35, scratch_metal: 1, cavity: 0.5, edges: 0.3, scuffs: 0, scuff_height: 1 };
  function wearParams(def) {
    const w = def && def.wear && typeof def.wear === 'object' && !Array.isArray(def.wear) ? def.wear : null;
    const out = { u: new Float32Array(28), byVariant: [], along: null, map: '' };
    if (!w || typeof w.map !== 'string' || !w.map) return out;
    const num = (v, d, lo, hi) => { const x = typeof v === 'number' && isFinite(v) ? v : d; return Math.min(hi, Math.max(lo, x)); };
    const D = WEAR_DEFAULTS;
    const lin = (v, d) => (Array.isArray(v) ? [0, 1, 2].map(k => num(v[k], d[k], 0, 1)) : d).map(x => Math.pow(x, 2.2));
    const amount = num(w.amount, D.amount, 0, 1);
    const tri = w.projection === 'triplanar' ? 1 : 0;
    const g = lin(w.grime_color, D.grime_color), st = lin(w.stain_color, D.stain_color), sc = lin(w.scratch_color, D.scratch_color);
    const byv = Array.isArray(w.by_variant) ? w.by_variant.slice(0, 4096).map(x => num(x, 1, 0, 1)) : [];
    const al = w.along && typeof w.along === 'object' ? w.along : null;
    const pt = v => Array.isArray(v) && v.length === 3 && v.every(x => typeof x === 'number' && isFinite(x)) ? v : null;
    const aA = al && pt(al.from), aB = al && pt(al.to);
    const aAm = al && Array.isArray(al.amount) ? al.amount : [1, 1];
    const along = aA && aB && (aA[0] !== aB[0] || aA[1] !== aB[1] || aA[2] !== aB[2])
      ? [aA[0], aA[1], aA[2], num(aAm[0], 1, 0, 1), aB[0], aB[1], aB[2], num(aAm[1], 1, 0, 1)] : null;
    out.u.set([amount, 1 / num(w.scale, D.scale, 0.05, 1000), 1 / num(w.detail_scale, D.detail_scale, 0.01, 1000), tri,
               g[0], g[1], g[2], num(w.grime, D.grime, 0, 1),
               st[0], st[1], st[2], num(w.stains, D.stains, 0, 1),
               sc[0], sc[1], sc[2], num(w.scratches, D.scratches, 0, 1),
               num(w.grime_rough, D.grime_rough, 0.05, 1), num(w.scratch_rough, D.scratch_rough, 0.05, 1),
               num(w.scratch_metal, D.scratch_metal, 0, 1), w.drips === false ? 0 : num(w.drips, D.drips, 0, 1),
               num(w.cavity, D.cavity, 0, 1), num(w.edges, D.edges, 0, 1), w.seed === 'none' ? 0 : 1, 0,
               byv.length, along ? 1 : 0, num(w.scuff_height, D.scuff_height, -1e6, 1e6), num(w.scuffs, D.scuffs, 0, 1)]);
    out.byVariant = byv;
    out.along = along;
    out.map = w.map;
    return out;
  }
  // GLASS (docs/lighting.md ▸ Glass): .bmat "opacity" 0..1 (1, the default: opaque). Under 1 the
  // material draws in the blended pass, sorted far to near, writing no depth.
  function glassOpacity(d) {
    const o = d && typeof d.opacity === 'number' && isFinite(d.opacity) ? d.opacity : 1;
    return Math.max(0, Math.min(1, o));
  }
  // casts no shadow: a flame or a lamp's glass whose .bmat says so, or a pane more clear than not
  const castsNone = d => !!d && (d.cast_shadows === false || glassOpacity(d) < 0.5);
  // a material's regions: .bmat "regions": ["<material>", "<material>"] (at most two; a region's own
  // regions are not followed). [region 1 or null, region 2 or null]
  function regionMats(mat) {
    const names = mat && mat.def && Array.isArray(mat.def.regions) ? mat.def.regions : [];
    const get = n => (typeof n === 'string' && n && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.material(n)) || null;
    return [get(names[0]), get(names[1])];
  }
  // the WEAR MASK a material names (its .bmat's wear.map), loaded once for every material that names it, as an internal
  // material "wear:<file>" whose base map it is (fetched at once and kept: loadMaterial ▸ the wear mask)
  const wearMaskName = mat => { const w = mat && mat.def && mat.def.wear; return w && typeof w.map === 'string' ? w.map : ''; };
  function wearMask(file) {
    const m = typeof BlissWebGPU !== 'undefined' && BlissWebGPU.material ? BlissWebGPU.material('wear:' + file) : null;
    return m && m.tex && m.tex.base ? m.tex.base : null;
  }
  function materialBG(mat) {
    if (!mat) return A.matDefault;
    // ...rebuilt when it or a region it draws with changes (a region's maps landing later)
    const R = regionMats(mat);
    const wm = wearMaskName(mat);
    const key = mat.version + ':' + (R[0] ? R[0].version + (R[0].tex ? 't' : '') : '-') + ':' + (R[1] ? R[1].version + (R[1].tex ? 't' : '') : '-') +
                ':' + (wm ? (wearMask(wm) ? 'w' : 'n') + CFG.wear : '-');
    if (!mat.advBG || mat.advVer !== key) {
      const old = mat.advBG;
      mat.advBG = materialBindGroup(mat); mat.advVer = key;
      // its uniform and storage buffers go with it (walk E: dropped to GC on every rebuild), once the
      // GPU is done with what was submitted; it is never bound again
      if (old && old.bufs) A.dev.queue.onSubmittedWorkDone().then(() => { for (const b of old.bufs) b.destroy(); });
    }
    return mat.advBG;
  }
  function meshBindGroup(m) {
    const key = m.tex || null;
    if (m.advBG && m.advTex === key) return m.advBG;
    // two shared "textured?" flag buffers, and one bind group for every untextured mesh (2026-12-11, fp-memory GH3f: a
    // 16-byte buffer per mesh was a 64 KB D3D12 resource each)
    if (!key && A.meshBGNone) { m.advBG = A.meshBGNone; m.advTex = null; return m.advBG; }
    const fk = key ? 'flagOne' : 'flagZero';
    if (!A[fk]) { A[fk] = A.dev.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
                  A.dev.queue.writeBuffer(A[fk], 0, new Float32Array([key ? 1 : 0, 0, 0, 0])); }
    m.advBG = A.dev.createBindGroup({ layout: A.meshBGL, entries: [
      { binding: 0, resource: { buffer: A[fk] } },
      { binding: 1, resource: key ? vw(key, { format: 'rgba8unorm-srgb' }) : vw(A.whiteSrgb) } ] });
    if (!key) A.meshBGNone = m.advBG;
    m.advTex = key;
    return m.advBG;
  }

  // ---- size-dependent targets ----------------------------------------------------
  function resize(w, h) {
    const dev = A.dev;
    // the old size's targets go once the frames that drew into them are done; before, each set waited
    // for GC (fp-memory GH3e: dynamic resolution resized 850 times in the walk, 6.6 GB collected undestroyed)
    const dead = [A.sceneMS, A.depthMS, A.scene, A.shaftT, A.bloomA, A.bloomB].filter(Boolean);
    if (dead.length) dev.queue.onSubmittedWorkDone().then(() => { for (const t of dead) t.destroy(); });
    A.w = w; A.h = h;
    const tgt = (tw, th, format, samples) => dev.createTexture({ size: [tw, th, 1], format, sampleCount: samples || 1,
      usage: GPUTextureUsage.RENDER_ATTACHMENT | (samples ? 0 : GPUTextureUsage.TEXTURE_BINDING) });
    A.sceneMS = tgt(w, h, 'rgba16float', 4);
    // sampleable: the decal pass reads the scene's depth back (texture_depth_multisampled_2d)
    A.depthMS = dev.createTexture({ size: [w, h, 1], format: 'depth24plus', sampleCount: 4,
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING });
    // the nearest glass pane's depth (▸ Glass): the particles split around it
    if (A.glassDepthMS) { const g = A.glassDepthMS; dev.queue.onSubmittedWorkDone().then(() => g.destroy()); }
    A.glassDepthMS = dev.createTexture({ size: [w, h, 1], format: 'depth24plus', sampleCount: 4,
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING });
    A.pDepthFor = null;                                  // the particles' depth groups follow the targets
    // the ambient occlusion and its blur, at half resolution (▸ Ambient occlusion)
    if (A.aoT) { const a = A.aoT, a2 = A.aoT2; dev.queue.onSubmittedWorkDone().then(() => { a.destroy(); a2.destroy(); }); }
    A.aoW = Math.max(1, (w + 1) >> 1); A.aoH = Math.max(1, (h + 1) >> 1);
    const aoTex = () => dev.createTexture({ size: [A.aoW, A.aoH, 1], format: 'r8unorm',
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_SRC });
    A.aoT = aoTex(); A.aoT2 = aoTex();
    A.aoFor = null; A.frameBG = null;
    A.decalBG2 = null;
    A.scene = tgt(w, h, 'rgba16float');
    // the light shafts' half-resolution march (rgb light, a distance)
    A.shaftW = Math.max(1, (w + 1) >> 1); A.shaftH = Math.max(1, (h + 1) >> 1);
    A.shaftT = tgt(A.shaftW, A.shaftH, 'rgba16float');
    A.depthBG = dev.createBindGroup({ layout: A.depthBGL, entries: [
      { binding: 0, resource: vw(A.depthMS) }, { binding: 1, resource: { buffer: A.depthUB } } ] });
    A.shaftCompBG = dev.createBindGroup({ layout: A.shaftCompBGL, entries: [
      { binding: 0, resource: vw(A.depthMS) }, { binding: 1, resource: vw(A.shaftT) },
      { binding: 2, resource: { buffer: A.depthUB } } ] });
    const qw = Math.max(1, w >> 2), qh = Math.max(1, h >> 2);
    A.bloomA = tgt(qw, qh, 'rgba16float'); A.bloomB = tgt(qw, qh, 'rgba16float');
    A.brightBG = dev.createBindGroup({ layout: A.postBGL, entries: [
      { binding: 0, resource: vw(A.scene) }, { binding: 1, resource: A.linSampler } ] });
    A.blurBG = [
      dev.createBindGroup({ layout: A.blurBGL, entries: [
        { binding: 0, resource: vw(A.bloomA) }, { binding: 1, resource: A.linSampler },
        { binding: 2, resource: { buffer: A.blurUB[0] } } ] }),
      dev.createBindGroup({ layout: A.blurBGL, entries: [
        { binding: 0, resource: vw(A.bloomB) }, { binding: 1, resource: A.linSampler },
        { binding: 2, resource: { buffer: A.blurUB[1] } } ] }) ];
    dev.queue.writeBuffer(A.blurUB[0], 0, new Float32Array([1.6 / qw, 0, 0, 0]));
    dev.queue.writeBuffer(A.blurUB[1], 0, new Float32Array([0, 1.6 / qh, 0, 0]));
    A.compBG = dev.createBindGroup({ layout: A.compBGL, entries: [
      { binding: 0, resource: vw(A.scene) }, { binding: 1, resource: vw(A.bloomA) },
      { binding: 2, resource: A.linSampler }, { binding: 3, resource: { buffer: A.compUB } },
      { binding: 4, resource: { buffer: A.S.autoExposureBuffer || BlissWebGPU.autoExposureBuffer } } ] });
  }

  // ---- BIG ROOMS: per-instance culling and levels of detail (2026-11-26) ----------------
  // docs/lighting.md ▸ Big rooms. Every instance is culled for every pass it could show up in
  // (the view, each sun cascade, each cube face being redrawn) by its bounding sphere, and the
  // ones that pass are copied, pass after pass, into ONE compacted instance buffer (A.cullBuf);
  // each pass draws ranges of it. Before, the unit was the draw command: 3,000 props share one
  // (mesh, material) bucket, so all 3,000 went through every pass. Now the view draws the
  // racks in front of it, a cascade the casters inside its box, a lamp's cube face the
  // props within its reach on that side.
  // LEVELS OF DETAIL: a mesh `X` with meshes `X_LOD1`, `X_LOD2` … (tools/mesh_compiler.py makes
  // them from a kit's *_LODn nodes) draws level n while its bounding sphere covers less than
  // LOD_COVER[n] of the screen's height (× project.json lighting.lod_bias). The level is picked
  // once a frame from the camera, and the shadow passes draw the same level. The base mesh's
  // texture and the draw command's material serve every level.
  const LOD_COVER = [Infinity, 0.12, 0.05, 0.02, 0.008, 0.003];
  const LOD_MAX = LOD_COVER.length;
  function ensureCull(n) {
    if (A.sph && A.sph.length >= n * 4) return;
    const cap = Math.max(1024, n * 2);
    A.sph = new Float32Array(cap * 4);
    A.lodOf = new Uint8Array(cap); A.castOf = new Uint8Array(cap); A.inView = new Uint8Array(cap);
    A.cmdOf = new Uint16Array(cap); A.cand = new Int32Array(cap);
    A.tmpL = [...Array(LOD_MAX).keys()].map(() => new Int32Array(cap));
    A.tmpN = new Int32Array(LOD_MAX);
  }
  function cullReserve(more) {
    const need = (A.cw + more) * INST_FLOATS;
    if (A.occWant && (!A.slotK || A.slotK.length < A.cw + more)) {
      const ns = new Int32Array(Math.max(16384, (A.cw + more) * 2)); if (A.slotK) ns.set(A.slotK); A.slotK = ns; }
    if (A.cullF && A.cullF.length >= need) return;
    const nf = new Float32Array(Math.max(need * 1.5, INST_FLOATS * 8192) | 0);
    if (A.cullF) nf.set(A.cullF.subarray(0, A.cw * INST_FLOATS));
    A.cullF = nf;
  }
  // instances of draw command c that pass `test` (indices from..to of `list`, or the run
  // from..to itself when list is null) -> the compacted array, grouped by level; one range
  // [c, level, first, count] per level onto `out`
  function emitCmd(inst, c, from, to, list, test, out) {
    const levels = A.chains[c].length, T = A.tmpL, cnt = A.tmpN, lod = A.lodOf;
    cnt.fill(0, 0, levels);
    for (let j = from; j < to; j++) {
      const k = list ? list[j] : j;
      if (!test(k)) continue;
      const L = lod[k]; T[L][cnt[L]++] = k;
    }
    for (let L = 0; L < levels; L++) {
      const n = cnt[L]; if (!n) continue;
      cullReserve(n);
      const F = A.cullF, t = T[L]; let w = A.cw * INST_FLOATS;
      // runs of consecutive instances (a shelf of books in one bucket) go in one copy
      for (let j = 0; j < n;) {
        const a = t[j]; let j2 = j + 1;
        while (j2 < n && t[j2] === t[j2 - 1] + 1) j2++;
        const len = (j2 - j) * INST_FLOATS;
        // a short run copied by hand (no subarray: garbage walk 0.4 GB), a long one natively (boot pair 20261213-1532: the
        // hand copy of a whole room's run in the first, still cold frames put the first view ~65 ms later)
        const o = a * INST_FLOATS;
        if (len <= 16 * INST_FLOATS) for (let q = 0; q < len; q++) F[w + q] = inst[o + q];
        else F.set(inst.subarray(o, o + len), w);
        w += len; j = j2;
      }
      if (A.occWant) { const SK = A.slotK; for (let j = 0; j < n; j++) SK[A.cw + j] = t[j]; }   // the occlusion probe's map
      out.push(c, L, A.cw, n); A.cw += n;
    }
  }
  // every caster in an ascending index list, by draw command
  function emitList(inst, list, n, test, out, noCast) {
    for (let j = 0; j < n;) {
      const c = A.cmdOf[list[j]]; let j2 = j + 1;
      while (j2 < n && A.cmdOf[list[j2]] === c) j2++;
      if (!noCast[c]) emitCmd(inst, c, j, j2, list, test, out);
      j = j2;
    }
  }
  // Once a frame: each instance's world sphere, whether it casts, its level, whether the view
  // can see it, and the box around every caster (the ROOM, when only the occupied room is
  // drawn — the cascades and the clusters fit themselves to it).
  function prepCull(inst, drawList, meshes, meshFor, X, noCast, eye, pf, screenH) {
    const cmds = drawList[0];
    let n = 0;
    for (let c = 0; c < cmds; c++) n = Math.max(n, drawList[2 + c * 3] + drawList[3 + c * 3]);
    ensureCull(n);
    A.cw = 0; A.nInst = n;
    const P = A.fpl, sph = A.sph, cullPx = CFG.cullPixels, bias = CFG.lodBias, small = CFG.smallCaster;
    const chains = A.chains || (A.chains = []);
    chains.length = cmds;
    let x0 = Infinity, y0 = Infinity, z0 = Infinity, x1 = -Infinity, y1 = -Infinity, z1 = -Infinity;
    const st = A.stats; st.lodInstances = [0, 0, 0, 0, 0, 0];
    for (let c = 0; c < cmds; c++) {
      const tIdx = drawList[1 + c * 3];
      const base = meshes[meshFor(tIdx)] || null;
      const chain = [base];
      if (!base) {
        // NOT HERE (2026-12-17): not drawn, and no shadow, and no part of the room's box (it was the placeholder cube)
        chains[c] = chain;
        for (let k = drawList[2 + c * 3], e = k + drawList[3 + c * 3]; k < e; k++) {
          const o = k * INST_FLOATS;
          sph[k * 4] = inst[o]; sph[k * 4 + 1] = inst[o + 1]; sph[k * 4 + 2] = inst[o + 2]; sph[k * 4 + 3] = 0;
          A.cmdOf[k] = c; A.castOf[k] = 0; A.inView[k] = 0; A.lodOf[k] = 0;
        }
        continue;
      }
      const more = X.lods ? X.lods(tIdx) : null;
      if (more) for (const slot of more) {
        const lm = meshes[slot];
        if (!lm || !lm.vb || lm.pendingUpload) break;
        chain.push(lm);
      }
      chains[c] = chain;
      const levels = chain.length;
      const bc = (base && base.bc) || [0, 0, 0], br = (base && (base.br || base.radius)) || 2.5;
      const bh = (base && base.bh) || [br, br, br];
      const first = drawList[2 + c * 3], count = drawList[3 + c * 3];
      const nc = noCast[c];
      for (let k = first; k < first + count; k++) {
        const o = k * INST_FLOATS, s = inst[o + 7];
        const sx = inst[o + 12], sy = inst[o + 13], sz = inst[o + 14], smax = Math.max(sx, sy, sz);
        const qx = inst[o + 3], qy = inst[o + 4], qz = inst[o + 5], qw = inst[o + 6];
        const vx = bc[0] * s * sx, vy = bc[1] * s * sy, vz = bc[2] * s * sz;
        // v + 2 q × (q × v + w v)
        const ax = qy * vz - qz * vy + qw * vx, ay = qz * vx - qx * vz + qw * vy, az = qx * vy - qy * vx + qw * vz;
        const cx = inst[o] + vx + 2 * (qy * az - qz * ay);
        const cy = inst[o + 1] + vy + 2 * (qz * ax - qx * az);
        const cz = inst[o + 2] + vz + 2 * (qx * ay - qy * ax);
        const r = br * s * smax;
        sph[k * 4] = cx; sph[k * 4 + 1] = cy; sph[k * 4 + 2] = cz; sph[k * 4 + 3] = r;
        A.cmdOf[k] = c;
        const casts = !nc && (inst[o + 11] & 1) ? (r < small ? 2 : 1) : 0;
        A.castOf[k] = casts;
        const dx = cx - eye[0], dy = cy - eye[1], dz = cz - eye[2];
        const d = Math.sqrt(dx * dx + dy * dy + dz * dz);
        const cov = d > r ? r * pf / d : 1e9;                 // the sphere's share of the screen height
        let vis = 1;
        if (d > r && !A.noCull) {
          if (cov * screenH < cullPx) vis = 0;                 // smaller than a pixel or so
          else for (let p = 0; p < 24; p += 4)
            if (P[p] * cx + P[p + 1] * cy + P[p + 2] * cz + P[p + 3] < -r) { vis = 0; break; }
        }
        A.inView[k] = vis;
        let L = 0;
        const cv = cov * bias;
        while (!A.noLod && L + 1 < levels && cv < LOD_COVER[L + 1]) L++;
        A.lodOf[k] = L;
        if (vis) st.lodInstances[L]++;
        if (casts) {
          // the room's box from each caster's turned BOX, not its sphere: a 20 m wall's sphere
          // is 20 m tall, and three of them made a 10 m hall look like a 40 m one
          const x2 = qx * qx, y2 = qy * qy, z2 = qz * qz;
          const ex = s * (Math.abs(1 - 2 * (y2 + z2)) * bh[0] + Math.abs(2 * (qx * qy - qz * qw)) * bh[1] + Math.abs(2 * (qx * qz + qy * qw)) * bh[2]);
          const ey = s * (Math.abs(2 * (qx * qy + qz * qw)) * bh[0] + Math.abs(1 - 2 * (x2 + z2)) * bh[1] + Math.abs(2 * (qy * qz - qx * qw)) * bh[2]);
          const ez = s * (Math.abs(2 * (qx * qz - qy * qw)) * bh[0] + Math.abs(2 * (qy * qz + qx * qw)) * bh[1] + Math.abs(1 - 2 * (x2 + y2)) * bh[2]);
          if (cx - ex < x0) x0 = cx - ex; if (cy - ey < y0) y0 = cy - ey; if (cz - ez < z0) z0 = cz - ez;
          if (cx + ex > x1) x1 = cx + ex; if (cy + ey > y1) y1 = cy + ey; if (cz + ez > z1) z1 = cz + ez;
        }
      }
    }
    // the room's sphere, on a half-metre grid so a carried prop does not make it swim
    if (x1 >= x0) {
      const q = v => Math.round(v * 2) / 2;
      A.room = [q((x0 + x1) / 2), q((y0 + y1) / 2), q((z0 + z1) / 2),
                Math.ceil(Math.hypot(x1 - x0, y1 - y0, z1 - z0)) / 2 + 0.5];
    } else A.room = null;
  }
  // the view frustum's planes from the 0..1-depth VP (Gribb–Hartmann), normalised
  function frustumPlanes(M) {
    const P = A.fpl || (A.fpl = new Float32Array(24));
    const row = r => [M[r], M[4 + r], M[8 + r], M[12 + r]];
    const r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
    const pl = [r3.map((v, i) => v + r0[i]), r3.map((v, i) => v - r0[i]), r3.map((v, i) => v + r1[i]),
                r3.map((v, i) => v - r1[i]), r2, r3.map((v, i) => v - r2[i])];
    pl.forEach((p, i) => { const l = Math.hypot(p[0], p[1], p[2]) || 1; for (let k = 0; k < 4; k++) P[i * 4 + k] = p[k] / l; });
    return P;
  }
  // a sphere against a cascade's ortho box (M: its light VP, 0..1 depth)
  function sphereInOrtho(M, k, sx, sy, sz) {
    const S = A.sph, x = S[k * 4], y = S[k * 4 + 1], z = S[k * 4 + 2], r = S[k * 4 + 3];
    const px = M[0] * x + M[4] * y + M[8] * z + M[12], py = M[1] * x + M[5] * y + M[9] * z + M[13];
    const pz = M[2] * x + M[6] * y + M[10] * z + M[14];
    if (sx === undefined) { sx = Math.hypot(M[0], M[4], M[8]); sy = Math.hypot(M[1], M[5], M[9]); sz = Math.hypot(M[2], M[6], M[10]); }
    const rx = r * sx, ry = r * sy, rz = r * sz;
    return !(px - rx > 1 || px + rx < -1 || py - ry > 1 || py + ry < -1 || pz + rz < 0 || pz - rz > 1);
  }
  // a sphere against one 90° cube face of a light at p (face: +X -X +Y -Y +Z -Z)
  function sphereInFace(k, p, face) {
    const S = A.sph, r = S[k * 4 + 3];
    const rel = [S[k * 4] - p[0], S[k * 4 + 1] - p[1], S[k * 4 + 2] - p[2]];
    const ax = face >> 1, a = (face & 1 ? -1 : 1) * rel[ax];
    const rr = r * Math.SQRT2;
    if (a + r <= 0) return false;
    for (let b = 0; b < 3; b++) if (b !== ax && (a - rel[b] < -rr || a + rel[b] < -rr)) return false;
    return true;
  }

  // ---- the sun's cascades --------------------------------------------------------
  const _lv = m4(), _lp = m4();
  // ROOM FIT (2026-11-26): indoors, the far slices of the view are bigger than the room that
  // is drawn. A slice whose sphere is bigger than the room's covers the room instead (the
  // whole room, from a fixed centre and size: no swim at all as the view turns), takes the
  // rest of the view's depth, and the slices after it are not drawn. Returns how many are.
  function cascades(eye, basis, fovY, aspect, sunFwd, dist, out, splits, texels, room) {
    const R = basis.subarray(0, 3), U = basis.subarray(3, 6), Fw = basis.subarray(6, 9);
    const near = 0.5, lam = 0.7;
    const edge = i => lam * near * Math.pow(dist / near, i / CASCADES) + (1 - lam) * (near + (dist - near) * i / CASCADES);
    const th = Math.tan(fovY / 2);
    const up = Math.abs(sunFwd[1]) > 0.99 ? [1, 0, 0] : [0, 1, 0];
    for (let i = 0; i < CASCADES; i++) {
      const d0 = i === 0 ? near : edge(i), d1 = edge(i + 1);
      splits[i] = d1;
      // the slice's bounding sphere: centred on the view axis where it is smallest
      const h1 = d1 * th, w1 = h1 * aspect;
      const far2 = h1 * h1 + w1 * w1;
      const h0 = d0 * th, w0 = h0 * aspect, near2 = h0 * h0 + w0 * w0;
      let zc = (d0 + d1) / 2 + (far2 - near2) / (2 * (d1 - d0));
      zc = Math.min(Math.max(zc, d0), d1);
      const rad = Math.sqrt(Math.max((d1 - zc) * (d1 - zc) + far2, (zc - d0) * (zc - d0) + near2));
      let r = Math.ceil(rad * 4) / 4;                           // a stable size: no swim as the view turns
      let c = [eye[0] + Fw[0] * zc, eye[1] + Fw[1] * zc, eye[2] + Fw[2] * zc];
      const fit = room && room[3] < r;
      if (fit) { c = [room[0], room[1], room[2]]; r = room[3]; }
      // snap the centre to the shadow map's texel grid in light space, so it does not shimmer
      lookDir([0, 0, 0], sunFwd, up, _lv);
      const texel = 2 * r / CFG.cascadeSize;
      let lx = _lv[0] * c[0] + _lv[4] * c[1] + _lv[8] * c[2];
      let ly = _lv[1] * c[0] + _lv[5] * c[1] + _lv[9] * c[2];
      const lz = _lv[2] * c[0] + _lv[6] * c[1] + _lv[10] * c[2];
      lx = Math.floor(lx / texel) * texel; ly = Math.floor(ly / texel) * texel;
      // reach back toward the sun for casters outside the slice (a roof above the camera)
      const back = Math.max(60, r * 2);
      ortho(lx - r, lx + r, ly - r, ly + r, -(lz + r + back), -(lz - r), _lp);
      mul(_lp, _lv, out[i]);
      texels[i] = texel;
      if (fit) {                                                  // the room: nothing beyond it to cover
        for (let j = i; j < CASCADES; j++) { splits[j] = 1e5; texels[j] = texel; if (j > i) out[j].set(out[i]); }
        return i + 1;
      }
    }
    return CASCADES;
  }

  // ---- the frame ------------------------------------------------------------------
  // X: { lights, lightCount, lightStride, env, drawMats, material(c), basis, fovY, time }
  const _vp = m4(), _inv = m4(), _cub = m4(), _cv = m4(), _tmp = m4();
  const _casc = [m4(), m4(), m4()], _splits = [0, 0, 0], _texels = [0, 0, 0];
  // ---- FAR FROM THE ORIGIN (2026-12-20: a bedroom 7.75 km out flickered, wall panels through their plaster) ----
  // A vertex's world position is float32: 7.75 km out it is rounded to half a millimetre, and vp × it (a sum of
  // kilometre-sized products that cancel to a few metres) loses the centimetres two faces' depth order turns on. So
  // every pass projects RELATIVE to a point near the eye, ORG (the eye snapped to ORG_SNAP m, so it moves seldom):
  // the CPU makes vp × translate(ORG) in float64 (vpo), the shader projects (iPos − org) + the vertex's offset, which
  // is exact to a few micrometres. The shadow passes do the same with their own matrices; the mesh pass's position
  // varying is relative too (its screen derivatives are the face's normal). Lights, fog and the rest stay world.
  const ORG_SNAP = 64;
  const ORG = [0, 0, 0], _vpo = m4(), _cascO = [m4(), m4(), m4()], _shO = new Float32Array(20);
  // out = M × translate(O), in float64 (M column-major, as the engine's matrices are)
  function shiftM(M, O, out) {
    for (let r = 0; r < 4; r++) {
      out[r] = M[r]; out[4 + r] = M[4 + r]; out[8 + r] = M[8 + r];
      out[12 + r] = M[r] * O[0] + M[4 + r] * O[1] + M[8 + r] * O[2] + M[12 + r];
    }
    return out;
  }
  // a shadow pass's uniform: its matrix shifted, and the origin (SU)
  function shadowU(M) { shiftM(M, ORG, _shO); _shO[16] = ORG[0]; _shO[17] = ORG[1]; _shO[18] = ORG[2]; _shO[19] = 1; return _shO; }
  // the mesh (its level) the view drew this frame for an instance, or null: for the outlines
  function drawnMesh(slot) {
    if (slot >= A.nInst || !A.inView[slot]) return null;
    const ch = A.chains[A.cmdOf[slot]];
    return ch ? ch[A.lodOf[slot]] || ch[0] : null;
  }
  function render(S, VP, EYE, ENV, inst, drawList, meshFor, sprites, X, sprDraw, invert4) {
    const dev = A.dev;
    if (S.width !== A.w || S.height !== A.h || !A.scene) resize(S.width, S.height);
    const cmds = drawList[0];
    let draws = 0;
    const st = A.stats; st.sunPasses = 0; st.cubeFaces = 0; st.cubeSkipped = 0; st.shadowDraws = 0;
    // depth to WebGPU's 0..1: the engine's VP is GL-style (-1..1), so z' = (z + w) / 2
    for (let c = 0; c < 4; c++) {
      _vp[c * 4] = VP[c * 4]; _vp[c * 4 + 1] = VP[c * 4 + 1]; _vp[c * 4 + 3] = VP[c * 4 + 3];
      _vp[c * 4 + 2] = 0.5 * VP[c * 4 + 2] + 0.5 * VP[c * 4 + 3];
    }
    X.vp01 = _vp; X.invert4 = invert4;
    // (▸ Far from the origin: the shell's, so the outlines it draws over this land on this depth; else the same rule)
    for (let k = 0; k < 3; k++) ORG[k] = S.org ? S.org[k] : Math.round(EYE[k] / ORG_SNAP) * ORG_SNAP;
    const basis = X.basis, aspect = S.width / Math.max(1, S.height);
    const pf = 1 / Math.tan(X.fovY / 2);
    // ---- 0. every instance: its sphere, its level, whether the view sees it; the room ----
    const t0 = performance.now();
    const meshes = S.meshes;
    // a MATERIAL may say it casts no shadow (glass, a flame: .bmat "cast_shadows": false; the
    // importer writes it for emissive-dominant and transparent glTF materials). Per draw command,
    // on top of MeshRenderer.cast_shadows per object.
    const noCast = A.noCast && A.noCast.length >= cmds ? A.noCast : (A.noCast = new Uint8Array(Math.max(64, cmds)));
    // GLASS per draw command: its opacity (1 opaque). A pane under 0.5 casts no shadow; on Low
    // (simple shading) a nearly clear one (under 0.35) is left out altogether: the cheap path
    const glassOp = A.glassOp && A.glassOp.length >= cmds ? A.glassOp : (A.glassOp = new Float32Array(Math.max(64, cmds)));
    for (let c = 0; c < cmds; c++) {
      const mt = X.material(c);
      const op = mt && mt.def ? glassOpacity(mt.def) : 1;
      glassOp[c] = op;
      noCast[c] = mt && castsNone(mt.def) ? 1 : 0;
    }
    frustumPlanes(_vp);
    // the animated instances' joint palettes (docs/animation.md), then what rides their sockets
    // (attachPose moves those instances): both BEFORE the cull, so it sees a carried prop where
    // it is drawn. Each instance's draw command and mesh come first.
    mapCommands(drawList, meshes, meshFor);
    st.animated = X.animCount ? posePalettes(X) : 0;
    st.attached = X.attachCount ? attachPose(inst, X) : 0;
    prepCull(inst, drawList, meshes, meshFor, X, noCast, EYE, pf, S.height);
    st.prepMs = performance.now() - t0;          // of cullMs: every instance's sphere, level and view test
    const room = A.room;
    const roomFar = room ? Math.hypot(EYE[0] - room[0], EYE[1] - room[1], EYE[2] - room[2]) + room[3] : 0;
    // ---- the lights -> the GPU records ----
    const Ls = X.lights, LS = X.lightStride;
    let nl = 0, sun = null;
    const LF = A.lightF;
    const cubes = [];
    const beamOf = A.beamOf || (A.beamOf = new Uint32Array(BEAM_MAX));
    let nBeam = 0;
    for (let i = 0; i < X.lightCount && nl < MAX_LIGHTS; i++) {
      const o = i * LS;
      if (Ls[o] === 0) { sun = o; continue; }
      const g = nl * LIGHT_F32;
      LF[g] = Ls[o + 1]; LF[g + 1] = Ls[o + 2]; LF[g + 2] = Ls[o + 3]; LF[g + 3] = Ls[o + 4];
      // colours arrive in display space; light them in linear
      const k = Ls[o + 19];
      LF[g + 4] = Math.pow(Ls[o + 5], 2.2) * k; LF[g + 5] = Math.pow(Ls[o + 6], 2.2) * k; LF[g + 6] = Math.pow(Ls[o + 7], 2.2) * k;
      LF[g + 7] = Ls[o];
      LF[g + 8] = Ls[o + 8]; LF[g + 9] = Ls[o + 9]; LF[g + 10] = Ls[o + 10]; LF[g + 11] = Ls[o + 11];
      let slot = Ls[o + 13];
      if (slot >= A.cubeSlots) slot = -1;
      // a spot light's beam (record float 20, when the engine sends it): its density in the air
      const beam = Ls[o] === 2 && LS > 20 ? Math.max(0, Ls[o + 20]) : 0;
      LF[g + 12] = Ls[o + 12]; LF[g + 13] = slot; LF[g + 14] = Ls[o + 14]; LF[g + 15] = beam;
      if (beam > 0 && nBeam < BEAM_MAX) beamOf[nBeam++] = nl;
      if (slot >= 0) cubes.push({ slot, rec: o });
      nl++;
    }
    if (nl) dev.queue.writeBuffer(A.lightSB, 0, LF, 0, nl * LIGHT_F32);
    // ---- frame uniforms ----
    const fu = A.fu; fu.fill(0);
    fu.set(_vp, 0);
    fu[16] = EYE[0]; fu[17] = EYE[1]; fu[18] = EYE[2]; fu[19] = X.time;
    for (let k = 0; k < 3; k++) { fu[20 + k] = basis[k]; fu[24 + k] = basis[3 + k]; fu[28 + k] = basis[6 + k]; }
    const sunShadows = sun !== null && Ls[sun + 13] >= 0;
    if (sun !== null) {
      fu[32] = -Ls[sun + 8]; fu[33] = -Ls[sun + 9]; fu[34] = -Ls[sun + 10]; fu[35] = 1;
      const ks = Ls[sun + 19];
      fu[36] = Math.pow(Ls[sun + 5], 2.2) * ks; fu[37] = Math.pow(Ls[sun + 6], 2.2) * ks; fu[38] = Math.pow(Ls[sun + 7], 2.2) * ks;
      fu[39] = sunShadows ? 1 : 0;
    }
    const E = X.env;
    const lin = v => Math.pow(Math.max(0, v), 2.2);
    fu[40] = lin(E[0]); fu[41] = lin(E[1]); fu[42] = lin(E[2]); fu[43] = E[11];
    fu[44] = lin(E[3]); fu[45] = lin(E[4]); fu[46] = lin(E[5]);
    fu[48] = lin(E[6]); fu[49] = lin(E[7]); fu[50] = lin(E[8]); fu[51] = E[9];
    // the clusters' depth slices end at the far side of the room (they spread over 250 m
    // otherwise, and a 30 m hall would use two thirds of them)
    const cNear = 0.5, cFar = room ? Math.min(250, Math.max(10, roomFar)) : 250;
    fu[52] = E[10]; fu[53] = cNear; fu[54] = cFar; fu[55] = Math.log(cFar / cNear);
    fu[56] = S.width; fu[57] = S.height; fu[58] = 1 / S.width; fu[59] = 1 / S.height;
    fu[60] = pf / aspect; fu[61] = pf; fu[62] = nl; fu[63] = CASCADES;
    if (sunShadows) {
      const sf = [Ls[sun + 8], Ls[sun + 9], Ls[sun + 10]];
      A.cascN = cascades(EYE, basis, X.fovY, aspect, sf, Math.max(2, Ls[sun + 17]), _casc, _splits, _texels,
                         CFG.regionFit ? room : null);
    } else { _splits[0] = _splits[1] = _splits[2] = -1; A.cascN = 0; }
    fu[64] = sunShadows ? _splits[0] : -1; fu[65] = sunShadows ? _splits[1] : -1; fu[66] = sunShadows ? _splits[2] : -1;
    fu[67] = CFG.cubeSize;
    for (let i = 0; i < CASCADES; i++) fu.set(shiftM(_casc[i], ORG, _cascO[i]), 68 + 16 * i);   // (looked up relative)
    fu[116] = _texels[0]; fu[117] = _texels[1]; fu[118] = _texels[2];
    // atmo.w: how far a light shaft is marched — to the room's far side, not past it
    fu[120] = E[19] || 0; fu[121] = X.time; fu[122] = CFG.shaftSteps; fu[123] = room ? roomFar : 1e5;
    // the sky's colour now (an Atmosphere's hour, or the Environment's): paper-light windows
    fu[124] = lin(E[13] || 0); fu[125] = lin(E[14] || 0); fu[126] = lin(E[15] || 0); fu[127] = CFG.shading === 0 ? 0 : 1;
    // the ambient occlusion: the room's floor (never occluded) and whether it runs this frame
    const aoOn = CFG.ssao === 1 && CFG.aoStrength > 0 && !!(A.aoPipe && A.aoBlurPipe && A.glassDepthPipe && A.meshPipeLE);
    fu[128] = lin(E[21] || 0); fu[129] = lin(E[22] || 0); fu[130] = lin(E[23] || 0); fu[131] = aoOn ? 1 : 0;
    fu[132] = CFG.specAA === 0 ? 0 : 1;                                // specular anti-aliasing
    fu[133] = CFG.wear === 0 ? 0 : 1;                                  // the wear layer (▸ Wear)
    const SD = A.shadowDiag;                                           // the cube shadow receiver (▸ Shadow acne)
    fu[136] = SD.noff; fu[137] = SD.geo; fu[138] = SD.slopeOff; fu[139] = SD.zbias; fu[140] = SD.fade; fu[141] = SD.tanFix;
    fu.set(shiftM(_vp, ORG, _vpo), 144);                               // F.vpo, F.org (▸ Far from the origin)
    fu[160] = ORG[0]; fu[161] = ORG[1]; fu[162] = ORG[2]; fu[163] = 1;
    dev.queue.writeBuffer(A.frameUB, 0, fu, 0, 164);              // to F.org
    // the composite: the exposure, and the heat shimmers projected onto the screen
    {
      const cu = A.compU || (A.compU = new Float32Array(60));
      cu.fill(0); cu[0] = E[11] || 1;
      gradeInto(cu, 48, S.width / Math.max(1, S.height));
      let ns = 0;
      const SH = X.shimmers, SS = X.shimmerStride || 8;
      for (let k = 0; k < (X.shimmerCount || 0) && ns < 8; k++) {
        const o = k * SS, x = SH[o], y = SH[o + 1], z = SH[o + 2];
        const cx = VP[0] * x + VP[4] * y + VP[8] * z + VP[12], cy = VP[1] * x + VP[5] * y + VP[9] * z + VP[13];
        const w = VP[3] * x + VP[7] * y + VP[11] * z + VP[15];
        if (w < 0.1) continue;                                         // behind the eye, or at it
        const g = 8 + ns * 4;
        cu[g] = cx / w * 0.5 + 0.5; cu[g + 1] = 0.5 - cy / w * 0.5;
        cu[g + 2] = SH[o + 3] * pf / w * 0.5;                          // the radius, as a share of the height
        cu[g + 3] = SH[o + 4];
        cu[40 + ns] = SH[o + 5];
        ns++;
      }
      cu[4] = ns; cu[5] = X.time % 1000; cu[6] = S.width / Math.max(1, S.height);
      A.stats.shimmers = ns;
      dev.queue.writeBuffer(A.compUB, 0, cu);
    }

    const enc = dev.createCommandEncoder();
    const timing = !!(X.onGpuTimes && A.qs);
    // a pass in the MIDDLE of a timed run (the second of three cascades, a middle cube face)
    // writes no timestamp at all: timestampWrites with neither index is a validation error that
    // drops the whole frame — which is what every timed frame with three cascades did until
    // 2026-11-26 (found measuring the big hall)
    const tsw = (i, begin, end) => timing && (begin || end) ? Object.assign({ querySet: A.qs },
      begin ? { beginningOfPassWriteIndex: 2 * i } : {}, end ? { endOfPassWriteIndex: 2 * i + 1 } : {}) : undefined;
    const markEmpty = i => { if (timing) enc.beginComputePass({ timestampWrites: tsw(i, true, true) }).end(); };
    // ---- the passes' instances: culled per pass into one compacted buffer ----
    const run = (c, list, test, out) => emitCmd(inst, c, drawList[2 + c * 3], drawList[2 + c * 3] + drawList[3 + c * 3], list, test, out);
    const inView = A.inView, castOf = A.castOf;
    const viewR = A.viewR || (A.viewR = []); viewR.length = 0;
    const glassR = A.glassR || (A.glassR = []); glassR.length = 0;
    const lowGlass = CFG.shading === 0;
    let nGlass = 0;
    // (A.visOnly, a measuring switch: only what the occlusion probe saw)
    const seen = A.visOnly && A.occSeen ? A.occSeen : null;
    for (let c = 0; c < cmds; c++) if (glassOp[c] >= 0.999)
      run(c, null, seen ? k => inView[k] === 1 && seen[k] === 1 : k => inView[k] === 1, viewR);
    {
      // the glass instances in view, far to near (each its own range: a pane over a pane composes right)
      const gl = A.glassList || (A.glassList = []); gl.length = 0;
      const S4 = A.sph;
      for (let c = 0; c < cmds; c++) {
        if (glassOp[c] >= 0.999) continue;
        if (lowGlass && glassOp[c] < 0.35) continue;            // Low: a clear pane is left out
        const first = drawList[2 + c * 3], count = drawList[3 + c * 3];
        for (let k = first; k < first + count; k++) {
          if (inView[k] !== 1) continue;
          const dx = S4[k * 4] - EYE[0], dy = S4[k * 4 + 1] - EYE[1], dz = S4[k * 4 + 2] - EYE[2];
          gl.push(dx * dx + dy * dy + dz * dz, k);
        }
      }
      const order = [];
      for (let j = 0; j < gl.length; j += 2) order.push(j);
      order.sort((p, q) => gl[q] - gl[p]);
      for (const j of order) { const k = gl[j + 1]; emitCmd(inst, A.cmdOf[k], 0, 1, [k], () => true, glassR); }
      nGlass = order.length;
    }
    st.glass = nGlass;
    const cascR = A.cascR || (A.cascR = [[], [], []]);
    const nCasc = sunShadows && cmds ? A.cascN : 0;
    for (let i = 0; i < CASCADES; i++) {
      cascR[i].length = 0;
      if (i >= nCasc) continue;
      const M = _casc[i];
      const nc = A.noCull;
      const sx = Math.hypot(M[0], M[4], M[8]), sy = Math.hypot(M[1], M[5], M[9]), sz = Math.hypot(M[2], M[6], M[10]);
      // a small caster (castOf 2) casts no sun shadow
      for (let c = 0; c < cmds; c++) if (!noCast[c]) run(c, null, k => castOf[k] === 1 && (nc || sphereInOrtho(M, k, sx, sy, sz)), cascR[i]);
    }
    // the cube shadows that are dirty (the C++ side decides which, at most `shadow_updates`
    // a frame, nearest first); each face draws the casters within the light's reach on its side
    const faces = [];
    for (const cb of cubes) {
      const o = cb.rec, e = Ls[o + 15];
      const dirty = Ls[o + 16] > 0.5 || A.cubeDrawn[cb.slot] !== e;
      if (!dirty) { st.cubeSkipped++; continue; }
      A.cubeDrawn[cb.slot] = e;
      const p = [Ls[o + 1], Ls[o + 2], Ls[o + 3]], r = Ls[o + 4];
      const cand = A.cand, S4 = A.sph, nI = A.nInst, near = Math.min(r, CFG.smallReach);
      let nc = 0;
      for (let k = 0; k < nI; k++) {
        const cs = castOf[k];
        if (!cs) continue;
        const dx = S4[k * 4] - p[0], dy = S4[k * 4 + 1] - p[1], dz = S4[k * 4 + 2] - p[2];
        const rr = (cs === 2 ? near : r) + S4[k * 4 + 3];     // the same rule as the C++ light list's hash
        if (A.noCull || dx * dx + dy * dy + dz * dz < rr * rr) cand[nc++] = k;
      }
      persp90(CUBE_NEAR, r, _cub);
      // a spot only needs the faces its cone can reach
      const spot = Ls[o] === 2, sd = [Ls[o + 8], Ls[o + 9], Ls[o + 10]];
      const reach = spot ? Math.cos(Math.min(Math.PI, Math.acos(Math.max(-1, Math.min(1, Ls[o + 11]))) + 0.96)) : -2;
      for (let f = 0; f < 6; f++) {
        const D = CUBE_DIRS[f];
        if (spot && D[0] * sd[0] + D[1] * sd[1] + D[2] * sd[2] < reach) continue;
        lookDir(p, D, CUBE_UPS[f], _cv);
        const M = mul(_cub, _cv, m4());
        const ranges = [];
        emitList(inst, cand, nc, A.noCull ? () => true : k => sphereInFace(k, p, f), ranges, noCast);
        faces.push({ layer: cb.slot * 6 + f, M, p, r, f, ranges });
      }
    }
    // ONE upload for every pass
    if (A.cw) {
      const bytes = A.cw * INST_STRIDE;
      if (!A.cullBuf || A.cullBuf.size < bytes) {
        if (A.cullBuf) A.cullBuf.destroy();
        A.cullBuf = dev.createBuffer({ size: Math.ceil(Math.max(bytes * 1.5, 65536) / 4) * 4,
                                       usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
      }
      dev.queue.writeBuffer(A.cullBuf, 0, A.cullF, 0, A.cw * INST_FLOATS);
    }
    st.cullMs = performance.now() - t0;
    let tris = 0, shadowInst = 0;
    const viewNames = ST.view; viewNames.clear();
    // plain / skinned: the pass's pipeline and its skinned twin; palGroup: where the twin's
    // palettes bind (a skinned mesh swaps the twin in for its ranges, docs/animation.md)
    const drawRanges = (pass, R, scene, plain, skinned, palGroup) => {
      let lastC = -1, skinOn = false, palBound = false;
      for (let j = 0; j < R.length; j += 4) {
        const c = R[j], chain = A.chains[c], base = chain[0], n = R[j + 3];
        const m = chain[R[j + 1]] || base;
        if (!base || !base.vb || base.pendingUpload) continue;
        const sk = !!(m.skinVB && skinned);
        if (sk !== skinOn) {
          pass.setPipeline(sk ? skinned : plain);
          if (sk && !palBound) { pass.setBindGroup(palGroup, A.palBG); palBound = true; }
          skinOn = sk;
        }
        if (sk) pass.setVertexBuffer(2, m.skinVB);
        if (scene && c !== lastC) {
          const mt = X.material(c);
          if (mt) viewNames.add(mt.name);
          pass.setBindGroup(1, materialBG(mt));
          pass.setBindGroup(2, meshBindGroup(base));               // every level draws with level 0's texture
          lastC = c;
        }
        pass.setVertexBuffer(0, m.vb, m.vbo || 0);
        pass.setVertexBuffer(1, A.cullBuf, R[j + 2] * INST_STRIDE);
        if (m.indexed) { pass.setIndexBuffer(m.ib, 'uint16', m.ibo || 0); pass.drawIndexed(m.count, n); }
        else pass.draw(m.count, n);
        draws++;
        if (scene) tris += (m.tris || 0) * n; else { st.shadowDraws++; shadowInst += n; }
      }
    };
    // ---- 1a. the sun's cascades ----
    if (nCasc) {
      for (let i = 0; i < nCasc; i++) dev.queue.writeBuffer(A.shadowUB, 256 * i, shadowU(_casc[i]));
      for (let i = 0; i < nCasc; i++) {
        const p = enc.beginRenderPass({ colorAttachments: [],
          depthStencilAttachment: { view: A.sunLayers[i], depthClearValue: 1, depthLoadOp: 'clear', depthStoreOp: 'store' },
          timestampWrites: tsw(0, i === 0, i === nCasc - 1) });
        p.setPipeline(A.sunShadowPipe); p.setBindGroup(0, A.shadowBG, [256 * i]);
        drawRanges(p, cascR[i], false, A.sunShadowPipe, A.sunShadowPipeSkin, 1);
        p.end(); st.sunPasses++;
      }
    } else markEmpty(0);
    // ---- 1b. the cube shadows that are dirty ----
    if (faces.length && cmds) {
      faces.forEach((fc, k) => dev.queue.writeBuffer(A.shadowUB, 256 * (CASCADES + k), shadowU(fc.M)));
      faces.forEach((fc, k) => {
        const p = enc.beginRenderPass({ colorAttachments: [],
          depthStencilAttachment: { view: A.cubeLayers[fc.layer], depthClearValue: 1, depthLoadOp: 'clear', depthStoreOp: 'store' },
          timestampWrites: tsw(1, k === 0, k === faces.length - 1) });
        p.setPipeline(A.cubeShadowPipe); p.setBindGroup(0, A.shadowBG, [256 * (CASCADES + k)]);
        drawRanges(p, fc.ranges, false, A.cubeShadowPipe, A.cubeShadowPipeSkin, 1);
        p.end(); st.cubeFaces++;
      });
    } else markEmpty(1);
    // ---- 2. clusters ----
    {
      const cp = enc.beginComputePass({ timestampWrites: tsw(2, true, true) });
      cp.setPipeline(A.clusterPipe); cp.setBindGroup(0, A.clusterBG);
      cp.dispatchWorkgroups(Math.ceil(CL_N / 64)); cp.end();
    }
    // ---- 3. the scene ----
    // the clear colour: an Atmosphere's sky when one drives the scene (env[20])
    const sky = (E[20] > 0.5) ? [E[13], E[14], E[15]] : (ENV.sky || [0, 0, 0]);
    // DECALS and PARTICLES draw after the opaque pass into the same MSAA targets, so when there
    // are any the scene pass keeps them and the LAST pass resolves; otherwise nothing changes
    const nDecals = (X.decalCount || 0), nEmit = (X.emitterCount || 0) + (A.liveRings || 0);
    // GLASS (▸ Glass) is drawn after the decals, with the particles split around it: the scene pass keeps its targets
    const more = nDecals > 0 || nEmit > 0 || glassR.length > 0;
    // the outlines (rhi_webgpu.js) test against this depth: kept only when there are any
    const outlined = typeof BlissWebGPU !== 'undefined' && BlissWebGPU.outlineCount && BlissWebGPU.outlineCount() > 0;
    // LIGHT SHAFTS (their own passes, after the scene): a sun with cascades, and the scene or the
    // hour asking for them (env[19]); they read the depth back, so it is kept
    // ...and BEAMS (a spot light's cone in the air) share the passes: either one runs them
    const shafts = CFG.shaftSteps > 0 && (((E[19] || 0) > 0 && sunShadows) || nBeam > 0);
    // THE DEPTH READ-BACK's uniforms (the light shafts, soft particles, the AO): the inverse view-projection,
    // the eye, the full and half sizes, the beams
    const writeDepthU = () => {
      const su = A.depthU || (A.depthU = new Float32Array(56));
      if (!invert4(_vp, su)) su.fill(0, 0, 16);
      { const t = A.depthInvO || (A.depthInvO = m4());                   // relative to ORG (vpo's inverse): the occlusion's points
        if (invert4(_vpo, t)) su.set(t, 36); else su.fill(0, 36, 52);
        su[52] = EYE[0] - ORG[0]; su[53] = EYE[1] - ORG[1]; su[54] = EYE[2] - ORG[2]; su[55] = 1; }
      su[16] = EYE[0]; su[17] = EYE[1]; su[18] = EYE[2]; su[19] = 1;
      su[20] = A.w; su[21] = A.h; su[22] = A.shaftW; su[23] = A.shaftH;
      new Uint32Array(su.buffer, 24 * 4, BEAM_MAX).set(beamOf);   // the beams' light indices
      su[32] = nBeam; su[33] = su[34] = su[35] = 0;
      dev.queue.writeBuffer(A.depthUB, 0, su);
    };
    // ---- AMBIENT OCCLUSION (▸ Ambient occlusion): the opaque view's depth first (skinned meshes too, FP-13:
    // without them the hands took the AO of what is behind them), the half-resolution AO from it, blurred; the scene pass then loads that
    // depth and tests less-equal, so each pixel is shaded once ----
    // ...and THE DEPTH PREPASS on its own (▸ Depth prepass): in a dense view (a wall of books, overdrawn many
    // times) shading each pixel once saves more than the extra geometry pass costs
    let nPre = 0; for (let j = 3; j < viewR.length; j += 4) nPre += viewR[j];
    const preOn = aoOn || (!!(A.glassDepthPipe && A.meshPipeLE) && (CFG.prepass === 1 || (CFG.prepass === 2 && nPre >= CFG.prepassAuto)));
    if (preOn) {
      writeDepthU();
      const pp = enc.beginRenderPass({ colorAttachments: [],
        depthStencilAttachment: { view: vw(A.depthMS), depthClearValue: 1, depthLoadOp: 'clear', depthStoreOp: 'store' },
        timestampWrites: tsw(9, true, !aoOn) });
      pp.setPipeline(A.glassDepthPipe); pp.setBindGroup(0, frameBindGroup());
      let lastC = -1, skinOn = false, palBound = false;
      for (let j = 0; j < viewR.length; j += 4) {
        const c = viewR[j], chain = A.chains[c], base = chain[0], m = chain[viewR[j + 1]] || base, n = viewR[j + 3];
        if (!base || !base.vb || base.pendingUpload) continue;
        // a skinned chain (the hands) writes its depth too (FP-13): its own pipeline, the palettes, the joints' stream
        const sk = !!m.skinVB;
        if (sk && !(A.preDepthPipeSkin && A.meshPipeSkinLE)) continue;
        if (sk !== skinOn) {
          pp.setPipeline(sk ? A.preDepthPipeSkin : A.glassDepthPipe);
          if (sk && !palBound) { pp.setBindGroup(3, A.palBG); palBound = true; }
          skinOn = sk;
        }
        if (sk) pp.setVertexBuffer(2, m.skinVB);
        if (c !== lastC) { pp.setBindGroup(1, materialBG(X.material(c))); pp.setBindGroup(2, meshBindGroup(base)); lastC = c; }
        pp.setVertexBuffer(0, m.vb, m.vbo || 0); pp.setVertexBuffer(1, A.cullBuf, viewR[j + 2] * INST_STRIDE);
        if (m.indexed) { pp.setIndexBuffer(m.ib, 'uint16', m.ibo || 0); pp.drawIndexed(m.count, n); } else pp.draw(m.count, n);
        draws++;
      }
      pp.end();
    }
    if (aoOn) {
      if (A.aoFor !== A.depthMS) {
        A.aoBG = dev.createBindGroup({ layout: A.aoBGL, entries: [
          { binding: 0, resource: vw(A.depthMS) }, { binding: 1, resource: { buffer: A.depthUB } },
          { binding: 2, resource: { buffer: A.aoUB } }] });
        A.aoBlurBG = dev.createBindGroup({ layout: A.aoBlurBGL, entries: [
          { binding: 0, resource: vw(A.depthMS) }, { binding: 1, resource: { buffer: A.depthUB } },
          { binding: 2, resource: vw(A.aoT) }] });
        A.aoFor = A.depthMS;
      }
      const au = A.aoU || (A.aoU = new Float32Array(4));
      au[0] = CFG.aoRadius; au[1] = CFG.aoStrength; au[2] = pf * 0.5 * A.h; au[3] = 0;
      dev.queue.writeBuffer(A.aoUB, 0, au);
      const full1 = (pipe, bg, view, ts) => { const p = enc.beginRenderPass({ colorAttachments: [{ view, clearValue: { r: 1, g: 1, b: 1, a: 1 },
        loadOp: 'clear', storeOp: 'store' }], timestampWrites: ts }); p.setPipeline(pipe); p.setBindGroup(0, bg); p.draw(3); p.end(); draws++; };
      full1(A.aoPipe, A.aoBG, vw(A.aoT));
      full1(A.aoBlurPipe, A.aoBlurBG, vw(A.aoT2), tsw(9, false, true));
    } else if (!preOn) markEmpty(9);
    st.ao = aoOn; st.prepass = preOn;
    const scenePass = enc.beginRenderPass({
      colorAttachments: [{ view: vw(A.sceneMS), resolveTarget: more ? undefined : vw(A.scene),
        clearValue: { r: lin(sky[0]), g: lin(sky[1]), b: lin(sky[2]), a: 1 }, loadOp: 'clear', storeOp: more ? 'store' : 'discard' }],
      depthStencilAttachment: { view: vw(A.depthMS), depthClearValue: 1, depthLoadOp: preOn ? 'load' : 'clear',
                                depthStoreOp: more || shafts || A.occWant || outlined ? 'store' : 'discard' },
      timestampWrites: tsw(3, true, !more) });
    if (S.skyTex) {
      const su = A.su || (A.su = new Float32Array(24));
      if (!invert4(VP, su)) su.fill(0, 0, 16);
      su[16] = EYE[0]; su[17] = EYE[1]; su[18] = EYE[2]; su[19] = 1;
      const t = ENV.skyTint || [1, 1, 1];
      su[20] = t[0]; su[21] = t[1]; su[22] = t[2]; su[23] = 1;
      dev.queue.writeBuffer(A.skyUB, 0, su);
      if (A.skyFor !== S.skyTex) {
        A.skyBG = dev.createBindGroup({ layout: A.skyBGL, entries: [
          { binding: 0, resource: { buffer: A.skyUB } }, { binding: 1, resource: vw(S.skyTex) },
          { binding: 2, resource: A.skySampler } ] });
        A.skyFor = S.skyTex;
      }
      scenePass.setPipeline(A.skyPipe); scenePass.setBindGroup(0, A.skyBG); scenePass.draw(3); draws++;
    }
    const opaquePipe = preOn ? A.meshPipeLE : A.meshPipe;
    scenePass.setPipeline(opaquePipe);
    scenePass.setBindGroup(0, frameBindGroup());
    drawRanges(scenePass, viewR, true, opaquePipe, preOn && A.meshPipeSkinLE && A.preDepthPipeSkin ? A.meshPipeSkinLE : A.meshPipeSkin, 3);
    scenePass.end();
    // THE OCCLUSION PROBE (a measuring tool, docs/lighting.md ▸ Occlusion): each instance the view drew,
    // drawn again alone with an occlusion query against the finished depth (less-equal, no writes).
    // An instance with no sample passing is hidden behind the rest. Asked for by probeOcclusion().
    if (A.occWant && A.occPipe && viewR.length) {
      const list = [];
      for (let j = 0; j < viewR.length; j += 4) for (let i = 0; i < viewR[j + 3]; i++) list.push(j, viewR[j + 2] + i);
      // WebGPU caps a query set at 4,096: one pass and one set per chunk
      const nq = Math.min(list.length / 2, 65536), CH = 4096, sets = [];
      for (let q0 = 0; q0 < nq; q0 += CH) {
        const cnt = Math.min(CH, nq - q0);
        const qs = dev.createQuerySet({ type: 'occlusion', count: cnt });
        const p = enc.beginRenderPass({ colorAttachments: [], occlusionQuerySet: qs,
          depthStencilAttachment: { view: vw(A.depthMS), depthReadOnly: true } });
        p.setPipeline(A.occUse || A.occPipe); p.setBindGroup(0, frameBindGroup());
        for (let q = 0; q < cnt; q++) {
          const j = list[(q0 + q) * 2], slot = list[(q0 + q) * 2 + 1], c = viewR[j], chain = A.chains[c], m = chain[viewR[j + 1]] || chain[0];
          p.beginOcclusionQuery(q);
          if (m && m.vb) {
            p.setBindGroup(1, materialBG(X.material(c))); p.setBindGroup(2, meshBindGroup(chain[0]));
            p.setVertexBuffer(0, m.vb, m.vbo || 0); p.setVertexBuffer(1, A.cullBuf, slot * INST_STRIDE);
            if (m.indexed) { p.setIndexBuffer(m.ib, 'uint16', m.ibo || 0); p.drawIndexed(m.count, 1); } else p.draw(m.count, 1);
          }
          p.endOcclusionQuery();
        }
        p.end();
        const rb = dev.createBuffer({ size: cnt * 8, usage: GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC });
        const mb = dev.createBuffer({ size: cnt * 8, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
        enc.resolveQuerySet(qs, 0, cnt, rb, 0); enc.copyBufferToBuffer(rb, 0, mb, 0, cnt * 8);
        sets.push({ q0, cnt, qs, rb, mb });
      }
      const want = A.occWant, K = A.slotK.slice(), nI = A.nInst, slots = list.filter((x, i) => i % 2 === 1);
      A.occWant = null;
      A.occAfter = () => Promise.all(sets.map(c => c.mb.mapAsync(GPUMapMode.READ))).then(() => {
        const seenK = new Uint8Array(nI); let vis = 0;
        for (const c of sets) {
          const r = new BigUint64Array(c.mb.getMappedRange().slice(0)); c.mb.unmap(); c.mb.destroy(); c.rb.destroy(); c.qs.destroy();
          for (let q = 0; q < c.cnt; q++) if (r[q] > 0n) { seenK[K[slots[c.q0 + q]]] = 1; vis++; }
        }
        A.occSeen = seenK;
        want({ drawn: nq, seen: vis, hidden: nq - vis });
      });
    }
    // what this frame drew (the editor's stats, the big-room perf test)
    let nView = 0; for (let j = 3; j < viewR.length; j += 4) nView += viewR[j];
    st.instances = A.nInst; st.visible = nView; st.viewTris = tris; st.shadowInstances = shadowInst;
    st.cascades = nCasc; st.room = room ? room[3] : 0; st.clusterFar = cFar;
    // THE DEPTH READ-BACK (the light shafts, soft particles): the inverse view-projection, the
    // eye, the full and half sizes
    if ((more || shafts) && !preOn) writeDepthU();
    // the glass: its depth (the nearest pane, for the particles' split), then its colour, far to near
    const glassStage = glassR.length && A.glassPipe && A.glassDepthPipe ? {
      depth(e) {
        const p = e.beginRenderPass({ colorAttachments: [],
          depthStencilAttachment: { view: vw(A.glassDepthMS), depthClearValue: 1, depthLoadOp: 'clear', depthStoreOp: 'store' } });
        p.setPipeline(A.glassDepthPipe); p.setBindGroup(0, frameBindGroup());
        drawRanges(p, glassR, true, A.glassDepthPipe, null, 3);
        p.end();
      },
      color(e, resolve) {
        const p = e.beginRenderPass({ colorAttachments: [{ view: vw(A.sceneMS), resolveTarget: resolve ? vw(A.scene) : undefined,
            loadOp: 'load', storeOp: resolve ? 'discard' : 'store' }],
          depthStencilAttachment: { view: vw(A.depthMS), depthReadOnly: true } });
        p.setPipeline(A.glassPipe); p.setBindGroup(0, frameBindGroup());
        drawRanges(p, glassR, true, A.glassPipe, null, 3);       // a skinned pane draws unskinned
        p.end();
      } } : null;
    if (more) draws += atmoPasses(enc, X, nDecals, tsw, glassStage);
    st.shafts = shafts ? A.shaftW * A.shaftH : 0;
    st.beams = shafts ? nBeam : 0;
    if (shafts) {
      let p = enc.beginRenderPass({ colorAttachments: [{ view: vw(A.shaftT),
        clearValue: { r: 0, g: 0, b: 0, a: -1 }, loadOp: 'clear', storeOp: 'store' }], timestampWrites: tsw(8, true, false) });
      p.setPipeline(A.shaftPipe); p.setBindGroup(0, frameBindGroup()); p.setBindGroup(1, A.depthBG); p.draw(3); p.end();
      p = enc.beginRenderPass({ colorAttachments: [{ view: vw(A.scene), loadOp: 'load', storeOp: 'store' }],
        timestampWrites: tsw(8, false, true) });
      p.setPipeline(A.shaftCompPipe); p.setBindGroup(0, A.shaftCompBG); p.draw(3); p.end();
      draws += 2;
    } else markEmpty(8);
    // ---- 4. auto-exposure (metered from this frame's scene), bloom and the composite ----
    if (typeof BlissWebGPU !== 'undefined' && BlissWebGPU.aeRun) BlissWebGPU.aeRun(enc, A.scene);
    const post = (pipe, bg, view, idx) => {
      const p = enc.beginRenderPass({ colorAttachments: [{ view, clearValue: { r: 0, g: 0, b: 0, a: 1 },
        loadOp: 'clear', storeOp: 'store' }], timestampWrites: tsw(idx, true, true) });
      p.setPipeline(pipe); p.setBindGroup(0, bg); p.draw(3); p.end(); draws++;
    };
    post(A.brightPipe, A.brightBG, vw(A.bloomA), 4);
    post(A.blurPipe, A.blurBG[0], vw(A.bloomB), 5);
    post(A.blurPipe, A.blurBG[1], vw(A.bloomA), 6);
    const canvasTex = S.ctx.getCurrentTexture();
    const canvasView = canvasTex.createView();
    post(A.compPipe, A.compBG, canvasView, 7);
    // SILHOUETTE OUTLINES over the finished picture (rhi_webgpu.js): the level each instance was drawn at
    const outDraws = outlined ? BlissWebGPU.outlineDraw(enc, canvasView, VP, inst, A.depthMS, drawnMesh,
      A.palBGL ? (A.olSkin || (A.olSkin = { bgl: A.palBGL, bg: A.palBG, fn: WGSL_SKIN_FN })) : null, tsw, OUTLINE_PASS) : 0;
    if (outDraws) draws += outDraws; else markEmpty(OUTLINE_PASS);
    if (sprites && sprites.n) draws += sprDraw(enc, canvasView, sprites);
    let mapBuf = null;
    if (timing) {
      enc.resolveQuerySet(A.qs, 0, 2 * PASS_NAMES.length, A.qsResolve, 0);
      mapBuf = A.qsPool.pop() || dev.createBuffer({ size: A.qsResolve.size, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
      enc.copyBufferToBuffer(A.qsResolve, 0, mapBuf, 0, A.qsResolve.size);
    }
    dev.queue.submit([enc.finish()]);
    if (A.occAfter) { const f = A.occAfter; A.occAfter = null; f(); }
    if (timing) {
      const tag = X.frameTag, cb = X.onGpuTimes, mb = mapBuf;
      mb.mapAsync(GPUMapMode.READ).then(() => {
        const t = new BigInt64Array(mb.getMappedRange().slice(0));
        mb.unmap();
        if (A.qsPool.length < 8) A.qsPool.push(mb); else mb.destroy();
        const out = {};
        for (let i = 0; i < PASS_NAMES.length; i++) out[PASS_NAMES[i]] = Math.max(0, Number(t[2 * i + 1] - t[2 * i]) / 1e6);
        cb(tag, out);
      }).catch(() => {});
    }
    st.lights = nl; st.sun = sun !== null; st.cubes = cubes.length; st.draws = draws;
    st.compacted = A.cw;
    return draws;
  }

  // The shell redrew something the C++ side cannot see change (a mesh finished loading):
  // every cube redraws — frameInputs tells the C++ side, which hands the redraws out
  // `shadow_updates` a frame (a hall of candles does not redraw 32 cubes in one frame).
  function invalidate() { A.forceCubes = true; A.lodStale = true; }

  // ---- particles and decals, on the GPU ------------------------------------------------
  function atmoInit() {
    if (A.atmoMade) return;
    A.atmoMade = true;
    const { RP, CPL } = A.pipeAsync;
    const dev = A.dev, CP = GPUShaderStage.COMPUTE, V = GPUShaderStage.VERTEX, FR = GPUShaderStage.FRAGMENT;
    A.pUB = dev.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    A.pBuf = dev.createBuffer({ size: POOL * 48, usage: GPUBufferUsage.STORAGE });
    A.eBuf = dev.createBuffer({ size: EMITTERS * EM_F32 * 4, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST });
    A.oBuf = dev.createBuffer({ size: POOL * 4, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST });
    A.owner = new Uint32Array(POOL).fill(0xffffffff);
    dev.queue.writeBuffer(A.oBuf, 0, A.owner);
    A.eF = new Float32Array(EMITTERS * EM_F32);
    A.rings = new Map();             // entity -> { slot, base, max, cursor, seen }
    A.freeSlots = [...Array(EMITTERS).keys()].reverse();
    const simBGL = dev.createBindGroupLayout({ entries: [
      { binding: 0, visibility: CP, buffer: { type: 'uniform' } },
      { binding: 1, visibility: CP, buffer: { type: 'storage' } },
      { binding: 2, visibility: CP, buffer: { type: 'read-only-storage' } },
      { binding: 3, visibility: CP, buffer: { type: 'read-only-storage' } } ] });
    CPL(p => { A.pSim = p; }, { layout: dev.createPipelineLayout({ bindGroupLayouts: [simBGL] }),
      compute: { module: dev.createShaderModule({ code: WGSL_PSIM }), entryPoint: 'main' } });
    A.pSimBG = dev.createBindGroup({ layout: simBGL, entries: [
      { binding: 0, resource: { buffer: A.pUB } }, { binding: 1, resource: { buffer: A.pBuf } },
      { binding: 2, resource: { buffer: A.eBuf } }, { binding: 3, resource: { buffer: A.oBuf } } ] });
    const drawBGL = dev.createBindGroupLayout({ entries: [0, 1, 2].map(b =>
      ({ binding: b, visibility: V, buffer: { type: 'read-only-storage' } })) });
    A.pDrawBG = dev.createBindGroup({ layout: drawBGL, entries: [
      { binding: 0, resource: { buffer: A.pBuf } }, { binding: 1, resource: { buffer: A.eBuf } },
      { binding: 2, resource: { buffer: A.oBuf } } ] });
    // group 2: the scene's depth read back (soft particles), the glass depth and the split mode (▸ Glass)
    A.pDepthBGL = dev.createBindGroupLayout({ entries: [
      { binding: 0, visibility: FR, texture: { sampleType: 'depth', multisampled: true } },
      { binding: 1, visibility: FR, buffer: { type: 'uniform' } },
      { binding: 2, visibility: FR, texture: { sampleType: 'depth', multisampled: true } },
      { binding: 3, visibility: FR, buffer: { type: 'uniform' } } ] });
    A.pModeUB = [0, 1, 2].map(m => { const b = dev.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      dev.queue.writeBuffer(b, 0, new Float32Array([m, 0, 0, 0])); return b; });
    const pdl = dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, drawBGL, A.pDepthBGL] });
    const mk = (set, blend, bl) => {
      const mod = dev.createShaderModule({ code: WGSL_PDRAW(blend) });
      return RP(set, { layout: pdl,
        vertex: { module: mod, entryPoint: 'vs' },
        fragment: { module: mod, entryPoint: 'fs', targets: [{ format: 'rgba16float', blend: bl }] },
        primitive: { topology: 'triangle-list' },
        depthStencil: { format: 'depth24plus', depthWriteEnabled: false, depthCompare: 'less' },
        multisample: { count: 4 } });
    };
    mk(p => { A.pSoft = p; }, 0, { color: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' }, alpha: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' } });
    mk(p => { A.pAdd = p; }, 1, { color: { srcFactor: 'one', dstFactor: 'one' }, alpha: { srcFactor: 'zero', dstFactor: 'one' } });
    // decals
    A.dBuf = dev.createBuffer({ size: 512 * 80, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST });
    A.dUB = dev.createBuffer({ size: 64, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    A.dF = new Float32Array(512 * 20);
    A.decalBGL = dev.createBindGroupLayout({ entries: [
      { binding: 0, visibility: V | FR, buffer: { type: 'read-only-storage' } },
      { binding: 1, visibility: FR, texture: { sampleType: 'depth', multisampled: true } },
      { binding: 2, visibility: FR, buffer: { type: 'uniform' } } ] });
    const ddl = dev.createPipelineLayout({ bindGroupLayouts: [A.frameBGL, A.matBGL, A.decalBGL] });
    const dk = (set, mode, bl) => {
      const mod = dev.createShaderModule({ code: WGSL_DECAL(mode) });
      return RP(set, { layout: ddl,
        vertex: { module: mod, entryPoint: 'vs' },
        fragment: { module: mod, entryPoint: 'fs', targets: [{ format: 'rgba16float', blend: bl }] },
        primitive: { topology: 'triangle-list', cullMode: 'front' },        // back faces: works with the eye inside
        multisample: { count: 4 } });
    };
    dk(p => { A.dMul = p; }, 0, { color: { srcFactor: 'dst', dstFactor: 'zero' }, alpha: { srcFactor: 'zero', dstFactor: 'one' } });
    dk(p => { A.dLit = p; }, 1, { color: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha' }, alpha: { srcFactor: 'zero', dstFactor: 'one' } });
  }
  // the rings: a stable run of pool slots per emitter (first fit), freed a second after the
  // emitter last appeared, so a scene that toggles one off and on does not shuffle the pool
  function ringFor(e, max, frame) {
    let r = A.rings.get(e);
    if (r && r.max !== max) { freeRing(e, r); r = null; }
    if (!r) {
      if (!A.freeSlots.length) return null;
      const used = [...A.rings.values()].sort((a, b) => a.base - b.base);
      let base = 0;
      for (const u of used) { if (base + max <= u.base) break; base = Math.max(base, u.base + u.max); }
      if (base + max > POOL) return null;               // the pool is full: this emitter waits
      r = { slot: A.freeSlots.pop(), base, max, cursor: 0, seen: frame };
      A.rings.set(e, r);
      A.owner.fill(r.slot, base, base + max);
      A.dev.queue.writeBuffer(A.oBuf, base * 4, A.owner, base, max);
    }
    r.seen = frame;
    return r;
  }
  function freeRing(e, r) {
    A.owner.fill(0xffffffff, r.base, r.base + r.max);
    A.dev.queue.writeBuffer(A.oBuf, r.base * 4, A.owner, r.base, r.max);
    A.freeSlots.push(r.slot); A.rings.delete(e);
  }
  function atmoPasses(enc, X, nDecals, tsw, glassStage) {
    atmoInit();
    const dev = A.dev;
    let draws = 0;
    const frame = (A.pFrame = (A.pFrame || 0) + 1);
    // ---- emitters -> the GPU records ----
    const em = X.emitters, ES = X.emitterStride || 32;
    for (let i = 0; i < (X.emitterCount || 0); i++) {
      const o = i * ES, e = em[o + 8];
      const r = ringFor(e, Math.max(1, em[o + 29] | 0), frame);
      if (!r) continue;
      const g = r.slot * EM_F32, F = A.eF;
      F[g] = em[o]; F[g + 1] = em[o + 1]; F[g + 2] = em[o + 2]; F[g + 3] = em[o + 7];
      for (let k = 0; k < 4; k++) F[g + 4 + k] = em[o + 3 + k];
      F[g + 8] = em[o + 9]; F[g + 9] = em[o + 10]; F[g + 10] = em[o + 11]; F[g + 11] = em[o + 12];
      F[g + 12] = em[o + 13]; F[g + 13] = em[o + 14]; F[g + 14] = em[o + 15]; F[g + 15] = em[o + 16];
      F[g + 16] = em[o + 17]; F[g + 17] = em[o + 18]; F[g + 18] = em[o + 19]; F[g + 19] = em[o + 23];
      F[g + 20] = em[o + 20]; F[g + 21] = em[o + 21]; F[g + 22] = em[o + 22]; F[g + 23] = em[o + 24];
      F[g + 24] = em[o + 25]; F[g + 25] = em[o + 26]; F[g + 26] = em[o + 27]; F[g + 27] = em[o + 28];
      F[g + 28] = r.max; F[g + 29] = em[o + 30]; F[g + 30] = em[o + 31] > 0.5 ? 1 : 0; F[g + 31] = r.base;
      F[g + 32] = r.cursor;
      r.cursor = (r.cursor + (em[o + 7] | 0)) % r.max;
    }
    for (const [e, r] of A.rings) {                     // gone for a second: give the slots back
      if (r.seen === frame) continue;
      A.eF[r.slot * EM_F32 + 3] = 0;                    // spawns nothing while its particles finish
      if (frame - r.seen > 60) freeRing(e, r);
    }
    A.liveRings = A.rings.size;
    if (A.rings.size) {
      dev.queue.writeBuffer(A.eBuf, 0, A.eF);
      dev.queue.writeBuffer(A.pUB, 0, new Float32Array([Math.min(0.1, X.dt || 0.016) * (X.particleTime === undefined ? 1 : X.particleTime), X.time, frame, 0]));
      const cp = enc.beginComputePass();
      cp.setPipeline(A.pSim); cp.setBindGroup(0, A.pSimBG); cp.dispatchWorkgroups(POOL / 64); cp.end();
    }
    // ---- decals ----
    const hasP = A.rings.size > 0;
    if (nDecals) {
      const D = X.decals, DS = X.decalStride || 20, F = A.dF;
      for (let i = 0; i < nDecals; i++) {
        const o = i * DS, g = i * 20;
        F[g] = D[o]; F[g + 1] = D[o + 1]; F[g + 2] = D[o + 2]; F[g + 3] = D[o + 10];
        F[g + 4] = D[o + 3]; F[g + 5] = D[o + 4]; F[g + 6] = D[o + 5]; F[g + 7] = D[o + 6];
        F[g + 8] = D[o + 7]; F[g + 9] = D[o + 8]; F[g + 10] = D[o + 9]; F[g + 11] = D[o + 11];
        F[g + 12] = D[o + 12]; F[g + 13] = D[o + 15]; F[g + 14] = 0; F[g + 15] = 0;
        F[g + 16] = D[o + 16]; F[g + 17] = D[o + 17]; F[g + 18] = D[o + 18]; F[g + 19] = 0;
      }
      dev.queue.writeBuffer(A.dBuf, 0, F, 0, nDecals * 20);
      const inv = A.dInv || (A.dInv = new Float32Array(16));
      X.invert4(X.vp01, inv);
      dev.queue.writeBuffer(A.dUB, 0, inv);
      if (!A.decalBG2) A.decalBG2 = dev.createBindGroup({ layout: A.decalBGL, entries: [
        { binding: 0, resource: { buffer: A.dBuf } }, { binding: 1, resource: vw(A.depthMS) },
        { binding: 2, resource: { buffer: A.dUB } } ] });
      const keep = hasP || !!glassStage;                 // a later pass resolves
      const p = enc.beginRenderPass({ colorAttachments: [{ view: vw(A.sceneMS),
        resolveTarget: keep ? undefined : vw(A.scene), loadOp: 'load', storeOp: keep ? 'store' : 'discard' }],
        timestampWrites: keep ? undefined : tsw(3, false, true) });
      p.setBindGroup(0, frameBindGroup()); p.setBindGroup(2, A.decalBG2);
      for (let i = 0; i < nDecals; i++) {
        const mat = X.decalMaterial(D[i * DS + 13]);
        p.setPipeline(D[i * DS + 11] > 0.5 ? A.dLit : A.dMul);
        p.setBindGroup(1, materialBG(mat));
        p.draw(36, 1, 0, i); draws++;
      }
      p.end();
    }
    // ---- particles: soft, then glow; the last pass resolves ----
    if (A.pDepthFor !== A.depthMS) {                     // the particles' depth groups, per split mode
      A.pDepthBG = A.pModeUB.map(ub => dev.createBindGroup({ layout: A.pDepthBGL, entries: [
        { binding: 0, resource: vw(A.depthMS) }, { binding: 1, resource: { buffer: A.depthUB } },
        { binding: 2, resource: vw(A.glassDepthMS) }, { binding: 3, resource: { buffer: ub } } ] }));
      A.pDepthFor = A.depthMS;
    }
    const particles = (mode, resolve) => {
      const p = enc.beginRenderPass({
        colorAttachments: [{ view: vw(A.sceneMS), resolveTarget: resolve ? vw(A.scene) : undefined,
          loadOp: 'load', storeOp: resolve ? 'discard' : 'store' }],
        depthStencilAttachment: { view: vw(A.depthMS), depthReadOnly: true },
        timestampWrites: resolve ? tsw(3, false, true) : undefined });
      p.setBindGroup(0, frameBindGroup()); p.setBindGroup(1, A.pDrawBG); p.setBindGroup(2, A.pDepthBG[mode]);
      p.setPipeline(A.pSoft); p.draw(6, POOL); p.setPipeline(A.pAdd); p.draw(6, POOL);
      p.end(); draws += 2;
    };
    if (glassStage) {
      // GLASS (▸ Glass): the nearest pane's depth; the particles behind it; the glass; the particles in front
      glassStage.depth(enc);
      if (hasP) particles(1, false);
      glassStage.color(enc, !hasP);
      if (hasP) particles(2, true);
    } else if (hasP) particles(0, true);
    if (!nDecals && !hasP && !glassStage) {              // listed emitters with no ring yet: resolve anyway
      const p = enc.beginRenderPass({ colorAttachments: [{ view: vw(A.sceneMS),
        resolveTarget: vw(A.scene), loadOp: 'load', storeOp: 'discard' }] });
      p.end();
    }
    A.stats.particles = A.rings.size; A.stats.decals = nDecals;
    return draws;
  }

  // ---- POSES (2026-11-26, docs/animation.md) -------------------------------------------------
  // A skinned .bmesh carries its skeleton (joints: parent, rest TRS, inverse bind matrix with the
  // import's placement folded in; roots: "pre", their parent matrix) and its clips, baked at
  // `fps` into tracks per joint ([offset, count] for T, R, S into the clip floats: count 0 = the
  // rest value, 1 = constant). The engine lists each animated instance with its clip, the clip
  // fading out, their times and the blend weight; here each becomes 64 joint matrices.
  // readSkin: the version-2 trailer of a .bmesh (tools/mesh_compiler.py ▸ skin_block), from its
  // byte offset `off` (the end of the texture), for `vc` vertices. Both shells' loaders call it.
  function readSkin(buf, off, vc) {
    off += (4 - off % 4) % 4;
    const dv = new DataView(buf);
    if (off + 16 > buf.byteLength || dv.getUint32(off, true) !== 0x4E494B53) return null;   // 'SKIN'
    const jl = dv.getUint32(off + 8, true), nf = dv.getUint32(off + 12, true);
    off += 16;
    const J = new Uint8Array(buf, off, vc * 4), W = new Uint8Array(buf, off + vc * 4, vc * 4);
    off += vc * 8;
    const jw = new Uint8Array(vc * 8);                     // interleaved for the GPU: joints, weights
    for (let i = 0; i < vc; i++) { jw.set(J.subarray(i * 4, i * 4 + 4), i * 8); jw.set(W.subarray(i * 4, i * 4 + 4), i * 8 + 4); }
    let skel = null;
    if (jl) skel = JSON.parse(new TextDecoder().decode(new Uint8Array(buf, off, jl)));
    off += jl;
    const F = nf ? new Float32Array(buf.slice(off, off + nf * 4)) : new Float32Array(0);
    return { jw, skel, F };
  }
  function skelPrep(skin) {
    if (skin.prep) return skin.prep;
    const sk = skin.skel, n = sk.joints.length;
    const depth = k => { let d = 0; while (sk.joints[k].parent >= 0) { k = sk.joints[k].parent; d++; } return d; };
    const P = { n, order: [...Array(n).keys()].sort((a, b) => depth(a) - depth(b)),
                parent: Int16Array.from(sk.joints.map(j => j.parent)),
                ibm: new Float32Array(n * 16), pre: new Float32Array(n * 16),
                rest: new Float32Array(n * 10),
                byName: new Map(sk.clips.map((c, i) => [c.name, i])),
                a: new Float32Array(n * 10), b: new Float32Array(n * 10), world: new Float32Array(n * 16) };
    sk.joints.forEach((j, k) => {
      P.ibm.set(j.ibm, k * 16);
      if (j.pre) P.pre.set(j.pre, k * 16);
      P.rest.set(j.t, k * 10); P.rest.set(j.r, k * 10 + 3); P.rest.set(j.s, k * 10 + 7);
    });
    skin.prep = P;
    return P;
  }
  // one clip at time t into out (per joint: t3 r4 s3); false when the mesh has no such clip
  function sampleClip(skin, P, ci, t, loop, out) {
    const clip = skin.skel.clips[ci];
    if (!clip) return false;
    const F = skin.F, dur = clip.duration;
    if (dur > 0) t = loop ? ((t % dur) + dur) % dur : Math.min(Math.max(t, 0), dur);
    const x = t * skin.skel.fps, f0 = Math.floor(x), u = x - f0;
    for (let k = 0; k < P.n; k++) {
      const tr = clip.tracks[k], o = k * 10;
      for (let a = 0; a < 3; a++) {
        const w = a === 1 ? 4 : 3, dst = o + (a === 0 ? 0 : a === 1 ? 3 : 7), off = tr[2 * a], cnt = tr[2 * a + 1];
        if (cnt === 0) { for (let i = 0; i < w; i++) out[dst + i] = P.rest[dst + i]; continue; }
        const i0 = Math.min(f0, cnt - 1), i1 = Math.min(f0 + 1, cnt - 1), p0 = off + i0 * w, p1 = off + i1 * w;
        let sgn = 1;
        if (w === 4) { let d = 0; for (let i = 0; i < 4; i++) d += F[p0 + i] * F[p1 + i]; if (d < 0) sgn = -1; }
        for (let i = 0; i < w; i++) out[dst + i] = F[p0 + i] + (F[p1 + i] * sgn - F[p0 + i]) * u;
      }
    }
    return true;
  }
  // column-major 4x4: o = a · (T R S) of the joint's t3 r4 s3 at q[k*10]
  function mulTRS(a, ao, q, k, o, oo) {
    const t = k * 10, x = q[t + 3], y = q[t + 4], z = q[t + 5], w0 = q[t + 6];
    const l = Math.sqrt(x * x + y * y + z * z + w0 * w0) || 1, X = x / l, Y = y / l, Z = z / l, W = w0 / l;
    const sx = q[t + 7], sy = q[t + 8], sz = q[t + 9];
    const m = _trs;
    m[0] = (1 - 2 * (Y * Y + Z * Z)) * sx; m[1] = 2 * (X * Y + Z * W) * sx; m[2] = 2 * (X * Z - Y * W) * sx; m[3] = 0;
    m[4] = 2 * (X * Y - Z * W) * sy; m[5] = (1 - 2 * (X * X + Z * Z)) * sy; m[6] = 2 * (Y * Z + X * W) * sy; m[7] = 0;
    m[8] = 2 * (X * Z + Y * W) * sz; m[9] = 2 * (Y * Z - X * W) * sz; m[10] = (1 - 2 * (X * X + Y * Y)) * sz; m[11] = 0;
    m[12] = q[t]; m[13] = q[t + 1]; m[14] = q[t + 2]; m[15] = 1;
    mul16(a, ao, m, 0, o, oo);
  }
  const _trs = new Float32Array(16);
  function mul16(a, ao, b, bo, o, oo) {
    for (let c = 0; c < 4; c++) {
      const b0 = b[bo + c * 4], b1 = b[bo + c * 4 + 1], b2 = b[bo + c * 4 + 2], b3 = b[bo + c * 4 + 3];
      for (let r = 0; r < 4; r++)
        o[oo + c * 4 + r] = a[ao + r] * b0 + a[ao + 4 + r] * b1 + a[ao + 8 + r] * b2 + a[ao + 12 + r] * b3;
    }
  }
  // every listed animated instance's palette, uploaded at once; returns how many were posed
  function posePalettes(X) {
    const N = X.animCount, S = X.animStride, R = X.anims, pal = A.palF;
    const done = A.posedRec || (A.posedRec = new Uint8Array(ANIM_MAX));
    done.fill(0);
    let posed = 0;
    for (let i = 0; i < N && i < ANIM_MAX; i++) {
      const o = i * S, slot = R[o] | 0;
      const base = A.baseOf[A.cmdOf[slot]];
      const skin = base && base.skin && base.skin.skel ? base.skin : null;
      if (!skin) continue;                                   // not a skinned mesh (or not loaded yet)
      const P = skelPrep(skin);
      const cur = P.byName.get(X.clipName(R[o + 1] | 0)), prev = R[o + 3] >= 0 ? P.byName.get(X.clipName(R[o + 3] | 0)) : undefined;
      const w = R[o + 5], loops = R[o + 6] | 0;
      const hasCur = cur !== undefined && sampleClip(skin, P, cur, R[o + 2], (loops & 1) !== 0, P.a);
      if (!hasCur) P.a.set(P.rest);                          // a clip the mesh does not have: the rest pose
      if (prev !== undefined && w < 1 && sampleClip(skin, P, prev, R[o + 4], (loops & 2) !== 0, P.b)) {
        const a = P.a, b = P.b;                              // the crossfade: from the old pose toward the new
        for (let k = 0; k < P.n; k++) {
          const t = k * 10;
          let d = 0; for (let q = 3; q < 7; q++) d += a[t + q] * b[t + q];
          const sg = d < 0 ? -1 : 1;
          for (let q = 0; q < 10; q++) a[t + q] = b[t + q] + ((q >= 3 && q < 7 ? a[t + q] * sg : a[t + q]) - b[t + q]) * w;
        }
      }
      const base16 = i * JOINT_MAX * 16;
      for (const k of P.order) {
        const par = P.parent[k];
        if (par < 0) mulTRS(P.pre, k * 16, P.a, k, P.world, k * 16);
        else mulTRS(P.world, par * 16, P.a, k, P.world, k * 16);
        mul16(P.world, k * 16, P.ibm, k * 16, pal, base16 + k * 16);
      }
      done[i] = 1;
      posed++;
    }
    if (posed) A.dev.queue.writeBuffer(A.palSB, 0, pal, 0, Math.min(N, ANIM_MAX) * JOINT_MAX * 16);
    return posed;
  }

  // ---- ATTACHING (2026-11-26, docs/animation.md ▸ Attaching) ----------------------------------
  // The engine draws an `Attach`ed object at its target's BIND socket (render_attach.inc); here,
  // once the target's joints are posed, it is moved onto the POSED socket before anything culls
  // or draws it. A skinned mesh's sockets, then its joints (the order the engine's records
  // index), each with its bind transform in mesh space: the joint's bind (the inverse of its
  // inverse bind matrix, the import's placement in it) times the socket node's own matrix.
  function inv4(m, o) {
    const a00 = m[0], a01 = m[1], a02 = m[2], a03 = m[3], a10 = m[4], a11 = m[5], a12 = m[6], a13 = m[7];
    const a20 = m[8], a21 = m[9], a22 = m[10], a23 = m[11], a30 = m[12], a31 = m[13], a32 = m[14], a33 = m[15];
    const b00 = a00 * a11 - a01 * a10, b01 = a00 * a12 - a02 * a10, b02 = a00 * a13 - a03 * a10;
    const b03 = a01 * a12 - a02 * a11, b04 = a01 * a13 - a03 * a11, b05 = a02 * a13 - a03 * a12;
    const b06 = a20 * a31 - a21 * a30, b07 = a20 * a32 - a22 * a30, b08 = a20 * a33 - a23 * a30;
    const b09 = a21 * a32 - a22 * a31, b10 = a21 * a33 - a23 * a31, b11 = a22 * a33 - a23 * a32;
    let det = b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;
    if (!det) { o.fill(0); o[0] = o[5] = o[10] = o[15] = 1; return; }
    det = 1 / det;
    o[0] = (a11 * b11 - a12 * b10 + a13 * b09) * det; o[1] = (a02 * b10 - a01 * b11 - a03 * b09) * det;
    o[2] = (a31 * b05 - a32 * b04 + a33 * b03) * det; o[3] = (a22 * b04 - a21 * b05 - a23 * b03) * det;
    o[4] = (a12 * b08 - a10 * b11 - a13 * b07) * det; o[5] = (a00 * b11 - a02 * b08 + a03 * b07) * det;
    o[6] = (a32 * b02 - a30 * b05 - a33 * b01) * det; o[7] = (a20 * b05 - a22 * b02 + a23 * b01) * det;
    o[8] = (a10 * b10 - a11 * b08 + a13 * b06) * det; o[9] = (a01 * b08 - a00 * b10 - a03 * b06) * det;
    o[10] = (a30 * b04 - a31 * b02 + a33 * b00) * det; o[11] = (a21 * b02 - a20 * b04 - a23 * b00) * det;
    o[12] = (a11 * b07 - a10 * b09 - a12 * b06) * det; o[13] = (a00 * b09 - a01 * b07 + a02 * b06) * det;
    o[14] = (a31 * b01 - a30 * b03 - a32 * b00) * det; o[15] = (a20 * b03 - a21 * b01 + a22 * b00) * det;
  }
  // the rotation of a column-major 4x4's upper 3x3 (its columns normalised: scale dropped)
  function quatOf(m, q) {
    const sx = Math.hypot(m[0], m[1], m[2]) || 1, sy = Math.hypot(m[4], m[5], m[6]) || 1, sz = Math.hypot(m[8], m[9], m[10]) || 1;
    const r00 = m[0] / sx, r10 = m[1] / sx, r20 = m[2] / sx, r01 = m[4] / sy, r11 = m[5] / sy, r21 = m[6] / sy;
    const r02 = m[8] / sz, r12 = m[9] / sz, r22 = m[10] / sz, tr = r00 + r11 + r22;
    let x, y, z, w;
    if (tr > 0) { const s = Math.sqrt(tr + 1) * 2; w = s / 4; x = (r21 - r12) / s; y = (r02 - r20) / s; z = (r10 - r01) / s; }
    else if (r00 > r11 && r00 > r22) { const s = Math.sqrt(1 + r00 - r11 - r22) * 2; w = (r21 - r12) / s; x = s / 4; y = (r01 + r10) / s; z = (r02 + r20) / s; }
    else if (r11 > r22) { const s = Math.sqrt(1 + r11 - r00 - r22) * 2; w = (r02 - r20) / s; x = (r01 + r10) / s; y = s / 4; z = (r12 + r21) / s; }
    else { const s = Math.sqrt(1 + r22 - r00 - r11) * 2; w = (r10 - r01) / s; x = (r02 + r20) / s; y = (r12 + r21) / s; z = s / 4; }
    q[0] = x; q[1] = y; q[2] = z; q[3] = w;
  }
  // column-major T · R · uniform S from a position at a[p], a quaternion at a[q]
  function trsOf(a, p, q, s, o) {
    const x = a[q], y = a[q + 1], z = a[q + 2], w = a[q + 3];
    o[0] = (1 - 2 * (y * y + z * z)) * s; o[1] = 2 * (x * y + z * w) * s; o[2] = 2 * (x * z - y * w) * s; o[3] = 0;
    o[4] = 2 * (x * y - z * w) * s; o[5] = (1 - 2 * (x * x + z * z)) * s; o[6] = 2 * (y * z + x * w) * s; o[7] = 0;
    o[8] = 2 * (x * z + y * w) * s; o[9] = 2 * (y * z - x * w) * s; o[10] = (1 - 2 * (x * x + y * y)) * s; o[11] = 0;
    o[12] = a[p]; o[13] = a[p + 1]; o[14] = a[p + 2]; o[15] = 1;
  }
  function skelSockets(skin) {
    if (skin.sockets) return skin.sockets;
    const sk = skin.skel, out = [];
    const bindOf = j => { const m = new Float32Array(16); inv4(sk.joints[j].ibm, m); return m; };
    for (const s of sk.sockets || []) {
      if (!(s.joint >= 0 && s.joint < sk.joints.length)) continue;
      const m = new Float32Array(16);
      mul16(bindOf(s.joint), 0, s.m, 0, m, 0);
      out.push({ name: s.name, joint: s.joint, bind: m });
    }
    sk.joints.forEach((j, k) => { if (j.name) out.push({ name: j.name, joint: k, bind: bindOf(k) }); });
    skin.sockets = out;
    return out;
  }
  // THE SOCKET TABLE, told to the engine by each skinned mesh's NAME once the shell has it (both
  // lighting models and both backends: the engine's bind placement needs it). noteSkin: the
  // shells' loadBmesh, with the slot it returns; sendSockets: each frame, cheap once all are sent.
  const _skinOf = new Map();                 // mesh slot -> its skin
  let _skinsUnsent = 0;
  const _q = [0, 0, 0, 1];
  function noteSkin(slot, skin) {
    if (!skin || !skin.skel) return;
    _skinOf.set(slot, skin); skin.sentAs = null; _skinsUnsent++;
  }
  function sendSockets(Module, meshIds) {
    if (!_skinsUnsent || !meshIds || !Module || !Module._bliss_render_mesh_socket) return;
    for (const name in meshIds) {
      const skin = _skinOf.get(meshIds[name]);
      if (!skin || skin.sentAs === name) continue;
      Module.ccall('bliss_render_mesh_sockets_clear', null, ['string'], [name]);
      skelSockets(skin).forEach((s, k) => {
        quatOf(s.bind, _q);
        Module.ccall('bliss_render_mesh_socket', null,
          ['string', 'string', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number'],
          [name, s.name, k, s.bind[12], s.bind[13], s.bind[14], _q[0], _q[1], _q[2], _q[3]]);
      });
      skin.sentAs = name;
    }
    let left = 0;
    for (const skin of _skinOf.values()) if (!skin.sentAs) left++;
    _skinsUnsent = left;
  }
  // every listed attachment whose target is posed this frame: from the bind socket to the posed one
  const _am = new Float32Array(16), _an = new Float32Array(16), _ap = new Float32Array(16);
  function attachPose(inst, X) {
    const N = X.attachCount, S = X.attachStride, R = X.attaches, pal = A.palF;
    let moved = 0;
    for (let i = 0; i < N; i++) {
      const o = i * S, s = R[o] | 0, ts = R[o + 1] | 0, k = R[o + 2] | 0, rec = R[o + 10] | 0;
      if (k < 0 || rec < 0 || rec >= ANIM_MAX || !A.posedRec[rec]) continue;   // the engine's placement stands
      const base = A.baseOf[A.cmdOf[ts]], skin = base && base.skin && base.skin.skel ? base.skin : null;
      const sock = skin ? skelSockets(skin)[k] : null;
      if (!sock) continue;
      // mesh space: the posed joint (its palette takes the bind pose to this one) · the bind socket · the offset
      mul16(pal, rec * JOINT_MAX * 16 + sock.joint * 16, sock.bind, 0, _am, 0);
      trsOf(R, o + 3, o + 6, 1, _an);
      mul16(_am, 0, _an, 0, _ap, 0);
      // world: the target's drawn transform, its scale on the mesh space (not on the rider)
      const t = ts * INST_FLOATS, d = s * INST_FLOATS;
      trsOf(inst, t, t + 3, inst[t + 7], _an);
      mul16(_an, 0, _ap, 0, _am, 0);
      quatOf(_am, _q);
      inst[d] = _am[12]; inst[d + 1] = _am[13]; inst[d + 2] = _am[14];
      inst[d + 3] = _q[0]; inst[d + 4] = _q[1]; inst[d + 5] = _q[2]; inst[d + 6] = _q[3];
      moved++;
    }
    return moved;
  }
  // each instance's draw command and base mesh, ahead of the cull (the poses need them first)
  function mapCommands(drawList, meshes, meshFor) {
    const cmds = drawList[0];
    let n = 0;
    for (let c = 0; c < cmds; c++) n = Math.max(n, drawList[2 + c * 3] + drawList[3 + c * 3]);
    ensureCull(n);
    const baseOf = A.baseOf || (A.baseOf = []);
    baseOf.length = cmds;
    for (let c = 0; c < cmds; c++) {
      baseOf[c] = meshes[meshFor(drawList[1 + c * 3])] || null;
      const first = drawList[2 + c * 3], count = drawList[3 + c * 3];
      for (let k = first; k < first + count; k++) A.cmdOf[k] = c;
    }
  }

  // ---- the shells' side, ONE copy for both (game.html, editor.html) -------------------
  // THE MODEL IN FORCE. project.json "lighting_model" ("simple" unless it says "advanced")
  // and "lighting" ({ shadow_lights, cube_size, cascade_size }). Applied when a project
  // opens (editor) or boots (game). The engine is told too, so game code can ask
  // (world_lighting_model) and so the C++ light list is never built for a simple project.
  let MODEL = 'simple';
  let warnedGL = false;
  function setModel(name, Module, cfg) {
    MODEL = name === 'advanced' ? 'advanced' : 'simple';
    if (MODEL === 'advanced' && A.S0) init(A.S0);      // the device is up: compile now, not on the first frame
    if (Module && Module._bliss_set_lighting_model) Module._bliss_set_lighting_model(MODEL === 'advanced' ? 1 : 0);
    if (Module && Module._bliss_set_shadow_budget)
      Module._bliss_set_shadow_budget(cfg && cfg.shadow_lights !== undefined ? Math.max(0, Math.min(SHADOW_SLOTS_MAX, cfg.shadow_lights | 0)) : 4);
    // how many cube maps may be redrawn in one frame (the rest wait their turn, nearest first)
    if (Module && Module._bliss_set_shadow_updates)
      Module._bliss_set_shadow_updates(cfg && cfg.shadow_updates !== undefined ? Math.max(1, Math.min(SHADOW_SLOTS_MAX, cfg.shadow_updates | 0)) : 4);
    // ...and how much casting geometry those redraws may cover (casters x 6 faces; 0 no limit)
    if (Module && Module._bliss_set_shadow_work)
      Module._bliss_set_shadow_work(cfg && cfg.shadow_work !== undefined ? Math.max(0, cfg.shadow_work | 0) : 12000);
    configure(cfg || {});
    // small casters (docs/lighting.md ▸ Small props at scale): which casters a cube's dirty test counts
    if (Module && Module._bliss_set_small_caster)
      Module._bliss_set_small_caster(Math.round(CFG.smallCaster * 1000), Math.round(CFG.smallReach * 1000));
    warnedGL = false;
    return MODEL;
  }
  // This frame's inputs for render(), or null to draw the simple model. Call AFTER
  // _bliss_render_instances(): the light list's shadow-dirty test reads this frame's
  // instances. backend: the shell's live backend ('webgpu' | 'webgl2').
  const _X = { advanced: true };
  let _lastNow = 0;
  // meshIds (optional): the shell's mesh name -> slot map, for the levels of detail
  let _lodCache = new Map(), _lodIds = null;
  // Each drawn mesh's own bounding sphere, told to the engine once (and again if the mesh is
  // re-registered): the light list's shadow-dirty test asks which casters a light reaches
  // (render_lights.inc ▸ bliss_render_mesh_bounds). Without meshIds the engine keeps its guess.
  const _boundsSent = new Map();             // table index -> the mesh object last described
  function sendMeshBounds(Module, tableStr, meshIds) {
    if (!meshIds || !Module._bliss_render_mesh_bounds || typeof BlissWebGPU === 'undefined' || !BlissWebGPU.meshBounds) return;
    const dl = Module._bliss_render_draw_list() >> 2, H = Module.HEAP32, cmds = H[dl];
    for (let c = 0; c < cmds; c++) {
      const tIdx = H[dl + 1 + c * 3];
      const m = BlissWebGPU.meshBounds(meshIds[tableStr(tIdx)]);
      if (!m || _boundsSent.get(tIdx) === m) continue;
      _boundsSent.set(tIdx, m);
      Module._bliss_render_mesh_bounds(tIdx, m.bc[0], m.bc[1], m.bc[2], m.br);
    }
  }
  // a clip's table index -> its name, for THIS FRAME only. Clips played from code are presentation strings
  // (mm/present-strings): side-table indices (bit 23) that every new world (a scene load, New Game, a join
  // package) clears and hands out again in another order, and a main-table index can name another string
  // in another scene. A cache kept across frames drew a stale name, so the pose fell back to rest.
  const _clipNames = new Map();
  // THE GRADE (render_moment.inc): read once a frame, first, for both models' composites
  // (rhi_webgpu.js reads BlissLighting.grade for the simple one), and particle_time for the
  // particles. null: none (an engine without it).
  let GRADE = null;
  function gradeInto(out, o, aspect) {
    const G = GRADE;
    out[o] = G ? G[0] : 1; out[o + 1] = G ? G[1] : 1; out[o + 2] = G ? G[5] : 0; out[o + 3] = G ? G[6] : 0;
    out[o + 4] = G ? G[2] : 1; out[o + 5] = G ? G[3] : 1; out[o + 6] = G ? G[4] : 1; out[o + 7] = 0;
    out[o + 8] = G ? G[7] / Math.max(0.1, aspect) : 0; out[o + 9] = G ? G[8] : 0; out[o + 10] = 0; out[o + 11] = 0;
  }
  function frameInputs(Module, backend, tableStr, meshIds) {
    if (Module._bliss_render_grade) {
      const gp = Module._bliss_render_grade(performance.now()) >> 2;
      GRADE = Module.HEAPF32.subarray(gp, gp + Module._bliss_render_grade_count());
    }
    if (MODEL !== 'advanced') return null;
    if (backend !== 'webgpu') {
      // WebGL2 has no advanced model: it draws the simple one, and says so once.
      if (!warnedGL) { console.warn('[bliss] lighting_model "advanced" needs WebGPU; WebGL2 draws the simple model'); warnedGL = true; }
      return null;
    }
    if (A.failed) return null;
    if (A.forceCubes && Module._bliss_render_lights_invalidate) { Module._bliss_render_lights_invalidate(); A.forceCubes = false; }
    sendMeshBounds(Module, tableStr, meshIds);
    const lp = Module._bliss_render_lights(performance.now()) >> 2;
    const n = Module._bliss_render_light_count(), stride = Module._bliss_render_light_stride();
    _X.lights = Module.HEAPF32.subarray(lp, lp + Math.max(1, n) * stride);
    _X.lightCount = n; _X.lightStride = stride;
    const ep = Module._bliss_render_env() >> 2;
    _X.env = Module.HEAPF32.subarray(ep, ep + 24);
    // particles (a presentation clock) and decals: shell/render_atmo.inc
    const now = performance.now();
    _X.dt = _lastNow ? (now - _lastNow) / 1000 : 0.016;
    _lastNow = now;
    if (Module._bliss_render_emitters) {
      // particle_time (the grade): 0 freezes every particle, emission included
      _X.particleTime = GRADE ? GRADE[9] : 1;
      const emp = Module._bliss_render_emitters(_X.dt * 1000 * _X.particleTime) >> 2, es = Module._bliss_render_emitter_stride();
      _X.emitterCount = Module._bliss_render_emitter_count(); _X.emitterStride = es;
      _X.emitters = Module.HEAPF32.subarray(emp, emp + Math.max(1, _X.emitterCount) * es);
      const dp = Module._bliss_render_decals() >> 2, ds = Module._bliss_render_decal_stride();
      _X.decalCount = Module._bliss_render_decal_count(); _X.decalStride = ds;
      _X.decals = Module.HEAPF32.subarray(dp, dp + Math.max(1, _X.decalCount) * ds);
      _X.decalMaterial = idx => BlissWebGPU.material(tableStr(idx | 0));
    }
    // HEAT SHIMMER (render_fx.inc): the composite wavers the air over these
    _X.shimmerCount = 0;
    if (Module._bliss_render_shimmers) {
      const sp = Module._bliss_render_shimmers() >> 2, ss = Module._bliss_render_shimmer_stride();
      _X.shimmerCount = Module._bliss_render_shimmer_count(); _X.shimmerStride = ss;
      _X.shimmers = Module.HEAPF32.subarray(sp, sp + Math.max(1, _X.shimmerCount) * ss);
    }
    // SKELETAL ANIMATION (render_anim.inc): one record per animated instance this frame
    _X.animCount = Module._bliss_render_anim_count ? Module._bliss_render_anim_count() : 0;
    if (_X.animCount) {
      const ap = Module._bliss_render_anims() >> 2, as = Module._bliss_render_anim_stride();
      _X.anims = Module.HEAPF32.subarray(ap, ap + _X.animCount * as); _X.animStride = as;
      _clipNames.clear();                    // per frame: indices move between worlds (above)
      _X.clipName = idx => { let v = _clipNames.get(idx); if (v === undefined) { v = tableStr(idx); _clipNames.set(idx, v); } return v; };
    }
    // ATTACHING (render_attach.inc): one record per object drawn at a drawn target's socket
    _X.attachCount = Module._bliss_render_attach_count ? Module._bliss_render_attach_count() : 0;
    if (_X.attachCount) {
      const tp = Module._bliss_render_attaches() >> 2, ts = Module._bliss_render_attach_stride();
      _X.attaches = Module.HEAPF32.subarray(tp, tp + _X.attachCount * ts); _X.attachStride = ts;
    }
    const bp = Module._bliss_camera_basis() >> 2;
    _X.basis = Module.HEAPF32.subarray(bp, bp + 9);
    _X.fovY = Module._bliss_camera_fov_y();
    _X.time = performance.now() / 1000;
    const dl = Module._bliss_render_draw_list() >> 2, dm = Module._bliss_render_draw_materials() >> 2;
    const H = Module.HEAP32;
    // per mesh (a data-table index): the slots of its lower levels, `<name>_LOD1`, `_LOD2` …
    if (meshIds !== _lodIds || A.lodStale) { _lodCache = new Map(); _lodIds = meshIds; A.lodStale = false; }
    _X.lods = meshIds ? tIdx => {
      let v = _lodCache.get(tIdx);
      if (v === undefined) {
        const name = tableStr(tIdx);
        v = [];
        for (let n = 1; n < LOD_MAX && meshIds[name + '_LOD' + n] !== undefined; n++) v.push(meshIds[name + '_LOD' + n]);
        if (!v.length) v = null;
        _lodCache.set(tIdx, v);
      }
      return v;
    } : null;
    // per draw command: its material — named by MeshRenderer.material, or else the mesh's own
    _X.material = c => {
      // "" (whatever its table index: a compiled scene's table need not keep "" at 0) = the mesh's own
      const own = tableStr(H[dm + c]);
      return BlissWebGPU.material(own || tableStr(H[dl + 1 + c * 3]));
    };
    return _X;
  }
  // ---- TEXTURE STREAMING (2026-11-26, docs/lighting.md ▸ Texture streaming) ---------------
  // A level of many rooms carries a material per room per prop blank, each with dozens of
  // variant layers. Fetching every layer of every room at boot was ~1,500 requests at once, and
  // Edge refused most of them (net::ERR_INSUFFICIENT_RESOURCES): "20 of 24 orm layers failed",
  // props with no textures. Two rules now:
  //   1. EVERY image goes through one queue: at most `texture_fetches` (6) in flight, the most
  //      urgent first, a transient failure retried with backoff; a layer that still fails keeps
  //      its place (filled with the first good image) and is named in a warning — never dropped.
  //   2. A material's images are fetched only when a room that is DRAWN uses it (the C++ side
  //      lists them: bliss_render_material_wants — awake rooms at priority 0, rooms one portal
  //      away at 1, what is on screen this frame before either), and let go of once no such room
  //      has used it for `texture_release_s` (30 s). Until its images arrive a material draws
  //      with its colours and no maps. Presentation only: nothing here reaches the sim.
  // A QUEUE: at most `max` requests in flight, the lowest `prio` first, transient failures retried.
  // Two of them: TQ for material images (texture_fetches, 6), AQ for the player shell's boot
  // assets — the project's .bmesh and .bmat files (2026-11-26: game.html fetched all 643 of the
  // slice's at once; asset_fetches, 8). Both obey the same rule; each counts its own.
  const makeQueue = (max, what) => ({ max, what, active: 0, queue: [], seq: 0, sorted: true,
    stats: { requested: 0, loaded: 0, retries: 0, failed: 0, maxInFlight: 0, cancelled: 0, shared: 0, reused: 0 } });
  const TQ = makeQueue(6, 'texture');
  // lighting.asset_fetches (2026-12-16): a file holds its place until the page's own thread has taken it in, so on a slow
  // computer the number in flight, not the line, sets how many come a second; most so in a bundle, where the files come
  // out of packs already here. ?assetfetches=N overrides it for one run (a before and after on one build)
  const AQ_MAX = 8;
  const assetFetches = (cfg, search) => {
    const q = /[?&]assetfetches=(\d+)/.exec(search || ''), n = q ? +q[1] : cfg && cfg.asset_fetches;
    return n > 0 ? Math.min(32, Math.max(1, n | 0)) : AQ_MAX;
  };
  const AQ = makeQueue(AQ_MAX, 'asset');
  // DECODES APART FROM THE FETCHES (2026-12-11, GH on the fresh wasm: play pop-in p95 3.0 s, of which the queue wait 3.1 s;
  // fetch p50 23 ms, body + decode p50 71 ms; the fetch gate never shut). A map held one of TQ's six slots through its
  // body AND its decode, so the six connections sat idle while images decoded. Now a slot is the network's part only
  // (request -> body in); the bytes then wait in DQ, at most `texture_decodes` (6) decoding at once, the most urgent
  // first. TQ starts no fetch while 2 x DQ.max bodies wait to decode, so undecoded bytes stay bounded.
  const DQ = { max: 6, active: 0, waiting: [], peak: 0, decoded: 0 };
  function decSlot(it, fn) {
    return new Promise((res, rej) => { DQ.waiting.push({ it, fn, res, rej }); if (DQ.waiting.length > DQ.peak) DQ.peak = DQ.waiting.length; decPump(); });
  }
  function decPump() {
    while (DQ.active < DQ.max && DQ.waiting.length) {
      let k = 0;
      for (let i = 1; i < DQ.waiting.length; i++) {
        const a = DQ.waiting[i].it, b = DQ.waiting[k].it;
        if (a.prio < b.prio || (a.prio === b.prio && a.seq < b.seq)) k = i;
      }
      const j = DQ.waiting.splice(k, 1)[0];
      DQ.active++; j.it.tDec = performance.now();
      Promise.resolve().then(j.fn).then(j.res, j.rej).finally(() => { DQ.active--; DQ.decoded++; decPump(); tqPump(TQ); });
    }
  }
  // what a finished response becomes: an image (no colour-space conversion: a normal map is
  // data), parsed JSON (a .bmat) or the bytes (a .bmesh)
  const decode = (kind, r) => kind === 'json' ? r.json() : kind === 'buffer' ? r.arrayBuffer() : decodeImage(r);
  // AN IMAGE IS DECODED FROM ITS BYTES, NOT FROM A BLOB (2026-12-06, the long walk's texture refusals).
  // r.blob() registers every body in the browser process's blob store, and a Blob weighs almost nothing
  // in the page's JS heap, so the collector never hurried to let them go: on a long walk through the
  // house the browser process grew ~0.75 MB/s to ~2.3 GB, the store's in-memory limit (a Playwright or
  // incognito profile has no disk to spill to), and from then on EVERY fetch failed (net::ERR_FAILED,
  // "Failed to fetch") — 650+ maps dropped after their retries. A probe of 1.5 MB fetches showed it in 8 s
  // (1,394 fetches, then all failed); the same 4,000 fetches through ImageDecoder stayed at 155 MB.
  // So: the bytes (an ArrayBuffer, in the page's heap where the collector sees it) through WebCodecs'
  // ImageDecoder, with the same options. r.blob() only where ImageDecoder is missing or the type is not
  // one it decodes (an insecure origin hides ImageDecoder; Firefox before 133).
  const IMG_TYPES = { png: 'image/png', jpg: 'image/jpeg', jpeg: 'image/jpeg', webp: 'image/webp', avif: 'image/avif',
                      gif: 'image/gif', bmp: 'image/bmp' };
  const BMP_OPTS = { colorSpaceConversion: 'none', premultiplyAlpha: 'none' };
  const decTypes = new Map();                                            // type -> Promise<supported>
  const canDecode = type => {
    if (!type || typeof ImageDecoder === 'undefined') return Promise.resolve(false);
    let p = decTypes.get(type);
    if (!p) decTypes.set(type, p = ImageDecoder.isTypeSupported(type).catch(() => false));
    return p;
  };
  // THE PIXEL PATH (2026-12-11, fp-memory GH3d: the GPU process stood 300-400 MB over its median at every room
  // entry, with Skia's GPU resources and the transfer cache 130-190 MB each, though our own copies in flight stayed
  // under 80 MB). An ImageBitmap made from the decoder's frame is a GPU-side image of its own in the GPU process,
  // copied into the texture and let go of later than we let go of it. A map is now the decoder's frame copied out
  // as RGBA bytes in the page ({ width, height, data, close }), written into its texture with queue.writeTexture
  // (rhi_webgpu ▸ putImage): no GPU-side image between. The bytes are the decoder's own (no colour conversion, no
  // premultiplying: a normal map is data). A browser whose VideoFrame.copyTo cannot give RGBA (or a file type
  // ImageDecoder does not read) keeps the ImageBitmap; PIX counts both.
  // A JPEG's 4:2:0 frame goes as its Y, U, V planes (rhi_webgpu ▸ putYuv makes it RGB on the GPU, the chroma
  // filtered as the ImageBitmap path did; GH3e: copyTo's RGBA took the nearest chroma sample, up to 47 apart at
  // colour edges). Only a full-range BT.601 frame (a JFIF JPEG's); any other goes as RGBA bytes. PIX.yuv counts these.
  const PIX = { on: true, yuvOn: true, jpeg: 'yuv', pixels: 0, yuv: 0, bitmaps: 0, fallback: 0, yuvOther: '' };
  // THE COPY BUFFERS, REUSED (2026-12-12, fp-memory, 797d1def walk: with 24 fetches and 12 decodes the page's JS heap stood
  // 526 -> 814 MB at the renderer's peak, every decode a fresh 1.5-5 MB copy, garbage faster than the collector took it). A
  // map's bytes (copyTo's RGBA or planes) go back to a pool when its image is closed, and the next map of the same size
  // takes them: rhi_webgpu ▸ putImage / putYuv write them with queue.writeTexture (copied at the call) before closeImg,
  // so a closed image's bytes are never read again. The pool holds at most BUFPOOL.max bytes and per size BUFPOOL.perSize
  // buffers (maps come in a few sizes: a 1024 map's frame is always the same length); past that a buffer is let go as before.
  const BUFPOOL = { bySize: new Map(), bytes: 0, max: 64 * 1048576, perSize: 8, hits: 0, misses: 0, given: 0, dropped: 0 };
  const bufTake = n => {
    const l = BUFPOOL.bySize.get(n);
    if (l && l.length) { BUFPOOL.bytes -= n; BUFPOOL.hits++; return l.pop(); }
    BUFPOOL.misses++; return new Uint8Array(n);
  };
  const bufGive = a => {
    if (!(a instanceof Uint8Array) || a.byteOffset !== 0 || a.byteLength !== a.buffer.byteLength) return;
    const n = a.byteLength;
    let l = BUFPOOL.bySize.get(n);
    if (BUFPOOL.bytes + n > BUFPOOL.max || (l && l.length >= BUFPOOL.perSize)) { BUFPOOL.dropped++; return; }
    if (!l) BUFPOOL.bySize.set(n, l = []);
    l.push(a); BUFPOOL.bytes += n; BUFPOOL.given++;
  };
  // give: where a closed image's bytes go back to (BUFPOOL here, or the decode worker's pool for the bytes it made)
  const pixelImage = (data, w, h, give) => ({ width: w, height: h, data, close() { const d = this.data; this.data = null; if (d) (give || bufGive)(d); } });
  const yuvImage = (data, layout, w, h, limited, give) => ({ width: w, height: h, yuv: { data, layout, cw: (w + 1) >> 1, ch: (h + 1) >> 1, limited },
                                                       close() { const y = this.yuv; this.yuv = null; if (y && y.data) (give || bufGive)(y.data); } });
  // THE DECODE WORKER (2026-12-17, the slow-frame probe: entering a room, 67-79 % of the slow frames' extra time was the
  // page's tasks between frames while 20-37 MB of maps a frame landed: the decoder's frames copied out (copyTo) and the
  // promise work around them, on the page's thread). The same decode, in one worker: ImageDecoder, then copyTo as RGBA
  // bytes or as YUV planes, or an ImageBitmap (the bitmap path, or copyTo's own failure), each as on the page, sent back
  // by transfer. The page gets the same images (pixelImage, yuvImage, an ImageBitmap) and so does everything after.
  // WHAT IS DECODED NEXT stays the page's (DQ, decPump: the most urgent waiting first): the worker is handed one job per
  // free DQ slot, so it never holds more than DQ.max, and a priority changed while bytes wait (tqSetPrio, a room ahead
  // drawn) still counts. The bytes a closed image held go back to the worker's own pool (BUFPOOL's sizes and caps).
  // Off: lighting.decode_worker false, or ?decodeworker=0 for one run; a worker that cannot decode (no ImageDecoder
  // there) or fails is let go of, and the page decodes as before. Counted in stats.imagePath.worker.
  const WK = { on: true, w: null, ready: null, broken: '', next: 1, jobs: new Map(), done: 0, failed: 0, given: 0, ms: 0,
              // the worker's memory, as the page knows it (BlissDiag counts it): its pool at its last reply, the bytes given
              // back since, and the files sent and not yet answered
              pool: 0, givenSince: 0, inBytes: 0 };
  try { if (/[?&]decodeworker=0(&|$)/.test(location.search || '')) WK.on = false; } catch (e) {}
  const WK_SRC = `'use strict';
const OPTS = { colorSpaceConversion: 'none', premultiplyAlpha: 'none' };
const POOL = { bySize: new Map(), bytes: 0, max: 64 * 1048576, perSize: 8 };
const take = n => { const l = POOL.bySize.get(n); if (l && l.length) { POOL.bytes -= n; return new Uint8Array(l.pop()); } return new Uint8Array(n); };
const give = b => { const n = b.byteLength; let l = POOL.bySize.get(n);
  if (POOL.bytes + n > POOL.max || (l && l.length >= POOL.perSize)) return; if (!l) POOL.bySize.set(n, l = []); l.push(b); POOL.bytes += n; };
const yuvOk = image => { if (image.format !== 'I420') return [false, '']; const cs = image.colorSpace || {};
  const ok = !cs.matrix || cs.matrix === 'bt470bg' || cs.matrix === 'smpte170m'; return [ok, ok ? '' : cs.matrix + ' fullRange ' + cs.fullRange]; };
self.onmessage = async ev => {
  const m = ev.data;
  if (m.give) { give(m.give); return; }
  if (m.hello) { self.postMessage({ hello: true, decoder: typeof ImageDecoder !== 'undefined' && typeof VideoFrame !== 'undefined' }); return; }
  const t0 = performance.now(), out = { id: m.id };
  let dec = null, image = null;
  try {
    dec = new ImageDecoder({ data: m.bytes, type: m.type, colorSpaceConversion: 'none', premultiplyAlpha: 'none' });
    image = (await dec.decode()).image;
    const w = image.visibleRect ? image.visibleRect.width : image.displayWidth, h = image.visibleRect ? image.visibleRect.height : image.displayHeight;
    out.w = w; out.h = h;
    if (m.mode !== 'bitmap' && typeof image.copyTo === 'function') {
      try {
        const [yuv, other] = m.yuv ? yuvOk(image) : [false, ''];
        if (other) out.yuvOther = other;
        if (yuv) {
          const data = take(image.allocationSize()), layout = await image.copyTo(data);
          out.kind = 'yuv'; out.data = data; out.layout = layout; out.limited = !!(image.colorSpace && image.colorSpace.fullRange === false);
        } else {
          const data = take(w * h * 4); await image.copyTo(data, { format: 'RGBA' });
          out.kind = 'rgba'; out.data = data;
        }
      } catch (e) { out.copyFailed = image.format + ': ' + (e && e.message || e); }
    }
    if (!out.kind) { out.kind = 'bitmap'; out.bmp = await createImageBitmap(image, OPTS); }
  } catch (e) { out.kind = ''; out.err = String(e && e.message || e); }
  finally { try { if (image) image.close(); } catch (e) {} try { if (dec) dec.close(); } catch (e) {} }
  out.ms = performance.now() - t0; out.pool = POOL.bytes;
  self.postMessage(out, out.data ? [out.data.buffer] : out.bmp ? [out.bmp] : []);
};`;
  function wkStart() {
    if (WK.ready || !WK.on) return WK.ready;
    WK.ready = new Promise(res => {
      try {
        const url = URL.createObjectURL(new Blob([WK_SRC], { type: 'text/javascript' }));
        WK.w = new Worker(url); URL.revokeObjectURL(url);
        const dead = why => {
          if (WK.broken) return;
          WK.broken = why; WK.on = false;
          console.info('[bliss] the decode worker is off (' + why + '): maps are decoded on the page');
          for (const j of WK.jobs.values()) j.rej(new Error('decode worker: ' + why));
          WK.jobs.clear(); WK.inBytes = 0; WK.pool = 0; WK.givenSince = 0; try { WK.w.terminate(); } catch (e) {} res(false);
        };
        WK.w.onerror = e => dead((e && e.message) || 'error');
        WK.w.onmessage = ev => {
          const m = ev.data;
          if (m.hello) { WK.answered = true; if (m.decoder) res(true); else dead('no ImageDecoder in a worker'); return; }
          const j = WK.jobs.get(m.id); if (!j) return;
          WK.jobs.delete(m.id); WK.ms += m.ms || 0; WK.inBytes -= j.nb || 0;
          if (m.pool !== undefined) { WK.pool = m.pool; WK.givenSince = 0; }
          if (m.err) { WK.failed++; j.rej(new Error(m.err)); } else { WK.done++; j.res(m); }
        };
        WK.w.postMessage({ hello: true });
        setTimeout(() => { if (!WK.answered) dead('no answer in 10 s'); }, 10000);
      } catch (e) { WK.broken = String(e && e.message || e); WK.on = false; res(false); }
    });
    return WK.ready;
  }
  // a buffer the worker made, back to its pool once its image is closed (its bytes already written to the GPU)
  const wkGive = a => { if (WK.w && !WK.broken && a && a.buffer && a.byteOffset === 0 && a.byteLength === a.buffer.byteLength) {
                          WK.given++; WK.givenSince += a.byteLength; try { WK.w.postMessage({ give: a.buffer }, [a.buffer]); } catch (e) {} } };
  // the worker's decode of one map's bytes (they are handed over: the page no longer has them), as decodeImageBytes'
  // image; null when the worker is off or not up (the page decodes)
  async function wkDecode(bytes, type, held) {
    if (!WK.on || !(await wkStart())) return null;
    const mode = (!PIX.on || (PIX.jpeg === 'bitmap' && type === 'image/jpeg') || typeof BlissWebGPU === 'undefined' || !BlissWebGPU.putImage) ? 'bitmap' : 'pixels';
    const yuv = mode === 'pixels' && PIX.yuvOn && !!BlissWebGPU.yuvStats;
    const id = WK.next++;
    const nb = bytes.byteLength; WK.inBytes += nb;
    const m = await new Promise((res, rej) => { WK.jobs.set(id, { res, rej, nb }); WK.w.postMessage({ id, bytes, type, mode, yuv }, [bytes]); });
    if (m.yuvOther && !PIX.yuvOther) PIX.yuvOther = m.yuvOther;
    if (m.copyFailed && !PIX.fallback++) console.info(`[bliss] maps as ImageBitmaps: VideoFrame.copyTo gave no RGBA (${m.copyFailed})`);
    if (m.kind === 'yuv') {
      PIX.yuv++; if (m.limited) PIX.yuvLimited = (PIX.yuvLimited || 0) + 1;
      const y = yuvImage(m.data, m.layout, m.w, m.h, m.limited, wkGive);
      return BlissWebGPU.trackImage ? BlissWebGPU.trackImage(y, m.data.byteLength) : y;
    }
    if (m.kind === 'rgba') { PIX.pixels++; return held(pixelImage(m.data, m.w, m.h, wkGive)); }
    PIX.bitmaps++; return held(m.bmp);
  }
  // a BT.601 4:2:0 frame: a JPEG's (full range) or a lossy WebP's (limited range: GH3f, 776 of the maps; the probe had
  // sampled only lossless ones, so these still took copyTo's nearest chroma)
  const yuvFrame = image => {
    if (image.format !== 'I420') return false;
    const cs = image.colorSpace || {};
    const ok = !cs.matrix || cs.matrix === 'bt470bg' || cs.matrix === 'smpte170m';
    if (!ok && !PIX.yuvOther) PIX.yuvOther = `${cs.matrix} fullRange ${cs.fullRange}`;
    return ok;
  };
  function imageType(r) {
    let type = (r.headers.get('Content-Type') || '').split(';')[0].trim().toLowerCase();
    if (!type.startsWith('image/')) { const m = /\.([a-z0-9]+)(?:[?#]|$)/i.exec(r.url || ''); type = (m && IMG_TYPES[m[1].toLowerCase()]) || ''; }
    return type;
  }
  async function decodeImage(r) { const type = imageType(r); return decodeImageBytes(await r.arrayBuffer(), type); }
  async function decodeImageBytes(bytes, type) {
    const held = b => (typeof BlissWebGPU !== 'undefined' && BlissWebGPU.trackImage) ? BlissWebGPU.trackImage(b, b.width * b.height * 4) : b;
    if (!(await canDecode(type))) { PIX.bitmaps++; return held(await createImageBitmap(new Blob([bytes], { type }), BMP_OPTS)); }
    if (WK.on && bytes instanceof ArrayBuffer) { const img = await wkDecode(bytes, type, held); if (img) return img; }
    const dec = new ImageDecoder({ data: bytes, type, ...BMP_OPTS });
    try {
      const { image } = await dec.decode();
      try {
        if (PIX.on && !(PIX.jpeg === 'bitmap' && type === 'image/jpeg') && typeof image.copyTo === 'function' && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.putImage) {
          const w = image.visibleRect ? image.visibleRect.width : image.displayWidth, h = image.visibleRect ? image.visibleRect.height : image.displayHeight;
          try {
            if (PIX.yuvOn && BlissWebGPU.yuvStats && yuvFrame(image)) {
              const data = bufTake(image.allocationSize());
              const layout = await image.copyTo(data);
              const limited = !!(image.colorSpace && image.colorSpace.fullRange === false);
              PIX.yuv++; if (limited) PIX.yuvLimited = (PIX.yuvLimited || 0) + 1;
              const y = yuvImage(data, layout, w, h, limited);
              return BlissWebGPU.trackImage ? BlissWebGPU.trackImage(y, data.byteLength) : y;
            }
            const data = bufTake(w * h * 4);
            await image.copyTo(data, { format: 'RGBA' });
            PIX.pixels++;
            return held(pixelImage(data, w, h));
          } catch (e) {
            if (!PIX.fallback++) console.info(`[bliss] maps as ImageBitmaps: VideoFrame.copyTo gave no RGBA (${image.format}: ${e && e.message || e})`);
          }
        }
        PIX.bitmaps++;
        return held(await createImageBitmap(image, BMP_OPTS));
      } finally { image.close(); }
    } finally { dec.close(); }
  }
  // THE WORKER'S DECODE AGAINST THE PAGE'S, per file (tests): the same bytes decoded both ways, the results compared
  // byte for byte. { url, kind, same, bytes } or { url, err }; kind is what the worker made (rgba, yuv, bitmap: not compared)
  async function decodeWorkerCompare(urls) {
    const out = [];
    for (const url of urls) {
      try {
        const r = await fetch(url), type = imageType(r), bytes = await r.arrayBuffer();
        const held = b => b;
        const w = await wkDecode(bytes.slice(0), type, held);
        if (!w) { out.push({ url, err: 'the worker is off: ' + (WK.broken || 'not on') }); continue; }
        const on = WK.on; WK.on = false;
        let p; try { p = await decodeImageBytes(bytes, type); } finally { WK.on = on; }
        const a = w.yuv ? w.yuv.data : w.data, b = p.yuv ? p.yuv.data : p.data;
        let same = null;
        if (a && b) { same = a.byteLength === b.byteLength; for (let i = 0; same && i < a.length; i++) if (a[i] !== b[i]) same = false; }
        out.push({ url, kind: w.yuv ? 'yuv' : w.data ? 'rgba' : 'bitmap', same, bytes: a ? a.byteLength : 0 });
        w.close(); p.close();
      } catch (e) { out.push({ url, err: String(e && e.message || e) }); }
    }
    return out;
  }
  // THE PIXEL PATH AGAINST THE BITMAP PATH, per file (tools/diag/pixpath_probe.js): each url decoded once, uploaded both
  // ways and compared on the GPU (BlissWebGPU.compareUpload). [{ url, type, format, ...diff }] or { url, err }
  async function imagePathCompare(urls) {
    const out = [];
    for (const url of urls) {
      try {
        const r = await fetch(url);
        let type = (r.headers.get('Content-Type') || '').split(';')[0].trim().toLowerCase();
        if (!type.startsWith('image/')) { const m = /\.([a-z0-9]+)(?:[?#]|$)/i.exec(url); type = (m && IMG_TYPES[m[1].toLowerCase()]) || ''; }
        const dec = new ImageDecoder({ data: await r.arrayBuffer(), type, ...BMP_OPTS });
        const { image } = await dec.decode();
        try {
          const w = image.visibleRect.width, h = image.visibleRect.height, data = new Uint8Array(w * h * 4);
          await image.copyTo(data, { format: 'RGBA' });
          const bmp = await createImageBitmap(image, BMP_OPTS);
          try { out.push({ url, type, format: image.format, ...(await BlissWebGPU.compareUpload(bmp, { width: w, height: h, data })) }); }
          finally { bmp.close(); }
        } finally { image.close(); dec.close(); }
      } catch (e) { out.push({ url, err: String(e && e.message || e) }); }
    }
    return out;
  }
  // THE FETCH GATE (the upload throttle): no new material fetch while the decoded maps waiting for their copy pass
  // the cap. A material's layers land together, so a gate that never opened could stall one half-fetched: after
  // GATE_STALL_MS with nothing let go of, one fetch goes anyway.
  const GATE = { since: 0, lastRelease: 0, waits: 0, forced: 0, timer: 0 };
  const GATE_STALL_MS = 400;
  function gateShut() {
    if (typeof BlissWebGPU === 'undefined' || !BlissWebGPU.heldBytes) return false;
    if (!GATE.hooked && BlissWebGPU.onImageRelease) {
      GATE.hooked = true;
      BlissWebGPU.onImageRelease(() => { GATE.lastRelease = performance.now(); if (GATE.since && !GATE.timer) GATE.timer = setTimeout(() => { GATE.timer = 0; tqPump(); }, 0); });
    }
    if (BlissWebGPU.heldBytes() < BlissWebGPU.heldMax) { GATE.since = 0; return false; }
    const now = performance.now();
    if (!GATE.since) { GATE.since = now; GATE.waits++; }
    if (now - Math.max(GATE.since, GATE.lastRelease) > GATE_STALL_MS) { GATE.forced++; GATE.since = now; return false; }
    if (!GATE.timer) GATE.timer = setTimeout(() => { GATE.timer = 0; tqPump(); }, 100);
    return true;
  }
  // BOOT ORDER (2026-12-11, the lead after GH3e: 215 boot maps took until 41 s, p50 31 s). Three stages from the first
  // streamed frame: 0 until every material on screen has its BASE MAP on the GPU ("first view"; 2026-12-16: all its maps
  // until then, which now come after the whole room's base maps), 1 until every material of the drawn rooms is in whole
  // ("start room"), 2 after. Before stage 2 nothing for the rooms a portal away is fetched, neither their maps
  // (TQ prio >= 1) nor their meshes (AQ prio >= 1, game.html's neighbour meshes): they shared the browser's six
  // connections with the first view's maps. In stage 0 the upload throttle is off (no fetch gate, no transient cap,
  // 12 ms of a frame: BlissWebGPU.setBootFocus). Each stage also ends on its own after STAGE_MS, so nothing waits for
  // good. Reported in popIn.boot: first_view_ms and start_room_ms from the first streamed frame, the same from the
  // loading screen's end (GAME_READY_SINCE), and the page's long tasks until the start room is in.
  const BOOT = { stage: 0, t0: 0, ready: 0, view: null, room: null, viewAt: 0, roomAt: 0, held: 0, deadline: 0, timer: 0,
                 long: [], longMs: 0, obs: null };
  const STAGE_MS = [10000, 20000];
  const bootHolds = (Q, it) => {
    if (BOOT.stage >= 2 || it.prio < 1) return false;
    // only where streaming will begin (WebGPU up): a WebGL page never streams, so never holds
    if (!BOOT.t0 && !(typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready)) return false;
    const now = performance.now();
    if (!BOOT.deadline) BOOT.deadline = now + STAGE_MS[1] + 30000;          // streaming not begun yet: a looser bound
    if (now > BOOT.deadline) { bootStage(2, now); return false; }
    if (!BOOT.timer) BOOT.timer = setTimeout(() => { BOOT.timer = 0; tqPump(TQ); tqPump(AQ); }, 500);
    BOOT.held++;
    return true;
  };
  function bootStage(s, now) {
    if (s <= BOOT.stage) return;
    if (BOOT.stage === 0 && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.setBootFocus) BlissWebGPU.setBootFocus(false);
    if (s >= 1 && !BOOT.viewAt) BOOT.viewTimedOut = true;
    if (s >= 2 && !BOOT.roomAt) BOOT.roomTimedOut = true;
    BOOT.stage = s;
    if (s >= 2 && BOOT.obs) { try { BOOT.obs.disconnect(); } catch (e) {} BOOT.obs = null; }
    Promise.resolve().then(() => { tqPump(TQ); tqPump(AQ); });
  }
  function bootScan(now, onScreen, drawn) {
    if (BOOT.stage >= 2) return;
    if (!BOOT.t0) {
      BOOT.t0 = now;
      BOOT.ready = (typeof GAME_READY_SINCE !== 'undefined' && GAME_READY_SINCE > 0) ? GAME_READY_SINCE : now;
      BOOT.deadline = now + STAGE_MS[1];
      if (typeof BlissWebGPU !== 'undefined' && BlissWebGPU.setBootFocus) BlissWebGPU.setBootFocus(true);
    }
    // ONCE THE BOOT'S OWN FILES ARE IN (2026-12-17): frames run under a game's cover while its meshes still come, and one not
    // here is not drawn, so a set taken then would be the few things that came first and its stage over at once. A page that
    // loads room by room says when (STREAM.bootDone, game.html)
    if (!BOOT.filesAt && !(typeof STREAM !== 'undefined' && !STREAM.bootDone && !window.BLISS_EMBEDDED_ASSETS)) BOOT.filesAt = ST.frame;
    // the sets are taken at the next scan that sees the screen's materials (the view is the frame before's)
    if (!BOOT.view && onScreen.size && BOOT.filesAt && ST.frame > BOOT.filesAt) { BOOT.view = [...onScreen]; BOOT.room = [...drawn]; }
    const done = names => names.every(n => { const e = MS.get(n); return !e || e.state === 'resident'; });
    const based = names => names.every(n => !MS.has(n) || BlissWebGPU.materialBaseIn(n));
    if (BOOT.view && !BOOT.viewAt && based(BOOT.view)) BOOT.viewAt = now;
    if (BOOT.room && !BOOT.roomAt && done(BOOT.room)) BOOT.roomAt = now;
    if (BOOT.stage === 0 && (BOOT.viewAt || now - BOOT.t0 > STAGE_MS[0])) bootStage(1, now);
    if (BOOT.stage === 1 && (BOOT.roomAt || now - BOOT.t0 > STAGE_MS[1])) bootStage(2, now);
  }
  // the page's long tasks while booting (what keeps the maps' decodes and the frames waiting)
  try {
    if (typeof PerformanceObserver !== 'undefined' && (PerformanceObserver.supportedEntryTypes || []).includes('longtask')) {
      BOOT.obs = new PerformanceObserver(list => { for (const e of list.getEntries()) {
        BOOT.longMs += e.duration;
        if (BOOT.long.length < 40) BOOT.long.push([Math.round(e.startTime), Math.round(e.duration)]);
        else { let k = 0; for (let i = 1; i < BOOT.long.length; i++) if (BOOT.long[i][1] < BOOT.long[k][1]) k = i;
               if (e.duration > BOOT.long[k][1]) BOOT.long[k] = [Math.round(e.startTime), Math.round(e.duration)]; }
      } });
      BOOT.obs.observe({ type: 'longtask', buffered: true });
    }
  } catch (e) {}
  function bootStats() {
    const r = v => v ? Math.round(v) : null;
    return { stage: BOOT.stage, streamed_at_ms: r(BOOT.t0), ready_at_ms: r(BOOT.ready),
             first_view_ms: BOOT.viewAt ? r(BOOT.viewAt - BOOT.t0) : null, start_room_ms: BOOT.roomAt ? r(BOOT.roomAt - BOOT.t0) : null,
             first_view_from_ready_ms: BOOT.viewAt ? r(BOOT.viewAt - BOOT.ready) : null, start_room_from_ready_ms: BOOT.roomAt ? r(BOOT.roomAt - BOOT.ready) : null,
             view_n: BOOT.view ? BOOT.view.length : 0, room_n: BOOT.room ? BOOT.room.length : 0,
             view_timed_out: !!BOOT.viewTimedOut, room_timed_out: !!BOOT.roomTimedOut, held: BOOT.held,
             long_tasks_ms: Math.round(BOOT.longMs), long_tasks: [...BOOT.long].sort((a, b) => a[0] - b[0]),
             marks: (typeof BLISS_BOOT !== 'undefined' && BLISS_BOOT) ? BLISS_BOOT : null };
  }
  function tqPump(Q) {
    Q = Q || TQ;
    while (Q.active < Q.max && Q.queue.length) {
      if (Q === TQ && BOOT.stage > 0 && gateShut()) break;              // no fetch gate in the first view (BOOT)
      if (Q === TQ && DQ.waiting.length >= 2 * DQ.max) break;           // bodies waiting to decode (DQ): decPump pumps again
      if (!Q.sorted) { Q.queue.sort((x, y) => x.prio - y.prio || (x.d || 0) - (y.d || 0) || x.seq - y.seq); Q.sorted = true; }
      if (bootHolds(Q, Q.queue.find(x => !x.cancelled) || Q.queue[0])) break;
      { const head = Q.queue.find(x => !x.cancelled); if (head && head.prio > 0 && holdExtras()) break; }   // (sorted: all after it wait too)
      // VISIBILITY FIRST (sorted above): on screen (-1), then the drawn rooms (0), ...; within a priority the NEAREST use first
      const it = Q.queue.shift();
      if (it.cancelled) continue;
      Q.active++;
      if (Q.active > Q.stats.maxInFlight) Q.stats.maxInFlight = Q.active;
      it.started = true; if (!it.tStart) it.tStart = performance.now();
      let freed = false;
      if (it.prio <= 0) { it.urgent = true; URG.active++; }
      const free = () => { if (!freed) { freed = true; Q.active--; if (it.urgent) urgentDone(); tqPump(Q); } };
      // THE NETWORK'S ORDER TOO (2026-12-12, fp-memory: texture_fetches 24): a page's fetch() is High priority in Chrome, so
      // more maps in flight than the 6 connections a host gets queued AHEAD of the asset queue's meshes, and the first
      // view and start room came later (2.7 -> 3.3 s, 3.5 -> 5.7 s). An on-screen map (prio -1) and every asset stay
      // High; the rest of the maps are Low, so the browser hands a free connection to what the screen needs first.
      // 2026-12-16 (mapPrio): the drawn rooms' base maps (prio <= 0) are High, every detail map Low.
      // ...and so is whatever a room ahead wants, of either queue (2026-12-17).
      // (the downloads' pool, shell/bliss_downloads.js, orders it by the same priority: higher sooner, so the negative)
      fetch(it.url, it.prio > 0 ? { priority: 'low', blissPriority: -it.prio } : { blissPriority: -it.prio }).then(r => {
        it.tGot = performance.now();                                   // the response's headers
        if (!r.ok) { const e = new Error('HTTP ' + r.status); e.status = r.status; throw e; }
        it.nBytes = +(r.headers && r.headers.get && r.headers.get('content-length')) || 0;
        if (it.kind !== 'bitmap') return decode(it.kind, r);
        // an image: the slot is the network's part (-> body in), the decode waits its turn in DQ
        const type = imageType(r);
        return r.arrayBuffer().then(bytes => { it.tBody = performance.now(); it.nBytes = bytes.byteLength; free(); return decSlot(it, () => decodeImageBytes(bytes, type)); });
      }).then(val => {
        Q.stats.loaded++; it.tDone = performance.now();
        if (val && val.byteLength) it.nBytes = val.byteLength;
        arrived(Q, it);
        it.resolve(val);
      }, err => {
          const status = err && err.status;
          // a missing or forbidden file will not appear by asking again, nor will a file that does
          // not parse; a refused, dropped or overloaded request (no status, 408, 429, 5xx) will
          const parse = err instanceof SyntaxError;
          const transient = !parse && (!status || status === 408 || status === 429 || status >= 500);
          if (transient && !it.cancelled && it.tries < 5) {
            it.tries++; Q.stats.retries++;
            setTimeout(() => { if (!it.cancelled) { it.started = false; Q.queue.push(it); Q.sorted = false; tqPump(Q); } },
                       250 * (1 << it.tries));
          } else {
            if (!it.cancelled) {
              Q.stats.failed++;
              console.warn(`[bliss] ${Q.what} "${it.label}" failed to load (${err && err.message || err}` +
                           `${transient ? ', after ' + it.tries + ' retries' : ''})` +
                           (Q === TQ ? ' — its layer is filled from the first image' : ''));
            }
            it.resolve(null);
          }
        }).finally(free);
    }
  }
  // ONLY WHAT THE WAIT IS FOR (2026-12-18; docs/lighting.md > Only what the wait is for): while a wait is on, and anything the
  // drawn rooms need is queued or on its way (priority 0 or less: their meshes, materials and base maps), nothing else starts:
  // not their detail maps, not the rooms ahead, not a room one door away, not a pack nobody reads from (static_fetch.js), not
  // the sounds of a room not drawn (bliss_audio.js). A WAIT: the game asking whether the regions or the view are in (the title's
  // hold, a door's black: bliss_regions_asked, bliss_view_asked), and the boot until its first such set is in. In ordinary play
  // nothing is held, so the rooms ahead keep coming while the player walks. Before this the line carried the rest beside the
  // wait (12 to 20 s of "Loading" at 25 Mbit/s for 3.7 to 12 MB). HOLD_GRACE_MS after the last of it lands the rest goes on:
  // time for the next look (textures every 8 frames, the asset list every 250 ms) to ask for what it names. A wait held
  // HOLD_MAX_MS lets the rest go until the next wait begins (a priority-0 file that keeps failing holds nothing for good).
  const HOLD_GRACE_MS = 300, HOLD_MAX_MS = 15000;
  const URG = { active: 0, lastDone: 0, ever: false, booted: false, since: 0, capped: false, timer: 0, held: 0 };
  function urgentQueued() {
    for (const Q of [AQ, TQ]) for (const x of Q.queue) if (!x.cancelled && x.prio <= 0) return true;
    return false;
  }
  function waitAsked() {
    try {
      const M = typeof Module !== 'undefined' ? Module : null;
      return !!(M && ((M._bliss_regions_asked && M._bliss_regions_asked()) || (M._bliss_view_asked && M._bliss_view_asked())));
    } catch (e) { return false; }
  }
  function holdExtras() {
    const now = performance.now();
    const busy = URG.active > 0 || urgentQueued() || (URG.ever && now - URG.lastDone < HOLD_GRACE_MS);
    if (!busy && URG.ever) URG.booted = true;                 // the boot's first set is in
    const waiting = !URG.booted || waitAsked();
    if (!waiting) { URG.since = 0; URG.capped = false; return false; }   // (a new wait starts afresh)
    if (!busy || URG.capped) return false;
    if (!URG.since) URG.since = now;
    if (now - URG.since > HOLD_MAX_MS) { URG.capped = true; return false; }
    URG.held++;
    armRelease();
    return true;
  }
  function armRelease() {                       // look again once it could be over, and let the rest go if it is
    if (URG.timer) return;
    URG.timer = setTimeout(() => {
      URG.timer = 0;
      if (holdExtras()) return;                 // (armed again)
      tqPump(AQ); tqPump(TQ);
      try { globalThis.dispatchEvent(new Event('bliss:extras-free')); } catch (e) {}
    }, HOLD_GRACE_MS + 20);
  }
  function urgentDone() { URG.active--; URG.ever = true; URG.lastDone = performance.now(); armRelease(); }
  globalThis.BLISS_HOLD_EXTRAS = holdExtras;       // (globalThis: the page's window; static_fetch.js and bliss_audio.js ask it)

  // EVERY FILE AS IT ARRIVES, IN ORDER (2026-12-18; BlissLighting.arrivals()): [ms (page clock), queue ('asset': meshes and
  // .bmat; 'map': images), name, bytes, prio, ms asked for]. Bytes are the file's own; what the line carried for it (a whole
  // pack, a span) is static_fetch's BLISS_STATIC_API.lineLog(). The first 20,000.
  const ARRIVALS = [];
  function arrived(Q, it) {
    if (ARRIVALS.length < 20000)
      ARRIVALS.push([Math.round(it.tDone), Q === TQ ? 'map' : 'asset', it.label, it.nBytes || 0, it.prio, Math.round(it.tReq)]);
  }
  // one request: { promise, prio, cancel() }; lower prio first. kind: 'bitmap' (default), 'json', 'buffer'
  function tqRequest(url, prio, label, kind, Q, d) {
    Q = Q || TQ;
    if (Q === TQ && (kind || 'bitmap') === 'bitmap') return shareRequest(url, prio, label, d);
    return tqWork(url, prio, label, kind, Q, d);
  }
  // ONE FILE, ONE FETCH AND ONE DECODE, HOWEVER MANY MATERIALS ASK (2026-12-24: a boot asked for 2,327 maps of 350 files,
  // 1.1 GB through fetch for 71 MB of images: one wood's base map 171 times, every one fetched, decoded and copied
  // again). A map asked for while the same file is waiting, coming or decoded and not yet let go of joins it:
  //   * waiting or coming: one more user of the one request, which takes the best priority any user asks for; a user
  //     cancelled before it starts leaves, and the request is cancelled only when every user has;
  //   * decoded, still held (some material has not copied it to the GPU yet): it is handed over at once.
  // The image counts its users (__blissRefs): every one closes it once it is copied (rhi_webgpu ▸ closeImg), and only
  // the last close lets it go. Once it is gone the next ask fetches it anew (the browser's cache has its bytes).
  const SHARE = new Map();                     // url -> { url, work, users: Set, state: 'waiting' | 'held', val }
  const imgAlive = v => !!v && !(typeof v.width === 'number' && v.width === 0) && !(v.data && v.data.byteLength === 0) &&
                        !(v.yuv && v.yuv.data && v.yuv.data.byteLength === 0);
  function shareRequest(url, prio, label, d) {
    let s = SHARE.get(url);
    if (s && s.state === 'held' && !imgAlive(s.val)) { SHARE.delete(url); s = null; }   // closed some other way: fetch anew
    if (s && s.state === 'waiting' && s.work.cancelled) { SHARE.delete(url); s = null; } // (its request was cancelled: never join it)
    const h = { url, prio, d: d || 0, label: label || url, kind: 'bitmap', cancelled: false, done: false, shared: !!s,
                tReq: performance.now(), tStart: 0, tGot: 0, tBody: 0, tDec: 0, tDone: 0 };
    h.promise = new Promise(r => { h.resolve = r; });
    TQ.stats.requested++;
    if (s && s.state === 'held') {                             // decoded and not let go of yet: at once
      TQ.stats.reused++;
      s.val.__blissRefs = (s.val.__blissRefs || 1) + 1;
      h.started = true; h.done = true; h.tStart = h.tGot = h.tBody = h.tDec = h.tDone = h.tReq;
      h.cancel = () => {};
      h.resolve(s.val);
      return h;
    }
    if (!s) {
      s = { url, users: new Set(), state: 'waiting', val: null };
      s.work = tqWork(url, prio, label, 'bitmap', TQ, d);
      TQ.stats.requested--;                                   // (counted once, as this user)
      SHARE.set(url, s);
      s.work.promise.then(val => shareSettle(s, val));
    } else {
      TQ.stats.shared++;
      tqSetPrio(s.work, prio, d);                             // the best any user asks for
    }
    s.users.add(h); h.share = s;
    Object.defineProperty(h, 'started', { get: () => h.done || s.work.started, set: () => {} });
    h.cancel = () => {                                         // as a lone request: only one that has not started
      if (h.cancelled || h.done || s.work.started) return;
      h.cancelled = true; s.users.delete(h); TQ.stats.cancelled++;
      h.resolve(null);
      // the last user gone: the request is cancelled and the entry leaves AT ONCE, so a map asked for again before the
      // cancelled request's promise settles starts its own (it used to join the cancelled one and get null: no map)
      if (!s.users.size) { s.work.cancel(); if (SHARE.get(url) === s) SHARE.delete(url); }
    };
    return h;
  }
  function shareSettle(s, val) {
    const users = [...s.users]; s.users.clear();
    if (val && users.length && typeof val === 'object') {
      s.state = 'held'; s.val = val;
      val.__blissRefs = users.length;
      val.__blissOnClose = () => { if (SHARE.get(s.url) === s) SHARE.delete(s.url); };
    } else if (SHARE.get(s.url) === s) SHARE.delete(s.url);
    const w = s.work;
    for (const h of users) {
      h.done = true;
      h.tStart = w.tStart; h.tGot = w.tGot; h.tBody = w.tBody; h.tDec = w.tDec; h.tDone = w.tDone; h.nBytes = w.nBytes;
      h.resolve(users.length ? val : null);
    }
  }
  // A STALL DUMP (tools/probe_texture_share.js): every shared entry still waiting (its users, its request's state and age),
  // the map queue's head, what is in flight and decoding, and the hold
  function shareDump() {
    const now = performance.now(), out = { now: Math.round(now), entries: [] };
    for (const s of SHARE.values()) {
      if (s.state !== 'waiting') continue;
      const w = s.work;
      out.entries.push({ url: s.url, users: s.users.size, prio: w.prio, started: !!w.started, cancelled: !!w.cancelled, tries: w.tries,
                         ageMs: Math.round(now - w.tReq), sinceStartMs: w.tStart ? Math.round(now - w.tStart) : null,
                         got: !!w.tGot, body: !!w.tBody, queued: TQ.queue.includes(w) });
    }
    out.held = [...SHARE.values()].filter(s => s.state === 'held').length;
    out.tq = { active: TQ.active, max: TQ.max, queued: TQ.queue.filter(x => !x.cancelled).length,
               head: TQ.queue.filter(x => !x.cancelled).slice(0, 8).map(x => ({ url: x.url, prio: x.prio, ageMs: Math.round(now - x.tReq) })) };
    out.aq = { active: AQ.active, queued: AQ.queue.filter(x => !x.cancelled).length };
    out.dq = { active: DQ.active, waiting: DQ.waiting.length };
    out.hold = { urgentActive: URG.active, booted: URG.booted, capped: URG.capped, since: URG.since ? Math.round(now - URG.since) : 0,
                 boot: typeof BOOT !== 'undefined' ? BOOT.stage : null };
    return out;
  }
  function tqWork(url, prio, label, kind, Q, d) {
    const it = { url, prio, d: d || 0, label: label || url, kind: kind || 'bitmap', seq: Q.seq++, tries: 0, cancelled: false, started: false,
                 tReq: performance.now(), tStart: 0, tGot: 0, tBody: 0, tDec: 0, tDone: 0 };
    it.promise = new Promise(r => { it.resolve = r; });
    it.cancel = () => { if (!it.started && !it.cancelled) { it.cancelled = true; Q.stats.cancelled++; it.resolve(null); } };
    Q.stats.requested++;
    Q.queue.push(it); Q.sorted = false;
    tqPump(Q);
    return it;
  }
  // The player shell's boot assets (.bmesh as bytes, .bmat as JSON) through AQ: resolves to the
  // value, or null once it has failed for good (and been named in a warning).
  // d (a mesh's: game.html ▸ meshOrder): within a priority, the lowest first; none: 0, in the order asked
  function fetchAsset(url, prio, label, kind, d) { return tqRequest(url, prio, label, kind, AQ, d).promise; }
  // asked for again with a better priority (a room that was ahead is drawn now): one still waiting moves up; one under way goes on
  function hurryAsset(url, prio, d) {
    const it = AQ.queue.find(x => x.url === url && !x.cancelled);
    if (it && prio < it.prio) { it.prio = prio; AQ.sorted = false; }
    if (it && d !== undefined && d !== it.d) { it.d = d; AQ.sorted = false; }   // (its place within the priority)
  }
  function assetStats() { return { ...AQ.stats, inFlight: AQ.active, queued: AQ.queue.length, fetches: AQ.max }; }
  // EVERY DRAWN MATERIAL'S BASE MAP BEFORE ANY DETAIL MAP (2026-12-16: a room whose base maps wait is plain pale shapes; what
  // the player faced got its normal and orm maps before the walls behind had any colour). prio is the material's: -1 on
  // screen, 0 in a drawn room, 1 a portal away. Base -1, 0, 1; the other maps 0.25, 0.5, 1.25, so whatever a drawn room needs
  // stays under 1 (bootHolds).
  const mapPrio = (prio, detail) => !detail ? prio : prio < 0 ? 0.25 : prio < 1 ? 0.5 : prio + 0.25;
  function tqSetPrio(it, prio, d) {
    if (it.share) { if (!it.cancelled && !it.done) tqSetPrio(it.share.work, prio, d); return; }   // a shared map's user: its request
    if (it.started || it.cancelled) return;
    if (prio < it.prio) { it.prio = prio; TQ.sorted = false; }
    if (d !== undefined && d !== it.d) { it.d = d; TQ.sorted = false; }
  }

  // name -> { def, urlFor, state: 'cold' | 'loading' | 'resident', items, prio, lastWanted, pinned }
  const MS = new Map();
  const ST = { frame: 0, lastScan: -1e9, scanAt: -1e9, releaseMs: 30000, scanEvery: 8, scanMs: 150, streaming: false, view: new Set(),
              mipNear: 6, detailNear: 2.5, detailMid: 0, budget: 1024 * 1048576, lastBudget: -1e9, evicted: 0, tierChanges: 0, meshEvict: null, meshEvicted: 0 };
  // MIP RESIDENCY (2026-12-06, docs/lighting.md ▸ Mip residency). A material whose nearest drawn use
  // (bliss_render_material_dist: metres from the eye to the nearest instance's bounds) is far keeps
  // only its lower mips: tier 0 whole, tier 1 at most 512 texels a side, tier 2 at most 256. The far
  // tiers are the full chain's own lower levels (BlissWebGPU.setMaterial ▸ opts.maxDim), so what the
  // sampler shows at a distance is unchanged; the top levels only matter close up.
  //   near N = lighting.mip_near (6 m), far F = 3 N.
  //   UP EARLY: whole within 1.5 N (9 m), tier 1 within 1.15 F; a player walks into the near range
  //   with the whole texture already fetching (its bytes come from the HTTP cache: every tier is
  //   decoded from the same file).
  //   DOWN LATE: a coarser tier only once the use has stayed 1.35 x past that line for 10 s.
  //   A tier change keeps the old texture drawn until the new one lands (setMaterial ▸ opts.keep).
  // THE BUDGET (lighting.texture_budget_mb, 1024): ONE total for every texture resident at once —
  // materials' and streamed meshes' own (BlissWebGPU.meshTexStats; the design ruling 2026-12-06: no per-room
  // cap). Over it, once a second, materials no drawn room used this scan are released, then mesh
  // textures not drawn for 2 s (the shell's hook, setMeshBudgetHook), then the farthest drawn
  // materials step down to tier 2, never one within 1.5 N. Pinned materials (the editor's) and atlases are always whole.
  const TIER_DIM = [0, 512, 256];
  const tierUp = d => (!(ST.mipNear > 0) || d < ST.mipNear * 1.5) ? 0 : d < ST.mipNear * 3 * 1.15 ? 1 : 2;
  function tierFor(e, d, now) {
    // an ATLAS stays whole: its padding and its mip cap are in the full image's texels (atlasUV, atlasLod)
    if (e.pinned || !(ST.mipNear > 0) || Array.isArray(e.def.atlas)) return 0;
    if (d < ST.mipNear * 1.5 && !e.nearFloor) e.floor = 0;    // near: the budget's floor lifts (not a near floor: room again lifts that)
    const up = Math.max(tierUp(d), e.floor | 0);
    const cur = e.state === 'cold' ? up : e.tier | 0;
    if (up <= cur) { e.coarseSince = 0; return up; }           // finer (or the same): at once
    const line = cur === 0 ? ST.mipNear * 1.5 : ST.mipNear * 3 * 1.15;
    if (d < line * 1.35) { e.coarseSince = 0; return cur; }
    if (!e.coarseSince) e.coarseSince = now;
    return now - e.coarseSince >= 10000 ? up : cur;
  }
  // DETAIL RESIDENCY (design ruling, 2026-12-10: "normal and roughness maps can be mipped as well based on distance"). The
  // normal and orm maps of a material (2 of its 3 maps; GH3b: most of a room's near gigabyte) have tiers of their
  // own: whole within lighting.mip_detail_near (2.5 m), where surface detail shows; 512 texels within
  // mip_detail_mid (3 x near); 256 beyond; never finer than the material's own tier. The base colour and emissive
  // keep the material's tier. Up early, down late, as tierFor. A change of the detail tier alone reloads only
  // the detail maps (the base stays as it is).
  const detailTierUp = d => {
    if (!(ST.detailNear > 0)) return 0;
    const mid = ST.detailMid > 0 ? ST.detailMid : ST.detailNear * 3;
    return d < ST.detailNear ? 0 : d < mid ? 1 : 2;
  };
  function detailTierFor(e, d, tier, now) {
    if (e.pinned || !(ST.detailNear > 0) || Array.isArray(e.def.atlas)) return tier;
    const up = Math.max(detailTierUp(d), tier);
    const cur = e.state === 'cold' ? up : Math.max(e.dtier | 0, tier);
    if (up <= cur) { e.dCoarseSince = 0; return up; }
    const mid = ST.detailMid > 0 ? ST.detailMid : ST.detailNear * 3;
    const line = cur === 0 ? ST.detailNear : mid;
    if (d < line * 1.35) { e.dCoarseSince = 0; return cur; }
    if (!e.dCoarseSince) e.dCoarseSince = now;
    return now - e.dCoarseSince >= 10000 ? up : cur;
  }
  // A material asset: its parsed .bmat and a function from a map's file name to a URL. The maps
  // load as ImageBitmaps with NO colour-space conversion (a normal map is data). opts.eager:
  // fetch now and keep it (the editor's material editor previewing what you are editing).
  // opts.lazy: wait for stream() to want it even though no frame has streamed yet (the player
  // shell registers its materials before the first frame: game.html ▸ loadAssets).
  function loadMaterial(name, def, urlFor, opts) {
    // its WEAR MASK (▸ Wear), once for all the materials that name it: fetched now and kept (it is small and shared)
    const wm = def && def.wear && typeof def.wear.map === 'string' && def.wear.map;
    if (wm && !MS.has('wear:' + wm)) loadMaterial('wear:' + wm, { base_map: wm }, urlFor, { eager: true });
    const prev = MS.get(name);
    if (prev) for (const it of prev.items) it.cancel();
    // A LAMP'S GLASS CAN COME AFTER ITS SHADOW (2026-12-16): until a .bmat is in, its mesh casts, and what a map was drawn from
    // (render_lights.inc) holds the material's number, not what its .bmat says. So the lamps' maps are drawn again when that changes
    if (castsNone(prev && prev.def) !== castsNone(def)) A.forceCubes = true;
    const e = { name, def: def || {}, urlFor, state: 'cold', items: [], prio: Infinity, lastWanted: -1e12,
                pinned: !!(opts && opts.eager), firstSight: false, now: Infinity, lastDrawn: -1e12 };
    MS.set(name, e);
    const mat = BlissWebGPU.setMaterial(name, def, null);              // its colours at once, no maps yet
    // fetched straight away: pinned ones, one that was resident or loading before (an edit), and
    // every material when no shell is streaming (a tool page that never calls stream())
    if (e.pinned || (prev && prev.state !== 'cold')) msLoad(e, prev && prev.state !== 'cold' ? Math.min(prev.prio, 0) : 0);
    else if (!ST.streaming && !(opts && opts.lazy)) msLoad(e, 2);   // lazy: a streaming shell registering before its first frame
    return mat;
  }
  function msLoad(e, prio, tier, keep, dtier, onlyDetail) {
    const def = e.def;
    if (keep && !onlyDetail) for (const it of e.items) it.cancel();
    const cold = e.state === 'cold', t0 = performance.now(), boot = !ST.bootDone;
    // ROOMS AHEAD (2026-12-17, lighting.near_rooms "first_sight"): for a room nobody is in yet, the base maps alone; the rest
    // when the room is drawn (stream ▸ one)
    e.firstSight = ST.firstSight && ST.streaming && prio >= 1 && !e.pinned;
    e.state = 'loading'; e.prio = prio; e.tier = tier | 0;
    e.dtier = Math.max(e.tier, dtier === undefined ? e.tier : dtier | 0);
    const items = onlyDetail ? e.items : (e.items = []);       // a detail-only reload adds to what is in flight
    const one = (f, detail) => {
      if (!(typeof f === 'string' && f)) return Promise.resolve(null);
      const url = e.urlFor(f);
      if (!url) return Promise.resolve(null);
      const it = tqRequest(url, mapPrio(prio, detail), `${e.name}: ${f}`, undefined, undefined, e.dist);
      it.detail = detail;                                                  // (a better priority keeps it behind the base maps)
      items.push(it);
      return it.promise;
    };
    // VARIANTS: base_maps / normal_maps / orm_maps / emissive_maps (lists) are layers, one per
    // variant (index = variant); a map with no list is base_map etc., shared by every variant.
    // The base layers first: base before the other maps (mapPrio). A reload at another size of a base map that is already
    // drawn waits with the detail maps: it only sharpens what is there.
    const sharper = !!keep && BlissWebGPU.materialBaseIn(e.name);
    const map = (listKey, oneKey, detail) => Array.isArray(def[listKey]) && def[listKey].length
      ? Promise.all(def[listKey].map(f => one(f, detail))) : (def[oneKey] ? one(def[oneKey], detail) : null);
    const images = e.firstSight ? { base: map('base_maps', 'base_map', false) } : onlyDetail
      ? { normal: map('normal_maps', 'normal_map', true), orm: map('orm_maps', 'orm_map', true) }
      : { base: map('base_maps', 'base_map', sharper), normal: map('normal_maps', 'normal_map', true),
          orm: map('orm_maps', 'orm_map', true), emissive: map('emissive_maps', 'emissive_map', true) };
    // K (the director's deferred fallback; ?detailcap=N or lighting.detail_cap: the normal and orm maps never above N a side, near or
    // not; pinned / atlas materials untouched): the detail tier's dim, capped
    let dd = TIER_DIM[e.dtier] || 0;
    if (ST.detailCap > 0 && !e.pinned && !Array.isArray(e.def.atlas)) dd = dd ? Math.min(dd, ST.detailCap) : ST.detailCap;
    BlissWebGPU.setMaterial(e.name, def, images, { maxDim: TIER_DIM[e.tier] || 0, maxDimSlot: { normal: dd, orm: dd }, keep: !!keep });
    Promise.all(items.map(it => it.promise)).then(() => {
      if (MS.get(e.name) === e && e.state === 'loading') {
        e.state = 'resident';
        if (e.warmT0) { popWarm(performance.now() - e.warmT0); e.warmT0 = 0; }
        // POP-IN: a cold material wanted on screen or in an awake room (prio <= 0), until its maps are in
        if (cold && prio <= 0) {
          popIn(performance.now() - t0, boot, prio < 0);
          // WHERE IT WENT (2026-12-11, GH3g: play p95 1.6 s): the slowest map's queue wait (asked -> fetch begun: the six
          // in flight, the fetch gate), its fetch (-> headers), its body and decode (-> decoded); a material is "in" once
          // its maps are decoded (their copies to the GPU come after, in the upload queue)
          if (!boot && items.length) {
            const last = items.reduce((a, x) => (x.tDone || 0) > (a.tDone || 0) ? x : a, items[0]);
            if (last.tDone) popPart(last.tStart - last.tReq, (last.tBody || last.tGot) - last.tStart,
                                    last.tDec && last.tBody ? last.tDec - last.tBody : 0, last.tDone - (last.tDec || last.tBody || last.tGot));
          }
        }
      }
    });
  }
  function msRelease(e) {
    for (const it of e.items) it.cancel();
    e.items = []; e.state = 'cold'; e.prio = Infinity; e.warmT0 = 0; e.firstSight = false; e.tier = 0; e.coarseSince = 0; e.dtier = 0; e.dCoarseSince = 0;
    BlissWebGPU.setMaterial(e.name, e.def, null);                       // the old textures are destroyed once the GPU is done
  }
  // Called by the shells once a frame (both, WebGPU only). Every `scanEvery` frames, or every `scanMs` when frames are
  // slow (2026-12-16: by frames alone, 8 frames a second meant one look a second, and the maps began late): ask the C++
  // side which materials the drawn rooms and their portal neighbours use, fetch what is cold,
  // hurry what is on screen, release what has gone unused for `releaseMs`.
  function stream(Module, tableStr) {
    ST.streaming = true;
    const now = performance.now();
    if (++ST.frame - ST.lastScan < ST.scanEvery && now - ST.scanAt < ST.scanMs) return;
    ST.lastScan = ST.frame; ST.scanAt = now;
    // A DETAIL-ONLY RELOAD needs every other map already in: it gives the material a new record on the GPU side, which
    // drops what the old one was still waiting for, so a base map in flight was lost and the material drew without it
    // until its next whole reload. Still loading: reload it whole (the files come from the HTTP cache).
    const mapsIn = e => e.state === 'resident' && BlissWebGPU.materialReady(e.name);
    // a room ahead starts nothing new while the textures stand near the budget: what is drawn may need the room
    const tight = ST.firstSight && ST.budget > 0 && BlissWebGPU.texBytes() + meshTexBytes() > ST.budget * 0.85;
    const one = (e, prio, d) => {
      e.lastWanted = now; e.scan = ST.frame; e.now = prio;
      if (ST.firstSight && prio >= 1 && !e.pinned) {
        e.dist = d;
        if (e.state === 'cold') { if (tight) ST.aheadHeld = (ST.aheadHeld || 0) + 1; else msLoad(e, prio, tierFor(e, d, now), false, 2); }
        // a room left: its finer maps go as an unused material's do; its base maps come back small at the next look
        else if (!e.firstSight) { if (now - e.lastDrawn > ST.releaseMs) msRelease(e); }
        else if (prio !== e.prio) { e.prio = prio; for (const it of e.items) tqSetPrio(it, mapPrio(prio, it.detail), d); }
        return;
      }
      e.lastDrawn = now;
      const tier = tierFor(e, d, now);
      const dtier = detailTierFor(e, d, tier, now);
      e.dist = d;
      // WARM POP-IN (2026-12-11, the lead): a material loading or in at priority >= 1 (a room a portal away) that is now
      // wanted here: the time until it is in (0 when it already was) — the room walked into after its portal's prefetch
      if (ST.bootDone && prio <= 0 && e.prio >= 1 && e.prio !== Infinity && e.state !== 'cold') {
        if (e.state === 'resident') popWarm(0); else if (!e.warmT0) e.warmT0 = now;
      }
      if (e.state === 'cold') msLoad(e, prio, tier, false, dtier);
      else if (e.firstSight) msLoad(e, prio, tier, true, dtier);           // a room ahead, now drawn: all of it, what is in kept meanwhile
      else if (tier !== (e.tier | 0)) { ST.tierChanges++; msLoad(e, Math.min(prio, e.prio), tier, true, dtier); }
      else if (dtier !== (e.dtier | 0)) { ST.detailChanges = (ST.detailChanges || 0) + 1; msLoad(e, Math.min(prio, e.prio), tier, true, dtier, mapsIn(e)); }
      else {                                                                // waiting: a better priority, and the use's distance now
        const better = prio < e.prio; if (better) e.prio = prio;
        for (const it of e.items) tqSetPrio(it, better ? mapPrio(prio, it.detail) : Infinity, d);
      }
    };
    const onScreen = new Set(), drawn = new Set();
    const want = (name, prio, d) => {
      const e = MS.get(name);
      if (!e) return;
      if (prio === 0 && ST.view.has(name)) prio = -1;                    // on screen right now
      if (BOOT.stage < 2) { if (prio < 0) onScreen.add(name); if (prio <= 0) drawn.add(name); }
      one(e, prio, d);
      // the materials its regions draw with come with it (docs/lighting.md ▸ Material regions)
      if (Array.isArray(e.def.regions)) for (const rn of e.def.regions.slice(0, 2))
        if (typeof rn === 'string' && rn !== name) { const r = MS.get(rn); if (r && (r.scan !== ST.frame || prio < r.now)) one(r, prio, d); }
    };
    // boot ends when the queue first runs dry with streaming under way (pop-in's boot / play line)
    if (!ST.bootDone && ST.frame > ST.scanEvery * 2 && TQ.stats.requested > 0 && TQ.active === 0 && !TQ.queue.some(x => !x.cancelled)) ST.bootDone = now;
    if (Module && Module._bliss_render_material_wants) {
      const p = Module._bliss_render_material_wants() >> 2, H = Module.HEAP32, n = H[p];
      // the nearest use of each (a wasm without it: 0 m, every material whole, as before)
      const dp = Module._bliss_render_material_dist ? Module._bliss_render_material_dist() >> 2 : 0, F = Module.HEAPF32;
      for (let k = 0; k < n; k++) want(tableStr(H[p + 1 + 2 * k]), H[p + 2 + 2 * k], dp ? F[dp + k] : 0);
    } else for (const name of MS.keys()) want(name, 0, 0);
    bootScan(now, onScreen, drawn);
    for (const e of MS.values())
      if (e.state !== 'cold' && !e.pinned && now - e.lastWanted > ST.releaseMs) msRelease(e);
    // THE BUDGET, AS SOON AS IT IS CROSSED (2026-12-11, GH3d: once a second let a room's landing maps stand 16 %
    // over it, 1184 MB at boot): every scan while over, once a second otherwise (the floors' lifting)
    if (ST.budget > 0 && (now - ST.lastBudget > 1000 || BlissWebGPU.texBytes() + meshTexBytes() > ST.budget)) { ST.lastBudget = now; budgetPass(now); }
    tqPump();
  }
  // over the budget: what no drawn room used this scan goes first (longest unused first), then the
  // farthest drawn materials step down to tier 2; never a pinned one, nor one within 1.5 N
  function budgetPass(now) {
    const used = BlissWebGPU.texBytes() + meshTexBytes();
    if (used < ST.budget * 0.85) { for (const e of MS.values()) { e.floor = 0; e.nearFloor = false; } return; }   // room again: floors lift
    let over = used - ST.budget;
    if (over <= 0) return;
    const live = [...MS.values()].filter(e => e.state !== 'cold' && !e.pinned);
    for (const e of live.filter(e => e.scan !== ST.frame).sort((a, b) => a.lastWanted - b.lastWanted)) {
      if (over <= 0) return;
      over -= BlissWebGPU.materialBytes(e.name); ST.evicted++; msRelease(e);
    }
    // then the rooms ahead, the last named first (they start again once there is room: stream ▸ tight)
    if (ST.firstSight) for (const e of live.filter(e => e.state !== 'cold' && e.scan === ST.frame && e.now >= 1).sort((a, b) => b.now - a.now)) {
      if (over <= 0) return;
      over -= BlissWebGPU.materialBytes(e.name); ST.evicted++; msRelease(e);
    }
    if (over > 0 && ST.meshEvict) { const f = ST.meshEvict(over, now) || 0; if (f > 0) { ST.meshEvicted++; over -= f; } }
    for (const e of live.filter(e => e.scan === ST.frame && (e.tier | 0) < 2 && e.dist >= ST.mipNear * 1.5).sort((a, b) => b.dist - a.dist)) {
      if (over <= 0) return;
      const b = BlissWebGPU.materialBytes(e.name);
      over -= b - b / ((e.tier | 0) === 0 ? 16 : 4);                    // tier 2 keeps ~1/16 of whole, 1/4 of tier 1
      e.floor = 2; ST.tierChanges++; ST.evicted++;                      // held there until near, or room again
      msLoad(e, e.prio, 2, true, 2);
    }
    // NEAR, LAST (2026-12-09, GH3b: a room's near tier alone held ~1 GB of 1024-texel kit maps, and the budget
    // stood 50 % over with nothing it was allowed to touch). Still over: the NEAR materials step down ONE tier
    // (whole -> 512 texels), farthest first; only the top mip goes, so what is a few metres off barely
    // changes. A near floor holds until there is room again (under 85 % of the budget), not merely until
    // near (tierFor lifts the far floor when near; this one is kept with e.nearFloor).
    if (over > 0) for (const e of live.filter(e => e.scan === ST.frame && (e.tier | 0) === 0 && e.dist < ST.mipNear * 1.5 && !Array.isArray(e.def.atlas))
                                   .sort((a, b) => b.dist - a.dist)) {
      if (over <= 0) return;
      const b = BlissWebGPU.materialBytes(e.name);
      over -= b - b / 4;                                                  // tier 1 keeps ~1/4 of whole
      e.floor = 1; e.nearFloor = true; ST.tierChanges++; ST.evicted++; ST.nearDropped = (ST.nearDropped || 0) + 1;
      msLoad(e, e.prio, 1, true, Math.max(1, e.dtier | 0));
    }
  }
  // the streamed meshes' own textures (0 without mesh texture residency's renderer)
  function meshTexBytes() { return typeof BlissWebGPU !== 'undefined' && BlissWebGPU.meshTexStats ? BlissWebGPU.meshTexStats().bytes : 0; }
  // mip residency: materials by tier, texture bytes against the budget (texMB = materials + meshes),
  // evictions and tier changes
  function mipStats() {
    const tiers = [0, 0, 0];
    const dtiers = [0, 0, 0];
    for (const e of MS.values()) if (e.state !== 'cold') { tiers[e.tier | 0]++; dtiers[Math.max(e.tier | 0, e.dtier | 0)]++; }
    const mb = typeof BlissWebGPU !== 'undefined' && BlissWebGPU.texBytes ? BlissWebGPU.texBytes() : 0, hb = meshTexBytes();
    const r = b => Math.round(b / 104857.6) / 10;
    return { mipNear: ST.mipNear, detailNear: ST.detailNear, tiers, detailTiers: dtiers, detailChanges: ST.detailChanges || 0, texMB: r(mb + hb), matMB: r(mb), meshMB: r(hb), budgetMB: Math.round(ST.budget / 1048576),
             evicted: ST.evicted, tierChanges: ST.tierChanges, meshEvictPasses: ST.meshEvicted, nearDropped: ST.nearDropped || 0 };
  }
  // what is fetched, queued and resident — for tests and the editor
  // POP-IN, BOOT AND PLAY APART (2026-12-11, the lead: p95 under 0.5 s and max under 3 s after the first frame, boot
  // reported separately). BOOT: a load begun before the texture queue first ran empty after streaming started
  // (ST.bootDone, stream()); PLAY: every later one. The top-level figures are play's.
  // POP.screen (2026-12-11): play's pop-in of the materials that were ON SCREEN when asked for (prio -1), what the player
  // sees; POP.play is every cold material of the awake rooms (the walk's OP_GOTO lands in a room with none of it in)
  const POP = { play: [], boot: [], screen: [], warm: [], warmZero: 0 };
  function popWarm(ms) { POP.warm.push(ms); if (!ms) POP.warmZero++; if (POP.warm.length > 20000) POP.warm.shift(); }
  function popIn(ms, boot, screen) {
    const a = boot ? POP.boot : POP.play; a.push(ms); if (a.length > 20000) a.shift();
    if (!boot && screen) { POP.screen.push(ms); if (POP.screen.length > 20000) POP.screen.shift(); }
  }
  // the slowest map's parts: wait (asked -> fetch begun), fetch (-> body in), dwait (-> its decode begun, DQ), decode (-> decoded)
  const POPP = { wait: [], fetch: [], dwait: [], decode: [] };
  function popPart(w, f, dw, d) { POPP.wait.push(w); POPP.fetch.push(f); POPP.dwait.push(dw); POPP.decode.push(d); if (POPP.wait.length > 20000) for (const k in POPP) POPP[k].shift(); }
  const popSum = a => {
    const r = [...a].sort((x, y) => x - y), q = f => r.length ? Math.round(r[Math.min(r.length - 1, Math.floor(f * r.length))]) : 0;
    return { n: r.length, mean_ms: r.length ? Math.round(r.reduce((x, y) => x + y, 0) / r.length) : 0, p50_ms: q(0.5), p95_ms: q(0.95), max_ms: r.length ? Math.round(r[r.length - 1]) : 0 };
  };
  function popStats() {
    return { ...popSum(POP.play), boot: { ...popSum(POP.boot), ends_ms: ST.bootDone ? Math.round(ST.bootDone) : null, ...bootStats() },
             gate_waits: GATE.waits, gate_forced: GATE.forced,
             screen: popSum(POP.screen), warm: { ...popSum(POP.warm), zero: POP.warmZero }, decodes: { max: DQ.max, active: DQ.active, waiting: DQ.waiting.length, peak: DQ.peak, decoded: DQ.decoded },
             parts: { wait: popSum(POPP.wait), fetch: popSum(POPP.fetch), dwait: popSum(POPP.dwait), decode: popSum(POPP.decode) } };
  }
  // IS WHAT THE CAMERA SEES IN? The materials the last frame drew (ST.view, and the ones their regions draw with):
  // waiting: those whose maps are not all on the GPU at the detail asked for (a material's 'resident' is earlier: its
  // maps decoded, their copies still queued); bare: those of them with no base map to draw with yet. The streamed
  // meshes' own textures are not counted. After a camera move the answer holds once a frame has been drawn AND
  // a scan has asked for the new view's detail: with f = view.frame read at the move, view.scan > f and waiting 0.
  function viewStats() {
    const names = new Set(), waiting = []; let bare = 0;
    for (const name of ST.view) {
      const e = MS.get(name);
      if (!e) continue;                                                 // not a streamed material
      names.add(name);
      if (Array.isArray(e.def.regions)) for (const rn of e.def.regions.slice(0, 2)) if (MS.has(rn)) names.add(rn);
    }
    for (const name of names) {
      if (MS.get(name).state === 'resident' && BlissWebGPU.materialReady(name)) continue;
      const m = BlissWebGPU.material(name), d = MS.get(name).def;
      waiting.push(name);
      if ((d.base_map || (Array.isArray(d.base_maps) && d.base_maps.length)) && !(m && m.tex.base)) bare++;
    }
    return { n: names.size, waiting: waiting.length, bare, names: waiting.slice(0, 8), frame: ST.frame, scan: ST.lastScan };
  }
  function streamStats() {
    const by = { cold: [], loading: [], resident: [] };
    for (const e of MS.values()) by[e.state].push(e.name);
    return { ...TQ.stats, sharing: SHARE.size, inFlight: TQ.active, queued: TQ.queue.filter(x => !x.cancelled).length, view: viewStats(),
             resident: by.resident.sort(), loading: by.loading.sort(), cold: by.cold.length, fetches: TQ.max,
             releaseMs: ST.releaseMs, popIn: popStats(), imagePath: { jpeg: PIX.jpeg, pixels: PIX.pixels, yuv: PIX.yuv, yuvLimited: PIX.yuvLimited || 0, bitmaps: PIX.bitmaps, fallback: PIX.fallback, on: PIX.on, yuvOn: PIX.yuvOn,
                          worker: { on: WK.on, up: !!(WK.w && !WK.broken), broken: WK.broken, done: WK.done, failed: WK.failed, inFlight: WK.jobs.size, given: WK.given, ms: Math.round(WK.ms) },
                          ...(PIX.yuvOther ? { yuvOther: PIX.yuvOther } : {}) },
             uploadBudgetMB: ST.uploadBudget, uploads: (() => { try { const u = BlissWebGPU.uploads; return u ? { transientMaxMB: u.transientMaxMB, heldMaxMB: u.heldMaxMB, heldPeakMB: u.heldPeakMB, transientWaits: u.transientWaits } : null; } catch (e) { return null; } })(),
             bufPool: { mb: +(BUFPOOL.bytes / 1048576).toFixed(1), sizes: BUFPOOL.bySize.size, hits: BUFPOOL.hits, misses: BUFPOOL.misses, given: BUFPOOL.given, dropped: BUFPOOL.dropped },
             uploads: (typeof BlissWebGPU !== 'undefined' && BlissWebGPU.uploads) || null, ...mipStats() };
  }

  // The clusters as the GPU last built them: { max, mean, full } — the most lights one froxel
  // held, the mean over froxels that hold any, and how many hit the cap. For tests and tuning.
  async function probeClusters() {
    if (!A.ready) return null;
    const dev = A.dev, size = CL_N * CL_STRIDE * 4;
    const rb = dev.createBuffer({ size, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const enc = dev.createCommandEncoder();
    enc.copyBufferToBuffer(A.clusterSB, 0, rb, 0, size);
    dev.queue.submit([enc.finish()]);
    await rb.mapAsync(GPUMapMode.READ);
    const u = new Uint32Array(rb.getMappedRange());
    let max = 0, sum = 0, any = 0, full = 0;
    for (let c = 0; c < CL_N; c++) {
      const n = u[c * CL_STRIDE];
      if (n > max) max = n;
      if (n) { sum += n; any++; }
      if (n >= CL_STRIDE - 1) full++;
    }
    rb.unmap(); rb.destroy();
    return { max, mean: any ? sum / any : 0, full, cap: CL_STRIDE - 1 };
  }

  // A/B switches for measuring (tests/e2e_bigroom.js): { noCull: every instance in every pass,
  // as before 2026-11-26; noLod: level 0 everywhere }. Not a project setting.
  // THE CUBE SHADOWS' BIASES (▸ Shadow acne), live, for a lighting diagnostic: any of
  //   noff (receiver normal offset, texels), geo (1: along the face's own normal, 0: the interpolated one),
  //   slopeOff (extra offset texels × tan of the light's angle, capped at 4), zbias (receiver depth bias, NDC),
  //   fade (terminator fade width in n·l, 0 off), bias / slope (the casters' constant and slope-scaled depth bias),
  //   cull ('none' | 'front' | 'back': which faces the casters drop),
  //   tanFix (1: the normal maps' tangent frame with the y-down sign; 0: the old, inverted one). No argument: the
  //   defaults back. Returns the set.
  const SHADOW_DEFAULTS = { noff: 1.0, geo: 1, slopeOff: 1.0, zbias: 0.0008, fade: 0, bias: 1, slope: 1.5, cull: 'none', tanFix: 1 };
  A.shadowDiag = Object.assign({}, SHADOW_DEFAULTS);
  function shadowDiag(o) {
    const was = A.shadowDiag;
    A.shadowDiag = Object.assign({}, o ? was : SHADOW_DEFAULTS, o || {});
    const D = A.shadowDiag;
    if (A.cubeShadowBuild && (D.bias !== was.bias || D.slope !== was.slope || D.cull !== was.cull)) A.cubeShadowBuild(D.bias, D.slope, D.cull);
    invalidate();                                                      // every cube redrawn with them
    return Object.assign({}, D);
  }
  function setDebug(o) { A.noCull = !!(o && o.noCull); A.noLod = !!(o && o.noLod); A.visOnly = !!(o && o.visibleOnly); }
  // THE OCCLUSION PROBE (measuring, docs/lighting.md ▸ Occlusion): on the next frame, which of the instances the
  // view draws are seen at all. Resolves to { drawn, seen, hidden }; setDebug({ visibleOnly: true }) then draws
  // only the seen ones (the camera still), so the frame with and without the hidden ones can be timed.
  // the ambient occlusion as it was last drawn (half resolution): { w, h, min, mean } (tests, tuning)
  async function probeAO() {
    if (!A.aoT2) return null;
    const w = A.aoW, h = A.aoH, bpr = Math.ceil(w / 256) * 256;
    const rb = A.dev.createBuffer({ size: bpr * h, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const enc = A.dev.createCommandEncoder();
    enc.copyTextureToBuffer({ texture: A.aoT2 }, { buffer: rb, bytesPerRow: bpr }, [w, h, 1]);
    A.dev.queue.submit([enc.finish()]);
    await rb.mapAsync(GPUMapMode.READ);
    const u = new Uint8Array(rb.getMappedRange());
    let mn = 255, sum = 0;
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) { const v = u[y * bpr + x]; if (v < mn) mn = v; sum += v; }
    rb.unmap(); rb.destroy();
    return { w, h, min: mn / 255, mean: +(sum / (w * h) / 255).toFixed(3) };
  }
  function probeOcclusion(o) {
    // (o.always: every sample passes — checks the counting itself, not what hides what)
    if (o && o.always && !A.occPipeAlways && A.occPipe) A.occPipeAlways = A.dev.createRenderPipeline(Object.assign({}, A.occDesc,
      { depthStencil: { format: 'depth24plus', depthWriteEnabled: false, depthCompare: 'always' } }));
    A.occUse = o && o.always ? A.occPipeAlways : A.occPipe;
    return new Promise(r => { A.occWant = r; });
  }

  // its caches, named for the memory accounting (BlissDiag.mem; bliss_diag.js)
  if (typeof BlissDiag !== 'undefined' && BlissDiag.cache) {
    const c = BlissDiag.cache;
    c('lighting.materials', () => MS); c('lighting.tq', () => TQ.queue); c('lighting.aq', () => AQ.queue);
    c('lighting.decTypes', () => decTypes); c('lighting.lodCache', () => _lodCache); c('lighting.skinOf', () => _skinOf);
    c('lighting.boundsSent', () => _boundsSent); c('lighting.clipNames', () => _clipNames);
    c('lighting.meshBG', () => A.meshBG); c('lighting.rings', () => A.rings); c('lighting.qsPool', () => A.qsPool);
    c('lighting.bufPool', () => BUFPOOL.bySize);
    // the decode worker's memory, which the page cannot see: its pool (at most its cap) and the files it has not answered
    c('lighting.decodeWorker', () => WK.w && !WK.broken ? { offHeapBytes: Math.min(64 * 1048576, WK.pool + WK.givenSince) + Math.max(0, WK.inBytes) } : null);
  }

  return { init, prewarm, render, configure, invalidate, PASS_NAMES, setModel, frameInputs, loadMaterial, probeClusters, setDebug, shadowDiag, probeOcclusion, probeAO,
           wearParams,
           glowWaits, stream, streamStats, shareDump, imagePathCompare, decodeWorkerCompare, fetchAsset, hurryAsset, assetStats, arrivals: () => ARRIVALS.slice(),
           holdStats: () => ({ holding: holdExtras(), urgentActive: URG.active, held: URG.held, booted: URG.booted, capped: URG.capped }), readSkin, noteSkin, sendSockets,
           // mip residency at run time (tests, the screenshot comparisons): { near (m; 0 off), budgetMB }
           // without configure()'s other keys returning to their defaults
           setMipResidency(o) { if (o && o.near !== undefined) ST.mipNear = Math.max(0, +o.near || 0);
                                if (o && o.detailNear !== undefined) ST.detailNear = Math.max(0, +o.detailNear || 0);
                                if (o && o.detailMid !== undefined) ST.detailMid = Math.max(0, +o.detailMid || 0);
                                if (o && o.budgetMB !== undefined) ST.budget = Math.max(0, +o.budgetMB || 0) * 1048576; return mipStats(); },
           // the shell's mesh texture release for the budget: fn(overBytes, now) -> bytes freed
           setMeshBudgetHook(fn) { ST.meshEvict = typeof fn === 'function' ? fn : null; },
           get model() { return MODEL; },
           get grade() { return GRADE; }, gradeInto,
           get ready() { return A.ready; }, get failed() { return A.failed; },
           // the pipelines asked for at device start and how long they took (all async)
           get pipelines() { return { asked: A.pipesAsked || 0, ms: A.pipesMs === undefined ? null : +A.pipesMs.toFixed(1), ready: !!A.ready }; },
           get stats() { return A.stats; }, get config() { return Object.assign({}, CFG); },
           get cubeSlots() { return A.cubeSlots || 0; } };     // the cube shadow array's slots (layers / 6)
})();
if (typeof module !== 'undefined') module.exports = BlissLighting;
