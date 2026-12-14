// E2E: NO AUTOMATED BROWSER TAKES A REAL POINTER LOCK (tests/no_real_pointer_lock.js; the director, 2026-11-28).
//
//   BLISS_CHROMIUM=<edge> node tests/e2e_no_real_lock.js
//
// Every way a script opens a page (browser.newPage, browser.newContext then newPage) gets the
// stub before the page's first script: requestPointerLock is not the platform's, a lock is granted
// as a fake (pointerLockElement, pointerlockchange) and ended the same way. Needs no server.
'use strict';
const { chromium } = require('playwright');

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); await browser.close().catch(() => {}); process.exit(1); };
  const ways = { 'browser.newPage': () => browser.newPage(),
                 'browser.newContext': async () => (await browser.newContext()).newPage() };
  for (const [how, open] of Object.entries(ways)) {
    const page = await open();
    await page.setContent('<canvas id="c" width="200" height="200"></canvas>');
    await page.mouse.click(100, 100);                 // a real gesture: a real API would grant a real lock now
    const r = await page.evaluate(async () => {
      const c = document.getElementById('c');
      const native = /\[native code\]/.test(Element.prototype.requestPointerLock.toString()) ||
                     /\[native code\]/.test(Document.prototype.exitPointerLock.toString());
      const changed = () => new Promise(res => document.addEventListener('pointerlockchange', () => res(true), { once: true }));
      let ev = changed();
      c.requestPointerLock();
      await ev;
      const locked = document.pointerLockElement === c;
      ev = changed();
      document.exitPointerLock();
      await ev;
      return { native, locked, after: document.pointerLockElement === null };
    });
    if (r.native) await fail(`${how}: the page has the platform's pointer lock`);
    if (!r.locked || !r.after) await fail(`${how}: the stub's lock did not come and go: ${JSON.stringify(r)}`);
    console.log(`  ok — ${how}: requestPointerLock is the stub; a lock comes and goes as a fake, the OS cursor untouched`);
  }
  await browser.close();
  console.log('E2E NO REAL LOCK: PASS');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + e.message); process.exit(1); });
