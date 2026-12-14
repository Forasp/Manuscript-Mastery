// SETTLED FRAMES (2026-11-30): wait until the drawn picture stops changing, instead of a fixed frame count.
//
// A comparison test (scaled against baked, on against off, before against after) must capture each side
// once the renderer has caught up: cube shadows redraw a few per frame (lighting.shadow_updates) after
// anything moves or appears, auto-exposure adapts over seconds, streamed textures arrive. A fixed number
// of frames is enough on a quiet fast machine and not under load (e2e_mesh_axis_scale differed 2-42% run
// to run on a busy box). settle() draws and reads the canvas back each animation frame, downsampled, and
// returns once three captures in a row match (each pixel within `tol` of the last, every channel), after
// at least `min` frames; or at `timeout`, reporting that it did not settle (a scene that never stops
// moving: flicker, particles, skinning; the caller decides whether that is a failure).
//
//   const s = await settle(page);                    // { settled, frames, ms, diff }
//   const s = await settle(page, { min: 6, tol: 2, timeout: 15000 });
//
// And on the PLAYER PAGE, pin the graphics settings first: open it with ?gfxbench=0 (no first-run benchmark
// stepping the presets down mid-test) and call pinGraphics(page) once it has booted: one preset (High by
// default: full render scale) with dynamic resolution OFF. On a slow machine the auto-detect picks Low or
// Medium, whose dynamic resolution moves the render scale between two captures; the axis-scale comparison
// read 0.5-28% apart from that alone (the two pictures soft by different amounts).
//
//   await page.goto(BASE + '/game.html?gfxbench=0&nolock=1'); ...booted...; await pinGraphics(page);
'use strict';

async function pinGraphics(page, preset = 2) {
  return page.evaluate(p => {
    if (typeof Module === 'undefined' || !Module._bliss_graphics_preset) return null;   // the editor: no graphics settings
    Module._bliss_graphics_preset(p);
    Module.ccall('bliss_graphics_set', null, ['string', 'number'], ['dynamic_res', 0]);
    if (typeof gfxApply === 'function') gfxApply();
    return typeof blissGraphics !== 'undefined' ? blissGraphics.get() : null;
  }, preset);
}

async function settle(page, opts = {}) {
  const o = Object.assign({ selector: '#glcanvas', min: 4, need: 2, tol: 1, timeout: 12000, w: 192, h: 108 }, opts);
  return page.evaluate(async o => {
    const src = document.querySelector(o.selector) || document.querySelector('canvas');
    const c = document.createElement('canvas'); c.width = o.w; c.height = o.h;
    const g = c.getContext('2d', { willReadFrequently: true });
    const t0 = performance.now();
    let prev = null, same = 0, frames = 0, diff = -1;
    for (;;) {
      await new Promise(r => requestAnimationFrame(r));
      frames++;
      // draw the current state now and read it in the same task: a WebGPU canvas's texture and a WebGL2
      // canvas's drawing buffer are both readable here (presentation only: nothing in the sim moves)
      if (typeof renderViewport === 'function') renderViewport();
      g.clearRect(0, 0, o.w, o.h);
      g.drawImage(src, 0, 0, o.w, o.h);
      const px = g.getImageData(0, 0, o.w, o.h).data;
      if (prev) {
        diff = 0;
        for (let i = 0; i < px.length; i++) { const d = Math.abs(px[i] - prev[i]); if (d > diff) diff = d; }
        same = diff <= o.tol ? same + 1 : 0;
      }
      prev = px;
      const ms = performance.now() - t0;
      if (same >= o.need && frames >= o.min) return { settled: true, frames, ms: Math.round(ms), diff };
      if (ms > o.timeout) return { settled: false, frames, ms: Math.round(ms), diff };
    }
  }, o);
}

module.exports = { settle, pinGraphics };
