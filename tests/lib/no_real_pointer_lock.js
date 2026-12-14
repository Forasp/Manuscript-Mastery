// NO AUTOMATED BROWSER EVER TAKES A REAL POINTER LOCK (design ruling, 2026-11-28).
//
// Headless Edge is a real browser with a hidden window: a page that calls requestPointerLock
// there makes Windows clip the REAL cursor, and the user's mouse was trapped at the top-left of the
// screen while tests and agents ran. So every browser context any script opens through
// Playwright gets, before its first page, a stub in place of the platform's lock:
//   Element.prototype.requestPointerLock  grants a FAKE lock (document.pointerLockElement is the
//                                         element, pointerlockchange fires) and asks the OS nothing;
//   document.exitPointerLock              ends it the same way.
// A page sees a lock come and go exactly as it would (the shells' code paths all run); the
// cursor is never touched.
//
// HOW IT REACHES EVERY CONTEXT. (The engine's copy is bliss/tests/no_real_pointer_lock.js, required
// by bliss/tests/chromium_path.js.) The game's launchers (tests/lib/e2e_game.js, tools/slice_tour.js,
// tools/render_hud_icons.js) require this before they launch, so it runs before any context exists.
// Playwright adds each new context (browser.newContext, browser.newPage, launchPersistentContext)
// to playwright.selectors' context set; that set's add() is wrapped here to install the stub
// first. A script that uses no chromium_path.js requires this file itself.
'use strict';

function STUB() {
  if (window.__blissNoRealLock) return;
  window.__blissNoRealLock = true;
  let held = null;
  const fire = t => setTimeout(() => document.dispatchEvent(new Event(t)), 0);
  Object.defineProperty(Document.prototype, 'pointerLockElement', { configurable: true, get() { return held; } });
  Element.prototype.requestPointerLock = function () { held = this; fire('pointerlockchange'); return Promise.resolve(); };
  Document.prototype.exitPointerLock = function () { if (held) { held = null; fire('pointerlockchange'); } };
}

let installed = false;
function install() {
  if (installed) return true;
  let pw;
  try { pw = require('playwright'); } catch (e) { return false; }      // not a Playwright script
  const set = pw.selectors && pw.selectors._contextsForSelectors;
  if (!set || typeof set.add !== 'function') {
    // a Playwright that no longer has the hook: fail loudly rather than run unguarded
    throw new Error('no_real_pointer_lock: this Playwright has no selectors._contextsForSelectors; ' +
                    'update tests/no_real_pointer_lock.js before running any browser test');
  }
  const add = set.add.bind(set);
  set.add = ctx => {
    if (ctx && typeof ctx.addInitScript === 'function' && !ctx.__blissNoRealLock) {
      ctx.__blissNoRealLock = true;
      // sent before anything the caller does next with the context: messages keep their order
      ctx.addInitScript(STUB).catch(() => {});
    }
    return add(ctx);
  };
  installed = true;
  return true;
}

install();
module.exports = { install, STUB };
