#!/usr/bin/env node
// LOCAL (web-textures session, 2026-12-06): MIP RESIDENCY SCREENSHOTS for the director. The same views with mip
// residency ON (lighting.mip_near 6 m: far materials keep only their lower mips) and OFF (every material
// whole), and the difference. Needs engine mm/mip-residency (BlissLighting.setMipResidency and
// bliss_render_material_dist in the wasm).
//
//   node audio/tools/mip_shots.js --out <dir> [--rooms "Reading Room,Catalogue Hall,Long Stair"] [--near 6]
//
// Per room, three views: the player at the room's marker (near), 0.4 x --span and 0.8 x --span metres
// along +x from it (mid, far; --span 8 by default): each view holds props at every distance. Each view: <room>_<view>_on.png, _off.png, _diff.png
// (|on - off| x 8), and a line in shots.json: the tiers resident, texture MB, and the pixels that differ.
// The sim is paused while a view is shot; lamps and particles that animate on their own can still
// differ between the two shots, and the diff shows where.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const OUT = path.resolve(L.arg('out', 'mip_shots'));
const NEAR = +L.arg('near', 3);                       // lighting.mip_near (the walk branch's 3)
const DNEAR = +L.arg('detail-near', 2.5);              // lighting.mip_detail_near: normal/orm whole within it (design ruling 12-10)
const ROOMS = (L.arg('rooms', 'Reading Room,Catalogue Hall,Long Stair') || '').split(',').map(s => s.trim()).filter(Boolean);
const r = L.reporter();

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(L.edge());
  const rows = [];
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    if (!await game.waitHud(page, /teja/, 60)) r.fail('no HUD after 60 s');
    const ok = await page.evaluate(() => typeof BlissLighting !== 'undefined' && !!BlissLighting.setMipResidency && !!Module._bliss_render_material_dist);
    if (!ok) throw new Error('this build has no mip residency (engine mm/mip-residency: setMipResidency, bliss_render_material_dist)');
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    const rooms = await page.evaluate(() => {
      const out = [];
      for (let e = 0; e <= Module._bliss_high_index(); e++) {
        const n = UTF8ToString(Module._bliss_object_name(e));
        if (n.startsWith('Room: ')) out.push({ e, name: n.slice(6) });
      }
      return out;
    });
    const stats = () => page.evaluate(() => { const s = BlissLighting.streamStats(); return { loading: s.loading.length, queued: s.queued, tiers: s.tiers, detailTiers: s.detailTiers, texMB: s.texMB, tierChanges: s.tierChanges, detailChanges: s.detailChanges }; });
    // settled: nothing loading or queued, and no tier change for `quiet` ms (a downgrade waits 10 s)
    const settle = async quiet => {
      const t0 = Date.now(); let last = null, since = Date.now();
      while (Date.now() - t0 < 60000) {
        await page.waitForTimeout(500);
        const s = await stats();
        const key = JSON.stringify([s.tiers, s.tierChanges, s.detailTiers, s.detailChanges]);
        if (key !== last || s.loading || s.queued) { last = key; since = Date.now(); }
        else if (Date.now() - since >= quiet) return s;
      }
      return Object.assign(await stats(), { unsettled: true });
    };
    const shot = async (file) => { await game.frames(page, 4); const b = await page.screenshot({ path: path.join(OUT, file) }); return b.toString('base64'); };
    const diff = (a, b, file) => page.evaluate(async ([a, b]) => {
      const img = async s => { const i = new Image(); i.src = 'data:image/png;base64,' + s; await i.decode(); return i; };
      const [ia, ib] = await Promise.all([img(a), img(b)]);
      const c = document.createElement('canvas'); c.width = ia.width; c.height = ia.height;
      const x = c.getContext('2d', { willReadFrequently: true });
      x.drawImage(ia, 0, 0); const A = x.getImageData(0, 0, c.width, c.height);
      x.drawImage(ib, 0, 0); const B = x.getImageData(0, 0, c.width, c.height);
      let n = 0, big = 0, max = 0;
      for (let i = 0; i < A.data.length; i += 4) {
        let d = 0;
        for (let k = 0; k < 3; k++) { const v = Math.abs(A.data[i + k] - B.data[i + k]); if (v > d) d = v; A.data[i + k] = Math.min(255, v * 8); }
        A.data[i + 3] = 255;
        if (d > 2) n++; if (d > 16) big++; if (d > max) max = d;
      }
      x.putImageData(A, 0, 0);
      return { differ: +(100 * n / (A.data.length / 4)).toFixed(3), differ_big: +(100 * big / (A.data.length / 4)).toFixed(3), max, png: c.toDataURL('image/png').split(',')[1] };
    }, [a, b]).then(d => { fs.writeFileSync(path.join(OUT, file), Buffer.from(d.png, 'base64')); delete d.png; return d; });

    for (const want of ROOMS) {
      const room = rooms.find(x => x.name.toLowerCase() === want.toLowerCase()) || rooms.find(x => x.name.toLowerCase().includes(want.toLowerCase()));
      if (!room) { r.fail(`no room named ${want}`); continue; }
      const p = await game.where(page, room.e);
      const y = p[1] > 2.6 ? 3 * Math.floor((p[1] + 0.4) / 3) : 0;
      const half = +L.arg('span', 8);                     // metres along +x from the marker (--span)
      const views = [['near', 0], ['mid', 0.4 * half], ['far', 0.8 * half]];
      for (const [view, dx] of views) {
        await game.cmd(page, L.OP.GOTO, pl, Math.round((p[0] + dx) * 1000), Math.round(y * 1000), Math.round(p[2] * 1000));
        await game.frames(page, 10);
        await page.waitForTimeout(3000);
        const tag = `${room.name.replace(/[^\w]+/g, '_')}_${view}`;
        await page.evaluate(([n, dn]) => BlissLighting.setMipResidency({ near: n, detailNear: dn }), [NEAR, DNEAR]);
        const sOn = await settle(12000);
        await page.evaluate(() => Module._bliss_set_sim_paused(1));
        const a = await shot(`${tag}_on.png`);
        await page.evaluate(() => Module._bliss_set_sim_paused(0));
        // the same view with the detail maps on the material's tier (detail residency off), to show what it saves
        await page.evaluate(n => BlissLighting.setMipResidency({ near: n, detailNear: 0 }), NEAR);
        const sNoDetail = await settle(3000);
        await page.evaluate(() => Module._bliss_set_sim_paused(1));
        const c = await shot(`${tag}_nodetail.png`);
        await page.evaluate(() => Module._bliss_set_sim_paused(0));
        await page.evaluate(() => BlissLighting.setMipResidency({ near: 0, detailNear: 0 }));
        const sOff = await settle(3000);
        await page.evaluate(() => Module._bliss_set_sim_paused(1));
        const b = await shot(`${tag}_off.png`);
        await page.evaluate(() => Module._bliss_set_sim_paused(0));
        const d = await diff(a, b, `${tag}_diff.png`);
        const dd = await diff(a, c, `${tag}_detaildiff.png`);           // what detail residency alone changes on screen
        const row = { room: room.name, view, on: sOn, nodetail: sNoDetail, off: sOff, ...d, detail: dd };
        rows.push(row);
        console.log(`  ${tag.padEnd(34)} on: tiers ${sOn.tiers} detail ${sOn.detailTiers} ${sOn.texMB} MB   off: tiers ${sOff.tiers} ${sOff.texMB} MB   ` +
                    `differ ${d.differ}% (>16: ${d.differ_big}%) max ${d.max}${sOn.unsettled || sOff.unsettled ? '  (unsettled)' : ''}`);
        console.log(`  ${''.padEnd(34)} detail residency: ${sNoDetail.texMB} -> ${sOn.texMB} MB (saves ${(sNoDetail.texMB - sOn.texMB).toFixed(1)}); ` +
                    `on screen differs ${dd.differ}% (>16: ${dd.differ_big}%) max ${dd.max}`);
      }
    }
    fs.writeFileSync(path.join(OUT, 'shots.json'), JSON.stringify(rows, null, 1));
  } catch (e) {
    r.fail('error: ' + (e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `MIP SHOTS: ${r.failures.length} FAILURE(S)` : `MIP SHOTS: ${rows.length} views in ${OUT}`);
  process.exit(r.failures.length ? 1 : 0);
})();
