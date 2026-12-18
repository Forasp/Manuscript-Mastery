#!/usr/bin/env node
// TEST FONTS, built here rather than shipped (tests/e2e_project_fonts.js). Three TrueType fonts whose
// every letter and digit is one block glyph, so text drawn in them is unmistakable by its WIDTH:
//
//   BlissTestBlock.ttf          static: each glyph 2000 units wide on a 1000-unit em, about twice
//                                any system font's letters (a label in it measures ~2x wider)
//   BlissTestVar[wght].ttf      VARIABLE, one axis wght 100..900 (default 100): the glyph is 1000
//                                units wide at 100 and 2000 at 900 (gvar on its right edge and its
//                                advance), so a label's width says which weight the browser used
//   BlissTestFeature.ttf        static, the block font with one OpenType feature, lnum: with it on, every
//                                block is 1000 units wide, so a label's width says whether it was on
//
//   node tests/fixtures/make_test_fonts.js <out dir>
//
// Only the tables a browser's font sanitizer wants: cmap glyf head hhea hmtx loca maxp name OS/2
// post, and fvar + gvar for the variable one. No dependency.
'use strict';
const fs = require('fs');
const path = require('path');

const UPEM = 1000;
const CHARS = [];                                       // A-Z a-z 0-9: the block glyph
for (let c = 0x41; c <= 0x5a; c++) CHARS.push(c);
for (let c = 0x61; c <= 0x7a; c++) CHARS.push(c);
for (let c = 0x30; c <= 0x39; c++) CHARS.push(c);

function be(n, bytes) { const b = Buffer.alloc(bytes); if (bytes === 2) b.writeUInt16BE(n & 0xffff); else b.writeUInt32BE(n >>> 0); return b; }
const u16 = n => be(n, 2), i16 = n => { const b = Buffer.alloc(2); b.writeInt16BE(n); return b; }, u32 = n => be(n, 4);
const fixed = v => u32(Math.round(v * 65536));
function checksum(buf) {
  const b = Buffer.concat([buf, Buffer.alloc((4 - buf.length % 4) % 4)]);
  let s = 0;
  for (let i = 0; i < b.length; i += 4) s = (s + b.readUInt32BE(i)) >>> 0;
  return s;
}

// glyph 0 .notdef (empty), 1 space (empty), 2 the block: a rectangle [50, 50]..[w-50, 700]
function glyfBlock(w) {
  const xs = [50, w - 50, w - 50, 50], ys = [50, 50, 700, 700];
  const parts = [i16(1), i16(50), i16(50), i16(w - 50), i16(700), u16(3) /* endPts */, u16(0) /* instructions */];
  parts.push(Buffer.from([1, 1, 1, 1]));               // on-curve, long x and y
  let px = 0, py = 0;
  for (const x of xs) { parts.push(i16(x - px)); px = x; }
  for (const y of ys) { parts.push(i16(y - py)); py = y; }
  const g = Buffer.concat(parts);
  return Buffer.concat([g, Buffer.alloc(g.length % 2)]);
}

function nameTable(family, extra = []) {
  const recs = [[1, family], [2, 'Regular'], [3, family + ' test'], [4, family], [6, family.replace(/\s/g, '')], ...extra];
  const strs = recs.map(([, s]) => Buffer.from(s, 'utf16le').swap16());
  const head = [u16(0), u16(recs.length), u16(6 + 12 * recs.length)];
  let off = 0;
  const entries = recs.map(([id], k) => { const e = Buffer.concat([u16(3), u16(1), u16(0x409), u16(id), u16(strs[k].length), u16(off)]); off += strs[k].length; return e; });
  return Buffer.concat([...head, ...entries, ...strs]);
}

function build(family, variable, feature) {
  const W0 = variable ? 1000 : 2000;
  const glyphs = [Buffer.alloc(0), Buffer.alloc(0), glyfBlock(W0)];
  const advances = [500, 400, W0];
  if (feature) { glyphs.push(glyfBlock(1000)); advances.push(1000); }   // 3: what lnum puts for the block
  const glyf = Buffer.concat(glyphs);
  const loca = Buffer.concat([0, ...glyphs.map((_, k) => glyphs.slice(0, k + 1).reduce((s, g) => s + g.length, 0))].map(o => u16(o / 2)));
  const head = Buffer.concat([fixed(1), fixed(1), u32(0) /* checkSumAdjustment, set below */, u32(0x5F0F3CF5),
    u16(0x000B), u16(UPEM), Buffer.alloc(8), Buffer.alloc(8), i16(0), i16(0), i16(2000), i16(1000),
    u16(0), u16(8), i16(2), i16(0) /* short loca */, i16(0)]);
  const hhea = Buffer.concat([fixed(1), i16(800), i16(-200), i16(0), u16(2000), i16(0), i16(0), i16(1950),
    i16(1), i16(0), i16(0), Buffer.alloc(8), i16(0), u16(glyphs.length)]);
  const hmtx = Buffer.concat(advances.map(a => Buffer.concat([u16(a), i16(a > 500 ? 50 : 0)])));
  const maxp = Buffer.concat([fixed(1), u16(glyphs.length), u16(4), u16(1), u16(0), u16(0), u16(2), u16(0), u16(0),
    u16(0), u16(0), u16(0), u16(0), u16(0), u16(0)]);
  // cmap format 4: space -> 1, the block for every char in CHARS -> 2 (one segment per char, then 0xFFFF)
  const segs = [[0x20, 0x20, 1], ...CHARS.map(c => [c, c, 2])].sort((a, b) => a[0] - b[0]);
  segs.push([0xffff, 0xffff, 0]);
  const delta = s => { const d = ((s[2] ? s[2] : 0) - s[0]) & 0xffff; return i16(d > 32767 ? d - 65536 : d); };
  const segX2 = segs.length * 2;
  let pow = 1, lg = 0; while (pow * 2 <= segs.length) { pow *= 2; lg++; }
  const sub = Buffer.concat([u16(4), u16(16 + segs.length * 8), u16(0), u16(segX2), u16(pow * 2), u16(lg), u16(segX2 - pow * 2),
    ...segs.map(s => u16(s[1])), u16(0), ...segs.map(s => u16(s[0])),
    ...segs.map(delta),
    ...segs.map(() => u16(0))]);
  const cmap = Buffer.concat([u16(0), u16(1), u16(3), u16(1), u32(12), sub]);
  const os2 = Buffer.concat([u16(4), i16(1000), u16(400), u16(5), u16(0), i16(650), i16(600), i16(0), i16(75), i16(650), i16(600),
    i16(0), i16(350), i16(50), i16(250), i16(0), Buffer.alloc(10), u32(1), u32(0), u32(0), u32(0), Buffer.from('BLIS'),
    u16(0x40), u16(0x20), u16(0x7a), i16(800), i16(-200), i16(0), u16(800), u16(200), u32(1), u32(0), i16(500), i16(700),
    u16(0), u16(0x20), u16(0)]);
  const post = Buffer.concat([fixed(3), fixed(0), i16(-100), i16(50), u32(0), u32(0), u32(0), u32(0), u32(0)]);
  const tables = { cmap, glyf, head, hhea, hmtx, loca, maxp, post, 'OS/2': os2 };
  // GSUB: script DFLT, one feature lnum, one single substitution, glyph 2 -> 3
  if (feature) tables.GSUB = Buffer.concat([fixed(1), u16(10), u16(30), u16(44),
    u16(1), Buffer.from('DFLT'), u16(8), u16(4), u16(0), u16(0), u16(0xffff), u16(1), u16(0),   // scripts
    u16(1), Buffer.from('lnum'), u16(8), u16(0), u16(1), u16(0),                                // features
    u16(1), u16(4), u16(1), u16(0), u16(1), u16(8), u16(1), u16(6), i16(1), u16(1), u16(1), u16(2)]);   // lookups
  if (!variable) tables.name = nameTable(family);
  else {
    tables.name = nameTable(family, [[256, 'Weight']]);
    // fvar: one axis, wght 100..900, default 100 (no named instances)
    tables.fvar = Buffer.concat([u16(1), u16(0), u16(16), u16(2), u16(1), u16(20), u16(0), u16(8),
      Buffer.from('wght'), fixed(100), fixed(100), fixed(900), u16(0), u16(256)]);
    // gvar: the block (glyph 2) at the axis's peak (+1.0 = wght 900) moves its right edge (points 1
    // and 2) and its advance (phantom point 5 of 8) +1000 in x; the other glyphs do not vary
    const deltaX = [0, 1000, 1000, 0, 0, 1000, 0, 0], deltaY = new Array(8).fill(0);
    const packWords = ds => Buffer.concat([Buffer.from([0x40 | (ds.length - 1)]), ...ds.map(d => i16(d))]);
    const packZeros = n => Buffer.from([0x80 | (n - 1)]);
    const data = Buffer.concat([Buffer.from([0]) /* point numbers: all points */, packWords(deltaX), packZeros(deltaY.length)]);
    const tupleHdr = Buffer.concat([u16(data.length), u16(0x8000 | 0x2000), i16(16384) /* peak +1.0, F2DOT14 */]);
    const g2 = Buffer.concat([u16(1), u16(4 + tupleHdr.length), tupleHdr, data]);
    const g2p = Buffer.concat([g2, Buffer.alloc(g2.length % 2)]);
    const nG = glyphs.length, offs = [0, 0, 0, g2p.length];
    const hdrLen = 20 + (nG + 1) * 2;
    tables.gvar = Buffer.concat([u16(1), u16(0), u16(1), u16(0), u32(hdrLen), u16(nG), u16(0), u32(hdrLen),
      ...offs.map(o => u16(o / 2)), g2p]);
  }
  // the font file: offset table, the directory (sorted by tag), the tables 4-aligned
  const tags = Object.keys(tables).sort();
  let pow2 = 1, lg2 = 0; while (pow2 * 2 <= tags.length) { pow2 *= 2; lg2++; }
  const dirLen = 12 + 16 * tags.length;
  let off = dirLen;
  const dir = [], bodies = [];
  for (const t of tags) {
    const b = tables[t], padded = Buffer.concat([b, Buffer.alloc((4 - b.length % 4) % 4)]);
    dir.push(Buffer.concat([Buffer.from(t.padEnd(4, ' ')), u32(checksum(b)), u32(off), u32(b.length)]));
    bodies.push(padded); off += padded.length;
  }
  const file = Buffer.concat([u32(0x00010000), u16(tags.length), u16(pow2 * 16), u16(lg2), u16(tags.length * 16 - pow2 * 16), ...dir, ...bodies]);
  // head.checkSumAdjustment
  const headOff = dir[tags.indexOf('head')].readUInt32BE(8);
  file.writeUInt32BE((0xB1B0AFBA - checksum(file)) >>> 0, headOff + 8);
  return file;
}

if (require.main === module) {
  const out = process.argv[2];
  if (!out) { console.error('usage: node tests/fixtures/make_test_fonts.js <out dir>'); process.exit(2); }
  fs.mkdirSync(out, { recursive: true });
  fs.writeFileSync(path.join(out, 'BlissTestBlock.ttf'), build('Bliss Test Block', false));
  fs.writeFileSync(path.join(out, 'BlissTestVar[wght].ttf'), build('Bliss Test Var', true));
  fs.writeFileSync(path.join(out, 'BlissTestFeature.ttf'), build('Bliss Test Feature', false, true));
  console.log('wrote BlissTestBlock.ttf, BlissTestVar[wght].ttf and BlissTestFeature.ttf to ' + out);
}
module.exports = { build };
