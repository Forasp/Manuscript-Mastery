// E2E: POST /api/render produces a real frame under whatever BLISS_CHROMIUM names.
//
// The render door (server/render_runner.js) used to accept a frame only when a WebGL2
// context existed. Microsoft Edge — the only browser on some dev boxes — has WebGPU, and the
// shells prefer it, so every Edge render was refused as "WebGL2 never came up". Now a ready
// WebGPU device counts too, and the server still refuses a frame with no renderer at all.
// This renders a scratch copy of the fixture project's scene and checks: the server says ok
// (which it does only if a renderer came up), the reply is a PNG of the requested size, and
// the frame is not one flat colour (a blank canvas would be).
const { BASE, shotPath } = require('./lib/env.js');
const fs = require('fs');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');
const { chromium } = require('playwright');

(async () => {
  const proj = cloneProject('sample', 'render');
  const fail = m => { console.error('FAIL: ' + m); proj.cleanup(); process.exit(1); };
  // Only for an HTTP request context; no page is opened in this process.
  const b = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const api = (await b.newContext()).request;
  await login(api);
  const r = await api.post(BASE + '/api/render', { data: {
    project: proj.name, width: 1280, height: 720, settle: 2500, encoding: 'base64' } });
  const j = await r.json().catch(() => null);
  if (!r.ok() || !j || !j.png_b64) fail(`render: HTTP ${r.status()} ${JSON.stringify(j).slice(0, 400)}`);
  const png = Buffer.from(j.png_b64, 'base64');
  if (png.readUInt32BE(0) !== 0x89504e47) fail('not a PNG');
  const w = png.readUInt32BE(16), h = png.readUInt32BE(20);
  if (w !== 1280 || h !== 720) fail(`size ${w}x${h}, asked 1280x720 (runner: ${JSON.stringify({ ...j, png_b64: undefined })})`);
  if (j.gl !== true) fail('the runner reports no renderer: ' + j.gl);
  // a flat frame compresses to almost nothing; a scene does not
  if (png.length < 4000) fail(`PNG of ${png.length} bytes: a blank frame`);
  fs.writeFileSync(shotPath('render_edge.png'), png);
  console.log(`  ok — /api/render: ${w}x${h} PNG, ${png.length} bytes, ` +
              `scene "${j.scene}", ${j.objects} objects`);
  console.log('E2E render (BLISS_CHROMIUM): PASS');
  await b.close();
  proj.cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
