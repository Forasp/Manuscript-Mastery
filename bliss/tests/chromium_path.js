// Where the e2e suite — and server/render_runner.js — finds its headless browser.
//
// ONE ANSWER, AND IT NEVER FALLS BACK TO A DOWNLOADED BROWSER. In order:
//
//   1. BLISS_CHROMIUM, if set. Any Chromium-engine browser Playwright can drive:
//      Microsoft Edge (msedge.exe), a pinned Chromium build, etc. On the director's
//      Windows box it is EDGE, always: his standing rule is no Google Chrome or
//      Chromium on that machine (enforced there by a hook), the variable is set
//      at user level, and so is PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1.
//   2. /opt/pw-browsers/chromium — the pinned browser in the Linux container the
//      suite was written against.
//   3. Microsoft Edge at its standard Windows install path, when nothing was set.
//
// If none of those exists this THROWS, naming BLISS_CHROMIUM. It used to hand
// Playwright `undefined`, which means "use the Chromium `npx playwright install`
// downloaded" — the thing that must not be needed, and on the director's box the thing
// that is deliberately not there. A clear error beats a launch that goes
// looking for a browser nobody should install.
'use strict';
const fs = require('fs');
const path = require('path');
// ...and whatever it launches never takes a REAL pointer lock (the user's mouse: tests/no_real_pointer_lock.js)
require('./no_real_pointer_lock.js');

function resolve() {
  const set = process.env.BLISS_CHROMIUM;
  if (set) {
    if (fs.existsSync(set)) return set;
    throw new Error(`BLISS_CHROMIUM=${set} does not exist. Point it at a Chromium-engine ` +
                    'browser (on Windows: Microsoft Edge, msedge.exe).');
  }
  const candidates = ['/opt/pw-browsers/chromium'];
  for (const root of [process.env['ProgramFiles(x86)'], process.env.ProgramFiles])
    if (root) candidates.push(path.join(root, 'Microsoft', 'Edge', 'Application', 'msedge.exe'));
  for (const c of candidates) if (fs.existsSync(c)) return c;
  throw new Error('No headless browser: set BLISS_CHROMIUM to a Chromium-engine browser ' +
                  '(on Windows: "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe"). ' +
                  'Do not download one.');
}

// THE DISCRETE GPU, FOR PERF RUNS (opt-in, 2026-11-30). On a laptop with integrated and discrete GPUs
// headless Edge is given the integrated one, whatever the page asks for (a WebGPU
// powerPreference "high-performance" request, or --use-webgpu-power-preference, changes nothing). Chromium's
// --force_high_performance_gpu does it, for WebGPU and WebGL alike. BLISS_HIGH_PERF_GPU=1 adds it to every
// chromium.launch / launchPersistentContext a script makes after requiring this file. Perf measurements opt
// in; correctness runs leave it off (they must pass on whatever GPU a machine hands them).
function highPerfGpu() {
  if (process.env.BLISS_HIGH_PERF_GPU !== '1') return;
  let pw;
  try { pw = require('playwright'); } catch (e) { return; }
  const c = pw.chromium;
  if (!c || c.__blissHighPerf) return;
  c.__blissHighPerf = true;
  const FLAG = '--force_high_performance_gpu';
  const withFlag = o => { o = Object.assign({}, o); o.args = (o.args || []).slice(); if (!o.args.includes(FLAG)) o.args.push(FLAG); return o; };
  // at the channel, not chromium.launch: most scripts write chromium.launch({ executablePath:
  // require('./chromium_path.js') }), where launch is looked up BEFORE this file runs. The channel is read
  // inside launch, at call time, so a launch written either way goes through here.
  const ch = c._channel;
  if (!ch) throw new Error('chromium_path: this Playwright has no BrowserType channel; update the BLISS_HIGH_PERF_GPU hook');
  c._channel = new Proxy(ch, { get(t, k) {
    const v = Reflect.get(t, k);
    if (k === 'launch' || k === 'launchPersistentContext') return (params, ...rest) => v.call(t, withFlag(params), ...rest);
    return v;
  } });
}
highPerfGpu();

// EXTRA FLAGS FROM THE ENVIRONMENT (CI, 2026-12-14): BLISS_CHROMIUM_ARGS, space-separated, added to every launch a
// script makes after requiring this file (the same channel hook as above). A GPU-less CI runner sets a software
// WebGPU adapter here (--enable-unsafe-webgpu, SwiftShader); a flag already in a launch's args is not repeated.
function extraArgs() {
  const extra = (process.env.BLISS_CHROMIUM_ARGS || '').split(/\s+/).filter(Boolean);
  if (!extra.length) return;
  let pw;
  try { pw = require('playwright'); } catch (e) { return; }
  const c = pw.chromium;
  if (!c || c.__blissExtraArgs) return;
  c.__blissExtraArgs = true;
  const name = a => a.split('=')[0];
  const withArgs = o => {
    o = Object.assign({}, o);
    o.args = (o.args || []).filter(a => !extra.some(x => name(x) === name(a))).concat(extra);
    return o;
  };
  const ch = c._channel;
  if (!ch) throw new Error('chromium_path: this Playwright has no BrowserType channel; update the BLISS_CHROMIUM_ARGS hook');
  c._channel = new Proxy(ch, { get(t, k) {
    const v = Reflect.get(t, k);
    if (k === 'launch' || k === 'launchPersistentContext') return (params, ...rest) => v.call(t, withArgs(params), ...rest);
    return v;
  } });
}
extraArgs();

module.exports = resolve();
