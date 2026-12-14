// How the e2e suite AUTHENTICATES. One definition, imported by all 20 suites.
//
// ---------------------------------------------------------------------------
// THE RULE (design ruling, 2026-12-08; docs/auth-model.md section 8, reversed)
//
// A fresh server store has an `admin` account with the DOCUMENTED DEFAULT
// password, "password" (server/users.py DEFAULT_ADMIN_PASSWORD), not flagged
// must-change, so test harnesses and bots can use it. So by default the suite
// logs in as admin / password, and that is all it needs to know.
//
//   BLISS_TEST_USER=name    log in as this admin instead. Unless BLISS_TEST_PASS
//                           is set too, the harness first runs the server's own
//                           recovery path, `python server/serve.py --reset-admin
//                           <name>`, which creates or resets that admin to the
//                           documented default password (a box whose `admin`
//                           has a changed password uses this).
//   BLISS_TEST_PASS=...     that account's password: skip the reset.
//   BLISS_PYTHON=...        the interpreter for --reset-admin, if the probe
//                           guesses wrong
//
// Why ADMIN: the suites work on filesystem clones of the fixture projects
// (tests/lib/scratch_project.js copies directories directly rather than going
// through the API) and on the legacy top-level scenes/ directory, which is
// unowned content a plain `user` may read but not write. e2e_home is where the
// NON-admin path is proven, with its own throwaway user: a test that a
// non-owner is refused is worth more than one that an owner gets in.
//
// A password set through BLISS_TEST_PASS is still never printed: not on
// success, not in an error.
// ---------------------------------------------------------------------------
'use strict';
const cp = require('child_process');
const path = require('path');
const { BASE, REPO } = require('./env');

const DEFAULT_USER = 'admin', DEFAULT_PASS = 'password';   // the documented default
const TEST_USER = process.env.BLISS_TEST_USER || DEFAULT_USER;

// The interpreter that owns server/users.json. It has to be a real Python 3
// (the store is written by hashlib.scrypt), and on this box `python3` is not a
// command — that cost a session once already, see server/node_bin.py for the
// same lesson about node. Probe rather than assume, and say which one won.
function findPython() {
  if (process.env.BLISS_PYTHON) return process.env.BLISS_PYTHON.split(' ');
  for (const cand of [['py', '-3.12'], ['py', '-3'], ['python'], ['python3']]) {
    try {
      const r = cp.spawnSync(cand[0], [...cand.slice(1), '--version'],
                             { encoding: 'utf8', timeout: 15000 });
      if (r.status === 0 && /Python 3/.test((r.stdout || '') + (r.stderr || '')))
        return cand;
    } catch { /* next */ }
  }
  return null;
}

let CACHED = null;      // { user, pass } for this process only, never exported

function provision() {
  if (CACHED) return CACHED;
  if (process.env.BLISS_TEST_PASS) {
    CACHED = { user: TEST_USER, pass: process.env.BLISS_TEST_PASS };
    return CACHED;
  }
  if (!process.env.BLISS_TEST_USER) {
    // the documented default admin, as a fresh store has it
    CACHED = { user: DEFAULT_USER, pass: DEFAULT_PASS };
    return CACHED;
  }
  // a named admin: put it on the documented default through the server's own
  // recovery path, then log in with that
  const py = findPython();
  if (!py) {
    throw new Error(
      'e2e: no Python 3 found to reset the test account. Set BLISS_PYTHON '
      + 'to the interpreter that runs server/serve.py, or set BLISS_TEST_PASS '
      + "to the password of the BLISS_TEST_USER admin.");
  }
  const r = cp.spawnSync(py[0],
    [...py.slice(1), path.join('server', 'serve.py'), '--reset-admin', TEST_USER],
    { cwd: REPO, encoding: 'utf8', timeout: 60000 });
  if (r.status !== 0) {
    throw new Error(
      `e2e: could not reset the '${TEST_USER}' account (exit ${r.status}). `
      + 'stderr: ' + String(r.stderr || '').slice(-400));
  }
  CACHED = { user: TEST_USER, pass: DEFAULT_PASS };
  return CACHED;
}

// THE call the 17 mechanical suites make. Same one line they used to have,
// with the credential removed from it.
//
// `api` is a Playwright APIRequestContext — normally page.context().request,
// which shares the browser's cookie jar, so logging in here also logs in the
// page. That property is why the session cookie can be HttpOnly: nothing needs
// to read it from script.
async function login(api, base = BASE) {
  const { user, pass } = provision();
  const res = await api.post(base + '/api/login', { data: { user, pass } });
  if (!res.ok()) {
    // The body of a failed login is deliberately uninformative ("wrong
    // username or password" for both unknown user and bad password), so say
    // what the harness knows instead of echoing it.
    throw new Error(`e2e: login as '${user}' failed with ${res.status()}. `
      + (process.env.BLISS_TEST_USER ? 'The account may have been changed '
         + 'since it was reset, or the server runs against a different repo '
         + 'than the tests.'
         : "This server's admin no longer has the documented default "
         + 'password: set BLISS_TEST_USER (an admin the harness may reset to '
         + 'the default) or BLISS_TEST_PASS.'));
  }
  return res;
}

// A throwaway NON-admin account, for the suites that need to prove a refusal.
// Registration is open (the design ruling), so this needs no privilege to do — and
// exercising the open-registration path from the suite is the cheapest way to
// keep it honest.
//
// Returns { user, request } where `request` is a fresh API context already
// carrying that user's session cookie, isolated from the admin one.
async function loginAsFreshUser(browserContextFactory, base = BASE) {
  const user = 'e2e_u_' + process.pid + '_'
               + Math.random().toString(36).slice(2, 8);
  // A random password, generated here and never leaving this function.
  const pass = 'p' + Math.random().toString(36).slice(2)
               + Math.random().toString(36).slice(2);
  const ctx = await browserContextFactory();
  const res = await ctx.request.post(base + '/api/register',
                                     { data: { user, pass } });
  if (!res.ok()) {
    throw new Error(`e2e: could not register throwaway user (${res.status()}) `
                    + await res.text());
  }
  const body = await res.json();
  if (body.role !== 'user') {
    // If this ever comes back "admin" the store was empty and this account
    // became the first one, which would make every denial assertion below it
    // vacuous. Fail loudly rather than pass for the wrong reason.
    throw new Error(`e2e: throwaway user came back as '${body.role}', not `
                    + "'user'. The server's store was empty, so this account "
                    + 'became the bootstrap admin and no denial test below '
                    + 'this point would mean anything.');
  }
  return { user, context: ctx, request: ctx.request };
}

// The credentials, for the ONE suite that drives the login FORM
// rather than the API (e2e_home — it is the suite that tests this feature, so
// it has to type into the boxes a person types into).
//
// Exported reluctantly and used in exactly one place. Everything else should
// call login() and never hold a password at all. Whatever receives this must
// not log it: e2e_home types it into #login-pass and never reads it back.
function credentials() {
  return { ...provision() };
}

module.exports = { login, loginAsFreshUser, credentials, TEST_USER };
