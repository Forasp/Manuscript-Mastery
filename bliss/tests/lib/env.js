// Where the e2e suite POINTS. One definition, imported by all 20 suites.
//
// ---------------------------------------------------------------------------
// WHY (1): concurrency. `const BASE = 'http://localhost:8300'` was copy-pasted
// into every file in tests/, so the harness could only ever mean ONE server,
// which could only ever serve ONE build directory — the main tree's. That made
// agents strictly serial: a second agent in its own git worktree would have
// been testing the main tree's build, and its green run would have meant
// nothing at all. Point the suite with BLISS_PORT / BLISS_BASE and an agent can
// bring up its own server on its own port against its own build/ and get a
// result that is actually about its own work.
//
// The defaults are today's values exactly, so nothing that exists changes
// behaviour: no env vars set → http://localhost:8300, same as the literal.
//
// ---------------------------------------------------------------------------
// WHY (2): screenshot churn. Suites wrote PNGs straight into docs/site/img/,
// which is TRACKED. Every run therefore dirtied the tree with binary diffs
// nobody asked for, and twice in one day an agent committed regenerated
// screenshots while reporting that it had restored them. This repo's history
// was already rewritten once (2026-08-15, 110 MB → 20 MB) to get binary churn
// out of it, so a miss is expensive.
//
// The fix is to remove the hazard rather than to ask people to be careful:
// screenshots go to build/e2e-img/ (untracked, .gitignore has build/) unless
// somebody DELIBERATELY asks to refresh the documentation images with
// BLISS_DOC_SHOTS=1. A normal run can no longer dirty a tracked path, so there
// is nothing to remember to restore. `.githooks/pre-commit` is the second
// layer, for anything that writes those files by another route.
//
// ---------------------------------------------------------------------------
//   BLISS_PORT=8301                     server port (default 8300)
//   BLISS_BASE=http://host:port         full origin; overrides BLISS_PORT
//   BLISS_DOC_SHOTS=1                   write screenshots into docs/site/img
//   BLISS_SHOT_DIR=/some/dir            explicit screenshot directory
//   BLISS_SINGLE=build/web-single-fx    the single-file engine build a suite bundles a
//                                       standalone page from (default build/web-single)
//
// THE SERVER MUST RUN A FIXTURE BUILD. The engine carries no game, so the suites bring
// their own: a fixture game (tests/fixtures/game, compiled in by -DBLISS_TEST_FIXTURES=ON)
// and a fixture project (tests/fixtures/projects/sample). Build and serve it with
//   emcmake cmake -B build/web-fx -DBLISS_TEST_FIXTURES=ON && cmake --build build/web-fx
//   emcmake cmake -B build/web-single-fx -DBLISS_SINGLE_FILE=ON -DBLISS_TEST_FIXTURES=ON
//   python3 server/serve.py --root build/web-fx --port 8300
// and run the suites with BLISS_SINGLE=build/web-single-fx.
'use strict';
const cp = require('child_process');
const fs = require('fs');
const path = require('path');

const REPO = path.join(__dirname, '..', '..');

// Arm the pre-commit guard from the act that creates the hazard.
//
// Git does not ship hooks with a clone, so `.githooks/pre-commit` is inert
// until somebody runs `git config core.hooksPath .githooks` — i.e. until
// somebody REMEMBERS, which is the exact failure mode this whole change
// exists to remove. Running any e2e suite is the moment screenshots get
// written, so it is also the right moment to make sure they cannot be
// committed by accident. Idempotent, and it never overrides a hooksPath
// somebody deliberately set to something else.
function armHooks() {
  try {
    if (!fs.existsSync(path.join(REPO, '.git'))) return;   // tarball, not a clone
    const cur = cp.spawnSync('git', ['config', '--local', 'core.hooksPath'],
                             { cwd: REPO, encoding: 'utf8' });
    if ((cur.stdout || '').trim()) return;                 // already configured
    cp.spawnSync('git', ['config', '--local', 'core.hooksPath', '.githooks'],
                 { cwd: REPO });
    console.log('[e2e] armed .githooks (pre-commit guard for docs/site/img)');
  } catch (e) {
    // No git on PATH is survivable; the suite is not a git operation.
    console.warn('[e2e] could not arm .githooks: ' + e.message);
  }
}
armHooks();

const PORT = String(process.env.BLISS_PORT || 8300);
// Trailing slashes are a classic source of `http://x:8300//api/ping`, which
// some routers treat as a different path. Normalise once, here.
const BASE = String(process.env.BLISS_BASE || `http://localhost:${PORT}`)
  .replace(/\/+$/, '');

const DOC_IMG = path.join(REPO, 'docs', 'site', 'img');
const SHOT_DIR = process.env.BLISS_SHOT_DIR
  ? path.resolve(process.env.BLISS_SHOT_DIR)
  : (process.env.BLISS_DOC_SHOTS === '1' ? DOC_IMG
                                         : path.join(REPO, 'build', 'e2e-img'));

// Suites screenshot unconditionally, so the directory has to exist before the
// first one fires — including on a clean checkout with no build/ yet.
function shotPath(name) {
  fs.mkdirSync(SHOT_DIR, { recursive: true });
  return path.join(SHOT_DIR, name);
}

// the single-file engine build a suite bundles standalone pages from
const SINGLE = path.resolve(REPO, process.env.BLISS_SINGLE || path.join('build', 'web-single'));

module.exports = { BASE, PORT, REPO, SHOT_DIR, DOC_IMG, SINGLE, shotPath };
