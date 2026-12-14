// the director's HUD icons (docs/ui/library-hud/hud.html's inline SVGs) rendered to PNGs for the engine UI's image nodes:
// white strokes on transparent, 96 px (the HUD tints them with the accent or the ink). Edge only (no Chromium download):
//   node tools/render_hud_icons.js <icons.json: {name: "<svg ...>"}> <out dir>
'use strict';
const fs = require('fs');
const path = require('path');
require('../tests/lib/no_real_pointer_lock.js');   // no automated Edge ever takes a REAL pointer lock (the user's mouse)
const { chromium } = require('playwright');

(async () => {
  const [src, outDir] = process.argv.slice(2);
  const icons = JSON.parse(fs.readFileSync(src, 'utf8'));
  fs.mkdirSync(outDir, { recursive: true });
  const exe = process.env.BLISS_CHROMIUM;
  if (!exe) throw new Error('BLISS_CHROMIUM (msedge.exe) is not set');
  const browser = await chromium.launch({ executablePath: exe, headless: true });
  const page = await browser.newPage({ viewport: { width: 96, height: 96 }, deviceScaleFactor: 1 });
  for (const [name, svg] of Object.entries(icons)) {
    const s = svg.replace(/stroke="currentColor"/g, 'stroke="#ffffff"').replace(/fill="currentColor"/g, 'fill="#ffffff"')
                 .replace(/<svg /, '<svg width="96" height="96" style="color:#fff;stroke:#fff" ');
    await page.setContent(`<html><body style="margin:0;background:transparent">${s}</body></html>`);
    await page.screenshot({ path: path.join(outDir, `hud_${name}.png`), omitBackground: true, clip: { x: 0, y: 0, width: 96, height: 96 } });
    console.log('rendered', name);
  }
  await browser.close();
})().catch(e => { console.error(e); process.exit(1); });
