// Waiting for a project to ACTUALLY be open, which is not the same thing as
// PROJ.name being set.
//
// ---------------------------------------------------------------------------
// WHAT WENT WRONG, AND WHY IT WAS INVISIBLE UNTIL NOW
//
// Every suite that opens a project does this:
//
//     await page.click(`[data-open="${PROJECT}"]`);
//     await page.waitForFunction(n => PROJ.name === n && engineReady, PROJECT);
//     await page.click('#m-file > button');
//     await page.click(`[data-srvscene="${SCENE}"]`);      // ← a DIFFERENT scene
//
// and shell/editor.html ▸ openProjectFrom() does this:
//
//     PROJ.name = name;                    // ← the suite is released HERE
//     ...
//     await refreshServerScenes();
//     await refreshCollections();          // one serial fetch per .bcol
//     await loadProjectAssets();
//     if (settings.default_scene)
//       await loadServerScene(settings.default_scene);     // ← lands LATER
//
// So the suite is released four awaits before the project has finished
// opening, and then the two of them race to decide which scene is loaded:
// the suite's chosen one, or project.json's default_scene arriving late and
// overwriting it.
//
// The suite USED TO win that race by accident, because a project's
// collections/ was an empty directory and refreshCollections() therefore
// returned in about a millisecond. The moment a project gained real prefabs —
// fifteen .bcol files, fetched one after another — that step started taking
// well over a second, the default scene began landing after the suite's scene,
// and four suites started failing in four different vocabularies, none of which
// said "you are looking at the wrong scene", which is what made it expensive.
//
// ---------------------------------------------------------------------------
// WHY THE FIX IS HERE AND NOT A LONGER TIMEOUT
//
// A longer timeout would be the wrong shape: nothing is slow, something is
// unsequenced, and waiting longer for an unsequenced thing just moves the
// coin toss. What the suite actually needs is the fact it was assuming —
// "openProjectFrom has finished" — and the observable form of that fact is
// that the project's default scene has been loaded, because loading it is the
// last thing openProjectFrom does.
//
// THE EDITOR IS STILL WRONG, and this does not pretend otherwise. Publishing
// PROJ.name before the project is open means a person clicking quickly can
// lose the same race, with no test to tell them. The fix there is one line in
// shell/editor.html — set PROJ.name after the open completes, or gate the
// menus on a `PROJ.opening` flag — and it belongs to whoever owns that file.
// This module makes the suites state their real precondition; it does not
// remove the reason they have to.
'use strict';

// Wait until the editor has finished opening a project, evidenced by its
// default scene being the loaded scene. Call it between opening a project and
// asking for any OTHER scene.
async function projectOpened(page, defaultSceneName, timeout = 60000) {
  await page.waitForFunction(
    n => typeof Module !== 'undefined' &&
         UTF8ToString(Module._bliss_scene_name()) === n,
    defaultSceneName, { timeout });
  // ...and, for an advanced project on WebGPU, the advanced pipelines are in. They compile
  // asynchronously from device start (2026-11-28, docs/lighting.md ▸ No one-time hitches), and
  // until they are, the viewport draws the simple model, which a suite would measure.
  await lightingReady(page, timeout);
}
async function lightingReady(page, timeout = 60000) {
  await page.waitForFunction(() => typeof GL === 'undefined' || GL.backend === 'webgl2' ||
    (GL.backend === 'webgpu' && (typeof BlissLighting === 'undefined' || BlissLighting.model !== 'advanced' ||
                                 BlissLighting.ready || BlissLighting.failed)),
    null, { timeout, polling: 50 });
}

module.exports = { projectOpened, lightingReady };
