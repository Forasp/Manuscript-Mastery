#!/usr/bin/env node
// A PLAIN STATIC FILE SERVER, for checking an exported bundle (docs/shipping.md).
//
// It serves a directory and nothing else: no /api, no project routes, no rewriting. That is
// what a static host gives a game, so a bundle that boots here needs nothing more. It answers
// HTTP Range requests unless told not to (--no-range answers 200 with the whole file, as some
// hosts do), so both of the bundle's ways of reading its packs can be checked. It binds
// 127.0.0.1 only and records every request (the boot check reads them).
//
//   node tools/static_server.js --root <dir> [--port 8370] [--no-range]
//   const { startStaticServer } = require('./tools/static_server.js');
//   const s = await startStaticServer({ root, port: 0, range: true });  // s.url, s.requests, s.close()
'use strict';
const fs = require('fs');
const http = require('http');
const path = require('path');

const TYPES = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8',
  '.json': 'application/json', '.wasm': 'application/wasm', '.png': 'image/png',
  '.webp': 'image/webp', '.avif': 'image/avif', '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg', '.svg': 'image/svg+xml',
  '.ogg': 'audio/ogg', '.mp3': 'audio/mpeg', '.wav': 'audio/wav', '.ttf': 'font/ttf',
  '.otf': 'font/otf', '.woff': 'font/woff', '.woff2': 'font/woff2', '.ico': 'image/x-icon',
};

// answer(path): a test's own answer for one request ({ status, body }), or nothing for the file itself
function startStaticServer({ root, port = 0, range = true, log = false, answer = null } = {}) {
  const base = path.resolve(root);
  const requests = [];
  const server = http.createServer((req, res) => {
    const u = new URL(req.url, 'http://x');
    let rel = decodeURIComponent(u.pathname);
    if (rel.endsWith('/')) rel += 'index.html';
    const file = path.resolve(base, '.' + rel);
    const rec = { method: req.method, path: u.pathname, range: req.headers.range || null, status: 0, bytes: 0 };
    requests.push(rec);
    const done = (status, headers, body) => {
      rec.status = status; rec.bytes = body ? body.length : 0;
      res.writeHead(status, headers); res.end(body);
      if (log) console.log(`${status} ${req.method} ${u.pathname}${rec.range ? ' ' + rec.range : ''} ${rec.bytes}`);
    };
    if (req.method !== 'GET' && req.method !== 'HEAD') return done(405, {}, null);
    const own = answer && answer(u.pathname);
    if (own) return done(own.status, { 'Content-Type': own.type || 'text/html' }, Buffer.from(own.body || ''));
    if (!file.startsWith(base + path.sep) && file !== base) return done(403, {}, null);
    let st = null;
    try { st = fs.statSync(file); } catch (e) { st = null; }
    if (!st || !st.isFile()) return done(404, { 'Content-Type': 'text/plain' }, Buffer.from('not found'));
    const type = TYPES[path.extname(file).toLowerCase()] || 'application/octet-stream';
    const m = range && req.headers.range && /^bytes=(\d+)-(\d*)$/.exec(req.headers.range);
    if (m) {
      const a = +m[1], b = m[2] === '' ? st.size - 1 : Math.min(+m[2], st.size - 1);
      if (a > b || a >= st.size)
        return done(416, { 'Content-Range': `bytes */${st.size}` }, null);
      const fd = fs.openSync(file, 'r');
      const body = Buffer.alloc(b - a + 1);
      fs.readSync(fd, body, 0, body.length, a);
      fs.closeSync(fd);
      return done(206, { 'Content-Type': type, 'Content-Length': body.length,
                         'Content-Range': `bytes ${a}-${b}/${st.size}`, 'Accept-Ranges': 'bytes' },
                  req.method === 'HEAD' ? null : body);
    }
    const body = fs.readFileSync(file);
    return done(200, { 'Content-Type': type, 'Content-Length': body.length,
                       ...(range ? { 'Accept-Ranges': 'bytes' } : {}) },
                req.method === 'HEAD' ? null : body);
  });
  return new Promise((resolve, reject) => {
    server.on('error', reject);
    server.listen(port, '127.0.0.1', () => {
      const p = server.address().port;
      resolve({ url: `http://127.0.0.1:${p}/`, port: p, requests,
                close: () => new Promise(r => server.close(() => r())) });
    });
  });
}

module.exports = { startStaticServer };

if (require.main === module) {
  const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
  const root = arg('root', null);
  if (!root) { console.error('usage: node tools/static_server.js --root <dir> [--port N] [--no-range]'); process.exit(2); }
  startStaticServer({ root, port: +arg('port', 8370), range: !process.argv.includes('--no-range'), log: true })
    .then(s => console.log(`serving ${path.resolve(root)} at ${s.url} (range ${!process.argv.includes('--no-range')})`));
}
