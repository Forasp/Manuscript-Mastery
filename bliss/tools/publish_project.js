#!/usr/bin/env node
// Publish a project for playtesting: project scenes → what the game loads.
//
// This is the step that makes the editor loop honest. A designer opens a
// scene, moves things, saves, hits Publish, opens the game — and sees their
// change. Without it the game would play whatever a build script happened to
// generate, and editing a level in the editor would change nothing.
//
// It compiles every scene the project declares (.bscene → .bsb, through the
// same engine the editor runs) and writes the published INDEX from
// project.json (the start scene, the meshes, the tick rate, the project's shell
// data), so adding or renaming a scene is a project edit, never a code edit.
//
// Usage: node tools/publish_project.js --project <name> [--out build/web/published]
//        node tools/publish_project.js --project <name> --per-project
'use strict';
const fs = require('fs');
const path = require('path');
const { bootEngine, loadSceneXml, writeBsb } = require('./scene_compiler.js');
const { projectDir } = require('./scene_api.js');

const REPO = path.join(__dirname, '..');

// writeBack (default true): keep the project's own compiled scenes/<id>.bsb in step with its
// source, as the editor loop wants. An EXPORT passes false (tools/export_static.js): it must
// leave the project's tree exactly as it found it, so the .bsb is written only into `out`.
// onScene(M, id): called with each scene loaded in the engine, before the next one replaces it
// (tools/export_static.js reads which room uses which asset).
// COPY ONLY WHAT CHANGED (2026-11-28: at the 18k-volume house a publish spent 5 of its 9.4 s copying
// ~800 MB of models and maps that had not changed). A file whose published copy has the same size
// and the same modification time is left alone; a copy made is stamped with its source's time, so
// the next publish can tell. An edited, replaced or new file always copies.
let COPIED = 0, KEPT = 0;
function copyIfChanged(src, dst) {
  let s, d = null;
  try { s = fs.statSync(src); } catch (e) { fs.copyFileSync(src, dst); return; }   // (let the copy say why)
  try { d = fs.statSync(dst); } catch (e) { d = null; }
  if (d && d.size === s.size && Math.abs(d.mtimeMs - s.mtimeMs) < 1) { ++KEPT; return; }
  fs.copyFileSync(src, dst);
  try { fs.utimesSync(dst, s.atime, s.mtime); } catch (e) { /* a copy without the stamp only copies again */ }
  ++COPIED;
}

async function publish({ project, out = null, engine = null,
                         spritesOut = null, writeBack = true, onScene = null } = {}) {
  if (!project) throw new Error('publish: no project named');
  const base = projectDir(project);
  const pj = JSON.parse(fs.readFileSync(path.join(base, 'project.json'), 'utf8'));
  const outDir = out || path.join(REPO, 'build', 'web', 'published');
  fs.mkdirSync(outDir, { recursive: true });

  const M = await bootEngine(engine, /*quiet=*/true);
  // the project's caps (its scenes must fit the pools) and the sim heap they live in
  require('./project_boot.js').applyProjectBoot(M, pj, { heaps: 'sim' });
  if (!M._bliss_init()) throw new Error('engine init failed');

  const scenes = (pj.scenes && pj.scenes.length)
    ? pj.scenes
    : fs.readdirSync(path.join(base, 'scenes')).filter(f => f.endsWith('.bscene'));

  const published = [];
  for (const file of scenes) {
    const id = file.replace(/\.bscene$/, '');
    const src = path.join(base, 'scenes', id + '.bscene');
    if (!fs.existsSync(src)) throw new Error(`scene missing: ${src}`);
    loadSceneXml(M, fs.readFileSync(src, 'utf8'));
    // keep the project's own compiled copy in step with its source, then
    // stage it where the game shell loads scenes from
    const projBsb = path.join(base, 'scenes', id + '.bsb');
    const outBsb = path.join(outDir, id + '.bsb');
    const bytes = writeBsb(M, writeBack ? projBsb : outBsb);
    if (onScene) onScene(M, id);
    if (writeBack) fs.copyFileSync(projBsb, outBsb);
    published.push({ id, bytes, objects: M._bliss_object_count() });
  }

  // The project's OWN meshes travel with the publish. A project owns the
  // models an artist imported into it (projects/<name>/assets/*.bmesh); the
  // repo's assets/ is the shared library every project may still name. Both
  // are listed in the index so the game loads exactly what its scenes
  // reference instead of a hardcoded name list — same name in both, the
  // project's copy wins.
  const bmeshIds = dir => (fs.existsSync(dir) ? fs.readdirSync(dir) : [])
    .filter(f => f.endsWith('.bmesh')).map(f => f.replace(/\.bmesh$/, ''));
  const projectAssets = bmeshIds(path.join(base, 'assets'));
  if (projectAssets.length) {
    const dst = path.join(outDir, 'assets');
    fs.mkdirSync(dst, { recursive: true });
    for (const id of projectAssets)
      copyIfChanged(path.join(base, 'assets', id + '.bmesh'),
                      path.join(dst, id + '.bmesh'));
  }
  const shared = bmeshIds(path.join(REPO, 'assets'))
    .filter(id => !projectAssets.includes(id));
  // EACH MESH'S SIZE AND REACH (2026-12-18, docs/lighting.md > Room-by-room streaming): [KB, radius in metres from its
  // origin], so the page fetches what looks biggest first (the nearest in radii), before a byte of it is in, and the
  // export puts a room's big things in its first pack. A file that is not a .bmesh (a pointer, where large files are
  // fetched apart) is left out: the page then takes it as a mesh of 1 m.
  const meshReach = file => {
    try {
      const buf = fs.readFileSync(file);
      if (buf.length < 20 || buf.readUInt32LE(0) !== 0x48534D42) return null;
      const vc = buf.readUInt32LE(8);
      if (20 + vc * 32 > buf.length) return null;
      let r2 = 0;
      for (let i = 0; i < vc; i++) {
        const o = 20 + i * 32, x = buf.readFloatLE(o), y = buf.readFloatLE(o + 4), z = buf.readFloatLE(o + 8);
        const d = x * x + y * y + z * z; if (d > r2) r2 = d;
      }
      return [Math.max(1, Math.round(buf.length / 1024)), Math.round(Math.sqrt(r2) * 100) / 100];
    } catch (e) { return null; }
  };
  const meshInfo = {};
  for (const [dir, ids] of [[path.join(REPO, 'assets'), shared], [path.join(base, 'assets'), projectAssets]])
    for (const id of ids) { const m = meshReach(path.join(dir, id + '.bmesh')); if (m) meshInfo[id] = m; }
  // MATERIALS (docs/decisions.md ▸ Materials): each .bmat and the image maps it names,
  // staged beside the meshes so a published page resolves them by the same file names.
  const assetDir = path.join(base, 'assets');
  const materials = (fs.existsSync(assetDir) ? fs.readdirSync(assetDir) : [])
    .filter(f => f.endsWith('.bmat')).map(f => f.replace(/\.bmat$/, ''));
  if (materials.length) {
    const dst = path.join(outDir, 'assets');
    fs.mkdirSync(dst, { recursive: true });
    for (const id of materials) {
      copyIfChanged(path.join(assetDir, id + '.bmat'), path.join(dst, id + '.bmat'));
      let def = {};
      try { def = JSON.parse(fs.readFileSync(path.join(assetDir, id + '.bmat'), 'utf8')); } catch (e) { continue; }
      const files = ['base_map', 'normal_map', 'orm_map', 'emissive_map'].map(k => def[k])
        .concat(...['base_maps', 'normal_maps', 'orm_maps', 'emissive_maps']
          .map(k => Array.isArray(def[k]) ? def[k] : []))             // variants
        .concat(def.wear && typeof def.wear.map === 'string' ? [def.wear.map] : []);   // the wear layer's mask (docs/lighting.md ▸ Wear)
      for (const f of files) {
        if (typeof f === 'string' && f && path.basename(f) === f && fs.existsSync(path.join(assetDir, f)))
          copyIfChanged(path.join(assetDir, f), path.join(dst, f));
      }
    }
  }

  // The project's OWN SPRITES travel too, and by a different road, because the
  // shell resolves a sprite from its NAME and nothing else: SpriteRenderer
  // stores a DataTable string and shell/game.html fetches 'sprites/<name>.png'
  // (shell/game.html ▸ spriteImageByName). There is no index entry to add and no place to
  // put a per-project prefix, so a project's sprites have to land in the same
  // folder the shared library's do — beside the build, next to the published folder.
  //
  // WHY THIS IS NOT THE MESH RULE COPIED. Meshes are loaded from the index, so
  // the index can say which folder each one came from and the project's copy
  // can win. Sprites have no such indirection; last write wins, and a project
  // that names a sprite the shared library also has will overwrite it in the
  // staging folder for as long as that publish is the live one. That is
  // acceptable while sprite names are unique across projects (they are — the
  // library has 5, all geometric shapes), and it is worth recording because the
  // day it stops being true the symptom is one project's art replacing another's
  // rather than an error.
  //
  // CMake stages the shared library the same way at link time
  // (CMakeLists.txt:122-124), so a rebuild restores anything a publish
  // shadowed.
  //
  // A STANDALONE BUILD NO LONGER DEPENDS ON ANY OF THIS. tools/build_game.py
  // embeds the sprite and clip packs into the single .html, so the staging
  // below is now only about the DEV SERVER — the editor and the hosted
  // game.html, which do fetch by relative path. That is the right split: a
  // shipped file carries its own art, a dev server serves a directory.
  const stage = (sub, ext, dstOverride, srcDir) => {
    const exts = Array.isArray(ext) ? ext : [ext];
    const src = srcDir || path.join(base, 'assets', sub);
    const files = (fs.existsSync(src) ? fs.readdirSync(src) : [])
      .filter(f => exts.some(x => f.toLowerCase().endsWith(x)));
    if (!files.length) return [];
    const dst = dstOverride || path.join(path.dirname(outDir), sub);
    fs.mkdirSync(dst, { recursive: true });
    for (const f of files)
      copyIfChanged(path.join(src, f), path.join(dst, f));
    return files;
  };
  const sprites = stage('sprites', '.png', spritesOut).length;
  // Audio travels by exactly the same road, and for the same reason: the
  // shells resolve a clip from its NAME and fetch 'audio/<name>.wav'. A project
  // that bakes its own music had nowhere to put it before this.
  // .ogg and .mp3 travel too (G7): a game ships compressed audio, and a .wav-only
  // stage of one published a silent game.
  const AUDIO_EXTS = ['.ogg', '.wav', '.mp3'];
  const audioDst = spritesOut ? path.join(path.dirname(spritesOut), 'audio') : null;
  const projectClips = stage('audio', AUDIO_EXTS, audioDst);
  const clips = projectClips.length;
  // THE CLIP INDEX (G9): which FILE each clip name is, so the shell fetches exactly
  // that one instead of guessing extensions (one 404 per clip). The project's own
  // win by name; a per-project stage also carries the shared library's, so the page
  // finds every clip in one place.
  const stemOf = f => f.replace(/\.[^.]+$/, '');
  const audioIndex = {};
  const sharedAudio = path.join(REPO, 'assets', 'audio');
  const projectAudio = path.join(base, 'assets', 'audio');
  const pickSmaller = (dir, files) => {
    for (const f of files) {
      const s = stemOf(f), cur = audioIndex[s];
      if (cur && cur.dir === projectAudio && dir !== projectAudio) continue;   // the project's copy wins
      const n = fs.statSync(path.join(dir, f)).size;
      if (cur && cur.dir === dir && cur.size <= n) continue;      // two formats: the smaller
      audioIndex[s] = { file: f, size: n, dir };
    }
  };
  const sharedFiles = fs.existsSync(sharedAudio)
    ? fs.readdirSync(sharedAudio).filter(f => AUDIO_EXTS.some(x => f.toLowerCase().endsWith(x))) : [];
  pickSmaller(sharedAudio, sharedFiles);
  pickSmaller(projectAudio, projectClips);
  if (audioDst) for (const s of Object.keys(audioIndex))
    if (audioIndex[s].dir === sharedAudio)
      copyIfChanged(path.join(sharedAudio, audioIndex[s].file), path.join(audioDst, audioIndex[s].file));

  // PROJECT FONTS (project.json "fonts", docs/project-json.md ▸ Fonts): each file, a path inside
  // the project, is copied to <out>/fonts/ and named in the index ({ family, file, weight?,
  // style?, features? }), so the player page fetches it from beside its scenes: nothing external. A file that
  // is missing, outside the project or not a font is named in a warning and left out; the page
  // then draws that text in its UI font.
  const fonts = [];
  if (Array.isArray(pj.fonts)) {
    const fontDir = path.join(outDir, 'fonts');
    const used = new Set();
    for (const f of pj.fonts) {
      const family = String((f && f.family) || '').trim(), src = String((f && f.src) || '');
      const abs = path.resolve(base, src);
      const ext = path.extname(abs).toLowerCase();
      if (!family || !src) { console.warn(`[publish] a font entry needs "family" and "src": ${JSON.stringify(f)}`); continue; }
      if (!abs.startsWith(path.resolve(base) + path.sep)) { console.warn(`[publish] font "${family}": ${src} is outside the project; left out`); continue; }
      if (!['.ttf', '.otf', '.woff', '.woff2'].includes(ext)) { console.warn(`[publish] font "${family}": ${src} is not a .ttf/.otf/.woff/.woff2; left out`); continue; }
      if (!fs.existsSync(abs)) { console.warn(`[publish] font "${family}": ${src} not found; left out (its text falls back)`); continue; }
      let file = path.basename(abs);
      for (let k = 2; used.has(file.toLowerCase()); ++k) file = path.basename(abs, ext) + '-' + k + ext;
      used.add(file.toLowerCase());
      fs.mkdirSync(fontDir, { recursive: true });
      copyIfChanged(abs, path.join(fontDir, file));
      const e = { family, file, src };
      if (f.weight !== undefined) e.weight = String(f.weight);
      if (f.style !== undefined) e.style = String(f.style);
      if (f.features !== undefined) e.features = f.features;   // OpenType features (the shells read them)
      if (f.after_boot) e.after_boot = true;          // fetched once the first frame is up, not waited for (game.html)
      fonts.push(e);
    }
  }
  // the index the game shell reads — derived from the project, not authored
  // by hand in a script. The start scene is project.json's default_scene.
  const start = String(pj.default_scene || scenes[0] || '').replace(/\.bscene$/, '');
  const index = {
    start,
    scenes: published.map(p => p.id),
    assets: [...shared, ...projectAssets],
    project_assets: projectAssets,          // served from <out>/assets/
    mesh_info: meshInfo,                    // name -> [KB, radius (m)], for the order meshes are fetched in
    materials,                              // <out>/assets/<name>.bmat (+ their maps)
    sim_hz: Math.min(240, Math.max(1, +pj.sim_hz || 10)),   // project setting
    net_input_delay_ticks: Math.min(6, Math.max(1, +pj.net_input_delay_ticks || 2)),   // project setting
    predict_local: pj.predict_local !== false,   // project setting: the game predicts its own player (default on)
    physics_model: pj.physics_model === 'advanced' ? 'advanced' : 'simple',   // project setting
    physics_substeps: Math.min(64, Math.max(0, +pj.physics_substeps || 0)),
    // the settle budget: absent keeps the engine's default (docs/physics.md ▸ Waking a room)
    physics_awake_budget: pj.physics_awake_budget === undefined || pj.physics_awake_budget === null
      ? null : Math.max(0, Math.floor(+pj.physics_awake_budget) || 0),
    audio: Object.fromEntries(Object.entries(audioIndex).map(([k, v]) => [k, v.file])),
    fonts,                                  // <out>/fonts/<file>, project fonts
  };
  // THE DOCUMENT VIEW'S LAYOUTS (docs/docview.md): assets/docview/<name>.json, carried whole; their
  // images are sprites (assets/sprites/<image>.png), staged with the rest
  const docviewDir = path.join(base, 'assets', 'docview');
  const layouts = {};
  for (const f of (fs.existsSync(docviewDir) ? fs.readdirSync(docviewDir) : []).filter(f => f.endsWith('.json')).sort()) {
    try { layouts[f.replace(/\.json$/, '')] = JSON.parse(fs.readFileSync(path.join(docviewDir, f), 'utf8')); }
    catch (e) { console.warn(`document layout ${f}: not JSON (${e.message}); left out`); }
  }
  // THE BACKGROUNDS' SIDECARS (the one source of truth per background):
  // assets/sprites/<background>.docview.json beside <background>.png, {"kind": "spread" | "scroll" | any
  // other name for a single page, "rects": [[x0, y0, x1, y1], ...] normalised to the image, "scroll", "ink",
  // "font"}. Carried as they are, with the image's name and its pixel size (from the PNG); the shell
  // turns them into layouts (game.html ▸ docviewFromSidecar).
  const spritesDir = path.join(base, 'assets', 'sprites');
  const pngSize = f => {
    try {
      const b = fs.readFileSync(f);
      if (b.length > 24 && b.readUInt32BE(12) === 0x49484452) return [b.readUInt32BE(16), b.readUInt32BE(20)];
    } catch (e) { /* missing */ }
    return null;
  };
  for (const f of (fs.existsSync(spritesDir) ? fs.readdirSync(spritesDir) : []).filter(f => f.endsWith('.docview.json')).sort()) {
    const name = f.slice(0, -'.docview.json'.length);
    const size = pngSize(path.join(spritesDir, name + '.png'));
    if (!size) { console.warn(`document layout ${f}: no ${name}.png beside it (a background is a PNG sprite); left out`); continue; }
    try { layouts[name] = Object.assign({ image: name }, JSON.parse(fs.readFileSync(path.join(spritesDir, f), 'utf8')), { size }); }
    catch (e) { console.warn(`document layout ${f}: not JSON (${e.message}); left out`); }
  }
  // ...and the project's own forms and fonts for them (project.json "docview")
  if (Object.keys(layouts).length || pj.docview) index.docview = { ...(pj.docview || {}), layouts };
  // the project's own shell data travels the same road a built page's does
  // (tools/build_game.py ▸ window.BLISS_PROJECT; game.html ▸ projectCfg): its
  // action table and caps. Passed through as data, never interpreted here.
  for (const k of ['actions', 'caps', 'heaps', 'nav', 'camera', 'lighting_model', 'lighting', 'name', 'title', 'captions', 'accessibility', 'web', 'residency', 'audio_stream'])
    if (pj[k] !== undefined && pj[k] !== null) index[k] = pj[k];
  fs.writeFileSync(path.join(outDir, 'index.json'),
                   JSON.stringify(index, null, 2) + '\n');
  return { project, out: outDir, published, index, assets: projectAssets,
           sprites, clips, files_copied: COPIED, files_kept: KEPT };
}

module.exports = { publish };

if (require.main === module) {
  const arg = (n, d) => {
    const i = process.argv.indexOf('--' + n);
    return i >= 0 ? process.argv[i + 1] : d;
  };
  // --sprites-out stages a project's ART without its scenes taking over
  // build/web/published, which matters for the EDITOR: it resolves a sprite by name
  // from one folder beside the build, whichever project is open.
  //
  // --per-project stages into build/web/projects/<name>/{published,sprites}, which
  // shell/game.html reads when it is asked for ?project=<name>, so several projects
  // can be published side by side.
  const project = arg('project', null);
  if (!project) { console.error('usage: node tools/publish_project.js --project <name> [--per-project]'); process.exit(2); }
  const perProject = process.argv.includes('--per-project');
  const root = perProject
    ? path.join(REPO, 'build', 'web', 'projects', project)
    : null;
  publish({ project,
            out: arg('out', root ? path.join(root, 'published') : null),
            engine: arg('engine', null),
            spritesOut: arg('sprites-out', root ? path.join(root, 'sprites') : null) })
    .then(r => {
      for (const p of r.published)
        console.log(`  ${p.id}: ${p.objects} objects, ${p.bytes} B`);
      console.log(`published ${r.published.length} scene(s) → ${r.out} ` +
                  `(start: ${r.index.start || 'none'}` +
                  (r.assets.length
                    ? `; project meshes: ${r.assets.join(', ')}` : '') +
                  (r.sprites ? `; ${r.sprites} project sprites` : '') +
                  (r.clips ? `; ${r.clips} project clips` : '') + ')');
      console.log(`  files: ${r.files_copied} copied, ${r.files_kept} unchanged (left as they were)`);
      // THE HOST'S PER-FILE CAP (tools/check_file_cap.js): what a host serves is the published
      // folder and, when it sits beside the engine (bliss.wasm), the engine's folder with it
      const { checkFileCap, capReport } = require('./check_file_cap.js');
      const served = fs.existsSync(path.join(path.dirname(r.out), 'bliss.wasm')) ? path.dirname(r.out) : r.out;
      const over = checkFileCap(served);
      if (over.length) {
        for (const l of capReport(served, over)) console.error(l);
        console.error(`publish failed: ${over.length} served file(s) at or past the host's 25 MiB per-file cap`);
        process.exit(1);
      }
      console.log(`  every served file is under 25 MiB (${served})`);
      process.exit(0);
    })
    .catch(e => { console.error('publish failed: ' + (e.stack || e.message)); process.exit(1); });
}
