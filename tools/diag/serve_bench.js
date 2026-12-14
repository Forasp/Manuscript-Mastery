// serve.py's own time per texture: what a fetch of one published map costs the dev server, no browser involved.
// The GH walk (20261212-1900) has on-screen pop-in waiting in the texture queue (wait p95 1692 ms) behind fetches that
// take 51 ms each, 6 at a time: ~118 maps a second. This says how much of the 51 ms is the server (and Python) and how
// much is the page (its main thread, the browser's connection pool), so the lever is chosen on a number, not a guess.
//
// node tools/diag/serve_bench.js [--web build/web/bliss] [--n 300] [--port 8381]
// Starts its own serve.py (--bind 127.0.0.1, a port outside 8400-8899 so never the director's 8460), reads N of the published
// .jpg maps at 1 and at 6 at a time (6 = the browser's per-host cap on HTTP/1.1), and the same files from disk; prints
// per-request p50/p95/max, requests a second and MB a second. Stops only the server it started (its own PID tree).
'use strict';
const fs = require('fs'), path = require('path'), cp = require('child_process'), http = require('http');
const arg = (k, d) => { const i = process.argv.indexOf('--' + k); return i > 0 ? process.argv[i + 1] : d; };
const ROOT = path.resolve(__dirname, '..', '..');
const WEB = path.resolve(arg('web', path.join(ROOT, 'build', 'web', 'bliss')));
const N = +arg('n', 300), PORT = +arg('port', 8381);
if (PORT >= 8400 && PORT <= 8899) { console.error('pick a port outside 8400-8899 (the playtest build runs on 8460)'); process.exit(2); }
const ADIR = path.join(WEB, 'published', 'assets');
const files = fs.readdirSync(ADIR).filter(f => /\.jpe?g$/i.test(f)).sort().slice(0, N);
const sizes = files.map(f => fs.statSync(path.join(ADIR, f)).size);
const agent = new http.Agent({ keepAlive: true, maxSockets: 6 });
const get = (url) => new Promise((res, rej) => {
  const t0 = process.hrtime.bigint();
  http.get(url, { agent }, r => { let n = 0; r.on('data', d => { n += d.length; }); r.on('end', () => res({ ms: Number(process.hrtime.bigint() - t0) / 1e6, n, code: r.statusCode })); }).on('error', rej);
});
const stats = (ms, bytes, wall) => {
  const v = ms.slice().sort((a, b) => a - b), q = p => v[Math.min(v.length - 1, Math.floor(p * v.length))];
  return `p50 ${q(0.5).toFixed(1)} ms, p95 ${q(0.95).toFixed(1)}, max ${v[v.length - 1].toFixed(1)}; ${(v.length / wall * 1000).toFixed(0)} req/s, ${(bytes / 1048576 / wall * 1000).toFixed(1)} MB/s`;
};
async function run(base, conc) {
  const ms = []; let bytes = 0, i = 0; const t0 = Date.now();
  await Promise.all(Array.from({ length: conc }, async () => {
    while (i < files.length) { const f = files[i++]; const r = await get(base + '/published/assets/' + encodeURIComponent(f)); if (r.code !== 200) throw new Error(f + ' HTTP ' + r.code); ms.push(r.ms); bytes += r.n; }
  }));
  return stats(ms, bytes, Date.now() - t0);
}
(async () => {
  const total = sizes.reduce((a, b) => a + b, 0);
  console.log(`${files.length} maps, ${(total / 1048576).toFixed(1)} MB, mean ${(total / files.length / 1024).toFixed(0)} KB, from ${ADIR}`);
  { const ms = []; const t0 = Date.now(); for (const f of files) { const a = process.hrtime.bigint(); fs.readFileSync(path.join(ADIR, f)); ms.push(Number(process.hrtime.bigint() - a) / 1e6); }
    console.log('disk read          ' + stats(ms, total, Date.now() - t0)); }
  const srv = cp.spawn('python', [path.join(ROOT, 'bliss', 'server', 'serve.py'), '--root', WEB, '--projects-dir', path.join(ROOT, 'project'),
                                  '--port', String(PORT), '--bind', '127.0.0.1'], { cwd: path.join(ROOT, 'bliss'), stdio: ['ignore', 'ignore', 'pipe'] });
  srv.stderr.on('data', () => {});
  const stop = () => { try { cp.spawnSync('taskkill', ['/T', '/F', '/PID', String(srv.pid)]); } catch (e) {} };
  try {
    const base = `http://127.0.0.1:${PORT}`;
    let up = false;
    for (let k = 0; k < 240 && srv.exitCode === null && !up; k++) { try { up = (await get(base + '/game.html')).code === 200; } catch (e) {} if (!up) await new Promise(r => setTimeout(r, 250)); }
    if (!up) throw new Error('serve.py did not come up on ' + PORT);
    await run(base, 6);                                                   // warm the OS file cache and the sockets
    console.log('serve.py, 1 at a time ' + await run(base, 1));
    console.log('serve.py, 6 at a time ' + await run(base, 6));
  } finally { stop(); agent.destroy(); }
})().catch(e => { console.error(e.message); process.exitCode = 1; });
