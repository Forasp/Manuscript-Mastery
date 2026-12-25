// ONE FILE, ONE FETCH AND ONE DECODE (shell/rhi_lighting.js ▸ shareRequest, shell/rhi_webgpu.js ▸ closeImg; Node only, no
// browser): materials that name the same map share one request and one decoded image, and the image is let go of only
// after the last of them has copied it, so no layer is ever handed a closed image.
//   node bliss/tests/texture_share.js
// The real texture queue (rhi_lighting.js, loadMaterial -> the queue -> the decode) against a fake network that counts
// each file's fetches, a fake decoder whose images report when they are closed, and a fake GPU side that "uploads"
// each map after a random delay using the real closeImg from rhi_webgpu.js. Checked:
//   1. many materials naming the same maps at once: one fetch per file; every upload sees a live image; each image is
//      closed exactly once, after its last upload, and nothing is left held;
//   2. one material naming one file for two layers: two uses, two closes, one real close (no image left open);
//   3. a material asking while the image is decoded and still held: handed over at once, no fetch; closed after both;
//   4. after the last close: the next ask fetches anew and gets a live image;
//   5. a user cancelled before the fetch starts leaves; the others still get the image; all cancelled: no fetch;
//   5b. the last user cancelled and the file asked for again at once: a request of its own, not the cancelled one's null;
//   6. a failed fetch: every user gets null (a layer filled from the first image, as before), and the next ask retries.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

let fails = 0;
const ok = (c, m) => { if (c) console.log('  ok   ' + m); else { fails++; console.log('  FAIL ' + m); } };
const sleep = ms => new Promise(r => setTimeout(r, ms));

const LIGHT = fs.readFileSync(path.join(__dirname, '..', 'shell', 'rhi_lighting.js'), 'utf8');
const GPU = fs.readFileSync(path.join(__dirname, '..', 'shell', 'rhi_webgpu.js'), 'utf8');
// the real closeImg, as rhi_webgpu.js has it
const a = GPU.indexOf('  const closeImg = x => {');
const b = GPU.indexOf('\n  };', a);
if (a < 0 || b < 0) { console.log('FAIL: closeImg not found in rhi_webgpu.js'); process.exit(1); }
const CLOSE_SRC = GPU.slice(a, b + 5);

function makePage(opts) {
  opts = opts || {};
  const net = { fetches: {}, fail: new Set(), gate: null };
  const images = [];                                       // every decoded image
  const uploads = [];                                      // { mat, slot, alive, img }
  const ctx = { console: { log() {}, warn() {}, error: console.error }, performance, setTimeout, clearTimeout, navigator: {}, self: {},
                Blob, Response, Promise, Map, Set, URL };
  ctx.window = ctx;
  ctx.fetch = async url => {
    net.fetches[url] = (net.fetches[url] || 0) + 1;
    if (net.gate) await net.gate;
    await sleep(2 + Math.random() * 6);
    if (net.fail.has(url)) return new Response('no', { status: 404 });
    return new Response(new Uint8Array(16), { status: 200, headers: { 'content-type': 'image/png' } });
  };
  ctx.createImageBitmap = async () => {
    const img = { id: images.length, width: 8, height: 8, closes: 0, close() { this.closes++; this.width = 0; this.height = 0; } };
    images.push(img);
    return img;
  };
  // the GPU side: the real closeImg; setMaterial takes each map (a list: the layers) and closes it once "uploaded"
  vm.createContext(ctx);
  vm.runInContext('var HELD = { bytes: 0, map: new Map(), peak: 0, onRelease: null };\n' + CLOSE_SRC + '\nthis.closeImg = closeImg;', ctx);
  const closeImg = ctx.closeImg;
  // an upload runs after a random delay, or (opts.hold) only once the test lets the held ones go (P.release())
  const held = [];
  const later = fn => opts.hold ? held.push(fn) : setTimeout(fn, 1 + Math.random() * (opts.uploadMs || 12));
  ctx.BlissWebGPU = {
    setMaterial(name, def, imgs) {
      if (!imgs) return { name };
      for (const slot of ['base', 'normal', 'orm', 'emissive']) {
        const src = imgs[slot];
        if (!src) continue;
        Promise.resolve(src).then(img => {
          const list = Array.isArray(img) ? img : [img];
          for (const x of list) {
            if (!x) continue;
            later(() => { uploads.push({ mat: name, slot, alive: x.width > 0, img: x }); closeImg(x); });
          }
        });
      }
      return { name };
    },
    materialBaseIn: () => false,
  };
  vm.runInContext(LIGHT + '\n;this.BL = BlissLighting;', ctx);
  return { BL: ctx.BL, net, images, uploads, release() { const f = held.splice(0); f.forEach(g => g()); } };
}
const settle = async (P, ms) => { await sleep(ms || 150); };
const allClosedOnce = imgs => imgs.every(i => i.closes === 1);

(async () => {
  console.log('TEXTURE SHARE');

  // 1. many materials, the same maps, at once
  {
    const P = makePage();
    const N = 40;
    for (let i = 0; i < N; i++)
      P.BL.loadMaterial('m' + i, { base_map: 'wood_base.jpg', normal_map: 'wood_normal.png', orm_map: 'orm_' + (i % 4) + '.png' }, f => 'http://h/' + f);
    await settle(P, 400);
    const f = P.net.fetches;
    ok(f['http://h/wood_base.jpg'] === 1 && f['http://h/wood_normal.png'] === 1, `${N} materials, one shared base and normal: fetched once each (${f['http://h/wood_base.jpg']}, ${f['http://h/wood_normal.png']})`);
    ok([0, 1, 2, 3].every(k => f['http://h/orm_' + k + '.png'] === 1), 'four orm maps among them: once each');
    ok(P.images.length === 6, `six files, six decodes (${P.images.length})`);
    ok(P.uploads.length === N * 3 && P.uploads.every(u => u.alive), `every one of the ${N * 3} uploads saw a live image (${P.uploads.filter(u => u.alive).length})`);
    ok(allClosedOnce(P.images), 'each image closed exactly once, after its last upload');
    const st = P.BL.streamStats();
    ok(st.sharing === 0, `nothing left held for sharing (${st.sharing})`);
    ok(st.requested === N * 3 && st.shared + st.reused === N * 3 - 6, `counts: ${st.requested} asked, ${st.shared} joined a request, ${st.reused} joined a held image`);
  }

  // 2. one file named for two layers of one material
  {
    const P = makePage();
    P.BL.loadMaterial('v', { base_maps: ['a.png', 'b.png', 'a.png'] }, f => 'http://h/' + f);
    await settle(P);
    const A = P.images.find(i => P.uploads.some(u => u.img === i));
    ok(P.net.fetches['http://h/a.png'] === 1 && P.images.length === 2, 'a file twice in a layer list: fetched and decoded once');
    ok(P.uploads.length === 3 && P.uploads.every(u => u.alive), 'all three layers uploaded from live images');
    ok(allClosedOnce(P.images) && P.BL.streamStats().sharing === 0, 'two uses, two closes, one real close: nothing left open');
  }

  // 3 + 4. joining a held image; after the last close, a new fetch
  {
    const P = makePage({ hold: true });                    // uploads wait for P.release(): the image stays held
    const until = async (f, ms) => { const t = Date.now(); while (!f() && Date.now() - t < (ms || 3000)) await sleep(5); };
    P.BL.loadMaterial('first', { base_map: 'c.png' }, f => 'http://h/' + f);
    await until(() => P.images.length === 1); await sleep(20);
    ok(P.images.length === 1 && P.images[0].width > 0 && P.uploads.length === 0, 'the first material\'s image is decoded and held');
    P.BL.loadMaterial('second', { base_map: 'c.png' }, f => 'http://h/' + f);
    await sleep(50);
    P.release();
    await sleep(20);
    ok(P.net.fetches['http://h/c.png'] === 1 && P.images.length === 1, 'the second, asking while it is held: handed the same image, no fetch');
    ok(P.uploads.length === 2 && P.uploads.every(u => u.alive) && P.images[0].closes === 1, 'both uploaded from it live; closed once, after both');
    ok(P.BL.streamStats().reused === 1, 'counted as reused');
    P.BL.loadMaterial('third', { base_map: 'c.png' }, f => 'http://h/' + f);
    await until(() => P.images.length === 2); await sleep(20);
    P.release();
    await sleep(20);
    ok(P.net.fetches['http://h/c.png'] === 2 && P.images.length === 2 && P.uploads[2] && P.uploads[2].alive,
       'after the last close: the next ask fetches anew, and its upload sees a live image');
  }

  // 5. cancels before the fetch starts
  {
    const P = makePage();
    let open; P.net.gate = new Promise(r => { open = r; });   // the network holds every fetch: the queue's 6 fill, the rest wait
    for (let i = 0; i < 6; i++) P.BL.loadMaterial('fill' + i, { base_map: 'fill' + i + '.png' }, f => 'http://h/' + f);
    await sleep(5);
    P.BL.loadMaterial('x', { base_map: 'd.png' }, f => 'http://h/' + f);
    P.BL.loadMaterial('y', { base_map: 'd.png' }, f => 'http://h/' + f);
    P.BL.loadMaterial('z', { base_map: 'e.png' }, f => 'http://h/' + f);
    await sleep(5);
    P.BL.loadMaterial('x', { base_map: 'other.png' }, f => 'http://h/' + f);   // x no longer wants d.png: its user leaves
    P.BL.loadMaterial('z', { base_map: 'other2.png' }, f => 'http://h/' + f);  // z was e.png's only user
    open(); P.net.gate = null;
    await settle(P, 400);
    ok(P.net.fetches['http://h/d.png'] === 1 && P.uploads.some(u => u.mat === 'y' && u.alive), 'one user cancelled: the other still gets the image, fetched once');
    ok(!P.net.fetches['http://h/e.png'], 'every user cancelled before it started: never fetched');
    ok(allClosedOnce(P.images) && P.BL.streamStats().sharing === 0, 'everything closed once, nothing left held');
  }

  // 5b. the last user cancels and, in the same moment, another material asks for the file: it gets its own request,
  //     never the cancelled one's null
  {
    const P = makePage();
    let open; P.net.gate = new Promise(r => { open = r; });
    for (let i = 0; i < 6; i++) P.BL.loadMaterial('fill' + i, { base_map: 'fill' + i + '.png' }, f => 'http://h/' + f);
    await sleep(5);
    P.BL.loadMaterial('z', { base_map: 'e.png' }, f => 'http://h/' + f);
    await sleep(5);
    P.BL.loadMaterial('z', { base_map: 'other2.png' }, f => 'http://h/' + f);   // z, e.png's only user, leaves...
    P.BL.loadMaterial('w', { base_map: 'e.png' }, f => 'http://h/' + f);        // ...and w asks for it at once
    open(); P.net.gate = null;
    await settle(P, 400);
    ok(P.net.fetches['http://h/e.png'] === 1 && P.uploads.some(u => u.mat === 'w' && u.slot === 'base' && u.alive),
       'a file asked for again just as its last user cancelled: fetched once, for the new asker, who gets a live image');
    ok(allClosedOnce(P.images) && P.BL.streamStats().sharing === 0, 'everything closed once, nothing left held');
  }

  // 6. a failed fetch
  {
    const P = makePage();
    P.net.fail.add('http://h/gone.png');
    P.BL.loadMaterial('p', { base_map: 'gone.png' }, f => 'http://h/' + f);
    P.BL.loadMaterial('q', { base_map: 'gone.png' }, f => 'http://h/' + f);
    await settle(P, 300);
    ok(P.net.fetches['http://h/gone.png'] === 1 && P.uploads.length === 0, 'a missing file: asked once for both, nothing uploaded (both got null)');
    P.net.fail.delete('http://h/gone.png');
    P.BL.loadMaterial('r', { base_map: 'gone.png' }, f => 'http://h/' + f);
    await settle(P, 300);
    ok(P.net.fetches['http://h/gone.png'] === 2 && P.uploads.length === 1 && P.uploads[0].alive, 'the next ask after a failure fetches again');
  }

  console.log(fails ? `TEXTURE SHARE: FAIL (${fails})` : 'TEXTURE SHARE: PASS');
  process.exit(fails ? 1 : 0);
})();
