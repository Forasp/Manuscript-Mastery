// gh_check.js <walk dir> [--json out.json]: walk GH's pass lines (nine, then 10: boot's first view, 11: pop-in) (docs/handoffs/web-textures-2026-12-07.md),
// each a yes or no, then peak and steady (median) memory per room from loud.json's room enter/leave times
// (mem_walk.js from 60530506 on; older walks get no room table).
// Reads <dir>/net_fail.json.acct (10 s samples), <dir>/loud.json, <dir>/walk.log.
const fs = require('fs'), path = require('path');
const dir = process.argv[2];
if (!dir) { console.error('usage: node gh_check.js <walk dir> [--json out.json]'); process.exit(2); }
const jOut = process.argv.includes('--json') ? process.argv[process.argv.indexOf('--json') + 1] : null;
const rd = f => { try { return fs.readFileSync(path.join(dir, f), 'utf8'); } catch (e) { return null; } };
const S = (rd('net_fail.json.acct') || '').trim().split('\n').filter(Boolean).map(l => { try { return JSON.parse(l); } catch (e) { return null; } })
  .filter(r => r && r.mem && r.proc);
if (!S.length) { console.error('no usable .acct samples'); process.exit(2); }
const loud = (() => { try { return JSON.parse(rd('loud.json')); } catch (e) { return null; } })();
const log = rd('walk.log') || '';
const max = a => a.reduce((m, x) => (x != null && x > m ? x : m), -Infinity);
const med = a => { const b = a.filter(x => x != null).sort((x, y) => x - y); return b.length ? b[b.length >> 1] : null; };
const r0 = x => (x == null || !Number.isFinite(x) ? '-' : Math.round(x));
const lines = [];
// an INFO line is reported (with what it would be) but neither passes nor fails GH
const line = (n, ok, text, info) => {
  if (info) { console.log(`INFO ${n}. ${text} (would ${ok === null ? 'have no data' : ok ? 'PASS' : 'FAIL'}; not gating)`); return; }
  lines.push({ n, ok, text }); console.log(`${ok === null ? ' ?  ' : ok ? 'PASS' : 'FAIL'} ${n}. ${text}`);
};
// line 10 (boot's first view) gates only with --gate-boot: the lead, 2026-12-11, until the ~25 s first-frame stall in
// _bliss_frame is fixed (boot_probe: in plain boots too, not memdiag's)
const GATE_BOOT = process.argv.includes('--gate-boot');

const rend = S.map(r => r.proc.renderer_mb), gpu = S.map(r => r.proc.gpu_mb);
console.log(`samples ${S.length}, ${(S[0].t / 1000).toFixed(0)}..${(S[S.length - 1].t / 1000).toFixed(0)} s`);
line(1, max(rend) <= 2400, `renderer private peak ${r0(max(rend))} MB (<= 2400; F 5601), end ${r0(rend[rend.length - 1])}`);
line(2, max(gpu) <= 2300, `GPU process private peak ${r0(max(gpu))} MB (<= 2300; F 3722), end ${r0(gpu[gpu.length - 1])}`);
const ab = S.map(r => r.mem.live && r.mem.live.audiobuffer ? r.mem.live.audiobuffer.mb : 0);
line(3, max(ab) <= 538, `live AudioBuffer peak ${r0(max(ab))} MB (<= 538 every sample)`);
const mt = S.map(r => r.meshTex).filter(Boolean);
const lastMt = mt[mt.length - 1] || {};
const mtRes = mt.map(m => m.residentMB);
const relN = (lastMt.released || 0) + (lastMt.budgetReleased || 0);
line(4, mt.length ? relN > 0 && mtRes[mtRes.length - 1] < max(mtRes) : null,
  `mesh textures released ${lastMt.released || 0} + budget ${lastMt.budgetReleased || 0}; resident MB peak ${r0(max(mtRes))}, end ${r0(mtRes[mtRes.length - 1])}`);
const tex = S.map(r => (r.mem.texture ? r.mem.texture.mb : null)).filter(x => x != null);
const under = tex.filter(x => x <= 1024).length;
line(5, tex.length ? under / tex.length >= 0.95 && max(tex) <= 1100 : null,
  `material + mesh texture MB <= 1024 in ${tex.length ? (100 * under / tex.length).toFixed(1) : '-'}% of samples, peak ${r0(max(tex))} (<= 1100)` +
  (S[S.length - 1].mem.texture ? `; budget ${S[S.length - 1].mem.texture.budget_mb}, evicted ${S[S.length - 1].mem.texture.evicted}` : ''));
// made.* counters are cumulative: rate a minute from minute 5 to the end
const after = S.filter(r => r.t >= 300000), a0 = after[0], a1 = after[after.length - 1];
const rate = k => (a0 && a1 && a1.t > a0.t ? (((a1.mem.gpu.made || {})[k] || 0) - ((a0.mem.gpu.made || {})[k] || 0)) / ((a1.t - a0.t) / 60000) : null);
// worst minute too: the counters per sample pair, scaled
let worstView = 0;
for (let i = 1; i < after.length; i++) {
  const d = ((after[i].mem.gpu.made || {}).View || 0) - ((after[i - 1].mem.gpu.made || {}).View || 0), dt = (after[i].t - after[i - 1].t) / 60000;
  if (dt > 0) worstView = Math.max(worstView, d / dt);
}
// VIEWS (2026-12-11, the lead): the canvas makes one view a frame (getCurrentTexture is a new texture each frame), so a
// rate a minute cannot pass at 60 fps. QUIET sample pairs (no upload job ran: <dir>/net_fail.json.tex): views a frame,
// frames counted by command encoders (one a frame when nothing uploads) <= 1.5. BURSTS: the views over that baseline
// per upload job <= VIEWS_PER_UPLOAD (2 x the figure after bliss 677e29a: one view per mip level; GH3d before it 16.7).
const VIEWS_PER_UPLOAD = 18;
const TX = (rd('net_fail.json.tex') || '').trim().split('\n').map(l => { try { return JSON.parse(l); } catch (e) { return null; } }).filter(r => r && r.uploads);
const upAt = t => { let b = null; for (const x of TX) { if (x.t <= t) b = x; else break; } return b ? b.uploads.done : 0; };
let qv = 0, qe = 0, bv = 0, be = 0, bu = 0;
for (let i = 1; i < after.length; i++) {
  const m = k => ((after[i].mem.gpu.made || {})[k] || 0) - ((after[i - 1].mem.gpu.made || {})[k] || 0);
  const u = upAt(after[i].t) - upAt(after[i - 1].t);
  if (u === 0) { qv += m('View'); qe += m('CommandEncoder'); } else { bv += m('View'); be += m('CommandEncoder'); bu += u; }
}
const perFrame = qe > 0 ? qv / qe : null, perUpload = bu > 0 && perFrame != null ? (bv - be * perFrame) / bu : null;
line(6, TX.length && perFrame != null ? perFrame <= 1.5 && (perUpload == null || perUpload <= VIEWS_PER_UPLOAD) : null,
  `views ${perFrame == null ? '-' : perFrame.toFixed(2)} per frame in quiet minutes (<= 1.5; ${qe} frames), ` +
  `${perUpload == null ? '-' : perUpload.toFixed(1)} per upload job in bursts (<= ${VIEWS_PER_UPLOAD}; ${bu} jobs); ` +
  `${r0(rate('View'))}/min overall, worst 10 s window ${r0(worstView)}/min; bind groups ${r0(rate('BindGroup'))}/min, encoders ${r0(rate('CommandEncoder'))}/min`);
const rooms = loud && loud.rooms ? loud.rooms : [];
const white = rooms.filter(r => r.meshTex && r.meshTex.whiteDrawn);
line(7, rooms.length ? white.length === 0 : null,
  `whiteDrawn 0 in every room shot: ${rooms.length} rooms, ${white.length} with white meshes` + (white.length ? ': ' + white.map(r => `${r.room} ${r.meshTex.whiteDrawn}`).join(', ') : ''));
const ur = S.map(r => r.unaccounted ? r.unaccounted.renderer_mb : null), ug = S.map(r => r.unaccounted ? r.unaccounted.gpu_mb : null);
// RAW AND ADJUSTED (the lead, 2026-12-12): a Playwright walk has DevTools' Network domain on, and the renderer keeps every
// response for it: the remainder probe measured that share on one build (20261212-2042, net against plain: +200 MB of
// renderer rest at the checkpoints). A raw-CDP walk (mem_walk --cdp, "walk driver: raw CDP" in walk.log) has none, so
// raw = adjusted. The gate reads the adjusted figure; both are printed. --devtools-mb N overrides the share.
const RAW_CDP = /walk driver: raw CDP/.test(log);
const DEVTOOLS_MB = process.argv.includes('--devtools-mb') ? +process.argv[process.argv.indexOf('--devtools-mb') + 1] : 200;
const devShare = RAW_CDP ? 0 : DEVTOOLS_MB;
const urAdj = max(ur) == null ? null : max(ur) - devShare;
line(8, urAdj <= 650 && max(ug) <= 1100, `remainders: renderer peak ${r0(urAdj)} adjusted (<= 650; raw ${r0(max(ur))}, ` +
  (RAW_CDP ? 'raw-CDP walk: no DevTools share' : `Playwright walk: minus DevTools Network's ${devShare}`) + `), GPU peak ${r0(max(ug))} (<= 1100)`);
const infraOk = (log.match(/memory-infra dump at [\d.]+ min: ok/g) || []).length, infraAll = (log.match(/memory-infra dump at [\d.]+ min/g) || []).length;
const infraFail = (log.match(/memory-infra dump at [\d.]+ min: (?!ok)/g) || []).length;
line(9, infraOk >= 3, `memory-infra dumps ok ${infraOk} (want 3; ${infraAll} lines, ${infraFail} not ok incl. retried tries)`);
const passed = lines.filter(l => l.ok === true).length;
// BOOT AND POP-IN (2026-12-11, the lead after GH3e): the first view textured within 5 s of the loading screen's end
// (bliss's popIn.boot.first_view_from_ready_ms; the start room reported beside it), and play's pop-in p95 < 0.5 s,
// max < 3 s. From the last .tex line that has them.
const popL = [...TX].reverse().find(x => x.popIn) || null, PB = popL && popL.popIn.boot;
const fv = PB && PB.first_view_from_ready_ms, sr = PB && PB.start_room_from_ready_ms;
line(10, PB && 'first_view_ms' in PB ? fv != null && fv <= 5000 : null,
  PB && 'first_view_ms' in PB ? `first view textured ${fv == null ? 'never' : (fv / 1000).toFixed(1) + ' s'} after the loading screen (<= 5 s; ${PB.view_n} materials${PB.view_timed_out ? ', stage timed out' : ''}), ` +
    `start room ${sr == null ? 'never' : (sr / 1000).toFixed(1) + ' s'} (${PB.room_n}${PB.room_timed_out ? ', timed out' : ''}); long tasks ${PB.long_tasks_ms} ms in boot` : 'no boot timeline (bliss before bd06d4f+1)',
  !GATE_BOOT);
// LINE 11 (the lead, 2026-12-11 after the fresh-wasm walk): pop-in ON SCREEN (bliss popIn.screen: materials on screen
// when first asked for, what the player sees) p95 <= 0.5 s. Line 12, INFO: the whole awake room after the walk's OP_GOTO
// teleport (popIn itself, the old line 11) and a room walked into after its portal's prefetch (popIn.warm: a material
// already loading or in at priority 1 when it became wanted here; 0 when it was in). A bliss before 2b852bc has no
// screen figure: line 11 then gates on the whole room, as before.
const PP = popL && popL.popIn, scr = PP && PP.screen, warm = PP && PP.warm;
const parts = PP && PP.parts ? `; parts p95: wait ${PP.parts.wait.p95_ms}, fetch ${PP.parts.fetch.p95_ms}` +
  (PP.parts.dwait ? `, dwait ${PP.parts.dwait.p95_ms}` : '') + `, decode ${PP.parts.decode.p95_ms}` : '';
line(11, PP ? (scr ? scr.p95_ms <= 500 : PP.p95_ms <= 500 && PP.max_ms <= 3000) : null,
  PP ? (scr ? `pop-in on screen p95 ${scr.p95_ms} ms (<= 500), max ${scr.max_ms} ms, n ${scr.n}` + parts +
              (PP.decodes ? `; decodes peak waiting ${PP.decodes.peak} of ${2 * PP.decodes.max}` : '')
            : `pop-in in play p95 ${PP.p95_ms} ms (<= 500), max ${PP.max_ms} ms (<= 3000), n ${PP.n} (no screen figure: bliss before 2b852bc)` + parts) : 'no popIn');
if (scr) line(12, warm ? warm.p95_ms <= 500 : null,
  `pop-in, whole awake room after a teleport: p95 ${PP.p95_ms} ms, max ${PP.max_ms}, n ${PP.n}; boot apart: n ${PB.n}, p95 ${PB.p95_ms} ms; ` +
  (warm ? `walked in after the portal's prefetch: p95 ${warm.p95_ms} ms (<= 500), max ${warm.max_ms}, n ${warm.n}, ${warm.zero || 0} already in` : 'no warm figure (bliss before the warm pop-in)'), true);

console.log(`\n${passed} of ${lines.length} pass` + (lines.some(l => l.ok === null) ? `, ${lines.filter(l => l.ok === null).length} without data` : ''));

// per room: peak and steady (median) over the samples inside [t_enter, t_leave]
const per = [];
if (rooms.length && rooms[0].t_enter != null) {
  const cols = [['rend', r => r.proc.renderer_mb], ['gpu', r => r.proc.gpu_mb], ['tex', r => (r.mem.texture ? r.mem.texture.mb : null)],
                ['audio', r => (r.mem.live && r.mem.live.audiobuffer ? r.mem.live.audiobuffer.mb : null)], ['wasm', r => r.mem.wasm && r.mem.wasm.reserved_mb]];
  // materials evicted by the texture budget while in the room (the .tex lines' running count; the lead, budget 960)
  const evAt = t => { let b = null; for (const x of TX) { if (x.t <= t) b = x; else break; } return b && b.evicted != null ? b.evicted : null; };
  console.log('\nroom'.padEnd(30) + cols.map(c => (c[0] + ' pk').padStart(9) + (c[0] + ' md').padStart(9)).join('') + '   n' + '  evict');
  for (const room of rooms) {
    const in_ = S.filter(r => r.t >= room.t_enter && r.t <= room.t_leave);
    const row = { room: room.room, n: in_.length };
    for (const [k, get] of cols) { const v = in_.map(get); row[k + '_peak'] = max(v); row[k + '_steady'] = med(v); }
    const e0 = evAt(room.t_enter), e1 = evAt(room.t_leave);
    row.evicted = e0 != null && e1 != null ? e1 - e0 : null;
    per.push(row);
    console.log(room.room.padEnd(29) + cols.map(c => String(r0(row[c[0] + '_peak'])).padStart(9) + String(r0(row[c[0] + '_steady'])).padStart(9)).join('') + String(in_.length).padStart(4) +
                String(row.evicted == null ? '-' : row.evicted).padStart(7));
  }
} else console.log('\n(no room times in loud.json: per-room table needs mem_walk.js 60530506 or later)');
if (jOut) fs.writeFileSync(jOut, JSON.stringify({ dir, lines, perRoom: per }, null, 1));
process.exit(passed === lines.length ? 0 : 1);
