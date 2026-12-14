// NO REAL POINTER LOCK UNDER TEST (design ruling, 2026-11-29). A headless Edge is a real browser with a
// hidden window: when a page calls requestPointerLock, Windows clips the person's real cursor to
// that window (the top-left of the screen). Every context a test opens gets this stub before any
// page script runs. The lock is granted in name only: pointerLockElement and 'pointerlockchange'
// behave as if it were taken, and nothing reaches the OS. Game URLs also carry ?nolock=1
// (shell/game.html refuses the lock itself; withNoLock below adds it).
//
//   const { noPointerLock, withNoLock } = require('./lib/no_pointer_lock.js');
//   const ctx = await browser.newContext(...); await noPointerLock(ctx);
//   await page.goto(withNoLock(url));
'use strict';

function stub() {
  let held = null;
  const change = () => document.dispatchEvent(new Event('pointerlockchange'));
  try {
    Object.defineProperty(Document.prototype, 'pointerLockElement', { configurable: true, get() { return held; } });
  } catch (e) { /* a browser that will not redefine it: the methods below still never lock */ }
  Element.prototype.requestPointerLock = function () { held = this; setTimeout(change, 0); return Promise.resolve(); };
  Document.prototype.exitPointerLock = function () { if (held) { held = null; setTimeout(change, 0); } };
}

// ONE STUB (integration5, 2026-11-28): tests/no_real_pointer_lock.js, which chromium_path.js loads, already
// stubs every Playwright context before its first page. Requiring it here makes sure it is installed even
// for a script that skipped chromium_path.js; noPointerLock adds nothing on top. `stub` stays exported.
require('../no_real_pointer_lock.js');
async function noPointerLock(ctx) { return ctx; }

function withNoLock(url) {
  if (/[?&]nolock=1(&|#|$)/.test(url)) return url;
  const hash = url.indexOf('#');
  const base = hash >= 0 ? url.slice(0, hash) : url, tail = hash >= 0 ? url.slice(hash) : '';
  return base + (base.includes('?') ? '&' : '?') + 'nolock=1' + tail;
}

module.exports = { noPointerLock, withNoLock, stub };
