// Tests work on a COPY of a fixture project, never on anything committed.
//
// Why this exists: several suites edit a real level to prove a workflow
// (move an object, swap a model, publish). They restored themselves at the end —
// which works right up until a run is interrupted, and then versioned source is
// left with a test's mesh name and a stray scene in project.json. That happened.
// "Self-restoring" is only true if the process finishes, so the fix is to never
// touch the original: clone it, work in the clone, delete the clone.
//
// The originals are the engine's own neutral fixtures (tests/fixtures/projects/,
// built by tests/fixtures/build_sample.js); the engine ships no game to test on.
'use strict';
const fs = require('fs');
const path = require('path');

const projects = require('../../tools/projects_dir.js');

const REPO = path.join(__dirname, '..', '..');
// Where a NEW project goes: the first directory of projects in BLISS_PROJECTS_DIR, else
// <engine>/projects (tools/projects_dir.js). A suite must run with the same
// BLISS_PROJECTS_DIR as the server it points at, or the two look in different places.
const PROJECTS = projects.primary();
const FIXTURES = path.join(REPO, 'tests', 'fixtures', 'projects');

// A unique scratch name per run so parallel/aborted runs can't collide.
function scratchName(tag) {
  return `e2e_${tag}_${process.pid}`;
}

// Clone a project (scenes, collections, assets, project.json) under a fresh
// name and return {name, dir, cleanup}. Compiled .bsb come along so the clone
// is immediately playable.
const RM = { recursive: true, force: true, maxRetries: 10, retryDelay: 200 };

function cloneProject(from, tag) {
  const name = scratchName(tag);
  const fixture = path.join(FIXTURES, from);
  const src = fs.existsSync(fixture) ? fixture : projects.projectDir(from);
  const dst = path.join(PROJECTS, name);
  fs.rmSync(dst, { recursive: true, force: true });
  fs.cpSync(src, dst, { recursive: true });
  // the clone owns its identity, not the original's
  const pjPath = path.join(dst, 'project.json');
  if (fs.existsSync(pjPath)) {
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.name = name;
    // The clone is OWNED by the test account (BE-38). A fixture has no owner
    // recorded, which the server would treat as readable by any logged-in user
    // and writable only by an admin. Stamping an owner makes the clone an
    // ordinary owned project and puts the suite on the same code path a real
    // user's project takes.
    pj.owner = process.env.BLISS_TEST_USER || 'admin';   // the suite's account (tests/lib/login.js)
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
  }
  fs.rmSync(path.join(dst, 'dist'), { recursive: true, force: true });
  // Windows: the dev server or the browser can still hold a file it just served (a font, a
  // .bsb) for a moment after the page closes, and rmSync fails with EPERM/EBUSY. Retry.
  const cleanup = () => fs.rmSync(dst, RM);
  return { name, dir: dst, cleanup };
}

// Belt and braces: sweep any scratch projects a previous aborted run left.
function sweepScratch() {
  if (!fs.existsSync(PROJECTS)) return;
  for (const d of fs.readdirSync(PROJECTS))
    if (/^e2e_/.test(d)) fs.rmSync(path.join(PROJECTS, d), RM);
}

module.exports = { cloneProject, sweepScratch, scratchName, PROJECTS, FIXTURES };
