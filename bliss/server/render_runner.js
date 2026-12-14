#!/usr/bin/env node
// Bliss Engine — the headless RENDER door: a project scene in, a PNG out.
//
// WHY THIS EXISTS
// Agents build rendering features they cannot see. That is not a figure of
// speech: a bug survived in this repo where the engine wrote 5 floats per icon
// and the shells read 7. Every test passed — none of them looks at pixels —
// and it was obvious in one frame to the first person who opened the editor.
// An agent that can only read numbers back out of the engine is checking its
// own arithmetic; this endpoint lets it check its own OUTPUT.
//
// WHY PLAYWRIGHT AND NOT AN OFFSCREEN GL CONTEXT
// The thing worth looking at is what a person would see, and what a person sees
// is the shells' WebGL2 view with the 2D overlay composited on top of it. A
// second renderer built to answer "what does it look like?" would be a second
// answer to that question, free to disagree with the real one — and it would
// disagree exactly where a rendering bug lives. So this drives the SAME
// editor page the e2e suites drive, in the same headless Chromium, and lets
// the browser's compositor do the flattening. The machinery was already here.
//
// THE PAGE IS DRIVEN THE WAY A PERSON DRIVES IT: open the project from Home,
// then load the scene from its scene list. That path also loads the project's
// own imported meshes, which a shortcut straight to loadServerScene() would
// skip — and a render missing its meshes is worse than no render, because it
// looks like an answer.
//
// Protocol (server/agent_ops.py convention): argv[1] is a JSON request file,
// exactly one JSON line goes to stdout. The PNG is written to req.out rather
// than base64'd through a pipe — it is megabytes, and server/mesh_runner.py
// already establishes "big binary goes to a path, the JSON reports on it".
//
// Request: { base, cookie, project?, scene_file?, width, height, play,
//            settle, transparent?, chrome?, select?, out }
'use strict';
const fs = require('fs');
const path = require('path');

const REPO = path.join(__dirname, '..');

// ONE answer in this repo to "where is the headless browser", and the e2e suite
// already owns it (BLISS_CHROMIUM; Edge on Windows; never a downloaded one). A
// second copy here is a second thing to get wrong on a new box. It throws when
// there is no browser, and that comes back as this runner's JSON error.
const CHROMIUM = require(path.join(REPO, 'tests', 'chromium_path.js'));

const emit = obj => process.stdout.write(JSON.stringify(obj) + '\n');

// The page logs; stdout is a protocol. Same muting as author_runner.js.
console.log = () => {};

(async () => {
  const req = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
  const { chromium } = require('playwright');

  const browser = await chromium.launch({
    executablePath: CHROMIUM,
    // Headless Chromium reaches WebGL2 through SwiftShader, which is software
    // and slow — a scene of a few million triangles renders at a handful of
    // frames a second here. That is a budget question (see `settle`), not a
    // correctness one: SwiftShader is a conformant rasterizer, so what comes
    // back is what the shaders say, which is the whole point.
    //
    // gpu: 'webgpu' (2026-11-25) asks for the machine's REAL GPU instead, through
    // WebGPU — the only way to photograph the advanced lighting model, which WebGL2 does
    // not draw. Opt-in: the default stays the conformant software rasterizer, and a box
    // with no GPU still answers (the page falls back to WebGL2 and `info.backend` says so).
    args: ['--allow-insecure-localhost'].concat(req.gpu === 'webgpu'
      ? ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11']
      : []),
  });

  let page = null;
  let loaded = null;          // the scene name right after it was loaded
  try {
    const ctx = await browser.newContext({
      viewport: { width: req.width, height: req.height },
      deviceScaleFactor: 1,
    });
    // The server gated this request on an admin session; the page needs the
    // same one to read the project's scenes. Passing the CALLER's token means
    // no credentials are duplicated into the render path, and a render can
    // never see more than the agent that asked for it.
    if (req.cookie) {
      const u = new URL(req.base);
      await ctx.addCookies([{ name: 'bliss_session', value: req.cookie,
                              domain: u.hostname, path: '/' }]);
    }
    page = await ctx.newPage();
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));

    const engineUp = () => page.waitForFunction(() => window.Module &&
      typeof engineReady !== 'undefined' && engineReady &&
      Module._bliss_object_count, null, { timeout: 60000 });

    if (req.project) {
      await page.goto(req.base + '/editor.html');
      await page.waitForSelector(`[data-open="${req.project}"]`, { timeout: 30000 });
      await page.click(`[data-open="${req.project}"]`);
      await page.waitForFunction(n => typeof PROJ !== 'undefined' &&
        PROJ.name === n && engineReady, req.project, { timeout: 60000 });
      // Opening a project kicks off a load of its OWN default_scene, and that
      // load is in flight when PROJ.name lands. Ask for a different scene
      // straight away and the two race — the default scene wins by finishing
      // second, and you get a beautifully rendered picture of the wrong scene.
      // (That is how this comment came to exist: a render of one scene came
      // back showing the project's default.) So let the default land first.
      await page.waitForFunction(() => Module._bliss_object_count() > 0,
                                 null, { timeout: 60000 });
      await page.waitForTimeout(750);
      if (req.scene_file) {
        // Pre-flight the fetch loadServerScene is about to make. Without this
        // a bad name is SILENT: the server answers 400 with a JSON error, the
        // page hands that text to applySceneXml, nothing loads, and the render
        // comes back showing whatever was already open — which is how a
        // request for one scene produced a photograph of another.
        await page.evaluate(async s => {
          const r = await fetch('/api/scenes/' + encodeURIComponent(s) + projQ());
          if (!r.ok) throw new Error(`scene "${s}": HTTP ${r.status}`);
          await loadServerScene(s);
        }, req.scene_file);
        await page.waitForFunction(() => Module._bliss_object_count() > 0,
                                   null, { timeout: 30000 });
      }
      // Belt as well as braces: remember what is loaded now and check it again
      // at the end. A wait is a guess about timing, and a guess that fails
      // silently hands back a confident picture of something else. If anything
      // swaps the scene out from under this render, say so instead.
      loaded = await page.evaluate(() => UTF8ToString(Module._bliss_scene_name()));
    } else {
      await page.goto(req.base + '/editor.html?home=0');
      await engineUp();
    }

    // PLAY IS OPT-IN, and defaults off for the same reason opening a scene in
    // the editor does not start playing it: a render of the authored scene is
    // the reproducible thing. With play:true, game components start ticking
    // and `settle` becomes "how far into the game", which is a different and
    // deliberately-asked-for picture.
    if (req.play) {
      await page.click('#play-btn');
      await page.waitForFunction(() => Module._bliss_authoring() === 0,
                                 null, { timeout: 15000 });
    }

    // Then drop the editor's chrome, so the frame is the SCENE at the size
    // that was asked for. Without this the viewport is whatever is left after
    // the panels, and an agent that asked for 1280×720 to compare two renders
    // gets neither 1280 nor 720. `gamemode` is the shells' own existing answer
    // (a built game boots into it), not a special case invented here.
    //
    // AFTER the Play click, never before: gamemode hides #play-btn.
    if (!req.chrome) {
      await page.evaluate(() => {
        document.body.classList.add('gamemode');
        // The editor opens with something selected, and a selection draws a
        // bracket and a name label into the 2D overlay. Those are AUTHORING
        // annotations: they are not in the scene, and an agent comparing two
        // renders should not have to know that the teal box is the editor
        // talking rather than something it just built.
        // Cleared in the ENGINE, not just in the JS mirror: pollSelection
        // reads the engine back every frame, so a JS-only clear reappears.
        Module._bliss_select_clear();
        pollSelection(true);
        resize();
      });
    }

    // SELECT AN OBJECT BY NAME — and do it AFTER the chrome block, which
    // clears the selection, because an explicitly requested selection is the
    // one thing that block is not talking about.
    //
    // Why this exists: some of what the editor draws is an AUTHORING AID for
    // the SELECTED object — the transform gizmo, and now the collider wire
    // sphere. Without a way to ask for a selection, none of it can be verified
    // through this door at all, and "render it and look at it" quietly does
    // not apply to the class of feature most likely to be drawn wrong.
    // A NAME, not an id: ids are slot indices nobody has in hand.
    if (req.select) {
      const found = await page.evaluate(s => {
        const e = names.findIndex(n => n === s);
        if (e < 0) return false;
        Module._bliss_select_single(e);
        pollSelection(true);
        return true;
      }, req.select);
      // Silence here would be a picture of an unselected object that looks
      // exactly like a broken gizmo. Say which it was.
      if (!found) throw new Error(`select: no object named "${req.select}"`);
    }

    // The requested size is the size of the PICTURE, not of the window. Even
    // with the chrome gone there is a menu bar row above the viewport, so ask
    // for 1280×720 and the frame comes back 1280×686 — which quietly breaks
    // the main thing renders get used for, comparing one against another. So
    // measure the gap and give the window that much more. One correction pass:
    // the leftover chrome is fixed-height, so a second would find nothing, and
    // looping here would hide a layout that never converges.
    const wrap = page.locator('#viewwrap');
    const box0 = await wrap.boundingBox();
    if (box0 && (Math.round(box0.width) !== req.width ||
                 Math.round(box0.height) !== req.height)) {
      await page.setViewportSize({
        width: Math.max(64, req.width + (req.width - Math.round(box0.width))),
        height: Math.max(64, req.height + (req.height - Math.round(box0.height))),
      });
      await page.evaluate(() => resize());
    }

    // camera: [cx, cy, cz, yaw°, pitch°, dist] — where to look (2026-11-25). Without it the
    // frame is wherever the editor's own camera opened, which is fine for "is anything
    // there" and useless for comparing two renders of one corner of a room.
    if (Array.isArray(req.camera) && req.camera.length >= 6) {
      await page.evaluate(c => Module._bliss_camera_look_at(c[0], c[1], c[2],
        c[3] * Math.PI / 180, c[4] * Math.PI / 180, c[5]), req.camera.map(Number));
    }

    // Meshes, sprite atlases and the first frames all need real wall time
    // under software GL. `settle` is honest about being a wait rather than a
    // frame count: a frame count would let a stalled page satisfy it instantly.
    await page.waitForTimeout(Math.max(0, req.settle | 0));

    if (loaded !== null) {
      const now = await page.evaluate(() => UTF8ToString(Module._bliss_scene_name()));
      if (now !== loaded)
        throw new Error(`the scene changed under the render: loaded "${loaded}", ` +
                        `about to photograph "${now}"`);
    }

    const info = await page.evaluate(() => ({
      scene: UTF8ToString(Module._bliss_scene_name()),
      objects: Module._bliss_object_count(),
      project: typeof PROJ !== 'undefined' ? PROJ.name : null,
      playing: Module._bliss_authoring() === 0,
      // If the WebGL2 context never came up, the PNG will be a picture of
      // nothing and would be reported as a successful render. Say so instead.
      // `typeof GL`, not `window.GL`: the shells declare it as a top-level
      // const, which is in scope but is NOT a property of window.
      // A RENDERER came up: a WebGL2 context, or (2026-11-25) a ready WebGPU device. A
      // browser that has WebGPU — Edge, or Chromium with gpu:'webgpu' — never makes a GL
      // context at all, and the frame is not blank for it.
      gl: typeof GL !== 'undefined' && (!!GL.gl ||
          (GL.backend === 'webgpu' && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready)),
      // which renderer drew the frame, and which lighting model (docs/decisions.md)
      backend: typeof GL !== 'undefined' ? GL.backend : null,
      lighting: typeof BlissWebGPU !== 'undefined' && GL.backend === 'webgpu'
        ? BlissWebGPU.lastModel : 'simple',
    }));

    // #viewwrap, not #glview: the 3D canvas and the 2D overlay are two
    // canvases stacked, and screenshotting either alone throws away half the
    // frame. The compositor flattens exactly what a person sees.
    //
    // page.screenshot goes through the compositor rather than readPixels,
    // which matters: the shells create their context WITHOUT
    // preserveDrawingBuffer, so a readback outside the drawing frame would
    // come back blank. The compositor has no such rule.
    const target = await page.locator('#viewwrap').count()
      ? page.locator('#viewwrap') : page;
    const png = await target.screenshot({ type: 'png', omitBackground: !!req.transparent });
    fs.writeFileSync(req.out, png);

    const shot = await page.locator('#viewwrap').boundingBox();
    emit({ ok: true, bytes: png.length,
           width: shot ? Math.round(shot.width) : req.width,
           height: shot ? Math.round(shot.height) : req.height,
           ...info,
           errors: errors.slice(0, 10) });
  } catch (e) {
    emit({ ok: false, error: (e && e.message) || String(e) });
  } finally {
    await browser.close().catch(() => {});
  }
  process.exit(0);
})().catch(e => {
  emit({ ok: false, error: (e && e.stack) || String(e) });
  process.exit(1);
});
