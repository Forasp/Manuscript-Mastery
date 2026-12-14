// THE WALK WITHOUT PLAYWRIGHT (fp-memory, 2026-12-12; the lead's option (a)): Playwright always enables DevTools'
// Network domain, and the renderer then keeps every response for the Network panel. The remainder probe measured it
// on one build (20261212-2042: renderer rest 100-130 MB without it, 300-325 with it, peak 134 -> 572). This drives the
// same headless Edge over raw CDP (node's own WebSocket) with no Network domain, behind the small part of Playwright's
// page API that tools/diag/mem_walk.js uses: evaluate, waitForFunction, waitForTimeout, keyboard.press, screenshot,
// on('console' | 'pageerror'), context().newCDPSession(), browser.newBrowserCDPSession(), browser.close().
//
// The same rules as every automated Edge here and as remainder_probe.js:
//   * headless, its own temp profile, ?nolock=1 and the pointer-lock stub (tests/lib/no_real_pointer_lock.js) before
//     the page's first script: never a real pointer lock (the user's mouse);
//   * the page is the window's own (brought to front, focus emulated): a background tab gets no animation frames;
//   * PROCESSES: only the Edge this module spawned (node's child, still running, its command line carrying this
//     module's own temp profile) is ever stopped, by its PID tree; anything it cannot prove is its own is left alone.
//   * No Network domain: requests are not seen (page.on('request'...) is accepted and never fires); the walk's
//     failures come from the page's console and exceptions instead.
'use strict';
const fs = require('fs'), os = require('os'), path = require('path'), cp = require('child_process');
const { STUB } = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'no_real_pointer_lock.js'));
const sleep = ms => new Promise(r => setTimeout(r, ms));

function connect(url) {
  return new Promise((res, rej) => {
    const ws = new WebSocket(url);
    let id = 0; const wait = new Map(), subs = new Map();
    const c = {
      send: (method, params = {}, sessionId) => new Promise((ok, no) => {
        if (ws.readyState !== 1) return no(new Error(method + ': CDP socket closed'));
        const m = { id: ++id, method, params }; if (sessionId) m.sessionId = sessionId;
        wait.set(m.id, { ok, no, method }); ws.send(JSON.stringify(m));
      }),
      // every event of a kind: fn(params, sessionId)
      on: (method, fn) => { (subs.get(method) || subs.set(method, []).get(method)).push(fn); },
      off: (method, fn) => { const l = subs.get(method); if (l) { const i = l.indexOf(fn); if (i >= 0) l.splice(i, 1); } },
      close: () => { try { ws.close(); } catch (e) {} },
    };
    ws.onopen = () => res(c);
    ws.onerror = e => rej(new Error('CDP socket: ' + (e && e.message || e)));
    ws.onclose = () => { for (const w of wait.values()) w.no(new Error(w.method + ': CDP socket closed')); wait.clear(); };
    ws.onmessage = ev => {
      const m = JSON.parse(typeof ev.data === 'string' ? ev.data : Buffer.from(ev.data).toString());
      if (m.id && wait.has(m.id)) { const w = wait.get(m.id); wait.delete(m.id); m.error ? w.no(new Error(w.method + ': ' + m.error.message)) : w.ok(m.result); return; }
      for (const fn of (subs.get(m.method) || []).slice()) { try { fn(m.params, m.sessionId); } catch (e) {} }
    };
  });
}

// the browser: Edge spawned by node, its DevTools port read from its own profile
async function launch(EDGE) {
  require(path.join(__dirname, '..', '..', 'tests', 'lib', 'no_real_pointer_lock.js'));   // as L.launch: the guard loaded
  const prof = fs.mkdtempSync(path.join(os.tmpdir(), 'mm-walk-cdp-'));
  const edge = cp.spawn(EDGE, ['--headless=new', '--remote-debugging-port=0', '--user-data-dir=' + prof, '--no-first-run', '--no-default-browser-check',
    '--allow-insecure-localhost', '--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
    '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows', 'about:blank'],
    { stdio: 'ignore', windowsHide: true });
  const ours = () => !!(edge.pid > 0 && edge.exitCode === null && edge.signalCode === null);
  let port = 0;
  for (let i = 0; i < 120 && !port; i++) { await sleep(250); try { port = +fs.readFileSync(path.join(prof, 'DevToolsActivePort'), 'utf8').split('\n')[0]; } catch (e) {} }
  const stop = async () => {
    if (ours()) { try { cp.execFileSync('taskkill', ['/T', '/F', '/PID', String(edge.pid)], { stdio: 'ignore' }); } catch (e) {} }
    await sleep(1500); try { fs.rmSync(prof, { recursive: true, force: true }); } catch (e) {}
  };
  if (!port) { await stop(); throw new Error('Edge gave no DevTools port'); }
  const ver = await (await fetch(`http://127.0.0.1:${port}/json/version`)).json();
  const bc = await connect(ver.webSocketDebuggerUrl);
  return {
    bc, pid: edge.pid, profile: prof, ours,
    // a browser-level session, as Playwright's (Tracing / memory-infra): the browser target itself
    newBrowserCDPSession: async () => {
      const mine = [];
      return {
        send: (m, p) => bc.send(m, p),
        once: (ev, fn) => { const h = (p, sid) => { if (sid) return; bc.off(ev, h); fn(p); }; bc.on(ev, h); mine.push([ev, h]); },
        on: (ev, fn) => { const h = (p, sid) => { if (!sid) fn(p); }; bc.on(ev, h); mine.push([ev, h]); },
        detach: async () => { for (const [ev, h] of mine) bc.off(ev, h); },
      };
    },
    close: async () => { bc.close(); await stop(); },
  };
}

const KEYS = { Shift: ['ShiftLeft', 16], Escape: ['Escape', 27], Enter: ['Enter', 13], Tab: ['Tab', 9], Space: ['Space', 32], ' ': ['Space', 32] };

// the page: as tests/lib/e2e_game.js watchedPage (title skipped unless opts.title, ?nolock=1, console errors and page
// errors fail the walk through r), opts.init a script string run before the page's own
async function watchedPage(browser, base, query, tag, r, opts = {}) {
  const { bc } = browser;
  const { targetInfos } = await bc.send('Target.getTargets');
  let targetId = ((targetInfos || []).find(t => t.type === 'page') || {}).targetId;
  if (!targetId) targetId = (await bc.send('Target.createTarget', { url: 'about:blank', newWindow: true })).targetId;
  const { sessionId: S } = await bc.send('Target.attachToTarget', { targetId, flatten: true });
  const sess = {
    send: (m, p) => bc.send(m, p, S),
    on: (ev, fn) => { const h = (p, sid) => { if (sid === S) fn(p); }; fn.__h = h; bc.on(ev, h); },
    off: (ev, fn) => { if (fn.__h) bc.off(ev, fn.__h); },
  };
  await sess.send('Page.enable');
  await sess.send('Runtime.enable');
  await sess.send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
  await sess.send('Page.bringToFront').catch(() => {});
  await sess.send('Emulation.setFocusEmulationEnabled', { enabled: true }).catch(() => {});
  await sess.send('Page.addScriptToEvaluateOnNewDocument', { source: `(${STUB.toString()})();` +
    (opts.title ? '' : `try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {}`) + (opts.init || '') });
  const t = tag ? tag + ': ' : '';
  const listeners = { console: [], pageerror: [] };
  sess.on('Runtime.consoleAPICalled', p => {
    const text = (p.args || []).map(a => a.value !== undefined ? String(a.value) : (a.description || '')).join(' ');
    if (p.type === 'error') r.fail(t + 'console error: ' + text.slice(0, 240));
    else if (/layers failed to load/.test(text)) r.fail(t + 'texture array incomplete: ' + text.slice(0, 240));
    for (const fn of listeners.console) fn({ type: () => p.type, text: () => text });
  });
  sess.on('Runtime.exceptionThrown', p => {
    const msg = (p.exceptionDetails.exception || {}).description || p.exceptionDetails.text;
    r.fail(t + 'page error: ' + String(msg).split('\n')[0]);
    for (const fn of listeners.pageerror) fn(new Error(msg));
  });
  const evaluate = async (fn, arg) => {
    const expression = typeof fn === 'function' ? `(${fn.toString()})(${arg === undefined ? '' : JSON.stringify(arg)})` : String(fn);
    const res = await sess.send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
    if (res.exceptionDetails) throw new Error('page: ' + ((res.exceptionDetails.exception || {}).description || res.exceptionDetails.text));
    return res.result.value;
  };
  const page = {
    evaluate,
    waitForTimeout: ms => sleep(ms),
    async waitForFunction(fn, arg, o = {}) {
      const timeout = o.timeout !== undefined ? o.timeout : 30000, every = o.polling === 'raf' ? 16 : (+o.polling || 100), end = Date.now() + timeout;
      for (;;) {
        const v = await evaluate(fn, arg === null ? undefined : arg).catch(() => false);
        if (v) return v;
        if (timeout && Date.now() > end) throw new Error(`waitForFunction: timeout ${timeout} ms exceeded`);
        await sleep(every);
      }
    },
    keyboard: {
      press: async key => {
        const [code, vk] = KEYS[key] || [key.length === 1 ? 'Key' + key.toUpperCase() : key, key.length === 1 ? key.toUpperCase().charCodeAt(0) : 0];
        const k = { key, code, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk };
        await sess.send('Input.dispatchKeyEvent', { type: 'rawKeyDown', ...k });
        await sess.send('Input.dispatchKeyEvent', { type: 'keyUp', ...k });
      },
    },
    screenshot: async (o = {}) => {
      const s = await sess.send('Page.captureScreenshot', { format: 'png' });
      const buf = Buffer.from(s.data, 'base64');
      if (o.path) fs.writeFileSync(o.path, buf);
      return buf;
    },
    on: (ev, fn) => { if (listeners[ev]) listeners[ev].push(fn); },   // request events: no Network domain, never fire
    context: () => ({ newCDPSession: async () => sess }),
    net: { inflight: 0, peak: 0, last: Date.now() },
    quiet: async ms => sleep(ms),
    session: sess,
  };
  const q = query || '';
  const loaded = new Promise(res => { const h = () => { sess.off('Page.loadEventFired', h); res(); }; sess.on('Page.loadEventFired', h); });
  await sess.send('Page.navigate', { url: base + '/game.html' + q + (q.includes('?') ? '&' : '?') + 'nolock=1' });
  await Promise.race([loaded, sleep(120000)]);
  return page;
}

module.exports = { launch, watchedPage };
