// E2E: A PROJECT EXPORTED AS A STATIC BUNDLE BOOTS FROM A PLAIN STATIC HOST (docs/shipping.md).
//
// tools/export_static.js exports a scratch copy of the fixture project from a fixture web build
// (BLISS_EXPORT_ENGINE, default build/web-fx). Then, in Edge, with no dev server involved:
//   * the bundle boots from tools/static_server.js answering Range (members read one by one);
//   * ...and from the same server ignoring Range (whole packs, as some hosts do);
//   * the zip unpacks (a small reader here: every entry inflates to the file it was made from)
//     and the unpacked copy boots too;
//   * no request goes to /api, none fails, the page names the game, and the project's own
//     files are exactly as they were (the export compiles scenes into the bundle only).
// The export's report must count few files.
const fs = require('fs');
const os = require('os');
const path = require('path');
const zlib = require('zlib');
const crypto = require('crypto');
const { cloneProject } = require('./lib/scratch_project.js');
const { exportStatic } = require('../tools/export_static.js');
const { staticBoot } = require('./static_boot.js');

const fail = (msg, cleanup) => { console.error('FAIL: ' + msg); if (cleanup) cleanup(); process.exit(1); };
const ok = msg => console.log('  ok — ' + msg);
const digestTree = dir => {
  const h = crypto.createHash('sha256');
  const walk = rel => {
    for (const e of fs.readdirSync(path.join(dir, rel), { withFileTypes: true }).sort((a, b) => a.name < b.name ? -1 : 1)) {
      const r = rel ? rel + '/' + e.name : e.name;
      if (e.isDirectory()) walk(r); else { h.update(r); h.update(fs.readFileSync(path.join(dir, r))); }
    }
  };
  walk('');
  return h.digest('hex');
};
function unzip(file, dest) {
  const b = fs.readFileSync(file);
  let e = b.length - 22;
  while (e >= 0 && b.readUInt32LE(e) !== 0x06054b50) e--;
  if (e < 0) throw new Error('no end of central directory');
  const n = b.readUInt16LE(e + 10);
  let p = b.readUInt32LE(e + 16);
  const names = [];
  for (let i = 0; i < n; i++) {
    if (b.readUInt32LE(p) !== 0x02014b50) throw new Error('bad central entry ' + i);
    const method = b.readUInt16LE(p + 10), crc = b.readUInt32LE(p + 16), csize = b.readUInt32LE(p + 20);
    const usize = b.readUInt32LE(p + 24), nlen = b.readUInt16LE(p + 28), xlen = b.readUInt16LE(p + 30), clen = b.readUInt16LE(p + 32);
    const local = b.readUInt32LE(p + 42);
    const name = b.toString('utf8', p + 46, p + 46 + nlen);
    p += 46 + nlen + xlen + clen;
    const lnlen = b.readUInt16LE(local + 26), lxlen = b.readUInt16LE(local + 28);
    const body = b.subarray(local + 30 + lnlen + lxlen, local + 30 + lnlen + lxlen + csize);
    const data = method === 8 ? zlib.inflateRawSync(body) : Buffer.from(body);
    if (data.length !== usize || (zlib.crc32 && (zlib.crc32(data) >>> 0) !== crc)) throw new Error('entry ' + name + ' does not match its record');
    fs.mkdirSync(path.dirname(path.join(dest, name)), { recursive: true });
    fs.writeFileSync(path.join(dest, name), data);
    names.push(name);
  }
  return names;
}

(async () => {
  const proj = cloneProject('sample', 'export');
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-e2e-export-'));
  const cleanup = () => { proj.cleanup(); fs.rmSync(tmp, { recursive: true, force: true }); };
  try {
    const engineDir = process.env.BLISS_EXPORT_ENGINE || path.join(__dirname, '..', 'build', 'web-fx');
    // the game-side config a project gives its export
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.export = { title: 'Exported Sample', icon: 'assets/sprites/square.png' };
    if (!fs.existsSync(path.join(proj.dir, pj.export.icon))) {
      fs.mkdirSync(path.join(proj.dir, 'assets', 'sprites'), { recursive: true });
      fs.copyFileSync(path.join(__dirname, '..', 'assets', 'sprites', 'square.png'), path.join(proj.dir, pj.export.icon));
    }
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    const before = digestTree(proj.dir);

    const out = path.join(tmp, 'bundle'), zip = path.join(tmp, 'bundle.zip');
    const rep = await exportStatic({ project: proj.name, engineDir, out, zip, log: () => {} });
    if (rep.files > 40) fail(`the bundle has ${rep.files} files`, cleanup);
    if (!fs.existsSync(path.join(out, 'index.html')) || !fs.existsSync(path.join(out, 'data', 'dir.json'))) fail('no index.html or data/dir.json', cleanup);
    const dir = JSON.parse(fs.readFileSync(path.join(out, 'data', 'dir.json'), 'utf8'));
    for (const want of ['bliss.wasm', 'published/index.json', 'published/' + rep.published.start + '.bsb'])
      if (!dir.files[want]) fail(`${want} is not in a pack`, cleanup);
    if (dir.files['bliss.wasm'][0] !== 0) fail('the wasm is not in the first pack', cleanup);
    if (digestTree(proj.dir) !== before) fail('the export changed the project\'s own files', cleanup);
    ok(`exported "${rep.title}": ${rep.files} files (${rep.packs} packs), ${(rep.bytes / 1048576).toFixed(2)} MB, zip ` +
       `${(rep.zip.bytes / 1048576).toFixed(2)} MB; the project untouched`);

    for (const range of [true, false]) {
      const r = await staticBoot({ dir: out, range, ticks: 40, timeoutS: 90, log: () => {} });
      if (!r.ok) fail(`boot (range ${range}): ${r.problems.join('; ')}`, cleanup);
      if (r.title !== 'Exported Sample') fail(`the page is titled "${r.title}"`, cleanup);
      if (range && !(r.stats && r.stats.ranged > 0)) fail('with Range the packs were not read by range', cleanup);
      if (!range && !(r.stats && r.stats.wholePacks > 0 && r.stats.ranged === 0)) fail('without Range the packs were not read whole', cleanup);
      ok(`boots from a plain static host, range ${range ? 'on' : 'off'}: tick ${r.tick} in ${(r.bootMs / 1000).toFixed(1)} s, ` +
         `${r.requests} requests, none to /api, none failed (${r.stats.ranged} ranged reads, ${r.stats.wholePacks} whole packs)`);
    }
    const unz = path.join(tmp, 'unzipped');
    const names = unzip(zip, unz);
    if (!names.includes('index.html')) fail('the zip has no index.html at its root', cleanup);
    const rz = await staticBoot({ dir: unz, range: false, ticks: 40, timeoutS: 90, log: () => {} });
    if (!rz.ok) fail('the unzipped bundle: ' + rz.problems.join('; '), cleanup);
    ok(`the zip (${names.length} entries, index.html at its root) unpacks byte for byte and boots: tick ${rz.tick}`);
    if (!fs.readFileSync(path.join(out, 'index.html'), 'utf8').includes('href="icon.png"')) fail('the page does not use the project icon', cleanup);
    ok('the page carries the project\'s title and icon');
    console.log('E2E static export (a bundle and its zip boot from a plain static host, range on and off): ALL PASS');
    cleanup();
    process.exit(0);
  } catch (e) {
    fail(e && e.stack || String(e), cleanup);
  }
})();
