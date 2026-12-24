// static_audit.js <published dir> <scene.bscene> [--src dir] [--json out.json]
// A static memory audit of a web build's data, no browser: per room the GPU bytes of its textures (decoded
// RGBA8 with a full mip chain, 4/3), its meshes' vertex/index bytes and their own textures, and its decoded
// audio (float32 PCM, what an AudioBuffer holds); the 20 biggest single assets; and assets published but
// referenced by nothing (scene, materials, index.json, or the game's source when --src is given).
// Sizes are upper bounds: mip residency keeps far materials at lower mips and the budget evicts.
const fs = require('fs'), path = require('path');
const args = process.argv.slice(2);
const opt = k => (args.includes(k) ? args[args.indexOf(k) + 1] : null);
const PUB = args[0], SCENE = args[1];
if (!PUB || !SCENE) { console.error('usage: node static_audit.js <published dir> <scene.bscene> [--src dir] [--json out]'); process.exit(2); }
const A = path.join(PUB, 'assets');
const MB = b => b / 1048576;

// ---- image headers -> [w, h]
function dims(buf) {
  if (buf[0] === 0x89 && buf[1] === 0x50) return [buf.readUInt32BE(16), buf.readUInt32BE(20)];        // PNG IHDR
  if (buf[0] === 0xff && buf[1] === 0xd8) {                                                             // JPEG SOFn
    let i = 2;
    while (i + 9 < buf.length) {
      if (buf[i] !== 0xff) { i++; continue; }
      const m = buf[i + 1];
      if (m >= 0xc0 && m <= 0xcf && m !== 0xc4 && m !== 0xc8 && m !== 0xcc) return [buf.readUInt16BE(i + 7), buf.readUInt16BE(i + 5)];
      if (m === 0xd8 || m === 0x01 || (m >= 0xd0 && m <= 0xd7)) { i += 2; continue; }
      i += 2 + buf.readUInt16BE(i + 2);
    }
    return null;
  }
  if (buf.toString('ascii', 0, 4) === 'RIFF' && buf.toString('ascii', 8, 12) === 'WEBP') {
    const c = buf.toString('ascii', 12, 16);
    if (c === 'VP8X') return [1 + buf.readUIntLE(24, 3), 1 + buf.readUIntLE(27, 3)];
    if (c === 'VP8L') { const b = buf.readUInt32LE(21); return [1 + (b & 0x3fff), 1 + ((b >> 14) & 0x3fff)]; }
    if (c === 'VP8 ') return [buf.readUInt16LE(26) & 0x3fff, buf.readUInt16LE(28) & 0x3fff];
    return null;
  }
  const isp = buf.indexOf('ispe');                                                                      // AVIF/HEIF
  if (buf.toString('ascii', 4, 8) === 'ftyp' && isp > 0) return [buf.readUInt32BE(isp + 8), buf.readUInt32BE(isp + 12)];
  return null;
}
const texBytes = d => (d ? d[0] * d[1] * 4 * 4 / 3 : 0);
const imgCache = new Map();
function image(name) {
  if (imgCache.has(name)) return imgCache.get(name);
  let r = { name, file: 0, dims: null, gpu: 0, missing: false };
  try { const b = fs.readFileSync(path.join(A, name)); r.file = b.length; r.dims = dims(b); r.gpu = texBytes(r.dims); }
  catch (e) { r.missing = true; }
  imgCache.set(name, r); return r;
}

// ---- materials: every map a .bmat names
const MAPK = ['base_map', 'normal_map', 'orm_map', 'emissive_map'], MAPS = ['base_maps', 'normal_maps', 'orm_maps', 'emissive_maps'];
const matCache = new Map();
function material(name) {
  if (matCache.has(name)) return matCache.get(name);
  let r = { name, maps: [], gpu: 0, missing: false };
  try {
    const j = JSON.parse(fs.readFileSync(path.join(A, name + '.bmat'), 'utf8'));
    for (const k of MAPK) if (typeof j[k] === 'string' && j[k]) r.maps.push(j[k]);
    for (const k of MAPS) if (Array.isArray(j[k])) for (const m of j[k]) if (typeof m === 'string' && m) r.maps.push(m);
    if (j.atlas && typeof j.atlas === 'string') r.maps.push(j.atlas);
    if (Array.isArray(j.atlas)) for (const m of j.atlas) if (typeof m === 'string') r.maps.push(m);
    r.maps = [...new Set(r.maps)];
    r.gpu = r.maps.reduce((t, m) => t + image(m).gpu, 0);
  } catch (e) { r.missing = true; }
  matCache.set(name, r); return r;
}

// ---- meshes: BMSH vc*32 + icnt*2 bytes of geometry, then the mesh's own texture
const meshCache = new Map();
function mesh(name) {
  if (meshCache.has(name)) return meshCache.get(name);
  let r = { name, geo: 0, tex: 0, texDims: null, file: 0, missing: false };
  try {
    const b = fs.readFileSync(path.join(A, name + '.bmesh')); r.file = b.length;
    const vc = b.readUInt32LE(8), ic = b.readUInt32LE(12), tl = b.readUInt32LE(16);
    r.geo = vc * 32 + ic * 2;
    if (tl) { const off = 20 + vc * 32 + ic * 2 + (ic % 2 ? 2 : 0); r.texDims = dims(b.subarray(off, off + tl)); r.tex = texBytes(r.texDims); }
  } catch (e) { r.missing = true; }
  meshCache.set(name, r); return r;
}

// ---- audio: Ogg Vorbis/Opus id header + the last page's granule -> float32 PCM bytes
function oggInfo(b) {
  let ch = 0, rate = 0, opus = false;
  const v = b.indexOf('\x01vorbis');
  if (v >= 0) { ch = b[v + 11]; rate = b.readUInt32LE(v + 12); }
  else { const o = b.indexOf('OpusHead'); if (o >= 0) { opus = true; ch = b[o + 9]; rate = 48000; } }
  const last = b.lastIndexOf('OggS');
  let gran = last >= 0 ? Number(b.readBigUInt64LE(last + 6)) : 0;
  if (opus) gran = Math.max(0, gran - b.readUInt16LE(b.indexOf('OpusHead') + 10));
  return { ch, rate, secs: rate ? gran / rate : 0 };
}
function wavInfo(b) {
  const f = b.indexOf('fmt '), d = b.indexOf('data');
  const ch = b.readUInt16LE(f + 10), rate = b.readUInt32LE(f + 12), bits = b.readUInt16LE(f + 22);
  return { ch, rate, secs: b.readUInt32LE(d + 4) / (ch * bits / 8) / rate };
}
const index = JSON.parse(fs.readFileSync(path.join(PUB, 'index.json'), 'utf8'));
const AUD = path.join(PUB, '..', 'audio');
const audCache = new Map();
function clip(name) {
  if (audCache.has(name)) return audCache.get(name);
  const file = (index.audio || {})[name] || name;
  let r = { name, file, bytes: 0, pcm: 0, secs: 0, ch: 0, rate: 0, missing: false };
  try {
    const b = fs.readFileSync(path.join(AUD, file)); r.bytes = b.length;
    const i = file.endsWith('.wav') ? wavInfo(b) : oggInfo(b);
    Object.assign(r, i);
    // decodeAudioData resamples to the context's rate (48 kHz on this machine) and stores float32
    r.pcm = r.secs * 48000 * Math.max(1, r.ch) * 4;
  } catch (e) { r.missing = true; }
  audCache.set(name, r); return r;
}

// ---- the scene: <o> nesting with positions (milli-units; parent scale applied, rotation ignored: rooms
// are 250 m apart, a few metres of rotated offset cannot move a mesh into the wrong room)
const rooms = [], placed = [];
{
  const text = fs.readFileSync(SCENE, 'utf8');
  const stack = [];
  const reO = /<o name="([^"]*)" pos="(-?\d+) (-?\d+) (-?\d+)"[^>]*?scale="(-?\d+)"[^>]*?(\/?)>|<\/o>|<c n="(MeshRenderer|AudioSource|MMRoom|Decal|MMItem)"([^>]*)>/g;
  const at = (s, k) => { const m = new RegExp('\\b' + k + '="([^"]*)"').exec(s); return m ? m[1] : null; };
  let m;
  while ((m = reO.exec(text))) {
    if (m[0] === '</o>') { stack.pop(); continue; }
    if (m[1] !== undefined) {
      const p = stack.length ? stack[stack.length - 1] : { x: 0, y: 0, z: 0, s: 1, name: '' };
      const o = { name: m[1], x: p.x + (+m[2]) * p.s, y: p.y + (+m[3]) * p.s, z: p.z + (+m[4]) * p.s, s: p.s * (+m[5]) / 1000 };
      if (m[6] !== '/') stack.push(o);
      else stack.push(o), stack.pop();
      continue;
    }
    const o = stack[stack.length - 1] || { x: 0, y: 0, z: 0, name: '' };
    const kind = m[7], a = m[8];
    // (a room on its own group: its box's middle authored, centred / centre_x..z, in the same units as its half sizes)
    if (kind === 'MMRoom') { const c = +at(a, 'centred') > 0;
      rooms.push({ id: at(a, 'room_id'), name: o.name.replace(/^Room: /, ''), x: c ? +at(a, 'centre_x') : o.x, y: c ? +at(a, 'centre_y') : o.y, z: c ? +at(a, 'centre_z') : o.z,
                   hx: +at(a, 'half_x'), hy: +at(a, 'half_y'), hz: +at(a, 'half_z') }); }
    else if (kind === 'MeshRenderer') placed.push({ kind, o: o.name, x: o.x, y: o.y, z: o.z, mesh: at(a, 'mesh'), material: at(a, 'material') });
    else if (kind === 'Decal') placed.push({ kind, o: o.name, x: o.x, y: o.y, z: o.z, material: at(a, 'material') });
    else if (kind === 'AudioSource') placed.push({ kind, o: o.name, x: o.x, y: o.y, z: o.z, clip: at(a, 'clip') });
  }
}
const roomOf = p => {
  let best = null, bd = Infinity;
  for (const r of rooms) {
    const dx = Math.max(0, Math.abs(p.x - r.x) - r.hx), dy = Math.max(0, Math.abs(p.y - r.y) - r.hy), dz = Math.max(0, Math.abs(p.z - r.z) - r.hz);
    const d = Math.hypot(dx, dy, dz);
    if (d < bd) { bd = d; best = r; }
  }
  return bd <= 8000 ? best : null;   // within 8 m of a room's box
};

// ---- per room: unique assets (a material or mesh counted once per room), and the whole house
const R = new Map();
const bucket = id => { if (!R.has(id)) R.set(id, { mats: new Set(), meshes: new Set(), clips: new Set(), n: 0 }); return R.get(id); };
const HOUSE = { mats: new Set(), meshes: new Set(), clips: new Set() };
for (const p of placed) {
  const r = roomOf(p), b = bucket(r ? r.name : (p.y < -50000 ? '(templates, parked below)' : '(outside rooms)'));
  b.n++;
  if (p.mesh) { b.meshes.add(p.mesh); HOUSE.meshes.add(p.mesh); }
  if (p.material) { b.mats.add(p.material); HOUSE.mats.add(p.material); }
  if (p.clip) { b.clips.add(p.clip); HOUSE.clips.add(p.clip); }
}
// room-named audio the game plays by room id (amb_<id>_*, mus_<id>_*), not placed in the scene
const audioNames = Object.keys(index.audio || {});
for (const r of rooms) {
  const key = r.id.replace(/-/g, '_');
  for (const n of audioNames) if (new RegExp('^(amb|mus|sfx)_' + key + '(_|$)').test(n)) { bucket(r.name).clips.add(n); HOUSE.clips.add(n); }
}
const sum = b => {
  // a mesh's own texture counts only when it is drawn without a material (material "" on that renderer);
  // measured per mesh here as an upper bound
  const mat = [...b.mats].reduce((t, m) => t + material(m).gpu, 0);
  const mt = [...b.meshes].reduce((t, m) => t + mesh(m).tex, 0), geo = [...b.meshes].reduce((t, m) => t + mesh(m).geo, 0);
  const au = [...b.clips].reduce((t, c) => t + clip(c).pcm, 0);
  return { mat, mt, geo, au, total: mat + mt + geo + au };
};
const f0 = x => MB(x).toFixed(0).padStart(7);
console.log(`${rooms.length} rooms, ${placed.length} placed components (mesh renderers, decals, audio sources)\n`);
console.log('room'.padEnd(34) + '  objs  mats meshes clips' + '  matTex meshTex    geo  audio  total (MB, upper bounds)');
const rows = [];
for (const [id, b] of [...R.entries()].sort((x, y) => sum(y[1]).total - sum(x[1]).total)) {
  const s = sum(b);
  rows.push({ room: id, objects: b.n, materials: b.mats.size, meshes: b.meshes.size, clips: b.clips.size, ...Object.fromEntries(Object.entries(s).map(([k, v]) => [k + '_mb', +MB(v).toFixed(1)])) });
  console.log(id.slice(0, 33).padEnd(34) + String(b.n).padStart(6) + String(b.mats.size).padStart(6) + String(b.meshes.size).padStart(7) + String(b.clips.size).padStart(6) +
    f0(s.mat) + f0(s.mt) + f0(s.geo) + f0(s.au) + f0(s.total));
}
const H = sum(HOUSE);
console.log('WHOLE HOUSE (each asset once)'.padEnd(34) + String(placed.length).padStart(6) + String(HOUSE.mats.size).padStart(6) + String(HOUSE.meshes.size).padStart(7) + String(HOUSE.clips.size).padStart(6) +
  f0(H.mat) + f0(H.mt) + f0(H.geo) + f0(H.au) + f0(H.total));

// ---- the 20 biggest single assets, decoded
const all = [];
for (const f of fs.readdirSync(A)) {
  if (/\.(jpg|png|webp|avif)$/i.test(f)) { const i = image(f); all.push({ kind: 'image', name: f, mb: MB(i.gpu), file_mb: MB(i.file), info: i.dims ? i.dims.join('x') : '?' }); }
  else if (f.endsWith('.bmesh')) { const m = mesh(f.slice(0, -6)); all.push({ kind: 'mesh', name: f, mb: MB(m.geo + m.tex), file_mb: MB(m.file), info: `geo ${MB(m.geo).toFixed(1)}` + (m.texDims ? ` tex ${m.texDims.join('x')}` : '') }); }
}
for (const n of audioNames) { const c = clip(n); all.push({ kind: 'audio', name: c.file, mb: MB(c.pcm), file_mb: MB(c.bytes), info: `${c.secs.toFixed(0)} s ${c.ch}ch ${c.rate}` }); }
all.sort((a, b) => b.mb - a.mb);
console.log('\nTHE 20 BIGGEST ASSETS, decoded (MB; file MB)');
for (const a of all.slice(0, 20)) console.log(`  ${a.mb.toFixed(1).padStart(6)}  ${a.file_mb.toFixed(2).padStart(6)}  ${a.kind.padEnd(5)} ${a.name}  ${a.info}`);
const byKind = k => all.filter(a => a.kind === k);
console.log(`\ntotals, everything published: images ${byKind('image').reduce((t, a) => t + a.mb, 0).toFixed(0)} MB decoded (${byKind('image').length}), ` +
  `meshes ${byKind('mesh').reduce((t, a) => t + a.mb, 0).toFixed(0)} MB (${byKind('mesh').length}), audio ${byKind('audio').reduce((t, a) => t + a.mb, 0).toFixed(0)} MB PCM (${byKind('audio').length})`);
// image size histogram
const hist = {};
for (const a of byKind('image')) hist[a.info] = (hist[a.info] || 0) + 1;
console.log('image sizes: ' + Object.entries(hist).sort((a, b) => b[1] - a[1]).slice(0, 12).map(([k, v]) => `${k} x${v}`).join(', '));

// ---- referenced by nothing
const src = opt('--src');
let srcText = '';
if (src) {
  const walk = d => { for (const e of fs.readdirSync(d, { withFileTypes: true })) { const p = path.join(d, e.name); if (e.isDirectory()) walk(p); else if (/\.(c|cc|cpp|h|hpp|inc|js|html|json|py)$/.test(e.name)) srcText += fs.readFileSync(p, 'utf8') + '\n'; } };
  for (const d of src.split(',')) walk(d);
}
const sceneText = fs.readFileSync(SCENE, 'utf8');
const usedImages = new Set();
for (const m of fs.readdirSync(A).filter(f => f.endsWith('.bmat'))) for (const x of material(m.slice(0, -5)).maps) usedImages.add(x);
const idxText = JSON.stringify(index);
const unused = { images: [], materials: [], meshes: [], audio: [] };
for (const f of fs.readdirSync(A)) {
  if (/\.(jpg|png|webp|avif)$/i.test(f)) { if (!usedImages.has(f) && !idxText.includes(f) && !sceneText.includes(f.replace(/\.\w+$/, '')) && !srcText.includes(f.replace(/\.\w+$/, ''))) unused.images.push(f); }
  else if (f.endsWith('.bmat')) { const n = f.slice(0, -5); if (!HOUSE.mats.has(n) && !sceneText.includes('"' + n + '"') && !srcText.includes(n)) unused.materials.push(n); }
  else if (f.endsWith('.bmesh')) { const n = f.slice(0, -6); if (!HOUSE.meshes.has(n) && !sceneText.includes('"' + n + '"') && !srcText.includes(n)) unused.meshes.push(n); }
}
for (const n of audioNames) if (!HOUSE.clips.has(n) && !sceneText.includes('"' + n + '"') && !srcText.includes(n)) unused.audio.push(n);
const umb = {
  images: unused.images.reduce((t, f) => t + image(f).gpu, 0), materials: unused.materials.reduce((t, n) => t + material(n).gpu, 0),
  meshes: unused.meshes.reduce((t, n) => t + mesh(n).geo + mesh(n).tex, 0), audio: unused.audio.reduce((t, n) => t + clip(n).pcm, 0),
};
console.log(`\nREFERENCED BY NOTHING${src ? '' : ' (no --src: the game\'s own code not searched, so these are candidates only)'}:`);
for (const k of Object.keys(unused)) console.log(`  ${k}: ${unused[k].length}, ${MB(umb[k]).toFixed(0)} MB decoded` + (unused[k].length ? ': ' + unused[k].slice(0, 12).join(', ') + (unused[k].length > 12 ? ' ...' : '') : ''));
// duplicates: identical image files under different names
const byHash = new Map();
const crypto = require('crypto');
for (const f of fs.readdirSync(A).filter(f => /\.(jpg|png|webp|avif)$/i.test(f))) {
  const h = crypto.createHash('sha1').update(fs.readFileSync(path.join(A, f))).digest('hex');
  if (!byHash.has(h)) byHash.set(h, []); byHash.get(h).push(f);
}
const dups = [...byHash.values()].filter(v => v.length > 1);
console.log(`\nIDENTICAL IMAGE FILES under different names: ${dups.length} sets, ${MB(dups.reduce((t, v) => t + (v.length - 1) * image(v[0]).gpu, 0)).toFixed(0)} MB decoded if each loads separately`);
for (const v of dups.sort((a, b) => image(b[0]).gpu * b.length - image(a[0]).gpu * a.length).slice(0, 15)) console.log(`  ${MB(image(v[0]).gpu).toFixed(1)} MB x${v.length}: ${v.join(', ')}`);
const out = opt('--json');
if (out) fs.writeFileSync(out, JSON.stringify({ rooms: rows, house: Object.fromEntries(Object.entries(H).map(([k, v]) => [k + '_mb', MB(v)])), biggest: all.slice(0, 50), unused, duplicates: dups }, null, 1));
