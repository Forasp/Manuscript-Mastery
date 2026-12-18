// THE KEEPER'S BED BLOTCHES, A LIGHTING DIAGNOSTIC (lead, 2026-12-07): art's Blender renders of the shipped four-poster
// (SM_KeepersBedroomFourPosterBed, its own mattress) are clean, so the dark/light mottling on the mattress is the
// engine's lighting. keepers_bed_east (tests/e2e_relayout_shots.js's camera) once per variant, the sim held so no lamp,
// clock or flicker moves between them. Only the toggles the engine already exports; no engine code.
//
//   as_shipped        the game's own settings
//   shadows_off       bliss_graphics_set shadow_lights 0 (no cube shadows)
//   ssao_off          bliss_graphics_set ssao 0
//   bed_casts_none    the four-poster's MeshRenderer cast_shadows 0, everything else as shipped. Its drapes and canopy are
//                     the same single mesh as the mattress, so they cannot be hidden on their own: this stops the whole
//                     bed (drapes, canopy, posts, mattress) casting, the nearest thing to "drapes and canopy hidden"
//   only_bedside_lamp every PointLight but the Bedside Lamp off, and the sun (Light) at 0; ambient (RegionGrade) kept
//   only_room_light   the same with only the Bedside Room Light (the other shadowed lamp over the bed)
//   shadow_2048       cube shadow faces at 2048 px (shadow_size). The shadow depth/normal bias is NOT exposed: it is
//                     fixed in bliss/shell/rhi_lighting.js shadowPipe(set, bias, slope); this is the nearest knob
//   as_shipped_again  everything put back, to show the toggles really were undone
//
//   node tests/e2e_bed_light_diag.js --base URL --no-publish [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const SHOTS = L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'bed_light_diag'));
const CAM = [7752.0, 4.75, -90, 27];   // keepers_bed_east: [engine x, z, yaw deg, pitch deg (positive looks down)]
const BED = 'The Keeper\'s Bed';

(async () => {
  const t0 = Date.now();
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  fs.mkdirSync(SHOTS, { recursive: true });
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    await game.cmd(page, OP.PLACE, pl, -1);
    await game.frames(page, 20);
    await game.cmd(page, OP.GOTO, pl, Math.round(CAM[0] * 1000), 0, Math.round(CAM[1] * 1000));
    await game.frames(page, 40);
    await page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(CAM[2] * Math.PI / 180 * 1000), Math.round(CAM[3] * Math.PI / 180 * 1000)]);
    await game.frames(page, 20);
    await page.evaluate(() => Module._bliss_set_sim_paused(1));   // nothing re-lights or dims a lamp from here on

    // what is there: the graphics keys and every light within 15 m of the bed, logged so the sheet can be read
    const inv = await page.evaluate(() => {
      const gs = k => Module.ccall('bliss_graphics_get', 'number', ['string'], [k]);
      const gfx = Object.fromEntries(['preset', 'lighting_model', 'shadow_lights', 'shadow_size', 'shafts', 'shading', 'ssao'].map(k => [k, gs(k)]));
      const H = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32, at = e => H.subarray(Module._bliss_entity_view() / 4 + e * 10);
      const out = { gfx, lights: [], types: {} };
      for (const n of Object.keys(COMPID)) if (/Light|Sun|Sky|Mood|Environment/.test(n)) out.types[n] = Module._bliss_comp_count(COMPID[n][0]);
      const [T, F] = COMPID.PointLight;
      for (let i = 0, m = Module._bliss_comp_count(T); i < m; i++) {
        const e = Module._bliss_comp_instance_entity(T, i), v = at(e);
        const d = Math.hypot(v[0] - 7750, v[2] - 4.75);
        if (d < 15) out.lights.push([UTF8ToString(Module._bliss_object_name(e)), +d.toFixed(2), Module._bliss_comp_get(T, e, F.on),
          Module._bliss_comp_get(T, e, F.intensity), Module._bliss_comp_get(T, e, F.shadows)]);
      }
      return out;
    });
    console.log('graphics', JSON.stringify(inv.gfx));
    console.log('light types', JSON.stringify(inv.types));
    for (const l of inv.lights) console.log('  light', JSON.stringify(l));

    const gset = (k, v) => page.evaluate(([k, v]) => Module.ccall('bliss_graphics_set', null, ['string', 'number'], [k, v]), [k, v]);
    // set (or put back) PointLight on/intensity for all but `keep`, the sun's intensity, and the bed's cast_shadows
    const lights = keep => page.evaluate(([keep, bed]) => {
      window.__diag = window.__diag || { pl: new Map(), sun: new Map() };
      const S = window.__diag;
      for (const kind of ['PointLight', 'SpotLight']) {
        if (!COMPID[kind]) continue;
        const [T, F] = COMPID[kind];
        for (let i = 0, m = Module._bliss_comp_count(T); i < m; i++) {
          const e = Module._bliss_comp_instance_entity(T, i), key = kind + ':' + e;
          if (!S.pl.has(key)) S.pl.set(key, [Module._bliss_comp_get(T, e, F.on), Module._bliss_comp_get(T, e, F.intensity)]);
          const [on0, in0] = S.pl.get(key), name = UTF8ToString(Module._bliss_object_name(e));
          const off = keep !== null && name !== keep;
          Module._bliss_comp_set(T, e, F.on, off ? 0 : on0);
          Module._bliss_comp_set(T, e, F.intensity, off ? 0 : in0);
        }
      }
      if (COMPID.Light) {
        const [U, G] = COMPID.Light;
        for (let i = 0, m = Module._bliss_comp_count(U); i < m; i++) {
          const e = Module._bliss_comp_instance_entity(U, i);
          if (!S.sun.has(e)) S.sun.set(e, Module._bliss_comp_get(U, e, G.intensity));
          Module._bliss_comp_set(U, e, G.intensity, keep !== null ? 0 : S.sun.get(e));
        }
      }
      if (Module._bliss_render_lights_invalidate) Module._bliss_render_lights_invalidate();
      return keep === null ? 'restored' : `only ${keep}`;
    }, [keep, BED]);
    const bedCasts = on => page.evaluate(([on, bed]) => {
      const [T, F] = COMPID.MeshRenderer;
      let n = 0;
      for (let i = 0, m = Module._bliss_comp_count(T); i < m; i++) {
        const e = Module._bliss_comp_instance_entity(T, i);
        if (UTF8ToString(Module._bliss_object_name(e)) === bed) { Module._bliss_comp_set(T, e, F.cast_shadows, on ? 1000 : 0); n++; }
      }
      return n;
    }, [on, BED]);
    const base = { shadow_lights: inv.gfx.shadow_lights, ssao: inv.gfx.ssao, shadow_size: inv.gfx.shadow_size };
    const reset = async () => {
      for (const [k, v] of Object.entries(base)) await gset(k, v);
      await lights(null);
      await bedCasts(true);
    };
    const VARIANTS = [
      ['1_as_shipped', async () => {}],
      ['2_shadows_off', () => gset('shadow_lights', 0)],
      ['3_ssao_off', () => gset('ssao', 0)],
      ['4_bed_casts_no_shadow', async () => { const n = await bedCasts(false); if (n < 1) r.fail('the bed\'s MeshRenderer not found'); }],
      ['5_only_bedside_lamp', () => lights('Bedside Lamp')],
      ['5b_only_room_light', () => lights('Bedroom Room Light')],
      ['6_shadow_size_2048', () => gset('shadow_size', 2048)],
      ['7_as_shipped_again', async () => {}],
    ];
    for (const [name, apply] of VARIANTS) {
      await reset();
      await apply();
      await game.frames(page, 30);
      await page.waitForTimeout(1500);
      await page.screenshot({ path: path.join(SHOTS, `keepers_bed_east_${name}.png`) });
      r.ok('shot ' + name);
    }
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(`e2e_bed_light_diag: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s, shots in ${SHOTS}`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
