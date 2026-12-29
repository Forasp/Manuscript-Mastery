// THE REPORT BUTTON IN THE GAME (#232; bliss/shell/bliss_diag.js > report, project.json "web": { "report" }): the page
// opened with ?details=1 shows the details report with Report on GitHub beside Copy details; pressing it opens this repo's
// bug form with the report filled in. window.open is stubbed: nothing is opened and nothing leaves the machine.
// Headless Edge only, no pointer lock (?nolock=1, from watchedPage).
//
//   node tests/e2e_report_button.js [--web build/web/bliss] [--no-publish]
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const FORM = 'https://github.com/Forasp/Manuscript-Mastery/issues/new?template=bug_report.yml&';

(async () => {
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '?details=1', '', r);
    await page.evaluate(() => { window.__opened = []; window.open = (u, t) => { window.__opened.push([u, t]); return {}; }; });
    await page.waitForFunction(() => typeof BlissDiag !== 'undefined' && BlissDiag.shown === 'details', null, { timeout: 240000 });
    const buttons = await page.evaluate(() => [...document.querySelectorAll('#bliss-diag button')].map(b => [b.dataset.action, b.textContent]));
    const rep = buttons.find(b => b[0] === 'report');
    if (rep && rep[1] === 'Report on GitHub' && buttons.some(b => b[0] === 'copy')) r.ok('the details card: ' + buttons.map(b => b[1]).join(', '));
    else r.fail('the details card\'s buttons: ' + JSON.stringify(buttons));
    await page.click('#bliss-diag button[data-action="report"]');
    const opened = await page.evaluate(() => window.__opened);
    const url = opened.length === 1 ? opened[0][0] : '';
    if (url.startsWith(FORM)) r.ok('it opens the bug form: ' + url.slice(0, 90));
    else r.fail('what it opened: ' + JSON.stringify(opened).slice(0, 300));
    const m = /[?&]details=([^&]*)/.exec(url), d = m ? decodeURIComponent(m[1]) : '';
    if (d.startsWith('Game: ') && /\nBuild: /.test(d) && /Log \(newest \d+ of \d+ lines\)/.test(d)) r.ok(`the report in it (${url.length} characters)`);
    else r.fail('its details: ' + d.slice(0, 300));
    if (url.length <= 6000 && !/[?&]title=/.test(url)) r.ok('under the URL budget, no title for ?details=1');
    else r.fail(`${url.length} characters, title ${/[?&]title=/.test(url)}`);
    const said = await page.evaluate(() => (document.querySelector('#bliss-diag .copied') || {}).textContent || '');
    if (/new tab/.test(said)) r.ok('it says so: ' + said); else r.fail('what it said: ' + said);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'REPORT BUTTON: PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
