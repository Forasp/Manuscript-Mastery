#!/usr/bin/env python3
"""The user store: accounts, password hashing, API tokens, rate limiting.

Everything in this file exists to answer one question — "who is this?" — and
to answer it the same way every time. serve.py decides what a principal may
DO (server/serve.py, CAPABILITIES); this file decides only who they ARE.

WHAT IS STORED, AND WHERE
  server/users.json, mode 0600, .gitignored, and refused by
  .githooks/pre-commit. It holds usernames, roles, scrypt password hashes and
  SHA-256 API-token hashes. It never holds a plaintext password and never
  holds a usable token.

WHY scrypt, AND WHY NOT argon2id
  docs/auth-model.md §1 makes the argument in full and the director ruled on it. The
  short form: `hashlib.scrypt` is a thin binding onto the OpenSSL that this
  interpreter already links, so the memory-hard primitive costs zero new
  dependencies. argon2-cffi is OWASP's first choice and a C extension, and the
  interpreter this server runs on (Python312, pinned by the deploy host's start-up script
  because it is the one with Pillow) has cost a session per missing wheel
  before. The stored-hash format below carries its own parameters, so adding
  "argon2id$..." as a second recognised prefix later is a contained change and
  not a migration.

  Nothing here is invented. RFC 7914, via the standard library.

THE PLAINTEXT RULE
  A plaintext password exists ONLY as a local variable inside `hash_password`
  and `verify_password`, and only for the duration of those calls. It is never
  an argument to anything that logs, never interpolated into an exception, and
  never returned. `raise ValueError(f"bad password {pw}")` is the exact line to
  never write. Failed logins are reported by USERNAME and source address; the
  attempt itself is not recorded anywhere.
"""
import base64
import hashlib
import hmac
import json
import os
import secrets
import string
import threading
import time

STORE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "users.json")

# ---- scrypt parameters ------------------------------------------------------
# n=2**15 measured at ~190 ms on this box (Python 3.12, OpenSSL 3.0). That is
# the right side of OWASP's guidance and imperceptible to a human pressing a
# button once. It is NOT imperceptible to a test suite that logs in twenty
# times, which is why the e2e harness authenticates with an API token minted
# once rather than by replaying a password (see tests/lib/login.js).
SCRYPT_N = 1 << 15
SCRYPT_R = 8
SCRYPT_P = 1
SCRYPT_KEYLEN = 32
SALT_BYTES = 16
# scrypt's memory use is roughly 128 * n * r bytes = 32 MB at these settings.
# hashlib enforces its own maxmem and defaults it to 0, meaning "the OpenSSL
# default", which is smaller than that. Pass it explicitly or the call raises.
SCRYPT_MAXMEM = 128 * SCRYPT_N * SCRYPT_R * 2

ROLES = ("admin", "user")

_LOCK = threading.RLock()


# ---- password hashing -------------------------------------------------------

def hash_password(password):
    """scrypt$<n>$<r>$<p>$<salt_b64>$<key_b64>. Self-describing on purpose:
    verification reads the parameters out of the stored string rather than
    from today's constants, so the cost can be raised without a flag day."""
    salt = secrets.token_bytes(SALT_BYTES)
    key = hashlib.scrypt(password.encode("utf-8"), salt=salt, n=SCRYPT_N,
                         r=SCRYPT_R, p=SCRYPT_P, dklen=SCRYPT_KEYLEN,
                         maxmem=SCRYPT_MAXMEM)
    return "scrypt$%d$%d$%d$%s$%s" % (
        SCRYPT_N, SCRYPT_R, SCRYPT_P,
        base64.b64encode(salt).decode(), base64.b64encode(key).decode())


def verify_password(password, stored):
    """(ok, needs_rehash). Compares with hmac.compare_digest, never ==.

    needs_rehash is true when the stored parameters are below current policy;
    the caller re-hashes on that successful login, which is the one moment the
    plaintext is legitimately in hand."""
    try:
        kind, n, r, p, salt_b64, key_b64 = stored.split("$")
        if kind != "scrypt":
            return False, False
        n, r, p = int(n), int(r), int(p)
        salt = base64.b64decode(salt_b64)
        key = base64.b64decode(key_b64)
    except (ValueError, TypeError):
        return False, False
    try:
        got = hashlib.scrypt(password.encode("utf-8"), salt=salt, n=n, r=r,
                             p=p, dklen=len(key),
                             maxmem=max(SCRYPT_MAXMEM, 128 * n * r * 2))
    except ValueError:
        return False, False
    if not hmac.compare_digest(got, key):
        return False, False
    weak = (n < SCRYPT_N or r < SCRYPT_R or p < SCRYPT_P
            or len(key) < SCRYPT_KEYLEN)
    return True, weak


# A real hash of a random throwaway password, computed once at import. An
# unknown username is verified against THIS, so the unknown-user path costs the
# same scrypt derivation as the wrong-password path. Without it, "no such user"
# returns in microseconds and "wrong password" returns in 190 ms, and that
# difference is a username oracle that no amount of identical response bodies
# can paper over. the design ruling on open sign-up requires this: with anyone able
# to register, enumerating who exists must still be impossible.
_DUMMY_HASH = hash_password(secrets.token_urlsafe(32))


# ---- API tokens -------------------------------------------------------------
# A token is NOT hashed with scrypt, and this is a deliberate departure from
# docs/auth-model.md §7A, recorded here rather than done quietly.
#
# scrypt exists to make an offline guessing attack expensive against a secret a
# human chose, i.e. one with maybe 30 bits of entropy. An API token here is 256
# bits from secrets.token_urlsafe — there is no guessing attack to slow down,
# and no amount of memory-hardness improves on "cannot be brute-forced". What
# the cost WOULD buy is 190 ms added to every single bearer-authenticated
# request, on the path MCP uses for every call it makes.
#
# So: SHA-256 over the random secret, compared with compare_digest. This is the
# same reasoning (and the same construction) behind how session tokens are
# already handled, and it is standard practice for high-entropy bearer
# credentials. The token id prefix makes lookup O(1) instead of a scan.
TOKEN_PREFIX = "blsk"
SCOPES = ("author", "read")


def _token_hash(secret):
    return hashlib.sha256(secret.encode("utf-8")).hexdigest()


def mint_token_string():
    """(display_token, token_id, secret). The display form is the ONLY time
    the secret is representable; the store keeps a hash of it and nothing
    else."""
    tid = secrets.token_hex(8)
    secret = secrets.token_urlsafe(32)
    return "%s_%s_%s" % (TOKEN_PREFIX, tid, secret), tid, secret


def split_token(raw):
    """(token_id, secret) or (None, None). Tolerates junk without raising.

    maxsplit=2 is load-bearing, not tidiness. secrets.token_urlsafe emits the
    base64url alphabet, which INCLUDES the underscore, so a plain split("_")
    shatters roughly half of all secrets into four or more pieces and rejects
    them. The symptom was every bearer token authenticating as guest while
    minting fine — an authentication failure that looks exactly like a
    permissions bug, because the 401 it produces says "login required" about a
    credential that is perfectly valid."""
    parts = (raw or "").split("_", 2)
    if len(parts) != 3 or parts[0] != TOKEN_PREFIX or not parts[1] \
            or not parts[2]:
        return None, None
    return parts[1], parts[2]


# ---- the documented default admin -------------------------------------------
# the design ruling (2026-12-08), reversing auth-model.md section 8: a fresh store
# gets an `admin` account whose password is the DOCUMENTED DEFAULT, and
# --reset-admin puts an account back to it. Not flagged must-change: bots and
# test harnesses must be able to use it. The server prints a plain note at
# start while an admin still has it (a note, never a block).
DEFAULT_ADMIN_USER = "admin"
DEFAULT_ADMIN_PASSWORD = "password"


# ---- password generation ----------------------------------------------------
_PW_ALPHABET = string.ascii_letters + string.digits


def generate_password(n=20):
    return "".join(secrets.choice(_PW_ALPHABET) for _ in range(n))


# ---- the store --------------------------------------------------------------

def _empty():
    return {"version": 1, "users": {}}


def load():
    with _LOCK:
        if not os.path.isfile(STORE):
            return _empty()
        try:
            with open(STORE, encoding="utf-8") as f:
                data = json.load(f)
        except (json.JSONDecodeError, OSError):
            # Refuse to guess. An unreadable store must not silently become an
            # empty one, because an empty store bootstraps a fresh admin and
            # that would turn a corrupt file into an account takeover.
            raise RuntimeError(
                "%s exists but could not be read. Fix or move it; the server "
                "will not start with an unreadable user store." % STORE)
        if not isinstance(data, dict) or "users" not in data:
            raise RuntimeError("%s is not a user store" % STORE)
        return data


def save(data):
    """Atomic replace, 0600. The temp file is created with the restrictive
    mode BEFORE anything is written into it — creating it 0644 and chmod-ing
    afterwards leaves a window where the hashes are world-readable."""
    with _LOCK:
        tmp = STORE + ".tmp"
        flags = os.O_WRONLY | os.O_CREAT | os.O_TRUNC
        fd = os.open(tmp, flags, 0o600)
        try:
            with os.fdopen(fd, "w", encoding="utf-8") as f:
                json.dump(data, f, indent=2)
        except Exception:
            try:
                os.unlink(tmp)
            except OSError:
                pass
            raise
        os.replace(tmp, STORE)
        try:
            os.chmod(STORE, 0o600)
        except OSError:
            pass                      # best effort; Windows ACLs differ


def exists():
    return os.path.isfile(STORE)


def user_count(data=None):
    return len((data or load()).get("users") or {})


VALID_NAME_CHARS = set(string.ascii_letters + string.digits + "-_.")


def valid_username(name):
    return (isinstance(name, str) and 1 <= len(name) <= 32
            and set(name) <= VALID_NAME_CHARS
            and name[0] in string.ascii_letters + string.digits)


MIN_PASSWORD_LEN = 8


def create_user(name, password, role="user", data=None, save_now=True):
    """Create an account. Returns the stored record (never the plaintext).

    The FIRST account created is an admin regardless of what was asked for —
    the design ruling: the first account becomes admin by being first, not by
    asking. Every later account is a plain user unless an admin says otherwise,
    so an open registration form cannot mint itself privileges."""
    if not valid_username(name):
        raise ValueError("username must be 1-32 letters, digits, - _ . and "
                         "start with a letter or digit")
    if not isinstance(password, str) or len(password) < MIN_PASSWORD_LEN:
        # Note the shape: the LENGTH is named, the password is not.
        raise ValueError("password must be at least %d characters"
                         % MIN_PASSWORD_LEN)
    if role not in ROLES:
        raise ValueError("unknown role")
    with _LOCK:
        data = data if data is not None else load()
        users = data.setdefault("users", {})
        if name.lower() in {u.lower() for u in users}:
            raise ValueError("that username is taken")
        if not users:
            role = "admin"
        users[name] = {
            "user": name,
            "role": role,
            "hash": hash_password(password),
            "created": int(time.time()),
            "tokens": {},
        }
        if save_now:
            save(data)
        return users[name]


def get_user(name, data=None):
    users = (data if data is not None else load()).get("users") or {}
    rec = users.get(name)
    if rec is not None:
        return rec
    # Usernames are stored as typed but matched case-insensitively, so "Bob"
    # and "bob" cannot become two accounts that look like one person.
    for k, v in users.items():
        if k.lower() == (name or "").lower():
            return v
    return None


def authenticate(name, password):
    """The account, or None. Constant work either way — see _DUMMY_HASH.

    On success with stale scrypt parameters the hash is upgraded in place, on
    the one occasion the plaintext is legitimately available."""
    if not isinstance(password, str):
        password = ""
    with _LOCK:
        data = load()
        rec = get_user(name, data)
        stored = rec["hash"] if rec else _DUMMY_HASH
        ok, needs_rehash = verify_password(password, stored)
        if not rec or not ok:
            return None
        if needs_rehash:
            rec["hash"] = hash_password(password)
            save(data)
        return dict(rec)


def set_password(name, password):
    with _LOCK:
        data = load()
        rec = get_user(name, data)
        if rec is None:
            raise ValueError("no such user")
        if not isinstance(password, str) or len(password) < MIN_PASSWORD_LEN:
            raise ValueError("password must be at least %d characters"
                             % MIN_PASSWORD_LEN)
        rec["hash"] = hash_password(password)
        rec.pop("must_change", None)
        save(data)


def set_role(name, role):
    if role not in ROLES:
        raise ValueError("unknown role")
    with _LOCK:
        data = load()
        rec = get_user(name, data)
        if rec is None:
            raise ValueError("no such user")
        if rec["role"] == "admin" and role != "admin" \
                and len([u for u in data["users"].values()
                         if u["role"] == "admin"]) <= 1:
            # A box with no admin cannot create one without --reset-admin at
            # the console. Refuse rather than strand it.
            raise ValueError("that is the only admin — promote someone else "
                             "first")
        rec["role"] = role
        save(data)
        # A demoted admin's existing tokens demote with them; a cached token
        # record still saying "admin" would outlive the demotion.
        _cache_clear()
        return dict(rec)


def delete_user(name):
    with _LOCK:
        data = load()
        rec = get_user(name, data)
        if rec is None:
            raise ValueError("no such user")
        if rec["role"] == "admin" and len(
                [u for u in data["users"].values()
                 if u["role"] == "admin"]) <= 1:
            raise ValueError("that is the only admin")
        del data["users"][rec["user"]]
        save(data)
        _cache_clear()          # their tokens die with the account, at once


def list_users():
    """Public shape only. No hashes, no token hashes — this is what the admin
    portal renders, and the portal is a web page."""
    data = load()
    out = []
    for rec in (data.get("users") or {}).values():
        out.append({"user": rec["user"], "role": rec["role"],
                    "created": rec.get("created", 0),
                    "tokens": len(rec.get("tokens") or {})})
    return sorted(out, key=lambda u: u["user"].lower())


# ---- token records ----------------------------------------------------------

def add_token(name, label, scope):
    """Mint a token for an account. Returns (display_token, record).
    The display token is the caller's only chance to see it."""
    if scope not in SCOPES:
        raise ValueError("scope must be one of: " + ", ".join(SCOPES))
    with _LOCK:
        data = load()
        rec = get_user(name, data)
        if rec is None:
            raise ValueError("no such user")
        display, tid, secret = mint_token_string()
        rec.setdefault("tokens", {})[tid] = {
            "id": tid, "label": str(label or "")[:64], "scope": scope,
            "sha256": _token_hash(secret), "created": int(time.time()),
            "last_used": 0,
        }
        save(data)
        return display, {"id": tid, "label": rec["tokens"][tid]["label"],
                         "scope": scope, "created": rec["tokens"][tid]["created"]}


def revoke_token(name, tid):
    with _LOCK:
        data = load()
        rec = get_user(name, data)
        if rec is None or tid not in (rec.get("tokens") or {}):
            raise ValueError("no such token")
        del rec["tokens"][tid]
        save(data)
        _cache_clear()      # revocation must be immediate, not TTL-eventual


def list_tokens(name):
    rec = get_user(name)
    if rec is None:
        return []
    return sorted(({"id": t["id"], "label": t.get("label", ""),
                    "scope": t.get("scope", "read"),
                    "created": t.get("created", 0),
                    "last_used": t.get("last_used", 0)}
                   for t in (rec.get("tokens") or {}).values()),
                  key=lambda t: t["created"])


# Successful token lookups are cached so a busy MCP client is not re-reading
# and re-parsing users.json on every request. Keyed on the presented secret's
# hash, so a revoked token cannot be served from cache for longer than this —
# and revocation clears the cache outright, which is what makes it immediate.
_TOKEN_CACHE = {}
_TOKEN_CACHE_TTL = 30.0


def _cache_clear():
    with _LOCK:
        _TOKEN_CACHE.clear()


def authenticate_token(raw):
    """{user, role, scope, token_id} for a valid Bearer token, else None."""
    tid, secret = split_token(raw)
    if tid is None:
        return None
    digest = _token_hash(secret)
    now = time.time()
    with _LOCK:
        hit = _TOKEN_CACHE.get(digest)
        if hit and hit[0] > now:
            return dict(hit[1])
        data = load()
        for rec in (data.get("users") or {}).values():
            tok = (rec.get("tokens") or {}).get(tid)
            if tok is None:
                continue
            if not hmac.compare_digest(tok.get("sha256", ""), digest):
                return None
            tok["last_used"] = int(now)
            try:
                save(data)
            except OSError:
                pass              # last_used is telemetry, not authorisation
            out = {"user": rec["user"], "role": rec["role"],
                   "scope": tok.get("scope", "read"), "token_id": tid}
            _TOKEN_CACHE[digest] = (now + _TOKEN_CACHE_TTL, dict(out))
            return out
    return None


# ---- rate limiting ----------------------------------------------------------
# the director ruled sign-up OPEN. The model's argument AGAINST open sign-up was sound,
# so the mitigations it implied have to be carried rather than dropped along
# with the recommendation. This is one of them: without it, an open /api/login
# on a LAN is an unlimited password-guessing oracle, and an open /api/register
# is an unlimited account-creation faucet.
#
# Fixed-window counters per (bucket, client address). Deliberately crude: this
# is a family LAN box, the attacker model is a curious teenager or a script
# somebody pointed at the wrong port, and a leaky-bucket implementation would
# be more code to get wrong for no additional protection here.
_RATE = {}
_RATE_LOCK = threading.Lock()

LIMITS = {
    # bucket:      (max attempts, window seconds)
    "login":       (10, 300),
    "register":    (5, 3600),
}


def rate_check(bucket, client):
    """(allowed, retry_after_seconds). Counts the attempt when it allows it."""
    cap, window = LIMITS.get(bucket, (30, 300))
    now = time.time()
    key = (bucket, client or "?")
    with _RATE_LOCK:
        start, count = _RATE.get(key, (now, 0))
        if now - start >= window:
            start, count = now, 0
        if count >= cap:
            return False, int(window - (now - start)) + 1
        _RATE[key] = (start, count + 1)
        # Opportunistic sweep; this dict is bounded by the number of hosts on
        # a LAN and needs no timer thread.
        if len(_RATE) > 512:
            for k, (s, _) in list(_RATE.items()):
                if now - s >= max(w for _, w in LIMITS.values()):
                    _RATE.pop(k, None)
        return True, 0


def rate_reset(bucket, client):
    """Called on a SUCCESSFUL login, so a person who typos twice and then gets
    it right is not still carrying the failures."""
    with _RATE_LOCK:
        _RATE.pop((bucket, client or "?"), None)


# ---- bootstrap --------------------------------------------------------------

def admins_on_default_password():
    """The admin accounts whose password is still DEFAULT_ADMIN_PASSWORD, for
    the server's startup note. One scrypt check per admin, once, at start."""
    with _LOCK:
        data = load()
        return sorted(rec["user"] for rec in (data.get("users") or {}).values()
                      if rec.get("role") == "admin"
                      and verify_password(DEFAULT_ADMIN_PASSWORD,
                                          rec.get("hash", ""))[0])


def bootstrap_admin(name=DEFAULT_ADMIN_USER):
    """Create the first admin with the documented default password
    (DEFAULT_ADMIN_PASSWORD; docs/auth-model.md section 8, as the director reversed it
    2026-12-08). Hashed with scrypt like every other password."""
    password = DEFAULT_ADMIN_PASSWORD
    with _LOCK:
        data = load()
        if data.get("users"):
            raise RuntimeError("user store is not empty")
        create_user(name, password, role="admin", data=data)
    return name, password


def reset_admin(name=DEFAULT_ADMIN_USER, password=None):
    """--reset-admin: put an admin account back to the documented default
    password (or to `password`, from --password), creating it if the store has
    no such account. Available only to whoever can run the process, which is
    the correct authority for this action."""
    if password is None:
        password = DEFAULT_ADMIN_PASSWORD
    if not isinstance(password, str) or len(password) < MIN_PASSWORD_LEN:
        raise ValueError("password must be at least %d characters"
                         % MIN_PASSWORD_LEN)
    with _LOCK:
        data = load()
        rec = get_user(name, data)
        if rec is None:
            create_user(name, password, role="admin", data=data)
        else:
            rec["role"] = "admin"
            rec["hash"] = hash_password(password)
            rec.pop("must_change", None)
            save(data)
    _cache_clear()
    return name, password
