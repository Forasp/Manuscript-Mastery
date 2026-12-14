// The presentation (UI) band through the .bscene XML (node, no browser).
//
//   node tests/scene_ui_band.js [bliss.js] [--bsb X.bsb [--scene X.bscene]]
//
// 1. A scene with a HUD (canvas + labels, made by bliss_ui_add: the presentation band) and sim
//    objects is written to a .bsb (A), to XML by the server's writer (tools/scene_api.js
//    buildSceneXml), loaded back from that XML by tools/scene_compiler.js and written to a
//    .bsb again (B). The XML must mark the HUD ui="1" and B must equal A byte for byte:
//    before the fix every loader made the HUD in the sim band, which is hashed and saved.
// 2. With --bsb (a server-authored .bsb; pass the game's own bliss.js, built on this engine, so
//    the components are the project's): the .bsb loads, the server writer writes its XML, and
//    that XML compiles back to the .bsb byte for byte. With --scene too, the server's own
//    .bscene is compiled and compared as well (one written before the fix has no ui="1", so its
//    HUD lands in the sim band: reported, and a failure only if it does carry ui="1").
'use strict';
const fs = require('fs');
const path = require('path');
const { bootEngine, loadSceneXml } = require('../tools/scene_compiler.js');
const { buildSceneXml } = require('../tools/scene_api.js');
const BlissOps = require('../tools/scene_ops.js');

const args = process.argv.slice(2);
const opt = k => { const i = args.indexOf(k); return i >= 0 ? args[i + 1] : null; };
const engine = args[0] && !args[0].startsWith('--') ? args[0] : null;
const sceneArg = opt('--scene'), bsbArg = opt('--bsb');
const fail = m => { console.error('FAIL: ' + m); process.exitCode = 1; throw new Error(m); };
const ok = m => console.log('  ok - ' + m);

const bsbBytes = M => {
  const len = M._bliss_bsb_write();
  if (len <= 0) fail('.bsb write failed');
  const p = M._bliss_bsb_buffer();
  return Buffer.from(M.HEAPU8.slice(p, p + len));
};
const firstDiff = (a, b) => { const n = Math.min(a.length, b.length); for (let i = 0; i < n; ++i) if (a[i] !== b[i]) return i; return n; };

bootEngine(engine, true).then(M => {
  try {
    if (bsbArg) {
      const pb = require('../tools/project_boot.js');
      pb.applyProjectBoot(M, pb.projectJsonForScene(sceneArg || bsbArg), { heaps: 'sim' });
    }
    if (!M._bliss_init()) fail('engine init failed');
    if (!M._bliss_object_new_ui || !M._bliss_object_is_ui) fail('this engine has no bliss_object_new_ui / bliss_object_is_ui');

    if (!bsbArg) {
      // 1. the round trip
      M.ccall('bliss_scene_new', null, ['string'], ['band']);
      const cv = M._bliss_ui_add(-1, 0 /*UI_CANVAS*/), lab = M._bliss_ui_add(cv, 2 /*UI_TEXT*/);
      const panel = M._bliss_ui_add(cv, 1 /*UI_PANEL*/), lab2 = M._bliss_ui_add(panel, 2);
      const box = M._bliss_object_new(-1), lid = M._bliss_object_new(box), lamp = M._bliss_object_new(-1);
      const name = (e, n) => M.ccall('bliss_object_set_name', null, ['string', 'number'], [n, e]);
      name(cv, 'HUD'); name(lab, 'Ink'); name(panel, 'Card'); name(lab2, 'Title');
      name(box, 'Box'); name(lid, 'Lid'); name(lamp, 'Lamp');
      M._bliss_object_set_pos_milli(lid, 0, 250, 0);
      M._bliss_scene_finish();
      const want = [[cv, 1], [lab, 1], [panel, 1], [lab2, 1], [box, 0], [lid, 0], [lamp, 0]];
      for (const [e, u] of want) if (M._bliss_object_is_ui(e) !== u) fail(`entity ${e}: is_ui ${M._bliss_object_is_ui(e)}, want ${u}`);
      ok('bliss_object_is_ui: the 4 HUD objects 1, the 3 sim objects 0');
      const A = bsbBytes(M);
      const xml = buildSceneXml(M, BlissOps.createSession(M, {}));
      const marked = (xml.match(/ ui="1"/g) || []).length;
      if (marked !== 4) fail(`the XML marks ${marked} objects ui="1", want 4\n${xml}`);
      ok('the server writer marks the 4 HUD objects ui="1" and nothing else');
      loadSceneXml(M, xml);
      const B = bsbBytes(M);
      if (!A.equals(B)) fail(`XML -> world -> .bsb differs from the scene's own .bsb (${A.length} vs ${B.length} bytes, first difference at ${firstDiff(A, B)})`);
      ok(`XML -> world -> .bsb equals the scene's own .bsb (${A.length} bytes)`);
      // and an old XML (no ui attribute) still loads: everything in the sim band, as before
      loadSceneXml(M, xml.replace(/ ui="1"/g, ''));
      const C = bsbBytes(M);
      if (A.equals(C)) fail('an XML without ui="1" compiled to the same .bsb (the band is not being read)');
      ok('an XML without ui="1" still loads (into the sim band, as before the fix)');
    } else {
      // 2. a server-authored .bsb: load -> server XML -> compile -> the same bytes
      const want = fs.readFileSync(bsbArg);
      if (want.length > M._bliss_bsb_capacity()) fail(`${path.basename(bsbArg)} is ${want.length} bytes, the buffer ${M._bliss_bsb_capacity()}`);
      M.HEAPU8.set(want, M._bliss_bsb_buffer());
      if (!M._bliss_bsb_load(want.length)) fail(`${path.basename(bsbArg)} did not load`);
      const xml = buildSceneXml(M, BlissOps.createSession(M, {}));
      const marked = (xml.match(/ ui="1"/g) || []).length;
      const c = loadSceneXml(M, xml);
      const got = bsbBytes(M);
      if (!want.equals(got))
        fail(`${path.basename(bsbArg)} -> XML -> .bsb is ${got.length} bytes against ${want.length}; first difference at ${firstDiff(want, got)}`);
      ok(`${path.basename(bsbArg)} -> server XML (${marked} objects ui="1") -> scene_compiler -> .bsb: byte for byte (${got.length} bytes, ${c.objects} objects, ${c.uiNodes} ui nodes)`);
      if (sceneArg) {
        const sx = fs.readFileSync(sceneArg, 'utf8');
        const smarked = (sx.match(/ ui="1"/g) || []).length;
        loadSceneXml(M, sx);
        const s = bsbBytes(M);
        let diff = 0;
        for (let i = 0; i < Math.min(s.length, want.length); ++i) if (s[i] !== want[i]) ++diff;
        if (s.equals(want)) ok(`${path.basename(sceneArg)} (${smarked} ui="1") -> .bsb: byte for byte`);
        else if (smarked === 0) console.log(`  note - ${path.basename(sceneArg)} has no ui="1" (written before the fix): it compiles to ${s.length} bytes against ${want.length}, ${diff} bytes differ; re-saved through the fixed writer it matches (above)`);
        else fail(`${path.basename(sceneArg)} (${smarked} ui="1") compiles to ${s.length} bytes against ${want.length}, first difference at ${firstDiff(want, s)}`);
      }
    }
    console.log('PASS');
  } catch (e) {
    if (!process.exitCode) { console.error('FAIL: ' + (e.stack || e.message)); process.exitCode = 1; }
  }
});
