#!/usr/bin/env node
// EXPORT A PROJECT AS A STATIC BUNDLE (2026-11-28; docs/shipping.md).
//
// The output is a directory (and, with --zip, a zip of it) that plays the project from any
// static web host, with no server API: open index.html. It carries
//   * the engine: the web build's bliss.js / bliss.wasm and the shell scripts;
//   * the project, published: its scenes (.bsb), the meshes they name (the project's and the
//     shared library's), its materials and their maps, its fonts, its audio clips, its sprites;
//   * the page: the build's game.html as index.html, with the project's title and icon.
//
// FEW FILES. Static hosts often cap or slow down large file counts and differ in how they
// serve compressed files. So everything the page fetch()es goes into a few PACKS (data/<hash>.pack,
// --pack-mb each) listed in data/dir-<hash>.json, and shell/static_fetch.js, loaded first, answers the
// page's fetches from them: by Range request where the host supports it, else whole packs.
// A member is stored gzipped when that saves 10% or more (the page decompresses it), so the
// bundle never depends on the host's Content-Encoding. Sprites stay plain files (the shells
// draw them through <img>). Boot-critical members (the wasm, the index, the start scene, the
// fonts) go in the first pack, so a host without Range still boots after one pack.
//
// NAMED BY CONTENT (2026-12-15; docs/shipping.md ▸ A page open across a release): a pack's name is a hash of its
// bytes, and the directory's of its own, so a page still open on an older build can never read a newer one's.
//
// It never touches the project: scenes are compiled into the bundle only (publish writeBack
// false). Nothing is uploaded anywhere.
//
// Usage:
//   node tools/export_static.js --project <name> --engine-dir <web build dir> --out <dir>
//        [--zip <file.zip>] [--pack-mb 24] [--layout packs|files] [--no-gzip]
//        [--report <file.json>]
//   --engine-dir: the NON-single-file web build that has the game compiled in (bliss.js,
//     bliss.wasm, game.html, the shell scripts). A game repository's own build/web/bliss.
//   --layout files: plain files instead of packs (no gzip): for a host without a file cap, or
//     to look inside.
// project.json "export" (all optional): { "title": "...", "icon": "<path in the project, .png
//   or .svg, or a data: URI>", "entry": "index.html", "signal_url": "<co-op signaling URL>",
//   "pack_mb": 24, "pack_salt": "", "cache_mb": 96, "first_load": "<path in the project>.json",
//   "first_load_early": ["audio/title.ogg", ...], "first_load_also": ["audio/step_01.ogg", ...] }. Title falls back to project.json "title", then the project name.
// THE HOST'S PER-FILE CAP (2026-12-14): the export fails when any file it wrote is 25 MiB or more
// (tools/check_file_cap.js; Cloudflare's static assets refuse such a file). So the default pack is
// 24 MB (it was 32, itself past the cap), and a member bigger than a pack, which gets a pack to itself,
// is caught here rather than at the host.
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const zlib = require('zlib');

const REPO = path.join(__dirname, '..');
const RUNTIME = ['bliss.js', 'bliss.wasm', 'rhi_webgpu.js', 'rhi_lighting.js', 'bliss_net.js', 'bliss_audio.js', 'bliss_diag.js', 'bliss_downloads.js'];
const MARKER = '.bliss-export';
const GZIP_EXTS = new Set(['.wasm', '.bsb', '.bmesh', '.json', '.bmat', '.ttf', '.otf', '.wav', '.txt', '.svg', '.glb', '.bin', '.bdp']);
// a game's DATA PACK beside the wasm, when its build ships one (docs/shipping.md ▸ The data pack):
// a boot member (the page fetches it before bliss_init), gzipped like the wasm
const DATA_PACK = 'game_data.bdp';
const TYPES = {
  '.wasm': 'application/wasm', '.json': 'application/json', '.png': 'image/png', '.webp': 'image/webp', '.avif': 'image/avif',
  '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg', '.svg': 'image/svg+xml', '.ogg': 'audio/ogg',
  '.mp3': 'audio/mpeg', '.wav': 'audio/wav', '.ttf': 'font/ttf', '.otf': 'font/otf', '.woff': 'font/woff',
  '.woff2': 'font/woff2',
};

const sha = (...parts) => { const h = require('crypto').createHash('sha256'); for (const p of parts) h.update(p); return h.digest('hex').slice(0, 20); };

const walk = (dir, out = [], rel = '') => {
  for (const e of fs.readdirSync(path.join(dir, rel), { withFileTypes: true })) {
    const r = rel ? rel + '/' + e.name : e.name;
    if (e.isDirectory()) walk(dir, out, r); else out.push(r);
  }
  return out;
};
const MB = n => (n / 1048576).toFixed(n < 10485760 ? 2 : 1) + ' MB';
const htmlEscape = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));

// THE FIRST LOAD'S FILES, IN ORDER (project.json export.first_load and first_load_also; docs/shipping.md > Packs and the
// first load). list: what a recorded boot read; also: what the first minute plays that a boot with nobody at the keys
// does not. A SOUND WITH NUMBERED TAKES (name_01.ogg, name_02.ogg) is played by a random pick, so a recording has only
// the takes it happened to hear: one take of a set brings the whole set. What was added goes last, so the recorded
// files keep the order they were read in. have: the Set of files this export holds.
const TAKE = /^(.*_)\d+(\.(?:ogg|mp3|wav|m4a|flac))$/i;
function firstLoadFiles(list, also, have) {
  const takes = new Map();
  for (const f of [...have].sort()) {
    const m = TAKE.exec(f);
    if (m) { const k = m[1] + '*' + m[2]; if (!takes.has(k)) takes.set(k, []); takes.get(k).push(f); }
  }
  const files = new Set(list.filter(f => have.has(f))), recorded = files.size;
  for (const f of [...files, ...also.filter(f => have.has(f))]) {
    files.add(f);
    const m = TAKE.exec(f);
    if (m) for (const s of takes.get(m[1] + '*' + m[2])) files.add(s);
  }
  return { files: [...files], added: files.size - recorded, gone: list.filter(f => !have.has(f)), alsoGone: also.filter(f => !have.has(f)) };
}

function category(rel) {
  if (RUNTIME.includes(rel) || rel === 'static_fetch.js' || rel.endsWith('.html') || rel.startsWith('icon.')) return 'engine and page';
  if (rel === DATA_PACK) return 'game data';
  if (rel.startsWith('sprites/')) return 'sprites';
  if (rel.startsWith('audio/')) return 'audio';
  if (rel.startsWith('published/fonts/')) return 'fonts';
  if (/\.bsb$/.test(rel) || rel === 'published/index.json') return 'scenes';
  if (/\.bmesh$/.test(rel)) return 'meshes';
  if (/\.bmat$/.test(rel)) return 'materials';
  if (rel.startsWith('published/assets/')) return 'textures';
  return 'other';
}

// THE ZIP: deflate what deflates, store the rest (packs, images, audio). Node's zlib only.
const crcTable = (() => { const t = new Uint32Array(256); for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } return t; })();
const crc32 = buf => { if (zlib.crc32) return zlib.crc32(buf) >>> 0; let c = 0xFFFFFFFF; for (let i = 0; i < buf.length; i++) c = crcTable[(c ^ buf[i]) & 0xFF] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; };
function writeZip(srcDir, files, outFile) {
  const fd = fs.openSync(outFile, 'w');
  let off = 0;
  const central = [];
  const put = b => { fs.writeSync(fd, b); off += b.length; };
  for (const rel of files) {
    const data = fs.readFileSync(path.join(srcDir, rel));
    if (data.length >= 0xFFFFFFFF) throw new Error(rel + ': too large for a zip without zip64');
    const deflate = /\.(html|js|json|txt|svg)$/i.test(rel);
    const body = deflate ? zlib.deflateRawSync(data, { level: 9 }) : data;
    const method = deflate ? 8 : 0;
    const name = Buffer.from(rel, 'utf8');
    const crc = crc32(data);
    const h = Buffer.alloc(30);
    h.writeUInt32LE(0x04034b50, 0); h.writeUInt16LE(20, 4); h.writeUInt16LE(0x0800, 6);   // UTF-8 names
    h.writeUInt16LE(method, 8); h.writeUInt32LE(0, 10); h.writeUInt32LE(crc, 14);
    h.writeUInt32LE(body.length, 18); h.writeUInt32LE(data.length, 22); h.writeUInt16LE(name.length, 26);
    const at = off;
    put(h); put(name); put(body);
    const c = Buffer.alloc(46);
    c.writeUInt32LE(0x02014b50, 0); c.writeUInt16LE(20, 4); c.writeUInt16LE(20, 6); c.writeUInt16LE(0x0800, 8);
    c.writeUInt16LE(method, 10); c.writeUInt32LE(0, 12); c.writeUInt32LE(crc, 16);
    c.writeUInt32LE(body.length, 20); c.writeUInt32LE(data.length, 24); c.writeUInt16LE(name.length, 28);
    c.writeUInt32LE(at, 42);
    central.push(Buffer.concat([c, name]));
  }
  const cstart = off;
  for (const c of central) put(c);
  const e = Buffer.alloc(22);
  e.writeUInt32LE(0x06054b50, 0); e.writeUInt16LE(files.length, 8); e.writeUInt16LE(files.length, 10);
  e.writeUInt32LE(off - cstart, 12); e.writeUInt32LE(cstart, 16);
  put(e);
  fs.closeSync(fd);
  return off;
}

// THE BUILD'S NAME in a player's report: the engine's and the project's commits (when they are git
// checkouts; "unknown" when not) and the export time. Nothing about the machine that made it.
function gitShort(dir) {
  try {
    return require('child_process').execFileSync('git', ['-C', dir, 'rev-parse', '--short', 'HEAD'],
      { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim() || 'unknown';
  } catch (e) { return 'unknown'; }
}
let _stamp = null;
function buildStamp() { return _stamp; }

async function exportStatic({ project, engineDir, out, zip = null, packMb = null, layout = 'packs',
                              gzip = true, report = null, log = console.log } = {}) {
  if (!project || !engineDir || !out) throw new Error('export: --project, --engine-dir and --out are needed');
  const eng = path.resolve(engineDir);
  for (const f of [...RUNTIME, 'game.html'])
    if (!fs.existsSync(path.join(eng, f))) throw new Error(`export: ${f} is not in ${eng} (a non-single-file web build?)`);
  const { projectDir } = require('./scene_api.js');
  const base = projectDir(project);
  const pj = JSON.parse(fs.readFileSync(path.join(base, 'project.json'), 'utf8'));
  const ex = pj.export || {};
  const title = String(ex.title || pj.title || pj.name || project);
  const entry = String(ex.entry || 'index.html');
  if (!/^[A-Za-z0-9_.-]+\.html$/.test(entry)) throw new Error(`export: entry "${entry}" must be a plain .html name`);
  // THE BROWSER GATE (2026-12-14; shell/gate.html, docs/shipping.md > The browser gate): project.json "export":
  // { "gate": true | { "play": "play.html", "font": "<project path>", "font_family": "...", "theme": {...} } }.
  // The entry is then the gate, which checks this browser can run the engine before anything heavy is
  // fetched and goes on to the game page (gate.play) or shows the supported-browsers splash.
  const gate = ex.gate ? (typeof ex.gate === 'object' ? ex.gate : {}) : null;
  const playPage = gate ? String(gate.play || 'play.html') : entry;
  if (gate && (!/^[A-Za-z0-9_.-]+\.html$/.test(playPage) || playPage === entry))
    throw new Error(`export: gate.play "${playPage}" must be a plain .html name other than the entry`);
  const packBytes = Math.max(1, +(packMb || ex.pack_mb || 24)) * 1048576;
  _stamp = { project: String(pj.name || project), project_commit: gitShort(base), engine_commit: gitShort(REPO),
             exported: new Date().toISOString().slice(0, 16) + 'Z' };

  // the output directory: made fresh; one that holds anything else is refused, not emptied
  const outDir = path.resolve(out);
  if (fs.existsSync(outDir)) {
    const items = fs.readdirSync(outDir);
    if (items.length && !items.includes(MARKER)) throw new Error(`export: ${outDir} is not empty and is not an earlier export; refusing to clear it`);
    fs.rmSync(outDir, { recursive: true, force: true });
  }
  fs.mkdirSync(outDir, { recursive: true });
  const stage = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-export-'));
  try {
    // 1. PUBLISH into the stage (never back into the project)
    const { publish } = require('./publish_project.js');
    // ...and, scene by scene, which room uses which asset and which rooms a portal joins, so the
    // packs can be laid out room by room (an engine without these exports packs by type, as before)
    const sceneRooms = [];
    const onScene = (M, id) => {
      if (!M._bliss_render_asset_regions) return;
      const str = i => M.UTF8ToString(M._bliss_table_str(i));
      const nameOf = e => M.UTF8ToString(M._bliss_object_name(e));
      const uses = [], links = [], ids = new Set();
      let p = M._bliss_render_asset_regions() >> 2;
      for (let k = 0, n = M.HEAP32[p]; k < n; k++) {
        const room = M.HEAP32[p + 3 + 3 * k];
        uses.push({ name: str(M.HEAP32[p + 1 + 3 * k]), kind: M.HEAP32[p + 2 + 3 * k], room });
        if (room >= 0) ids.add(room);
      }
      p = M._bliss_render_region_links() >> 2;
      for (let k = 0, n = M.HEAP32[p]; k < n; k++) {
        const a = M.HEAP32[p + 1 + 2 * k], c = M.HEAP32[p + 2 + 2 * k];
        links.push([a, c]); ids.add(a); ids.add(c);
      }
      // every Region (rooms no asset names still have a place in the order), where it is, and
      // whether it wakes at the scene's start
      const T = M.ccall('bliss_comp_find', 'number', ['string'], ['Region']);
      if (T >= 0) for (let i = 0, n = M._bliss_comp_count(T); i < n; i++) ids.add(M._bliss_comp_instance_entity(T, i));
      const names = new Map(), awake = new Set(), at = new Map();
      for (const r of ids) {
        names.set(r, nameOf(r));
        at.set(r, [0, 1, 2].map(a => M._bliss_object_get_pos_milli(r, a) / 1000));
        if (M._bliss_render_region_will_wake(r)) awake.add(r);
      }
      sceneRooms.push({ id, uses, links, names, awake, at });
    };
    const pub = await publish({ project, out: path.join(stage, 'published'), engine: path.join(eng, 'bliss.js'),
                                spritesOut: path.join(stage, 'sprites'), writeBack: false, onScene });
    const idx = pub.index;
    // 2. THE SHARED LIBRARY's meshes the index names travel too (the dev server serves them
    //    from /api/assets; a static host has no API), so the index lists every mesh as local
    const assetsDir = path.join(stage, 'published', 'assets');
    fs.mkdirSync(assetsDir, { recursive: true });
    const owned = new Set(idx.project_assets || []);
    for (const id of idx.assets || []) {
      if (owned.has(id)) continue;
      const src = path.join(REPO, 'assets', id + '.bmesh');
      if (fs.existsSync(src)) fs.copyFileSync(src, path.join(assetsDir, id + '.bmesh'));
    }
    idx.project_assets = [...(idx.assets || [])];
    fs.writeFileSync(path.join(stage, 'published', 'index.json'), JSON.stringify(idx) + '\n');
    // ...and the sprites the BUILD serves: CMake stages the library's and any
    // BLISS_EXTRA_SPRITE_DIRS a game adds into <build>/sprites. The project's own (publish staged
    // them) win by name. Export from a game's own build: a shared dev build's sprites/ also holds
    // whatever other projects were published into it. Publish already staged the clips the index
    // names, the library's included.
    for (const src of [path.join(eng, 'sprites'), path.join(REPO, 'assets', 'sprites')]) {
      if (!fs.existsSync(src)) continue;
      fs.mkdirSync(path.join(stage, 'sprites'), { recursive: true });
      for (const f of fs.readdirSync(src)) {
        const d = path.join(stage, 'sprites', f);
        if (/\.(png|webp)$/i.test(f) && !fs.existsSync(d)) fs.copyFileSync(path.join(src, f), d);
      }
    }
    // 3. THE RUNTIME
    // THE PUBLIC RUNTIME (CMake BLISS_PUBLIC; docs/shipping.md > The public build): when the build made
    // one (<engine-dir>/public/bliss.js + .wasm, without the state-writing exports), it is what ships;
    // the publish above ran on the full engine beside it, which the node tools need
    const pubRt = path.join(eng, 'public');
    const fromPublic = f => (f === 'bliss.js' || f === 'bliss.wasm') && fs.existsSync(path.join(pubRt, 'bliss.wasm')) &&
                            fs.existsSync(path.join(pubRt, 'bliss.js'));
    for (const f of RUNTIME) fs.copyFileSync(path.join(fromPublic(f) ? pubRt : eng, f), path.join(stage, f));
    if (fromPublic('bliss.wasm')) {
      const { check } = require('./check_public_exports.js');
      const { problems } = check(path.join(stage, 'bliss.wasm'));
      if (problems.length) throw new Error('export: public/bliss.wasm is not a public runtime: ' + problems.join('; '));
      log('  the public runtime ships (public/bliss.js, public/bliss.wasm): no state-writing exports');
    }
    if (fs.existsSync(path.join(eng, DATA_PACK))) fs.copyFileSync(path.join(eng, DATA_PACK), path.join(stage, DATA_PACK));
    // the build's copy (a shipping build's is minified), else the engine's source
    fs.copyFileSync(fs.existsSync(path.join(eng, 'static_fetch.js')) ? path.join(eng, 'static_fetch.js') : path.join(REPO, 'shell', 'static_fetch.js'),
                    path.join(stage, 'static_fetch.js'));
    // the icon: a file in the project (copied beside the page) or a data: URI
    let iconHref = '';
    const icon = ex.icon || pj.icon || '';
    if (typeof icon === 'string' && icon.startsWith('data:image/')) iconHref = icon;
    else if (typeof icon === 'string' && icon) {
      const p = path.resolve(base, icon);
      if (p.startsWith(path.resolve(base) + path.sep) && fs.existsSync(p) && /\.(png|svg|ico|webp)$/i.test(p)) {
        iconHref = 'icon' + path.extname(p).toLowerCase();
        fs.copyFileSync(p, path.join(stage, iconHref));
      } else log(`warning: export icon ${icon} not found inside the project (or not .png/.svg/.ico/.webp); none used`);
    }

    // the gate's display font: a plain file beside the pages, fetched only when the splash shows
    let gateFont = '';
    if (gate && gate.font) {
      const p = path.resolve(base, String(gate.font));
      const lfs = fs.existsSync(p) && fs.readFileSync(p).subarray(0, 40).toString('latin1').startsWith('version https://git-lfs');
      if (lfs) log(`warning: export gate font ${gate.font} is a Git LFS pointer (git lfs pull); Georgia used`);
      else if (p.startsWith(path.resolve(base) + path.sep) && fs.existsSync(p) && /\.(ttf|otf|woff2?)$/i.test(p)) {
        gateFont = 'gate/display' + path.extname(p).toLowerCase();
        fs.mkdirSync(path.join(stage, 'gate'), { recursive: true });
        fs.copyFileSync(p, path.join(stage, gateFont));
      } else log(`warning: export gate font ${gate.font} not found inside the project (or not a font file); Georgia used`);
    }

    // 4. PACK (or lay out plain)
    const all = walk(stage);
    const plain = new Set(['static_fetch.js', ...RUNTIME.filter(f => f.endsWith('.js'))]);
    if (iconHref && !iconHref.startsWith('data:')) plain.add(iconHref);
    if (gateFont) plain.add(gateFont);
    const packable = layout === 'packs' ? all.filter(r => !plain.has(r) && !r.startsWith('sprites/')) : [];
    const startBsb = 'published/' + idx.start + '.bsb';
    // (an "after_boot" font is fetched once the first frame is up: not in the boot pack, so it adds nothing before it)
    const lateFonts = new Set((idx.fonts || []).filter(f => f && f.after_boot && f.file).map(f => 'published/fonts/' + f.file));
    const bootFile = r => r === 'bliss.wasm' || r === DATA_PACK || r === 'published/index.json' || r === startBsb ||
                          (r.startsWith('published/fonts/') && !lateFonts.has(r));
    // ROOM BY ROOM (2026-11-28): each file goes with the nearest room that uses it, counted in
    // portals from the start scene's awake rooms (what is under no room counts as distance 0), so
    // the files a room needs sit together and a host's Range read fetches one room at a time
    // (the directory's "rooms": a room's spans; shell/static_fetch.js ▸ prefetch). Other scenes'
    // rooms come after the start scene's; files no scene names, last, by type.
    const staged = new Set(packable);
    // every material's base map, from every .bmat there is: the materials a .bmat's regions draw with are named by no scene
    const baseMaps = new Set();
    for (const bm of staged) if (bm.endsWith('.bmat')) {
      let def = {};
      try { def = JSON.parse(fs.readFileSync(path.join(stage, bm), 'utf8')); } catch (e) { def = {}; }
      for (const f of [def.base_map, ...(Array.isArray(def.base_maps) ? def.base_maps : [])])
        if (typeof f === 'string' && f) baseMaps.add('published/assets/' + f);
    }
    const filesOf = (name, kind) => {
      if (kind === 1) return [`published/assets/${name}.bmesh`, ...[...staged].filter(r => r.startsWith(`published/assets/${name}_LOD`) && r.endsWith('.bmesh'))];
      if (kind === 2) return idx.audio && idx.audio[name] ? ['audio/' + idx.audio[name]] : [];
      const bm = `published/assets/${name}.bmat`;
      if (!staged.has(bm)) return [];
      let def = {};
      try { def = JSON.parse(fs.readFileSync(path.join(stage, bm), 'utf8')); } catch (e) { def = {}; }
      const maps = ['base_map', 'normal_map', 'orm_map', 'emissive_map'].map(k => def[k])
        .concat(...['base_maps', 'normal_maps', 'orm_maps', 'emissive_maps'].map(k => Array.isArray(def[k]) ? def[k] : []))
        .concat(def.wear && typeof def.wear.map === 'string' ? [def.wear.map] : []);   // the wear mask (docs/lighting.md ▸ Wear)
      return [bm, ...maps.filter(f => typeof f === 'string' && f).map(f => 'published/assets/' + f)];
    };
    const home = new Map();                           // file -> { order, room }
    const roomOrder = [];                             // [order, room name]
    sceneRooms.sort((a, c) => (a.id === idx.start ? -1 : c.id === idx.start ? 1 : 0));
    sceneRooms.forEach((sc, si) => {
      const dist = new Map();
      const q = [...sc.awake];
      for (const r of q) dist.set(r, 0);
      for (let i = 0; i < q.length; i++)
        for (const [a, c] of sc.links)
          for (const [x, y] of [[a, c], [c, a]])
            if (x === q[i] && !dist.has(y)) { dist.set(y, dist.get(x) + 1); q.push(y); }
      const orderOf = r => si * 1000 + (r < 0 ? 0 : dist.has(r) ? Math.min(dist.get(r), 900) : 900);
      // ...and, among rooms as many portals away (or where a game joins its rooms by its own doors
      // and the scene has no Portal), the nearest in space to an awake room first
      const starts = [...sc.awake].map(r => sc.at.get(r)).filter(Boolean);
      const near = r => {
        const p = sc.at.get(r);
        if (r < 0 || !p || !starts.length) return 0;
        return Math.round(Math.min(...starts.map(s => Math.hypot(p[0] - s[0], p[1] - s[1], p[2] - s[2]))));
      };
      for (const r of sc.names.keys()) roomOrder.push([orderOf(r), near(r), sc.names.get(r)]);
      for (const u of sc.uses) {
        const order = orderOf(u.room), space = near(u.room), room = u.room >= 0 ? sc.names.get(u.room) : '';
        for (const f of filesOf(u.name, u.kind)) {
          if (!staged.has(f) || bootFile(f)) continue;
          const had = home.get(f);
          if (!had || order < had.order || (order === had.order && space < had.space)) home.set(f, { order, space, room });
        }
      }
      const bsb = 'published/' + sc.id + '.bsb';
      if (bsb !== startBsb && staged.has(bsb)) home.set(bsb, { order: si * 1000 - 1, space: 0, room: '' });
    });
    // BASE MAPS BEFORE THE OTHERS (2026-12-16): without its base map a thing draws as a plain pale shape, without its normal
    // or orm map only a little flatter. late: what a room can be shown without, in packs of its own, so the packs a room
    // is first drawn from hold nothing else
    const typeTier = r => /\.(bsb|bmat|bmesh)$/.test(r) ? 1 : r.startsWith('audio/') ? 4 : baseMaps.has(r) ? 2 : 3;
    const late = r => typeTier(r) > 2;
    // within a room too: its meshes and materials first (the first frame waits for them), then its
    // textures, then its clips (2026-11-28: by path alone, a room's audio/ came before its
    // published/assets/, and one start room's 30 MB of clips stood in front of its meshes)
    // THE FIRST LOAD TOGETHER (2026-12-14, docs/shipping.md > Packs and the first load). A host that ignores Range
    // serves whole packs, so a first load cost every pack that held ONE of its files: 145 MB for 73 MB read. The
    // files a first load reads (project.json export.first_load: a list tests/static_boot.js records from a real
    // boot) get the packs after the boot pack, by FIRST_ORDER and within it in the order they were read; every room's
    // other files start a pack of their own. A listed file that is gone is counted and named; one not listed still loads, from its
    // room's pack. Without a list: as before, but room by room.
    const firstAt = new Map();
    // FIRST_ORDER: 0 export.first_load_early (a title's music); 1 meshes and materials; 2 base maps; 3 first_load_also's
    // sounds, and any other kind of file; then, in packs of their own, 4 the other maps; 5 the other sounds
    const soon = new Map();                           // file -> 0 or 3, by the project's two lists
    const firstTier = r => soon.has(r) ? soon.get(r) : r.startsWith('audio/') ? 5 : !/\.(bsb|bmat|bmesh|png|jpe?g|webp)$/i.test(r) ? 3
      : typeTier(r) === 3 ? 4 : typeTier(r);
    if (ex.first_load) {
      const p = path.resolve(base, String(ex.first_load));
      let list = [];
      try { list = JSON.parse(fs.readFileSync(p, 'utf8')).files || []; }
      catch (e) { log(`warning: export first_load ${ex.first_load} cannot be read (${e.message}): no first-load packs`); }
      const also = list.length && Array.isArray(ex.first_load_also) ? ex.first_load_also.map(String) : [];
      const early = list.length && Array.isArray(ex.first_load_early) ? ex.first_load_early.map(String) : [];
      const { files: first, added, gone, alsoGone } = firstLoadFiles(list, [...early, ...also], staged);
      for (const f of firstLoadFiles([], also, staged).files) soon.set(f, 3);
      for (const f of early) soon.set(f, 0);
      for (const f of first) if (!bootFile(f)) firstAt.set(f, firstAt.size);
      if (alsoGone.length) log(`warning: export first_load_early or first_load_also names ${alsoGone.length} file(s) this export does not have: ${alsoGone.join(', ')}`);
      log(`  first load: ${list.length} files listed, ${added} added (other takes of their sounds, and first_load_also), ${gone.length} no longer exist` + (gone.length ? ` (${gone.slice(0, 5).join(', ')}${gone.length > 5 ? ', ...' : ''})` : ''));
      if (list.length && gone.length > list.length * 0.1)
        log(`warning: ${Math.round(gone.length / list.length * 100)} % of the first-load list no longer exists: record it again (docs/shipping.md > Packs and the first load)`);
    }
    // A ROOM'S BIG THINGS FIRST (2026-12-18): within a room, its meshes by reach (the index's mesh_info), the largest first,
    // after its scenes and materials, so its first pack holds what fills the view and the loose small bodies come last
    const meshInfo = idx.mesh_info || {};
    const within = r => {
      const m = /^published\/assets\/(.+)\.bmesh$/.exec(r), info = m && meshInfo[m[1]];
      return info ? '1' + String(9999999 - Math.min(9999999, Math.round(info[1] * 1000))).padStart(7, '0') + r : '0' + r;
    };
    const key = r => bootFile(r) ? [0, 0, 0, '', 0, r] : firstAt.has(r) ? [1, firstTier(r), firstAt.get(r), '', 0, r]
      : home.has(r) ? [2, home.get(r).order, home.get(r).space, home.get(r).room, typeTier(r), within(r)]
      : [3, typeTier(r), 0, '', 0, r];
    // what a pack may hold: the boot files, the first load, one room's files, or the rest
    const section = r => { const k = key(r); return k[0] === 2 ? (late(r) ? '2 late ' : '2 ') + k[3] : k[0] === 1 ? (k[1] > 3 ? '1 late' : '1') : String(k[0]); };
    const cmp = (x, y) => { for (let i = 0; i < 6; i++) if (x[i] !== y[i]) return x[i] < y[i] ? -1 : 1; return 0; };
    packable.sort((a, c) => cmp(key(a), key(c)));
    const files = {};
    const packs = [], sizes = [];
    const rows = [];                                  // the report: one row per shipped member/file
    let cur = null, firstPacks = 0;                   // the packs of the boot files and the first load: 0..firstPacks-1
    fs.mkdirSync(path.join(outDir, 'data'), { recursive: true });
    // THE SALT (project.json export.pack_salt): a few bytes after a pack's last member, which no member lists. They
    // change every pack's bytes, and so its name, for a host that keeps files by content and holds a bad copy of one
    const salt = ex.pack_salt ? Buffer.from('\nbliss pack salt: ' + ex.pack_salt + '\n') : null;
    const flush = () => {
      if (!cur) return;
      if (salt) { fs.writeSync(cur.fd, salt); cur.hash.update(salt); cur.size += salt.length; }
      fs.closeSync(cur.fd);
      const name = `data/${cur.hash.digest('hex').slice(0, 20)}.pack`;
      fs.renameSync(cur.tmp, path.join(outDir, name));
      packs[cur.n] = name; sizes[cur.n] = cur.size;
      cur = null;
    };
    for (const r of packable) {
      const raw = fs.readFileSync(path.join(stage, r));
      let body = raw, gz = 0;
      if (gzip && GZIP_EXTS.has(path.extname(r).toLowerCase()) && raw.length > 512) {
        const z = zlib.gzipSync(raw, { level: 9 });
        if (z.length <= raw.length * 0.9) { body = z; gz = 1; }
      }
      // a new pack when this one is full (a member bigger than a pack gets one to itself), and for
      // each section: the boot files alone, the first load, then each room
      const sec = section(r);
      if (!cur || cur.sec !== sec || (cur.size > 0 && cur.size + body.length > packBytes)) {
        flush();
        const tmp = path.join(outDir, 'data', `${packs.length}.writing`);
        packs.push(tmp);                                // its name comes with its last byte (flush)
        cur = { fd: fs.openSync(tmp, 'w'), tmp, hash: require('crypto').createHash('sha256'), size: 0, n: packs.length - 1, sec };
      }
      if (sec === '0' || sec === '1' || sec === '1 late') firstPacks = packs.length;
      fs.writeSync(cur.fd, body);
      cur.hash.update(body);
      files[r] = [cur.n, cur.size, body.length, gz, TYPES[path.extname(r).toLowerCase()] || 'application/octet-stream'];
      cur.size += body.length;
      rows.push({ rel: r, raw: raw.length, shipped: body.length, gz });
    }
    flush();
    // the plain files
    for (const r of all) {
      if (layout === 'packs' && !plain.has(r) && !r.startsWith('sprites/')) continue;
      fs.mkdirSync(path.dirname(path.join(outDir, r)), { recursive: true });
      fs.copyFileSync(path.join(stage, r), path.join(outDir, r));
      const n = fs.statSync(path.join(outDir, r)).size;
      rows.push({ rel: r, raw: n, shipped: n, gz: 0 });
    }
    // every room's spans: its files' places, adjacent ones merged
    const rooms = {};
    for (const [f, h] of home) {
      if (!h.room || !files[f]) continue;
      const [pk, off, len] = files[f];
      (rooms[h.room] || (rooms[h.room] = [])).push([pk, off, len]);
    }
    for (const nm of Object.keys(rooms)) {
      const s = rooms[nm].sort((x, y) => x[0] - y[0] || x[1] - y[1]), out = [];
      for (const e of s) {
        const last = out[out.length - 1];
        if (last && last[0] === e[0] && last[1] + last[2] === e[1]) last[2] += e[2]; else out.push([...e]);
      }
      rooms[nm] = out;
    }
    // (it names its packs, so its own hash is this exact set's)
    const dirJson = JSON.stringify({ version: 3, packs, sizes, files, rooms, ...(firstAt.size ? { first_packs: firstPacks } : {}) });
    const dirName = `data/dir-${sha(dirJson)}.json`;
    if (layout === 'packs') fs.writeFileSync(path.join(outDir, dirName), dirJson);
    // what boot reads: the boot files and what the start rooms (distance 0) use
    const bootBytes = Object.entries(files).reduce((s, [f, m]) => s + (bootFile(f) || (home.has(f) && home.get(f).order === 0) ? m[2] : 0), 0);
    const roomSizes = Object.entries(rooms).map(([nm, sp]) => [nm, sp.reduce((s, x) => s + x[2], 0)]).sort((x, y) => y[1] - x[1]);
    // THE START ROOMS, named in the page: static_fetch.js reads their blocks as the page loads, while
    // the wasm compiles and the engine starts, rather than once the start scene is built (docs/shipping.md ▸ Boot)
    const bootRooms = [...new Set([...home.values()].filter(h => h.room && h.order === 0 && rooms[h.room]).map(h => h.room))];
    if (layout !== 'packs') fs.rmSync(path.join(outDir, 'data'), { recursive: true, force: true });

    // 5. THE PAGE: the build's game.html, told it is a shipped game and where its files are
    let html = fs.readFileSync(path.join(eng, 'game.html'), 'utf8');
    html = html.replace(/<title>[\s\S]*?<\/title>/, `<title>${htmlEscape(title)}</title>`);
    if (iconHref) html = html.replace(/<link rel="icon"[^>]*>/, `<link rel="icon" href="${htmlEscape(iconHref)}">`);
    const cfg = {
      BLISS_SHIPPED: 1,
      // what "Copy details" names the build as (shell/bliss_diag.js): commits and the export time
      BLISS_BUILD: buildStamp(),
      ...(pj.web ? { BLISS_WEB: pj.web } : {}),
      BLISS_GAME_TITLE: title,
      BLISS_AUDIO_FILES: idx.audio || {},
      ...(layout === 'packs' ? { BLISS_STATIC: { dir: dirName, packs, boot_rooms: bootRooms, ...(ex.cache_mb ? { cache_mb: +ex.cache_mb } : {}) } } : {}),
      ...(ex.signal_url ? { BLISS_SIGNAL_URL: String(ex.signal_url) } : {}),
      // co-op across networks: STUN/TURN for WebRTC (none = players on one LAN; docs/signaling.md)
      ...(Array.isArray(ex.ice_servers) && ex.ice_servers.length ? { BLISS_ICE_SERVERS: ex.ice_servers } : {}),
      // co-op: this build's SOURCE (bliss_build_id.txt, tools/build_id.py), so two exports with
      // the same component schema but different code are told apart at the room code, while a
      // dev build and a shipping build of the same source play together (docs/shipping.md ▸ The
      // build ID). An engine built before the id existed: a hash of its wasm, as before.
      BLISS_BUILD_ID: fs.existsSync(path.join(eng, 'bliss_build_id.txt'))
        ? fs.readFileSync(path.join(eng, 'bliss_build_id.txt'), 'utf8').trim().slice(0, 40)
        : require('crypto').createHash('sha256').update(fs.readFileSync(path.join(eng, 'bliss.wasm'))).digest('hex').slice(0, 12),
    };
    if (gate) cfg.BLISS_GATE_PAGE = entry;                 // WebGPU failing in the game after all: back to the gate
    const head = '<script>\n' + Object.entries(cfg).map(([k, v]) => `window.${k} = ${JSON.stringify(v)};`).join('\n') +
                 '\n</script>\n' + (layout === 'packs' ? '<script src="bliss_downloads.js"></script>\n<script src="static_fetch.js"></script>\n' : '');
    // (the downloads' pool before the pack reader, which wraps its fetch: a member answered from memory takes no slot)
    if (!/<head>/i.test(html)) throw new Error('export: game.html has no <head>');
    html = html.replace(/<head>/i, m => m + '\n' + head);
    fs.writeFileSync(path.join(outDir, playPage), html);
    rows.push({ rel: playPage, raw: Buffer.byteLength(html), shipped: Buffer.byteLength(html), gz: 0 });
    if (gate) {
      const src = fs.existsSync(path.join(eng, 'gate.html')) ? path.join(eng, 'gate.html') : path.join(REPO, 'shell', 'gate.html');
      let g = fs.readFileSync(src, 'utf8');
      g = g.replace(/<title>[\s\S]*?<\/title>/, `<title>${htmlEscape(title)}</title>`);
      if (iconHref) g = g.replace(/<head>/i, m => m + `\n<link rel="icon" href="${htmlEscape(iconHref)}">`);
      const gcfg = { play: playPage, title, build: [_stamp.project, _stamp.project_commit, _stamp.engine_commit].filter(Boolean).join(' '),
                     ...(gateFont ? { font: gateFont, font_family: String(gate.font_family || 'GateDisplay') } : {}),
                     ...(iconHref ? { icon: iconHref } : {}),
                     ...(gate.theme && typeof gate.theme === 'object' ? { theme: gate.theme } : {}) };
      // (JSON in a script: "</" escaped so no value can close the tag)
      g = g.replace(/<head>/i, m => m + `\n<script>window.BLISS_GATE = ${JSON.stringify(gcfg).replace(/<\//g, '<\\/')};</script>`);
      fs.writeFileSync(path.join(outDir, entry), g);
      rows.push({ rel: entry, raw: Buffer.byteLength(g), shipped: Buffer.byteLength(g), gz: 0 });
    }
    fs.writeFileSync(path.join(outDir, MARKER), `exported ${project} ${new Date().toISOString()}\n`);

    // 6. THE REPORT
    const shippedFiles = walk(outDir);
    const total = shippedFiles.reduce((s, r) => s + fs.statSync(path.join(outDir, r)).size, 0);
    const largest = shippedFiles.map(r => ({ rel: r, size: fs.statSync(path.join(outDir, r)).size }))
      .sort((a, b) => b.size - a.size).slice(0, 5);
    const cats = {};
    for (const row of rows) {
      const c = cats[category(row.rel)] || (cats[category(row.rel)] = { files: 0, raw: 0, shipped: 0 });
      c.files++; c.raw += row.raw; c.shipped += row.shipped;
    }
    let zipBytes = null;
    if (zip) {
      const zf = path.resolve(zip);
      fs.mkdirSync(path.dirname(zf), { recursive: true });
      zipBytes = writeZip(outDir, shippedFiles.filter(r => r !== MARKER), zf);
    }
    const nShip = shippedFiles.filter(r => r !== MARKER).length;
    const rep = { project, title, entry, layout, packs: packs.length, ...(layout === 'packs' ? { dir: dirName } : {}), files: nShip, bytes: total,
                  rooms: { count: Object.keys(rooms).length, boot_bytes: bootBytes, largest: roomSizes.slice(0, 5) },
                  zip: zip ? { file: path.resolve(zip), bytes: zipBytes } : null, categories: cats, largest,
                  published: { scenes: idx.scenes, start: idx.start, meshes: (idx.assets || []).length,
                               materials: (idx.materials || []).length, clips: Object.keys(idx.audio || {}).length,
                               fonts: (idx.fonts || []).length } };
    log(`exported ${project} ("${title}") to ${outDir}: ${nShip} files, ${MB(total)}` +
        (layout === 'packs' ? ` (${packs.length} packs)` : '') + (zip ? `; zip ${MB(zipBytes)}` : ''));
    log('  ' + 'what'.padEnd(16) + 'files'.padStart(7) + 'raw'.padStart(12) + 'shipped'.padStart(12));
    for (const [k, c] of Object.entries(cats).sort((a, b) => b[1].shipped - a[1].shipped))
      log('  ' + k.padEnd(16) + String(c.files).padStart(7) + MB(c.raw).padStart(12) + MB(c.shipped).padStart(12));
    log('  largest: ' + largest.map(l => `${l.rel} ${MB(l.size)}`).join(', '));
    if (Object.keys(rooms).length)
      log(`  room by room: ${Object.keys(rooms).length} rooms; boot reads ${MB(bootBytes)} (the boot files and the start rooms); ` +
          'largest rooms: ' + roomSizes.slice(0, 3).map(([nm, s]) => `${nm} ${MB(s)}`).join(', '));
    if (report) fs.writeFileSync(path.resolve(report), JSON.stringify(rep, null, 2) + '\n');
    const { checkFileCap, capReport } = require('./check_file_cap.js');
    const over = checkFileCap(outDir);
    if (over.length) {
      for (const l of capReport(outDir, over)) log(l);
      throw new Error(`${over.length} exported file(s) at or past the host's 25 MiB per-file cap (a smaller --pack-mb, or a smaller member)`);
    }
    return rep;
  } finally {
    fs.rmSync(stage, { recursive: true, force: true });
  }
}

// a bundle's directory file: data/dir-<hash>.json (data/dir.json before 2026-12-15); null when it has none
function bundleDirFile(bundle) {
  const d = path.join(bundle, 'data');
  const f = fs.existsSync(d) ? fs.readdirSync(d).filter(n => /^dir(-[0-9a-f]+)?\.json$/.test(n)) : [];
  return f.length === 1 ? path.join(d, f[0]) : null;
}

module.exports = { exportStatic, writeZip, bundleDirFile, firstLoadFiles };

if (require.main === module) {
  const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
  exportStatic({
    project: arg('project'), engineDir: arg('engine-dir'), out: arg('out'), zip: arg('zip', null),
    packMb: arg('pack-mb', null), layout: arg('layout', 'packs'), gzip: !process.argv.includes('--no-gzip'),
    report: arg('report', null),
  }).then(() => process.exit(0), e => { console.error('export failed: ' + (e && e.message || e)); process.exit(1); });
}
