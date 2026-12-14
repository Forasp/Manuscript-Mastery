// WHERE PROJECTS LIVE — the node side's one answer. Twin of server/projects_dir.py, which
// documents the rules in full; the two must agree rule for rule (tests/e2e_projects_dir.js
// holds them to it).
//
// BLISS_PROJECTS_DIR is a list (path.delimiter: ';' on Windows, ':' elsewhere). Each entry is
// a directory OF projects, or a project itself (it holds project.json: named by project.json's
// "name", else its directory). <engine>/projects is always searched last; the first entry that
// has a name wins; new projects go in the first directory of projects.
'use strict';
const fs = require('fs');
const path = require('path');

const ENV = 'BLISS_PROJECTS_DIR';
const REPO = path.join(__dirname, '..');
const DEFAULT = path.join(REPO, 'projects');
const SAFE_PROJECT = /^[\w-]{1,32}$/;

const norm = p => {
  const r = path.resolve(p);
  return process.platform === 'win32' ? r.toLowerCase() : r;
};
const expand = p => (p.startsWith('~') ? path.join(require('os').homedir(), p.slice(1)) : p);

function entries() {
  const raw = process.env[ENV] || '';
  const out = [], seen = new Set();
  for (let e of [...raw.split(path.delimiter), DEFAULT]) {
    e = e.trim();
    if (!e) continue;
    e = path.resolve(expand(e));
    if (seen.has(norm(e))) continue;
    seen.add(norm(e));
    out.push(e);
  }
  return out;
}

function mountedName(d) {
  const pj = path.join(d, 'project.json');
  let st;
  try { st = fs.statSync(pj); } catch (e) { return null; }
  if (!st.isFile()) return null;
  let name = null;
  try { name = JSON.parse(fs.readFileSync(pj, 'utf8')).name; } catch (e) { name = null; }
  if (typeof name === 'string' && SAFE_PROJECT.test(name)) return name;
  const base = path.basename(path.resolve(d));
  return SAFE_PROJECT.test(base) ? base : null;
}

function roots() {
  return entries().map(e => ({ path: e, kind: mountedName(e) ? 'project' : 'dir' }));
}

function primary() {
  const r = roots().find(x => x.kind === 'dir');
  return r ? r.path : DEFAULT;
}

const isDir = d => { try { return fs.statSync(d).isDirectory(); } catch (e) { return false; } };

function find(name) {
  if (!SAFE_PROJECT.test(name || '')) return null;
  for (const r of roots()) {
    if (r.kind === 'project') { if (mountedName(r.path) === name) return r.path; }
    else if (isDir(path.join(r.path, name))) return path.join(r.path, name);
  }
  return null;
}

// Where project `name` is, or where it would be created. Throws on a bad name.
function projectDir(name, ...sub) {
  if (!SAFE_PROJECT.test(name || '')) throw new Error('bad project name');
  const base = find(name) || path.join(primary(), name);
  return sub.length ? path.join(base, ...sub) : base;
}

function isMounted(name) {
  const d = find(name);
  return !!d && roots().some(r => r.kind === 'project' && norm(r.path) === norm(d));
}

function listing() {
  const out = [], seen = new Set();
  for (const r of roots()) {
    if (r.kind === 'project') {
      const n = mountedName(r.path);
      if (n && !seen.has(n)) { seen.add(n); out.push({ name: n, dir: r.path }); }
      continue;
    }
    if (!isDir(r.path)) continue;
    for (const d of fs.readdirSync(r.path).sort()) {
      const full = path.join(r.path, d);
      if (seen.has(d) || !fs.existsSync(path.join(full, 'project.json'))) continue;
      seen.add(d);
      out.push({ name: d, dir: full });
    }
  }
  return out;
}

module.exports = { ENV, DEFAULT, entries, roots, primary, find, projectDir, isMounted, listing };

// `node tools/projects_dir.js` prints the resolution as JSON (the suite compares it with
// the Python twin's answer for the same environment).
if (require.main === module) {
  const names = process.argv.slice(2);
  process.stdout.write(JSON.stringify({
    roots: roots(), primary: primary(), listing: listing(),
    find: Object.fromEntries(names.map(n => [n, find(n)])),
  }) + '\n');
}
