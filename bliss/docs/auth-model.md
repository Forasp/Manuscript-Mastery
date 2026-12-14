# Bliss Engine — the security model

Accounts, roles, sessions, API tokens and project ownership of the dev
server (`server/serve.py`, `server/users.py`). This page describes what is
built.

**Any server that other people can reach must change the default admin
password at first start** (Account panel, or `python server/serve.py
--reset-admin USER --password PASS`). See §8.

The server speaks plain HTTP. Passwords and session cookies cross the wire in
the clear, so a server must not be exposed to the public internet without
HTTPS in front of it. By default it listens on `127.0.0.1` only; serving a LAN
is a choice made with `--bind 0.0.0.0` or `--bind ::`.

---

## 1. Password storage

Passwords are hashed with `hashlib.scrypt` from the Python standard library:
n=2¹⁵, r=8, p=1, a 32-byte key, a 16-byte random salt. The hash is stored as one
self-describing string, so the parameters travel with it and can be raised
later:

```
scrypt$16384$8$1$<salt_b64>$<key_b64>
```

Verification re-derives with the parameters **read from the stored string**
and compares with `hmac.compare_digest`. A hash weaker than current policy is
re-hashed on the next successful login.

scrypt is RFC 7914, memory-hard, and `hashlib.scrypt` binds to OpenSSL, so no
extra dependency is needed. (argon2id is OWASP's first choice; the stored
format allows adding it as a new prefix, verifying both and re-hashing on
login.) A pure-Python fallback is not used. n=2¹⁵ costs about 190 ms per
verification; clients that log in many times in a row (test suites) should wait
on the login result instead of a fixed timeout.

The plaintext exists only as a local variable inside the login and
create-user handlers. It is never passed to anything that logs, never put in
an exception message, a URL or a query string. Failed logins log the username
and the source address, never the attempt.

The user store is a file beside `projects/` holding usernames, roles, scrypt
hashes and token hashes. It is git-ignored; it is a credential store and must
never be committed.

---

## 2. Sessions

An opaque server-side random token in an HttpOnly cookie (`bliss_session`).

```python
Session = {user, role, issued_at, last_seen, scope}
```

| property | value |
|---|---|
| token | `secrets.token_urlsafe(32)` (256-bit) |
| storage | server-side dict, **in memory** only |
| identity | every session names a user |
| absolute expiry | 30 days |
| idle expiry | none |
| sweep | lazily on lookup, and on any login |
| logout | deletes the session; it invalidates immediately |
| cookie | `HttpOnly; SameSite=Lax; Path=/`; `Secure` only when serving HTTPS |

Sessions are not persisted: a server restart logs everyone out, which doubles
as revocation. No client code reads the cookie (the editor learns its role
from `GET /api/session`, which returns `{role, user, expires_in}`).

The cookie's `Max-Age` outlives the session by a day. If both expired together
the browser would stop sending the cookie at the instant the session died, the
server would see an ordinary guest, and the editor would be silently demoted.
Instead the server treats *a cookie it cannot resolve* as an expired session
and reports `expired` from `/api/session`, so the editor can say so. This cannot
misfire on a guest (no cookie) or a deliberate logout (the cookie is cleared
with `Max-Age=0`).

The request principal is resolved per request, never memoised on the handler
object: HTTP/1.1 keep-alive reuses one handler for every request on a socket.

---

## 3. Sign-up

Sign-up is **open**: anyone who can reach the server may register
(`POST /api/register`; the user sets their own password, so no credential is
relayed by a third party or carried in a URL). `POST /api/users` lets an admin
create an account directly; both go through `users.create_user`. The
mitigations that make open sign-up acceptable on a LAN server:

* `POST /api/login` and `POST /api/register` are **rate-limited** per source
  address (`users.LIMITS`: 10 logins / 5 min, 5 registrations / hour), answered
  with 429 and `Retry-After`.
* **A login never reveals whether a username exists.** An unknown user and a
  wrong password give identical status, identical body and identical timing:
  `users.authenticate` verifies an unknown name against a dummy hash instead of
  returning early.
* **No registration can set a role.** The first account is the default admin
  that `_bootstrap_if_empty()` creates before the socket opens (§8); the
  registration path never grants admin.
* The server listens on loopback unless told otherwise, so "anyone who can
  reach the server" is nobody else until it is started with `--bind`.

---

## 4. Roles

Exactly two roles, `admin` and `user`, as a fixed capability table in code
(`CAPABILITIES`). There is no permission system and no role editing.

| capability | admin | user | guest |
|---|:--:|:--:|:--:|
| log in | ✔ | ✔ | — (guest is the absence of a login) |
| create / open / edit **own** projects on the server | ✔ | ✔ | ✘ (local folder only) |
| read / edit / delete **another user's** project | ✔ | ✘ | ✘ |
| publish (`/api/publish`) own project | ✔ | ✔ | ✘ |
| build (`/api/build`) own project | ✔ | ✔ | ✔ (anon build, no persistence) |
| author via REST / MCP against own projects | ✔ | ✔ | ✘ |
| `/api/render`, `/api/capture`, `/api/simulate` on own projects | ✔ | ✔ | ✘ |
| live editor channel (`/api/editor/*`) | ✔ | ✔ (own editor) | ✘ |
| `/api/rebuild` — rebuild the ENGINE | ✔ | ✘ | ✘ |
| create / disable / delete users, reset passwords | ✔ | ✘ | ✘ |
| issue API tokens for **own** account | ✔ | ✔ | ✘ |
| the admin portal | ✔ | ✘ | ✘ |
| read the shared asset library (`/api/assets`, `/api/sprites`, `/api/audio`) | ✔ | ✔ | ✔ |

`/api/rebuild` is admin-only because it recompiles the engine every other
session runs: it is an operation on the machine, not on a project.
`GET /api/schema` is open to any logged-in user.

---

## 5. The guest path

A guest is not a weak account; it is a different storage world. A guest's
projects are files in a folder they picked on their own machine (File System
Access API, handle remembered in IndexedDB) and the server holds nothing of
theirs. The server is pure compute for them. Guest work stays in its folder
whether or not the person ever registers; it does not migrate on sign-up.

An expired session reads as guest for gating, but `/api/session` tells the
editor it expired, so a user is never demoted mid-edit without a message.

---

## 6. Project ownership

One owner per project, recorded as an `owner` field in
`projects/<name>/project.json`. One function, `project_access(settings,
principal)` in `server/serve.py`, answers `"owner" | "editor" | "reader" |
None` and is the only code that decides who may touch a project. Routes call
`_authorize_project()`, which calls it, so no call site asks about ownership
itself.

* It reads a `collaborators` list from `project.json`; nothing writes that key
  yet, so adding sharing means writing the key and adding the route that does.
* `"editor"` is returned to an admin touching a project owned by someone else.
* An **absent** `owner` means unowned repository content: readable by any
  logged-in user, writable only by an admin. Existing projects are not stamped
  with an owner, so version-controlled `project.json` files stay clean.
* `GET /api/projects` returns the projects the caller owns; an admin sees all,
  marked with their owner.
* Every route taking `?project=` authorizes the project, not just the session;
  the path comes from one `_project_dir(name)` helper that resolves **and**
  authorizes.
* Deleting a user is refused while they own projects; an admin reassigns or
  deletes them first.

---

## 7. The agent API and MCP

`/api/render` passes the CALLER'S authority through to the headless browser,
so a render can never see more than the agent that asked for it.

**API tokens** are a credential belonging to a real account:

* Any user creates named tokens for their **own** account
  (`/api/tokens`). A token is shown **once**, at creation; only a hash is
  stored.
* The token hash is SHA-256, not scrypt: scrypt exists to slow guessing of a
  human-chosen secret, while a token is 256 bits from `secrets.token_urlsafe`
  and cannot be brute-forced. The hash is compared with `hmac.compare_digest`
  and looked up by a token-id prefix, so authentication is O(1). Passwords
  remain scrypt.
* A token carries the account's identity and a **scope**, at most the
  account's own capabilities: `author` (everything a `user` can do to their own
  projects) or `read` (query, tree, schema, simulate, render; no writes).
* It is presented as `Authorization: Bearer <token>`, never a cookie or query
  parameter, and can be revoked individually, effective immediately.

**MCP is a client of the REST server** (`server/mcp_server.py`). It
authenticates with an API token from `$BLISS_API_TOKEN` or a local config file
outside the repository, and every tool is an HTTP call, so ownership and
capabilities are decided in one place for every caller. MCP therefore needs a
running dev server. No secret is ever committed; the MCP registration snippet
in `docs/agent-api.md` names the variable, never a value.

**`/api/render`** hands the browser a derived token, not the caller's own
cookie: it names the same user, has scope `read` only, expires in 120 s and is
deleted when the render returns. A render can see strictly less than its
caller, and the same mechanism serves cookie and bearer-token callers.

---

## 8. The default admin

A fresh user store gets the account `admin` with the documented default
password **`password`** (`server/users.py` `DEFAULT_ADMIN_USER` /
`DEFAULT_ADMIN_PASSWORD`), on every machine, not only a local one. It is hashed
with scrypt and stored like any other password, and it is not flagged
must-change, so scripts and test harnesses can log in with it.

**Any server reachable by other people must change this password at first
start.** Anyone who can reach a server that still has the default can log in
as admin.

* While an admin still has the default password, the server prints one line at
  start: `[bliss] admin is using the default password; change it in the Account
  panel for a networked box`. It is a note, never a block.
* **`python server/serve.py --reset-admin [USER]`** puts that admin account
  (default `admin`) back to the documented default, creating it if needed, and
  exits. `--reset-admin USER --password PASS` sets PASS instead (at least 8
  characters). Nothing prints a password.
* **Change it** from the editor's Account panel (`POST /api/users/password`).
* The e2e suites log in as `admin` / `password` unless `BLISS_TEST_USER` (an
  admin the harness resets to the default) or `BLISS_TEST_PASS` say otherwise
  (`tests/lib/login.js`). `tests/default_admin_test.py` covers the default,
  `--reset-admin` and the start-up note.

---

## 9. Server invariants

* **The request body is consumed before routing** (in `parse_request()`), so a
  handler that answers 401/403 and returns early cannot leave body bytes behind
  as the next request line under HTTP/1.1 keep-alive. No handler may read
  `self.rfile`.
* **`/api/author`**, the authoring endpoint, is gated both on "may you write?"
  and on "write to WHICH project".
* Refusal paths are tested as carefully as success paths: a logged-in
  non-owner is refused on every project route, a plain user on every
  admin-only capability, and the same account succeeds in its own project as
  the control.
