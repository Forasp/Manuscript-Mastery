#!/usr/bin/env node
// THE REPORT LINK (shell/bliss_diag.js > reportTo, reportLink; Node only, no browser): the link a "Report a bug"
// button opens, from project.json "web": { "report" }. It must start with the project's tracker and form, carry the
// scrubbed details report in `details`, stay under a URL's limit with a full log, and keep the newest lines.
//   node bliss/tests/report_link_test.js
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const diagSrc = fs.readFileSync(path.join(__dirname, '..', 'shell', 'bliss_diag.js'), 'utf8').replace(/\r\n/g, '\n');

let bad = 0;
const check = (ok, what) => { if (!ok) bad++; console.log(`  ${ok ? 'ok  ' : 'FAIL'} ${what}`); };

function page() {
  const quiet = () => {};
  const g = { console: { log: quiet, info: quiet, warn: quiet, error: quiet },
              performance: { now: () => 0 }, setTimeout, clearTimeout, setInterval: () => 0, Map, Set, WeakSet, WeakMap, Promise,
              JSON, Math, Object, Array, String, Number, Error, Date, RegExp, encodeURIComponent, decodeURIComponent,
              addEventListener: () => {}, location: { search: '', href: '' },
              navigator: { userAgent: 'Mozilla/5.0 (Windows NT 10.0) Edg/131.0' }, screen: { width: 1920, height: 1080 },
              innerWidth: 1600, innerHeight: 900, devicePixelRatio: 1, BLISS_GAME_TITLE: 'A Game',
              document: { addEventListener: () => {}, createElement: () => ({ style: {}, getContext: () => null }), readyState: 'complete',
                          body: null, head: null, title: 'A Game' } };
  g.window = g; g.globalThis = g; g.self = g;
  vm.createContext(g);
  vm.runInContext(diagSrc, g);
  return g;
}
const URL_ = 'https://github.com/owner/repo/issues/new';
const field = (url, k) => { const m = new RegExp('[?&]' + k + '=([^&]*)').exec(url); return m ? decodeURIComponent(m[1]) : null; };

{ // no report block: no link
  const g = page();
  check(g.BlissDiag.reportLink('x') === null, 'no "report" block: no link');
  g.BlissDiag.reportTo({ url: 'http://example.test/new' });
  check(g.BlissDiag.reportLink('x') === null, 'a plain-http tracker is refused');
  g.BlissDiag.reportTo(null);
  check(g.BlissDiag.report('x') === false, 'report() with no block opens nothing');
}
{ // a full log: 300 long lines, with a room code in a query string and an address in them
  const g = page();
  g.BlissDiag.reportTo({ url: URL_, template: 'bug_report.yml', label: 'Report on GitHub' });
  for (let i = 0; i < 300; i++)
    g.console.log(`line ${String(i).padStart(3, '0')} fetch https://game.test/published/a.bmesh?room=SECRETCODE by someone@example.com ` + 'x'.repeat(300));
  const url = g.BlissDiag.reportLink('Bug: The game stopped with an error');
  check(url.startsWith(URL_ + '?template=bug_report.yml&'), 'starts with the tracker and its form: ' + url.slice(0, 70));
  check(field(url, 'title') === 'Bug: The game stopped with an error', 'the title: ' + field(url, 'title'));
  check(url.length <= 6000, `under the URL budget (${url.length} characters, 300 lines of ~380)`);
  const d = field(url, 'details') || '';
  check(d.startsWith('Game: A Game'), 'details start with the Game line');
  check(!/SECRETCODE|\?room=/.test(d), 'no query string (room code) in the link');
  check(!/someone|[\w.]+@[\w-]+\.\w/.test(d) && /\[email\]/.test(d), 'no address in the link (scrubbed to [email])');
  check(/line 299 /.test(d) && !/line 000 /.test(d), 'the newest line kept, the oldest left out');
  const kept = (/Log \(newest (\d+) of 300 lines\)/.exec(d) || [])[1];
  const left = (/\((\d+) older log lines left out here/.exec(d) || [])[1];
  check(kept && left && +kept + +left === 300 && +kept > 0, `says what it kept (${kept}) and left out (${left})`);
  const lines = d.split('\n').filter(l => /^\S+ log line \d{3} /.test(l)).map(l => +/line (\d{3})/.exec(l)[1]);
  check(lines.every((n, i) => i === 0 || n === lines[i - 1] + 1), 'the kept lines in order, none skipped');
}
{ // a short log: all of it, nothing said left out; no title: no title parameter
  const g = page();
  g.BlissDiag.reportTo({ url: URL_, template: 'bug_report.yml' });
  for (let i = 0; i < 5; i++) g.console.warn('short ' + i);
  const url = g.BlissDiag.reportLink('');
  const d = field(url, 'details') || '';
  check(field(url, 'title') === null, 'no title for ?details=1');
  check(/Log \(newest 5 of 5 lines\)/.test(d) && !/left out/.test(d) && /short 4/.test(d), 'a short log goes whole');
}
console.log(bad ? `REPORT LINK: ${bad} FAILED` : 'REPORT LINK: PASS');
process.exit(bad ? 1 : 0);
