// Helpers for Tripo Studio's image page (studio.tripo3d.ai/workspace/generate-image), run in the Claude built-in
// browser pane with javascript_tool. Paste the whole file once after each page load. See art/tripo/RUNBOOK.md.
window.mmLoadAll = async (rounds = 25) => {           // scroll the history so older jobs are in the DOM
  const sc = [...document.querySelectorAll('*')].filter(e => e.scrollHeight > e.clientHeight + 200 && /auto|scroll/.test(getComputedStyle(e).overflowY));
  for (let i = 0; i < rounds; i++) { sc.forEach(e => e.scrollTop = e.scrollHeight); await new Promise(r => setTimeout(r, 1100)); }
  sc.forEach(e => e.scrollTop = 0);
};
// the output images of the job whose prompt starts with prefix ([] if not ready)
window.mmOutFor = (prefix) => {
  const b = [...document.querySelectorAll('button')].find(b => b.innerText.trim().startsWith(prefix));
  if (!b) return null;
  let el = b;
  for (let k = 0; k < 10 && el; k++) {
    el = el.parentElement;
    const ims = [...new Set([...el.querySelectorAll('img')].map(i => i.src).filter(s => /generate-image\//.test(s)))];
    if (ims.length > 4) return [];
    if (ims.length) return ims.sort((a, c) => ((a.match(/image_(\d)/) || [0, 0])[1]) - ((c.match(/image_(\d)/) || [0, 0])[1]));
  }
  return [];
};
window.mmCrop = async (src, k, n) => {               // column k of n of an image, as a PNG blob
  const b = await (await fetch(src)).blob(); const bm = await createImageBitmap(b); const w = bm.width / n;
  const c = new OffscreenCanvas(Math.round(w), bm.height);
  c.getContext('2d').drawImage(bm, Math.round(k * w), 0, Math.round(w), bm.height, 0, 0, Math.round(w), bm.height);
  return await c.convertToBlob({ type: 'image/png' });
};
window.mmClearRefs = async () => {
  for (let k = 0; k < 6; k++) {
    const im = [...document.images].find(i => i.src.startsWith('blob:') || (/tripo-studio\/\d+\/.*input\./.test(i.src) && i.closest('.overflow-x-auto')));
    if (!im) break; const b = im.parentElement.querySelector('button'); if (!b) break; b.click(); await new Promise(r => setTimeout(r, 500));
  }
};
window.mmSetRef = async (blob, name) => {
  const inp = document.querySelector('input[type=file]'); const dt = new DataTransfer();
  dt.items.add(new File([blob], name, { type: 'image/png' })); inp.files = dt.files;
  inp.dispatchEvent(new Event('change', { bubbles: true })); await new Promise(r => setTimeout(r, 2500));
};
window.mmSetCount = (n) => {
  const lab = [...document.querySelectorAll('*')].find(e => e.childElementCount === 0 && e.innerText?.trim() === 'Number of Images');
  let g = lab; for (let i = 0; i < 4; i++) { g = g.parentElement; const bs = [...g.querySelectorAll('button')].filter(b => /^[1-4]$/.test(b.innerText.trim())); if (bs.length === 4) { bs[n - 1].click(); return true; } }
  return false;
};
window.mmSetAspect = (label) => {
  const g = [...document.querySelectorAll('button')].find(b => b.innerText.trim() === '1:1').parentElement;
  const b = [...g.children].find(c => c.innerText.trim() === label); if (b) { b.click(); return true; } return false;
};
window.mmFree = () => +((document.body.innerText.match(/Free (\d+)\/1000/) || [])[1] || -1);
window.mmBalance = () => +(((document.querySelector('header') || document.body).innerText.match(/\b\d{4,6}\b/) || [])[0] || -1);
// generate with the current prompt settings; returns {f0, f1, cost}: cost must be '0' (free images only)
window.mmGen = async (text) => {
  const ta = document.querySelector('textarea'); const set = Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype, 'value').set;
  set.call(ta, text); ta.dispatchEvent(new Event('input', { bubbles: true })); await new Promise(r => setTimeout(r, 500));
  const cost = (document.body.innerText.match(/\n(\d+)\n\d*\n?Generate Image/) || [])[1]; const f0 = window.mmFree();
  if (cost !== '0') return { f0, f1: f0, cost };
  [...document.querySelectorAll('button')].find(b => b.innerText.trim() === 'Generate Image').click();
  await new Promise(r => setTimeout(r, 3000)); return { f0, f1: window.mmFree(), cost };
};
window.mmCLEAN = ' Redraw only the object in the reference image as one clean game asset for 3D modelling: the same design, carving, materials and colours, standing alone and complete, empty, nothing on or around it (no lamps, candles, books, scrolls, papers, cushions, coats or props), shown whole in a front three-quarter view, centred with margin, on a plain light grey background, soft even light, no shadows on the floor, no text. Stylized hand-painted game art.';
// one clean source: job {id, concept (prompt prefix of the concept job), img (0-3), k, n (crop column), desc}
window.mmRunJob = async (j) => {
  await window.mmClearRefs();
  const src = window.mmOutFor(j.concept)[j.img]; const blob = await window.mmCrop(src, j.k, j.n);
  await window.mmSetRef(blob, j.id + '.png'); window.mmSetCount(1); window.mmSetAspect('3:4');
  return await window.mmGen('MMSRC ' + j.id + ': ' + j.desc + window.mmCLEAN);
};
// a queue: push jobs onto window.mmQueue; progress in window.mmQlog; stops on any non-zero cost
window.mmQueue = window.mmQueue || []; window.mmQlog = window.mmQlog || [];
if (window.mmQtimer) clearInterval(window.mmQtimer);
window.mmQbusy = false;
window.mmQtimer = setInterval(async () => {
  if (window.mmQbusy || !window.mmQueue.length) return; window.mmQbusy = true;
  try {
    const j = window.mmQueue[0]; const r = await window.mmRunJob(j);
    if (r.cost !== '0') { window.mmQlog.push('STOP cost ' + r.cost); window.mmQueue = []; }
    else if (r.f1 > r.f0) { window.mmQueue.shift(); window.mmQlog.push(j.id + ' ' + r.f0 + '->' + r.f1); }
  } catch (e) { window.mmQlog.push('ERR ' + j?.id + ' ' + e); window.mmQueue.shift(); } finally { window.mmQbusy = false; }
}, 9000);
// sources -> Tripo upload: mmSrcInfo(id) fetches the clean image ({ready,size,type}); after
// tripo_create_image_upload_grant(type,size), mmPutSrc(id, upload_url, owner_header) PUTs it (returns 200)
window.mmSrcUrl = (id) => { const r = window.mmOutFor('MMSRC ' + id + ':'); return (r && r.length) ? r[0] : null; };
window.mmSrcInfo = async (id) => {
  const u = window.mmSrcUrl(id); if (!u) return { ready: false };
  const b = await (await fetch(u)).blob(); window.mmBlobs = window.mmBlobs || {}; window.mmBlobs[id] = b;
  return { ready: true, size: b.size, type: b.type };
};
window.mmPutSrc = async (id, url, owner) => {
  const b = window.mmBlobs[id];
  const r = await fetch(url, { method: 'PUT', body: b, headers: { 'Content-Type': b.type, 'If-None-Match': '*', 'X-Amz-Meta-Owner-User-Id': owner } });
  return r.status;
};
// whole bookcases (2026-12-05): straight-front sources. A job {id, concept, img, k, n, desc}; the prompt is tagged
// 'MMFRONT <id>:'. Set window.mmRunJob = window.mmRunFront to drive the queue with front views.
window.mmFRONT = ' Redraw only the bookcase in the reference image as one clean game asset for 3D modelling: the same design, carving, statues, materials and colours, standing alone and complete, all shelves empty, nothing on or around it (no lamps, candles, books, cushions or props). Shown in a straight-on FRONT ELEVATION view, camera exactly level with its centre and square to its front, no perspective, no three-quarter angle, symmetric, the whole bookcase centred with margin, on a plain light grey background, soft even light, no floor shadow, no text. Stylized hand-painted game art.';
window.mmRunFront = async (j) => {
  await window.mmClearRefs();
  const src = window.mmOutFor(j.concept)[j.img]; const blob = await window.mmCrop(src, j.k, j.n);
  await window.mmSetRef(blob, j.id + '.png'); window.mmSetCount(1); window.mmSetAspect('3:4');
  return await window.mmGen('MMFRONT ' + j.id + ': ' + j.desc + window.mmFRONT);
};
// fetch a front source into window.mmBlobs[id] with its real image type (Studio serves application/octet-stream)
window.mmFrontInfo = async (id) => {
  const r = window.mmOutFor('MMFRONT ' + id + ':'); if (!r || !r.length) return { ready: false };
  const b = await (await fetch(r[0])).blob(); const h = new Uint8Array(await b.slice(0, 12).arrayBuffer());
  const t = (h[0] == 0x89 && h[1] == 0x50) ? 'image/png' : (h[0] == 0xFF && h[1] == 0xD8) ? 'image/jpeg' : (h[8] == 0x57 && h[9] == 0x45) ? 'image/webp' : '?';
  window.mmBlobs = window.mmBlobs || {}; window.mmBlobs[id] = new Blob([b], { type: t });
  return { ready: true, size: b.size, type: t };
};
'mm helpers loaded';
