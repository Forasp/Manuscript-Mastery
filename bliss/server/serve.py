#!/usr/bin/env python3
"""Bliss Engine dev server — the editor's backend.

Serves the built shell with COOP/COEP headers (SharedArrayBuffer-ready) and
exposes the editor API:

  GET  /api/ping              → {"ok": true, "bliss": "dev-server",
                                 "node": true, "node_path": "..."}
  GET  /api/scenes            → ["skirmish.bscene", ...]
  GET  /api/scenes/<name>     → scene XML
  PUT  /api/scenes/<name>     → save scene XML (writes scenes/<name>)
  POST /api/rebuild           → run the engine build, return {"ok", "log"}

…and the authoring API, which speaks the ONE op protocol
(tools/scene_ops.js) instead of hand-written XML:

  GET  /api/agent             → generated, machine-readable description of
                                the whole surface (ops, endpoints, example)
  GET  /api/schema            → the component schema from the engine (cached)
  POST /api/author            → apply an op batch to a project scene and save
                                the .bscene (format 3) + .bsb
  GET  /api/tree?project=&scene= → the scene hierarchy as JSON

The rebuild endpoint is the seed of the Phase 3 script workflow: edit C++
(including game/game_actions.cpp / game_components.cpp), hit Rebuild in the
editor, reload — the loop the scripting plan describes. Phase 6 layers the
REST/MCP agent API on this same server.

Usage:  python3 server/serve.py [--root build/web] [--port 8000] [--bind 127.0.0.1]

It listens on THIS MACHINE ONLY (127.0.0.1) unless told otherwise. Serving the LAN
(another device's browser, LAN multiplayer, the home server) is explicit:
--bind 0.0.0.0 (IPv4, every interface) or --bind :: (both families).
"""
import argparse
import base64
import functools
import http.server
import json
import os
import re
import secrets
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from urllib.parse import unquote

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import agent_ops                        # the authoring protocol, shared with MCP
import node_bin                         # WHICH node, verified — see node_bin.py
import projects_dir                     # WHERE projects live — see projects_dir.py
import users                            # accounts, scrypt, tokens, rate limits
from node_bin import NODE

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# The single-file engine a build bundles (serve.py --single); a list so main() can set it.
SINGLE_DIR = [os.path.join(REPO, "build", "web-single")]
SCENES_DIR = os.path.join(REPO, "scenes")
# Projects are NOT a fixed directory: server/projects_dir.py resolves them from
# BLISS_PROJECTS_DIR (serve.py --projects-dir), <engine>/projects/ last.
SAFE_NAME = re.compile(r"^[\w\-. ]{1,64}\.(bscene|bsb)$")
SAFE_COL = re.compile(r"^[\w\-. ]{1,64}\.bcol$")
SAFE_SCRIPT = re.compile(r"^[\w\-]{1,48}\.(cpp|h)$")
SAFE_PROJECT = re.compile(r"^[\w\-]{1,32}$")
SAFE_HTML = re.compile(r"^[\w\-. ]{1,64}\.html$")
SAFE_MESH = re.compile(r"^[\w\-]{1,48}\.bmesh$")
SAFE_MESH_NAME = re.compile(r"^[\w\-]{1,48}$")
SAFE_SCENE_ID = re.compile(r"^[\w\-]{1,48}$")
SAFE_ROOM = re.compile(r"^[\w\-]{1,32}$")
# project asset files: meshes, scripts, audio, images (audio/images are
# stored-but-inert until the engine grows those systems)
SAFE_PASSET = re.compile(
    r"^[\w\-. ]{1,128}\.(glb|gltf|bmesh|bmat|cpp|h|wav|ogg|mp3|png|jpg|jpeg|webp|avif|colliders\.json)$")
# (2026-12-11, the editor-rooms test: the game's cover maps are .avif -- cover_<id>_normal.avif, _orm, _unid -- and a
#  body's id runs to 43 characters, so a name was refused 400 as "bad" where it should have been served, or a missing one
#  answered 404. avif is served like the other images; a name may run to 128)
# a project's own sprite, served read-only to the editor (GET /api/psprites/<name>.png?project=P)
SAFE_SPRITE = re.compile(r"^[\w\-. ]{1,128}\.png$")
# a mesh's lower level of detail (tools/mesh_compiler.py): <part>_LOD1.bmesh, _LOD2 …
LOD_MESH = re.compile(r"_LOD[1-9]\d*\.bmesh$", re.I)


def project_dir(project, sub):
    """Directory for a project's scenes/collections/dist — or the legacy
    top-level dirs when no project is selected. Never escapes the repo."""
    if project:
        if not SAFE_PROJECT.match(project):
            return None
        base = projects_dir.find(project)
        if base is None:
            return None
        d = os.path.join(base, sub)
    else:
        d = SCENES_DIR if sub == "scenes" else os.path.join(REPO, sub)
    os.makedirs(d, exist_ok=True)
    return d


# ---- assets: shared repo library + the project's own -----------------------
# A project owns its meshes so it can be backed up or moved on its own
# (projects/<name>/assets/*.bmesh). The repo's assets/ stays the SHARED
# library every project can still reference by name — existing scenes name
# meshes, not paths, so nothing they already point at moves. When both
# libraries hold the same name the project's copy wins (it is listed last,
# and every consumer keys on the basename).
def shared_asset_paths():
    d = os.path.join(REPO, "assets")
    if not os.path.isdir(d):
        return []
    return sorted(os.path.join(d, f) for f in os.listdir(d)
                  if f.endswith(".bmesh"))


def project_asset_paths(project):
    if not project or not SAFE_PROJECT.match(project):
        return []
    d = projects_dir.project_path(project, "assets")
    if not os.path.isdir(d):
        return []
    return sorted(os.path.join(d, f) for f in os.listdir(d)
                  if f.endswith(".bmesh"))


# ---- the shared library's NON-MESH halves ----------------------------------
# assets/sprites/*.png and assets/audio/*.wav are as much a part of the shared
# library as assets/*.bmesh is. They were staged beside the build as static
# files and never listed, so the asset browser could not show them and nothing
# could be dragged onto an object — the one asset class that shipped with the
# engine was the one class an artist could not reach. Meshes had /api/assets
# from the start; these are the same listing for the same directory tree.
#
# Names only. The BYTES are already served: the build stages sprites/ and
# audio/ next to editor.html, and both the editor's overlay and its WebAudio
# loader resolve a clip by NAME against those paths, exactly as a published
# page does. A second byte door here would be a second way to resolve the same
# asset, free to disagree with the one the game uses.
def library_names(sub, exts):
    d = os.path.join(REPO, "assets", sub)
    if not os.path.isdir(d):
        return []
    return sorted(f for f in os.listdir(d)
                  if f.lower().endswith(exts) and SAFE_PASSET.match(f))


def build_asset_paths(project):
    """Everything a build/publish of this project should carry: the shared
    library first, then the project's own (same name → project wins)."""
    proj = project_asset_paths(project)
    owned = {os.path.basename(p) for p in proj}
    return [p for p in shared_asset_paths()
            if os.path.basename(p) not in owned] + proj


def _library_paths(sub, ext, project):
    """Shared library + the project's own, for a non-mesh asset class.

    Same rule as build_asset_paths and for the same reason: the shared library
    is what every project may name, the project directory is what one project
    owns, and where both define a name the project's copy wins. Sprites and
    audio needed this the moment tools/build_game.py started EMBEDDING them —
    before that they were staged as loose files and the question of who owned a
    name was settled by whoever wrote last, which is the shadowing hazard
    tools/publish_project.js documents at length.
    """
    exts = ext if isinstance(ext, tuple) else (ext,)
    def listing(d):
        if not os.path.isdir(d):
            return []
        return sorted(os.path.join(d, f) for f in os.listdir(d)
                      if f.lower().endswith(exts) and SAFE_PASSET.match(f))
    proj = (listing(projects_dir.project_path(project, "assets", sub))
            if project and SAFE_PROJECT.match(project) else [])
    # ownership is by NAME (the stem), not by file: a project's hall.ogg replaces the
    # library's hall.wav, because the shells ask for "hall" and get whichever is there
    stem = lambda p: os.path.splitext(os.path.basename(p))[0]
    owned = {stem(p) for p in proj}
    return [p for p in listing(os.path.join(REPO, "assets", sub))
            if stem(p) not in owned] + proj


def build_sprite_paths(project):
    return _library_paths("sprites", ".png", project)


AUDIO_EXTS = (".ogg", ".wav", ".mp3")


def build_audio_paths(project):
    # .ogg and .mp3 as well as .wav (G7): a game ships compressed audio, and a
    # .wav-only publish of one was a silent game
    return _library_paths("audio", AUDIO_EXTS, project)


def audio_index(project):
    """{clip name: URL} for every clip a page may play, the project's own first.
    The editor fetches exactly that file (G9: no 404 per clip); a name given in
    two formats resolves to the smallest file."""
    # a clip is the project's when it is not the shared library's: projects may live
    # anywhere (BLISS_PROJECTS_DIR, server/projects_dir.py), the library only in <engine>/assets
    lib = os.path.join(os.path.abspath(os.path.join(REPO, "assets")), "")
    owned = lambda p: bool(project) and not os.path.abspath(p).startswith(lib)
    out, size = {}, {}
    for path in build_audio_paths(project):
        name, n = os.path.splitext(os.path.basename(path))[0], os.path.getsize(path)
        if name in size and size[name] <= n and not owned(path):
            continue
        size[name] = n
        out[name] = ("api/project_audio/" + project + "/" + os.path.basename(path)
                     if owned(path)
                     else "audio/" + os.path.basename(path))
    return out


AUDIO_TYPES = {".ogg": "audio/ogg", ".wav": "audio/wav", ".mp3": "audio/mpeg"}
# project fonts (project.json "fonts", docs/project-json.md ▸ Fonts): what /api/project_font serves
FONT_TYPES = {".ttf": "font/ttf", ".otf": "font/otf", ".woff": "font/woff", ".woff2": "font/woff2"}


def build_material_paths(project):
    """The project's material assets (assets/<name>.bmat). Project-owned only: the
    shared library carries no materials (docs/decisions.md ▸ Materials). build_game.py
    embeds each one AND the image maps it names, resolved beside it."""
    if not project or not SAFE_PROJECT.match(project):
        return []
    d = projects_dir.project_path(project, "assets")
    if not os.path.isdir(d):
        return []
    return sorted(os.path.join(d, f) for f in os.listdir(d)
                  if f.lower().endswith(".bmat") and SAFE_PASSET.match(f))


# ---- scene management (create / rename / delete) ----------------------------
# Adding, renaming or deleting a level was a filesystem chore: touch two files
# (.bscene + its compiled .bsb) AND hand-edit project.json's scenes[] and
# default_scene. These keep all of it in step so a project owner never opens a
# terminal for it.
EMPTY_SCENE = ('<?xml version="1.0" encoding="UTF-8"?>\n'
               '<scene format="3" name="{name}" speed_milli="1000">\n'
               '</scene>\n')


def read_project_json(project):
    pj = projects_dir.project_path(project, "project.json")
    if not os.path.isfile(pj):
        return None, None
    with open(pj, encoding="utf-8") as f:
        return pj, json.load(f)


def write_project_json(pj, settings):
    with open(pj, "w", encoding="utf-8") as f:
        json.dump(settings, f, indent=2)


def scene_key_uses(settings, scene_id):
    """Which reserved project.json keys point at this scene id."""
    keys = []
    for k in ("default_scene",):
        v = str(settings.get(k) or "")
        if not v:
            continue
        cur = v[:-len(".bscene")] if v.endswith(".bscene") else v
        if cur == scene_id:
            keys.append(k)
    return keys


def rename_in_settings(settings, old, new):
    """Point every project.json reference at the renamed scene."""
    for k in ("default_scene",):
        v = str(settings.get(k) or "")
        if not v:
            continue
        ext = v.endswith(".bscene")
        if (v[:-len(".bscene")] if ext else v) == old:
            settings[k] = new + ".bscene" if ext else new
    settings["scenes"] = [new + ".bscene" if f == old + ".bscene" else f
                          for f in (settings.get("scenes") or [])]


def compile_scene_file(src, dst):
    """.bscene → .bsb through the same headless engine the editor runs.
    Returns (ok, log)."""
    try:
        r = subprocess.run([NODE, "tools/scene_compiler.js", src, dst],
                           cwd=REPO, capture_output=True, text=True,
                           timeout=60)
        return r.returncode == 0 and os.path.isfile(dst), \
            (r.stdout + r.stderr)[-2000:]
    except subprocess.TimeoutExpired:
        return False, "scene compile timed out"
    except FileNotFoundError:
        return False, "node not installed"


# WebRTC signaling mailboxes: room → append-only message list. Peers POST
# offers/answers/ICE and poll with ?since=N. In-memory: signaling only
# matters while both peers are live; the game itself flows peer-to-peer.
SIGNAL_LOCK = threading.Lock()
SIGNAL_ROOMS = {}

# ---- live editor control channel -------------------------------------------
# An agent posts op batches (tools/scene_ops.js vocabulary) at
# POST /api/editor/ops; a browser editor with "Agent Control" ON long-polls
# GET /api/editor/poll, runs the batch against ITS live engine, and posts back
# to /api/editor/result. So the human watching the editor sees the agent work
# appear in their open scene. One batch in flight at a time; everything times
# out, nothing blocks forever, and with no editor attached the agent gets an
# immediate error so it can fall back to the headless path (tools/scene_api.js).
EDITOR_CV = threading.Condition()
EDITOR = {
    "seq": 0,          # batch id counter
    "pending": None,   # {"id", "ops"} queued, not yet picked up
    "taken": None,     # id the editor is currently running
    "result": None,    # {"id", "ok", "results"|"error"} for the waiting agent
    "pollers": 0,      # editors currently parked in a long poll
    "last_poll": 0.0,  # monotonic time of the last poll
    # WHOSE editor is attached (BE-38). This channel is one global mailbox, not
    # one per project, and the batch lands in whatever scene the attached
    # editor has open — so without this, any logged-in user could push ops into
    # somebody ELSE's editor and rewrite the scene they were working on. The
    # capability table says a user drives "own editor"; this is what makes
    # "own" mean anything, since the channel has no project to authorise
    # against. An admin may drive any attached editor, as everywhere else.
    "user": None,
}
EDITOR_ATTACH_S = 15.0     # no poll within this → "no editor attached"
EDITOR_OPS_TIMEOUT_S = 30.0
EDITOR_HOLD_S = 20.0       # long-poll hold before returning empty


def _editor_attached_locked():
    return (EDITOR["pollers"] > 0
            or (time.monotonic() - EDITOR["last_poll"]) < EDITOR_ATTACH_S)


def editor_dispatch(ops, timeout=EDITOR_OPS_TIMEOUT_S, principal=None):
    """Run an op batch in the attached live editor. Returns (ok, payload).
    Callable from other routes (e.g. /api/author with target="live").

    `principal` is who is asking. The batch executes in whatever scene the
    attached editor has open, so the only meaningful authorisation is "is that
    editor yours?" — see EDITOR["user"]."""
    if not isinstance(ops, list):
        return False, {"ok": False, "error": "ops must be a list"}
    deadline = time.monotonic() + timeout
    with EDITOR_CV:
        if not _editor_attached_locked():
            return False, {"ok": False, "error": "no editor attached — open "
                           "the editor and turn on Agent Control (Project "
                           "menu), or use the headless path"}
        owner = EDITOR.get("user")
        if principal is not None and owner and owner != principal.get("user")                 and principal.get("role") != "admin":
            # Deliberately does not name the other user: knowing WHO is at the
            # keyboard is not something this channel needs to disclose.
            return False, {"ok": False, "error": "the attached editor belongs "
                           "to someone else"}
        # one batch in flight: wait briefly for the slot rather than racing
        while EDITOR["pending"] is not None or EDITOR["taken"] is not None:
            if not EDITOR_CV.wait(max(0.0, deadline - time.monotonic())):
                return False, {"ok": False, "error": "editor busy"}
            if time.monotonic() >= deadline:
                return False, {"ok": False, "error": "editor busy"}
        EDITOR["seq"] += 1
        bid = EDITOR["seq"]
        EDITOR["pending"] = {"id": bid, "ops": ops}
        EDITOR["result"] = None
        EDITOR_CV.notify_all()
        while True:
            res = EDITOR["result"]
            if res is not None and res.get("id") == bid:
                EDITOR["result"] = None
                EDITOR_CV.notify_all()
                if res.get("ok"):
                    return True, {"ok": True, "results": res.get("results", [])}
                return False, {"ok": False,
                               "error": res.get("error", "editor error")}
            if not EDITOR_CV.wait(max(0.0, deadline - time.monotonic())) \
                    or time.monotonic() >= deadline:
                # abandon the batch so the channel does not wedge
                if EDITOR["pending"] and EDITOR["pending"]["id"] == bid:
                    EDITOR["pending"] = None
                if EDITOR["taken"] == bid:
                    EDITOR["taken"] = None
                EDITOR_CV.notify_all()
                return False, {"ok": False, "error": "editor timed out"}


def editor_take(hold=EDITOR_HOLD_S, user=None):
    """Editor long poll: the next batch, or None after `hold` seconds.

    Polling is what CLAIMS the channel: the editor that is listening is the one
    that owns it, and `user` is stamped here rather than anywhere else because
    this is the only moment the server learns whose browser is attached."""
    deadline = time.monotonic() + hold
    with EDITOR_CV:
        EDITOR["pollers"] += 1
        EDITOR["user"] = user
        EDITOR["last_poll"] = time.monotonic()
        EDITOR_CV.notify_all()
        try:
            while EDITOR["pending"] is None:
                if not EDITOR_CV.wait(max(0.0, deadline - time.monotonic())) \
                        or time.monotonic() >= deadline:
                    return None
            batch = EDITOR["pending"]
            EDITOR["pending"] = None
            EDITOR["taken"] = batch["id"]
            return batch
        finally:
            EDITOR["pollers"] -= 1
            EDITOR["last_poll"] = time.monotonic()


def editor_result(req, principal=None):
    """Editor posts a finished batch back; unblocks the waiting agent.

    Only the editor that CLAIMED the channel may report on it. Batch ids are
    sequential integers, so without this anyone logged in could guess one and
    feed a fabricated result to the agent waiting on it — not a write, but a
    lie, which is worse in an authoring loop where the agent believes it."""
    with EDITOR_CV:
        bid = req.get("id")
        owner = EDITOR.get("user")
        if principal is not None and owner and owner != principal.get("user") \
                and principal.get("role") != "admin":
            return {"ok": False, "error": "not your editor channel"}
        if EDITOR["taken"] != bid:
            return {"ok": False, "error": "stale batch id"}
        EDITOR["taken"] = None
        EDITOR["result"] = {"id": bid, "ok": bool(req.get("ok")),
                            "results": req.get("results", []),
                            "error": req.get("error", "")}
        EDITOR_CV.notify_all()
        return {"ok": True}


def editor_status():
    with EDITOR_CV:
        age = time.monotonic() - EDITOR["last_poll"]
        return {"ok": True, "attached": _editor_attached_locked(),
                "pollers": EDITOR["pollers"],
                "last_poll_age": None if EDITOR["last_poll"] == 0 else round(age, 2),
                "busy": EDITOR["pending"] is not None or EDITOR["taken"] is not None}

# ---- accounts, sessions, capabilities (BE-38) -------------------------------
# What replaced what: ADMIN_USER/ADMIN_PASS were a hardcoded "admin"/"password"
# in this file, in the repo, in git history, and ADMIN_TOKENS was a set of bare
# strings — a token was a capability with no identity behind it, so nothing the
# server did could be attributed to anyone. Both are DELETED rather than
# defaulted (docs/auth-model.md §8): every argument for keeping a known
# credential "just for dev" is the argument that keeps it forever.
#
# Identity now comes from server/users.py. This section is only about how a
# request PRESENTS an identity and what that identity is allowed to do.
#
# THE DEPLOYMENT CAVEAT, stated plainly because the director ruled sign-up open:
#   This server speaks plain HTTP. On a LAN that is a considered trade — the
#   box has no certificate and adding one would break every bookmark. But it
#   means a password crosses the wire in the clear and a session cookie is
#   readable by anything on the same network segment. THIS DEPLOYMENT MUST NOT
#   BE EXPOSED PUBLICLY WITHOUT HTTPS. With open registration, exposing it
#   publicly means anyone on the internet may create an account and get server
#   -side storage. The `Secure` cookie flag is set only when serving HTTPS,
#   because hardcoding it on plain HTTP breaks the LAN box entirely.
COOKIE_NAME = "bliss_session"

# token -> session record. IN MEMORY, DELIBERATELY (docs/auth-model.md §2).
# A restart logging everyone out is today's behaviour, it is honest, and it is
# a free revocation mechanism. The moment sessions are a file, that file is a
# credential store on disk that has to be permissioned, gitignored and reasoned
# about — a second thing with the properties of users.json, for the sake of not
# retyping a password after a server restart.
SESSIONS = {}
SESSIONS_LOCK = threading.Lock()

# 30 days absolute, NO idle timeout — the design ruling, much longer than the model
# proposed, because this is a home LAN and being logged out of your own editor
# is the annoyance that makes people pick worse passwords. Logout still
# invalidates immediately, which is the property that was actually asked for.
#
# Overridable by BLISS_SESSION_TTL (seconds) so that expiry is TESTABLE. A
# 30-day timer cannot be waited out by a test suite, and the alternative to an
# override is that the expired-session path — the one docs/auth-model.md §5
# calls the worst way this feature can fail — is the one path nothing ever
# exercises. This is not a security door: it is read from the environment of
# whoever starts the process, who could equally edit this file.
SESSION_TTL_S = 30 * 24 * 3600
try:
    SESSION_TTL_S = max(1, int(os.environ.get("BLISS_SESSION_TTL")
                               or SESSION_TTL_S))
except ValueError:
    pass


# ---- the capability table ---------------------------------------------------
# Two roles, fixed, in code. NOT data: no permissions table, no groups, no
# role-editing UI (docs/auth-model.md §4, and decisions.md's YAGNI). A third
# role is a separate decision if something ever needs one.
#
# Capabilities are coarse on purpose. They answer "what KIND of thing is this",
# and the finer question — "is this particular project yours?" — is answered in
# exactly one place, project_access() below.
CAP_PROJECT_READ = "project.read"      # open/list/inspect a project
CAP_PROJECT_WRITE = "project.write"    # save/author/import/delete within one
CAP_PROJECT_CREATE = "project.create"  # make a new one
CAP_SCHEMA = "schema"                  # GET /api/schema — documentation
CAP_EDITOR = "editor"                  # the live editor control channel
CAP_TOKENS = "tokens"                  # mint/revoke tokens on your OWN account
CAP_REBUILD = "rebuild"                # recompile the ENGINE — the box, not a project
CAP_USERS = "users"                    # create/delete users, set roles
CAP_REPO = "repo"                      # write SHARED, box-wide content

_USER_CAPS = frozenset({CAP_PROJECT_READ, CAP_PROJECT_WRITE,
                        CAP_PROJECT_CREATE, CAP_SCHEMA, CAP_EDITOR,
                        CAP_TOKENS})
CAPABILITIES = {
    "user": _USER_CAPS,
    # The three admin-only capabilities all have the same shape: they change
    # the BOX rather than a project.
    #   rebuild — recompiles the engine every other session is running
    #   users   — creates and deletes accounts
    #   repo    — writes the shared asset library, the top-level scenes/ dir
    #             and game/scripts/, all of which every project can see
    "admin": _USER_CAPS | {CAP_REBUILD, CAP_USERS, CAP_REPO},
}

# A token's scope is a CEILING, never a grant: the effective capability set is
# the role's capabilities intersected with the scope's. A read token on an
# admin account is still read-only; an author token on a plain user does not
# become admin. Cookie sessions carry scope "author" and are limited only by
# their role.
SCOPE_CAPS = {
    "author": frozenset(CAPABILITIES["admin"]),        # no reduction
    "read": frozenset({CAP_PROJECT_READ, CAP_SCHEMA}),
}


def new_session(user, role, scope="author", ttl=SESSION_TTL_S):
    """Mint a session and return its opaque token. 256 bits from
    secrets.token_urlsafe: 16 bytes was already fine, 32 is free."""
    token = secrets.token_urlsafe(32)
    now = time.time()
    with SESSIONS_LOCK:
        # Sweep on mint. A dict this size needs no timer thread, and login is
        # the one moment we are certain to be running.
        for t, s in list(SESSIONS.items()):
            if s["expires_at"] <= now:
                del SESSIONS[t]
        SESSIONS[token] = {"user": user, "role": role, "scope": scope,
                           "issued_at": now, "expires_at": now + ttl}
    return token


def drop_session(token):
    with SESSIONS_LOCK:
        return SESSIONS.pop(token, None) is not None


def drop_sessions_for(user):
    """Every session belonging to an account. Used when the account is deleted
    or demoted — a role change that a live session outlives is a role change
    that did not happen."""
    with SESSIONS_LOCK:
        for t, s in list(SESSIONS.items()):
            if s["user"] == user:
                del SESSIONS[t]


def capabilities_of(principal):
    if not principal:
        return frozenset()
    role = CAPABILITIES.get(principal.get("role"), frozenset())
    scope = SCOPE_CAPS.get(principal.get("scope", "author"),
                           SCOPE_CAPS["read"])
    return role & scope


# ---- project ownership, built with sharing in mind --------------------------
# THE ONE PLACE that decides whether a principal may touch a project. the director's
# ruling: single owner for now, but structured so a collaborator list can be
# added later without revisiting the ~30 routes that today ask only "are you
# admin?". Those routes must never ask "is owner == me"; they ask
# _authorize_project(), which asks this, and this is where sharing arrives.
#
# Adding sharing later is: honour `collaborators` below (it is already read),
# and add the route that writes it. Nothing else in this file changes.
#
# The three answers, strongest first:
#   "owner"  — full control, including delete and reassign
#   "editor" — read and write, not delete (reserved for collaborators)
#   "reader" — read only
#   None     — this project does not exist as far as you are concerned
def project_access(settings, principal):
    if not principal:
        return None                      # guests have no server-side projects
    caps = capabilities_of(principal)
    if CAP_PROJECT_READ not in caps:
        return None
    user = principal.get("user")
    owner = (settings or {}).get("owner")

    # An admin may reach anything. This is a capability of the ROLE, not a
    # property of the project, which is why it is checked before ownership.
    if principal.get("role") == "admin":
        return "owner" if owner in (None, user) else "editor"

    if owner and owner == user:
        return "owner"

    # Reserved extension point. Nothing writes this key yet, so the loop never
    # fires today — it is here so that when sharing lands, it lands HERE and
    # the call sites are already correct.
    for c in ((settings or {}).get("collaborators") or []):
        if isinstance(c, dict) and c.get("user") == user:
            return "editor" if c.get("access") == "edit" else "reader"

    # No owner recorded at all = repo content that predates ownership
    # (a project placed on the server by hand rather than created through it).
    # Deliberately NOT migrated by stamping an owner into it: a project.json
    # under version control would then be dirtied on every clone to record a
    # fact the absence already states. Absent owner therefore means: any
    # logged-in user may READ it, and only an admin may write it.
    if owner is None:
        return "reader"

    # Someone else's project, and you are not on it. Not "forbidden" so much as
    # "not yours" — see _authorize_project for why the status code differs.
    if (settings or {}).get("public_read"):
        return "reader"
    return None


class BlissHandler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        ".wasm": "application/wasm",
        ".js": "text/javascript",
    }

    # ---- HTTP/1.1, and the invariant that makes it safe --------------------
    #
    # Without this line http.server defaults to HTTP/1.0 and closes the socket
    # after every response, so a browser opens a fresh TCP connection for every
    # single API call. Measured from a real Chromium page against this server:
    # a /api/ping that curl answers in 3 ms cost 85 ms median from the browser,
    # 34 requests out of 34 on a brand-new connection. That is not latency, it
    # is setup, and it is what made e2e_home's login chain (two sequential
    # round trips) expensive enough to lose a race. `netstat` showed the other
    # half of it: a wall of TIME_WAIT sockets, and a load generator that merely
    # asked for /api/ping in a loop exhausted the Windows ephemeral port range
    # outright and made fetch() fail rather than be slow.
    #
    # Keep-alive is not free, and the price is an invariant: a connection is
    # only reusable if BOTH sides agree on where each message ends.
    #
    #   Responses — every one must carry an accurate Content-Length (or be
    #   defined as bodyless). Audited: `_json` sets it, and so does every
    #   hand-rolled path (the script/asset/collection/scene/dist readers, the
    #   image/png from /api/render, the Set-Cookie login reply).
    #   SimpleHTTPRequestHandler sets it for static files, for its generated
    #   directory listings, for its 301 on a directory without a trailing
    #   slash, and `send_error` sets it for every error page. 304 carries none
    #   and needs none: it is bodyless by definition and both curl and Chromium
    #   treat it so.
    #
    #   Requests — every body must be CONSUMED, whatever the handler decides.
    #   This is the half that would actually have broken, and it would have
    #   broken silently: `_require_admin()` answers 401 and returns *before* a
    #   handler reads the body, and so do the 413 and bad-name refusals. Under
    #   HTTP/1.0 the leftover bytes died with the socket. Under keep-alive they
    #   become the next request line, and the client hangs on a reply to a
    #   request the server never saw. e2e_home step 2 fires exactly that shape:
    #   a guest PUT with a 5-byte body that is refused before it is read.
    #
    # So the body is read HERE, in parse_request, before any routing or auth
    # decision exists to forget it — every verb, every route, including ones
    # nobody has written yet. Handlers read `self.body`; none of them touch
    # `self.rfile`. That is deliberate: a rule that lives in a comment is
    # enforced by whoever is least likely to have read it.
    protocol_version = "HTTP/1.1"

    # An idle kept-alive connection pins a thread in ThreadingHTTPServer for as
    # long as the client holds it open. Reap them: a browser that wants another
    # request after this simply opens another connection, which is the HTTP/1.0
    # behaviour we are leaving behind and therefore costs nothing we did not
    # already pay. Long handlers (/api/build runs node for up to 180 s) are
    # unaffected — this is a socket timeout, and a busy handler is not doing
    # socket operations.
    # ...BUT LONGER THAN THE BROWSER KEEPS ONE (2026-12-07). "Simply opens another connection" holds only if
    # the browser knows the old one is gone. Reaped at 30 s, a connection the browser still had in its pool
    # (Chromium keeps a used idle socket ~5 min) was closed under the next request sent on it; a POST is not
    # replayed, and e2e_hands' joiner lost its WebRTC answer that way (/api/signal, c5a61fd3: 16 reaps in the
    # second before the answer, 30 s after the page's boot opened them). Past the browser's own idle limit,
    # the browser always closes first. The cost is a few threads per page held a few minutes longer.
    # (bliss_net.js retries and repeats the handshake too: this removes the cause, not the only cure.)
    timeout = 330

    # A backstop above every per-route limit (the largest are 64 MB, on
    # /api/import_mesh and /api/author). Past this we refuse WITHOUT reading, so the refusal
    # closes the connection rather than swallowing the payload to keep it.
    MAX_BODY = 128 * 1024 * 1024
    # A PUT's own cap: a scene's (the editor saves the whole .bscene XML -- the game's slice is 42.7 MB and grows: a .bsb at
    # its 49 MB cap writes ~100 MB of XML) or anything else's (8 MB: a mesh, a material, a script). 2026-12-11, the
    # editor-rooms test: the editor could not save the game's main scene (413 at 8 MB)
    PUT_SCENE_MAX = 128 * 1024 * 1024
    PUT_OTHER_MAX = 8 * 1024 * 1024

    def parse_request(self):
        if not super().parse_request():
            return False                      # base class already answered
        self._reset_request_state()
        return self._take_body()

    def _reset_request_state(self):
        """Clear everything derived from the PREVIOUS request on this socket.

        BaseHTTPRequestHandler reuses ONE handler instance for every request on
        a kept-alive connection, so any attribute cached on `self` outlives the
        request that produced it. _principal() memoises on the instance, which
        without this would mean: log out, and the very next request on the same
        connection is still authenticated as the user who just left — until the
        browser happens to open a new socket. That is a session that survives
        its own revocation, and it would be invisible to any test using a fresh
        connection per request (curl) while being the normal case for a
        browser. HTTP/1.1 keep-alive landed in ce9dd3e; this is the second
        thing it changed the rules for, after request bodies."""
        self._principal_cache = "unset"
        self.session_expired = False

    def _take_body(self):
        """Consume the request body, once, before anything can route on it.

        Returns False having already sent a response, in which case
        handle_one_request abandons the request. `send_error` emits
        `Connection: close` itself, so the cases we refuse to read are also the
        cases where the socket does not have to survive.
        """
        self.body = b""
        if self.headers.get("Transfer-Encoding"):
            # http.server cannot decode chunked, and a body it cannot measure
            # is one it cannot skip. Nothing in this repo sends one; say so
            # explicitly rather than mis-parse it as a pipelined request.
            self.send_error(501, "chunked request bodies are not supported")
            return False
        raw = self.headers.get("Content-Length")
        if raw is None:
            return True
        try:
            n = int(raw)
            if n < 0:
                raise ValueError
        except ValueError:
            self.send_error(400, "bad Content-Length")
            return False
        if n > self.MAX_BODY:
            self.send_error(413, "request body too large")
            return False
        body = self.rfile.read(n)
        if len(body) != n:                    # client vanished mid-body
            self.close_connection = True
            return False
        self.body = body
        return True

    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def _json(self, obj, code=200):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _query(self):
        if "?" not in self.path:
            return {}
        return dict(p.split("=", 1) for p in
                    self.path.split("?", 1)[1].split("&") if "=" in p)

    def _route(self):
        return self.path.split("?", 1)[0]

    # ---- who is asking ------------------------------------------------------
    #
    # THE INVARIANT THIS SECTION MUST NOT BREAK: every method here may answer
    # and return early, and that is only safe because parse_request() has
    # already consumed the request body (see the protocol_version comment
    # above). Nothing below reads self.rfile. Nothing below may ever read
    # self.rfile. An early return that leaves an unread body turns into the
    # next request line under keep-alive, and the client hangs on a reply to a
    # request the server never saw — a failure that looks like anything except
    # an authentication bug. BE-38 adds a SECOND early return (ownership) on
    # top of the existing one (login), which is exactly why this is restated
    # here rather than left upstairs.

    def _client(self):
        """Source address, for rate limiting. Not trusted for anything else,
        and deliberately not read from X-Forwarded-For: nothing in front of
        this server sets it, so honouring it would let a caller choose its own
        rate-limit bucket."""
        try:
            return self.client_address[0]
        except (AttributeError, IndexError):
            return "?"

    def _cookie(self, name):
        for part in self.headers.get("Cookie", "").split(";"):
            k, _, v = part.strip().partition("=")
            if k == name:
                return v
        return ""

    def _principal(self):
        """Who is asking: {user, role, scope, via} or None for a guest.

        Resolved once per request and cached on the handler, because several
        routes ask more than once and a bearer token costs a store read. The
        cache is cleared per request in parse_request() — see
        _reset_request_state(), and read that before trusting this one.

        Sets self.session_expired when a cookie is PRESENTED and cannot be
        resolved, which is this server's definition of an expired session; the
        long comment below says why that is the honest reading rather than an
        approximation. docs/auth-model.md §5 is explicit that expiry must be
        reported as expiry rather than as a silent demotion to guest — the
        editor may have unsaved authoring work on screen, and "you are a guest
        now" explains the wrong thing.

        A Bearer header that does not resolve falls through to the cookie
        rather than refusing outright. That is not a hole (the cookie is a real
        credential and is checked normally); it just means a caller holding
        both a broken token and a good session gets in on the session."""
        if getattr(self, "_principal_cache", "unset") != "unset":
            return self._principal_cache
        self.session_expired = False
        out = None

        # Bearer first. An API token is an explicit, deliberate credential;
        # a cookie can ride along on a request the caller did not intend to
        # authenticate (which is what SameSite=Lax is for). Never a query
        # parameter and never a cookie — a credential in a URL lands in logs,
        # in history, and in the Referer header.
        auth = self.headers.get("Authorization", "")
        if auth[:7].lower() == "bearer ":
            out = users.authenticate_token(auth[7:].strip())

        if out is None:
            tok = self._cookie(COOKIE_NAME)
            if tok:
                with SESSIONS_LOCK:
                    sess = SESSIONS.get(tok)
                    if sess is not None and sess["expires_at"] <= time.time():
                        del SESSIONS[tok]          # lazy sweep, no timer thread
                        sess = None
                    if sess is None:
                        # A cookie we cannot resolve IS an expired session, and
                        # this branch — not the lazy sweep above — is the one
                        # that fires in practice. Sessions live in memory, so
                        # the ordinary way to lose one is a server restart, and
                        # after a restart the token is not "expired", it is
                        # simply gone. Distinguishing those two internally
                        # would mean persisting sessions, which §2 rules out
                        # for good reasons.
                        #
                        # It cannot false-positive on a guest: a guest has no
                        # cookie at all, having never logged in. It cannot
                        # false-positive on a deliberate logout either, because
                        # /api/logout clears the cookie with Max-Age=0, so the
                        # browser stops presenting it.
                        self.session_expired = True
                    if sess is not None:
                        out = {"user": sess["user"], "role": sess["role"],
                               "scope": sess.get("scope", "author"),
                               "via": "cookie",
                               "expires_at": sess["expires_at"]}
        self._principal_cache = out
        return out

    def _require_cap(self, cap, what=None):
        """Gate a route on a capability. False means already answered.

        Two different refusals, and the difference is the point:
          401 — you are not logged in (or your session expired). Log in.
          403 — you ARE logged in and this is simply not yours to do. Logging
                in again will not help, and saying 401 would send the editor
                round a pointless re-login loop.
        """
        p = self._principal()
        if p is None:
            return self._deny_unauthenticated()
        if cap not in capabilities_of(p):
            self._json({"error": what or
                        "your account may not do that", "role": p["role"],
                        "user": p["user"]}, 403)
            return False
        return True

    def _deny_unauthenticated(self):
        if getattr(self, "session_expired", False):
            self._json({"error": "your session expired — log in again",
                        "expired": True}, 401)
        else:
            self._json({"error": "login required"}, 401)
        return False

    # ---- the single authorizing project resolver ----------------------------
    # docs/auth-model.md §6 calls this "the single most likely place for a
    # Phase 2 bug": ~30 routes used to ask one question ("are you admin?") and
    # now ask two ("are you logged in?" and "is this yours?"). A route that
    # forgets the second is a silent read-anyone's-project hole, and it fails
    # OPEN, so no test notices unless the test is looking for it.
    #
    # The fix is structural rather than diligent. There is exactly one way for
    # a handler to turn a project name into a path, and it authorises on the
    # way through. `project_dir()` (module level, no auth) is called by this
    # and by nothing else in the handler.
    def _authorize_project(self, project, write=False):
        """True if the caller may touch this project. False means this method
        has ALREADY sent the refusal and the handler must simply return.

        `project` may be "" — the legacy top-level scenes/ world, which
        predates projects entirely and is treated as admin-owned repo content.

        There is deliberately no `missing_ok` / `force` / `skip` parameter. An
        authorization function with an escape hatch grows call sites that use
        it, and each one is invisible in a grep for the function name. The one
        route that legitimately acts on a project that does not exist yet —
        POST /api/projects creating a new one — handles that by not calling
        this at all when the name is genuinely new, which is readable at the
        call site rather than hidden in a default argument.
        """
        p = self._principal()
        if p is None:
            return self._deny_unauthenticated()
        caps = capabilities_of(p)
        need = CAP_PROJECT_WRITE if write else CAP_PROJECT_READ
        if need not in caps:
            self._json({"error": "this credential is read-only"
                        if write and CAP_PROJECT_READ in caps else
                        "your account may not do that"}, 403)
            return False

        if not project:
            # Top-level scenes/ and collections/ are repo content, not anyone's
            # project. Readable by any logged-in user, writable by an admin —
            # the same rule as an unowned project, for the same reason.
            if write and p["role"] != "admin":
                self._json({"error": "the shared repo scenes are admin-only; "
                            "work in a project"}, 403)
                return False
            return True

        if not SAFE_PROJECT.match(project):
            self._json({"error": "bad project name"}, 400)
            return False
        pj = projects_dir.project_path(project, "project.json")
        if not os.path.isfile(pj):
            self._json({"error": "unknown project"}, 404)
            return False
        try:
            with open(pj, encoding="utf-8") as f:
                settings = json.load(f)
        except (json.JSONDecodeError, OSError):
            settings = {}
        access = project_access(settings, p)
        if access is None:
            # 404, NOT 403, and this is deliberate. Answering 403 for
            # "somebody else's project" confirms that a project by that name
            # exists, which turns /api/projects/<guess> into a directory of
            # everyone's work. A user who cannot see it is told it is not
            # there, which from their side is true.
            self._json({"error": "unknown project"}, 404)
            return False
        if write and access not in ("owner", "editor"):
            self._json({"error": "that project is not yours to change"}, 403)
            return False
        return True

    def _project_dir(self, project, sub, write=False):
        """Resolve a project subdirectory AND authorise it. None means this
        method has already answered.

        Every handler goes through here. `grep -n 'project_dir(' serve.py`
        should show module-level project_dir called from exactly one place —
        this one — and self._project_dir everywhere else."""
        if not self._authorize_project(project, write=write):
            return None
        d = project_dir(project, sub)
        if d is None:
            self._json({"error": "unknown project"}, 404)
            return None
        return d

    def _role(self):
        """Back-compat shim for the two places that only want a label:
        /api/session and the /api/agent description."""
        p = self._principal()
        return p["role"] if p else "guest"

    def _build_anon(self, req):
        scenes = req.get("scenes")
        start = req.get("start", "")
        if (not isinstance(scenes, dict) or not scenes
                or start not in scenes):
            return self._json({"error": "need scenes{name:b64} + start"}, 400)
        heaps = req.get("heaps") or {}
        if heaps:
            h = {k: max(1, int(heaps.get(k, d))) for k, d in
                 (("persistent", 64), ("sim", 512), ("asset", 1024),
                  ("frame", 64), ("debug", 256))}
            if (h["persistent"] + h["sim"] + h["asset"]
                    + 2 * h["frame"] + h["debug"]) > 2048:
                return self._json({"error": "heaps exceed the 2 GB cap"}, 400)
            heaps = h
        with tempfile.TemporaryDirectory(prefix="bliss-anon-") as td:
            bsbs = []
            for name, b64 in list(scenes.items())[:32]:
                if not re.match(r"^[\w\-. ]{1,64}$", name):
                    return self._json({"error": "bad scene name"}, 400)
                p = os.path.join(td, name + ".bsb")
                try:
                    with open(p, "wb") as f:
                        f.write(base64.b64decode(b64))
                except (ValueError, OSError):
                    return self._json({"error": f"bad b64 for {name}"}, 400)
                bsbs.append(p)
            assets = shared_asset_paths()
            for name, b64 in (req.get("assets") or {}).items():
                if not SAFE_MESH.match(name):
                    return self._json({"error": "bad asset name"}, 400)
                p = os.path.join(td, name)
                with open(p, "wb") as f:
                    f.write(base64.b64decode(b64))
                assets.append(p)
            pj = os.path.join(td, "project.json")
            with open(pj, "w", encoding="utf-8") as f:
                json.dump({"name": req.get("title", "game"),
                           "title": req.get("title", ""),
                           "icon": req.get("icon", ""),
                           "heaps": heaps}, f)
            out = os.path.join(td, "game.html")
            # No project here — this endpoint builds from posted bytes — so the
            # sprites and clips it can carry are the shared library's.
            cmd = [sys.executable, "tools/build_game.py",
                   SINGLE_DIR[0],
                   os.path.join(REPO, "shell", "editor.html"), out,
                   "--start", start, "--scenes"] + bsbs \
                  + ["--assets"] + assets \
                  + ["--sprites"] + build_sprite_paths(None) \
                  + ["--audio"] + build_audio_paths(None) \
                  + ["--project-json", pj]
            try:
                r = subprocess.run(cmd, cwd=REPO, capture_output=True,
                                   text=True, timeout=120)
            except subprocess.TimeoutExpired:
                return self._json({"ok": False, "log": "build timed out"}, 500)
            if r.returncode != 0 or not os.path.isfile(out):
                return self._json({"ok": False,
                                   "log": (r.stdout + r.stderr)[-3000:]})
            with open(out, "rb") as f:
                html = f.read()
            return self._json({"ok": True, "bytes": len(html),
                               "log": (r.stdout + r.stderr)[-1500:],
                               "html_b64": base64.b64encode(html).decode()})

    def _file_path(self, prefix, sub, pattern, write=False):
        """A file inside a project, authorised. None means already answered.

        Goes through self._project_dir, so /api/scenes/<f>?project=someone-else
        is refused here rather than in each of the four routes that use it —
        which is the whole reason the resolver and the authoriser are the same
        function."""
        name = self._route()[len(prefix):]
        if not pattern.match(name):
            self._json({"error": "bad name"}, 400)
            return None
        d = self._project_dir(self._query().get("project", ""), sub,
                              write=write)
        if d is None:
            return None
        return os.path.join(d, name)

    def _scene_path(self, write=False):
        return self._file_path("/api/scenes/", "scenes", SAFE_NAME,
                               write=write)

    AGENT_ENDPOINTS = {
        "POST /api/login": ('{"user","pass"} -> session cookie (HttpOnly, '
                            "SameSite=Lax, 30 days). Everything that persists "
                            "server-side requires a login. Rate-limited, and "
                            "the refusal is identical for an unknown username "
                            "and a wrong password."),
        "POST /api/register": ('{"user","pass"} -> a new account + session. '
                               "Sign-up is OPEN: anyone who can reach this "
                               "server may register. The FIRST account on a "
                               "fresh store becomes admin by being first; "
                               "every later one is a plain user."),
        "POST /api/logout": "end this session immediately and clear the cookie",
        "GET /api/session": ('{role,user,scope,caps,expires_in,expired}. '
                             "`expired` distinguishes a session that aged out "
                             "from a visitor who never logged in."),
        "GET /api/tokens": "list API tokens on your own account",
        "POST /api/tokens": ('{"label","scope":"author"|"read"} -> an API '
                             "token, SHOWN ONCE. Present it as "
                             "`Authorization: Bearer <token>` — never a "
                             "cookie, never a query parameter. The scope is a "
                             "CEILING on the account's own capabilities, so a "
                             "read token cannot write even for an admin."),
        "DELETE /api/tokens/<id>": "revoke a token, immediately",
        "GET /api/users": "list accounts (admin)",
        "POST /api/users": '{"user","pass","role"} -> create an account (admin)',
        "POST /api/users/role": '{"user","role"} -> change a role (admin)',
        "POST /api/users/password": ('{"user"?,"pass"} -> set a password; '
                                     "your own, or anyone's if you are admin"),
        "DELETE /api/users/<name>": ("delete an account (admin). Refused "
                                     "while they still own projects."),
        "POST /api/project_owner": '{"project","owner"} -> reassign (admin)',
        "POST /api/run_tests": "build and run the native unit tests (admin)",
        "GET /api/ping": "liveness",
        "GET /api/agent": "this description (generated, never stale)",
        "GET /api/schema": ("the component schema straight from the engine: "
                            "types, fields, kind, def/min/max/step (milli). "
                            "Read this before authoring."),
        "POST /api/author": ('{"project","scene","new"?,"ops":[...],'
                             '"target":"headless"|"live","save":true} -> '
                             "{ok, results, saved}. THE authoring endpoint: "
                             "applies an op batch and writes the .bscene "
                             "(format 3) + compiled .bsb into "
                             "projects/<project>/scenes/."),
        "GET /api/tree?project=&scene=": "the scene hierarchy as JSON",
        "GET /api/projects": "list projects",
        "GET /api/scenes?project=": "list scene FILES in a project",
        "GET /api/scenes/<file>?project=": "fetch one scene file",
        "PUT /api/scenes/<file>?project=": ("write a scene file verbatim "
                                            "(the editor's save path; "
                                            "prefer /api/author)"),
        "POST /api/compile": '{"project"?,"scene":"name.bscene"} -> name.bsb',
        "POST /api/import_mesh": ('{"project","name","src_b64","length"?,'
                                  '"forward"?} -> compile a dropped .glb/.gltf '
                                  "with tools/mesh_compiler.py and store the "
                                  ".bmesh in projects/<project>/assets/ "
                                  "(the editor's model-import path)"),
        "GET /api/assets": "list the shared library's meshes (.bmesh)",
        "GET /api/sprites": ("list the shared library's sprite images "
                             "(assets/sprites/*.png) — the names a "
                             "SpriteRenderer.sprite field takes"),
        "GET /api/audio": ("list the shared library's audio clips "
                           "(assets/audio/*.wav) — the names an "
                           "AudioSource.clip field takes"),
        "GET /api/passets?project=": "list the project's OWN asset files",
        "POST /api/scene_new": '{"project","name","title"?} -> new .bscene + '
                               ".bsb, registered in project.json scenes[]",
        "POST /api/scene_rename": ('{"project","from","to"} -> rename the '
                                   "scene and every project.json reference "
                                   "to it (scenes[], default_scene)"),
        "POST /api/scene_delete": ('{"project","name"} -> delete .bscene + '
                                   ".bsb and de-register it; refuses the "
                                   "project's start scene"),
        "POST /api/simulate": ('{"project"?,"scene":"name.bscene|name.bsb"?,'
                               '"ticks":100,"commands":[{"tick":5,"cmd":'
                               '"game","op":3,"entity":19,"args":[100,0,50]}]} '
                               "-> deterministic run summary + state hash"),
        "POST /api/capture": ('{"target":"headless"|"live","project"?,'
                              '"scene"?,"frames":240,"run"?,"records":false} '
                              "-> frame capture: per-frame cost, engine zones "
                              "and a ranked summary. headless = C++ zones "
                              "only (no page, no GPU); live = the same ops in "
                              "an attached editor, which adds JS phases and "
                              "per-pass GPU time. Ask live when the question "
                              "is about RENDERING"),
        "POST /api/render": ('{"project"?,"scene"?,"width":1280,'
                             '"height":720,"play":false,"settle":2500,'
                             '"select":"<object name>"?,'
                             '"gpu":"webgpu"?,"camera":[cx,cy,cz,yaw,pitch,dist]?,'
                             '"encoding":"base64"?} -> image/png bytes (or '
                             'JSON with png_b64). LOOK AT YOUR OWN WORK: '
                             "renders one frame of the scene in a real "
                             "headless browser — the same WebGL2 view a "
                             "person sees, 2D overlay composited on. Every "
                             "other endpoint here returns numbers, and "
                             "numbers cannot show you a rendering bug. "
                             "play=false renders the AUTHORED scene (game "
                             "components do not tick in an editor); play=true "
                             "presses Play first. Seconds, not milliseconds, "
                             "and one at a time. select= picks an object by NAME "
                             "before the shutter, which is the only way to "
                             "see an authoring aid that draws for the "
                             "selection (transform gizmo, collider wire "
                             "sphere)"),
        "POST /api/build": "bundle a project into a standalone .html",
        "POST /api/publish": ('{"project"} -> compile the project\'s scenes '
                              "and write the published index from "
                              "project.json, so /game.html plays what the "
                              "editor just saved"),
        "POST /api/rebuild": "rebuild the engine (cmake), return the log",
        "GET /api/editor/status": ("is a live editor attached? (the /api/"
                                   "editor/* channel behind "
                                   'target="live" authoring)'),
    }

    # ---- the authoring protocol (tools/scene_ops.js) ------------------------
    # Live target: the browser editor runs the SAME executor, so an op batch
    # can be handed to an attached editor instead of a headless session — the
    # human watches it happen in their open scene. That is the /api/editor/*
    # channel's `editor_dispatch`; the batch lands in the editor's CURRENT
    # scene (project/scene in the body are ignored) and the human saves. If
    # the channel is absent or no editor is polling, say so plainly rather
    # than quietly authoring somewhere else.
    def _author_live(self, req, ops):
        dispatch = globals().get("editor_dispatch")
        if dispatch is None:
            return self._json({"ok": False, "error":
                               "no editor attached: this server has no live "
                               "editor channel (/api/editor/*). Use "
                               'target="headless" to author on the server.'},
                              503)
        try:
            ok, payload = dispatch(ops, principal=self._principal())
        except Exception as e:                    # channel errors are results
            return self._json({"ok": False, "error": str(e)}, 502)
        payload = dict(payload)
        payload["target"] = "live"
        payload["saved"] = None                   # the human saves the scene
        return self._json(payload, 200 if ok else 503)

    # ---- frame capture ------------------------------------------------------
    # One endpoint, two doors, because a frame has two halves and they live in
    # different places. target="headless" boots the engine here and reports the
    # C++ zones — cheap, repeatable, no browser needed, and blind to rendering.
    # target="live" sends the SAME debug.* ops down the editor channel, where
    # the page can add its JS phases and the GPU's real per-pass timings. If
    # the question is "why is rendering slow", it is the live door you want.
    def _api_capture(self, req):
        target = req.get("target", "headless")
        if target not in ("headless", "live"):
            return self._json({"ok": False,
                               "error": 'target must be "headless" or "live"'},
                              400)
        frames = max(1, min(240, int(req.get("frames", 240) or 240)))
        want_records = bool(req.get("records", False))
        # agent_ops.capture resolves the project path itself, so the NAME is
        # authorised here before it is handed over. The live target ignores
        # project/scene entirely (it captures whatever the attached editor has
        # open), but authorising unconditionally is cheaper to keep correct
        # than a rule about which branch needs it.
        if not self._authorize_project(req.get("project") or ""):
            return
        if target == "live":
            dispatch = globals().get("editor_dispatch")
            if dispatch is None:
                return self._json({"ok": False, "error": "this server has no "
                                   "live editor channel"}, 503)
            # No `run`: the editor's own frame loop is what filled the ring,
            # and stepping the engine out from under a human would be both
            # wrong and unmeasurable.
            ops = [{"op": "debug.capture", "frames": frames}]
            if req.get("profiler") is not None:
                ops.insert(0, {"op": "debug.profiler",
                               "on": bool(req["profiler"])})
            try:
                ok, payload = dispatch(ops, principal=self._principal())
            except Exception as e:
                return self._json({"ok": False, "error": str(e)}, 502)
            if not ok:
                return self._json(payload, 503)
            cap = (payload.get("results") or [None])[-1] or {}
            if isinstance(cap, dict) and not want_records:
                cap.pop("records", None)
            return self._json({"ok": True, "target": "live", "capture": cap})
        try:
            out = agent_ops.capture(
                project=req.get("project"), scene=req.get("scene"),
                frames=frames, run=req.get("run"), dt=req.get("dt"),
                records=want_records)
            out["target"] = "headless"
            return self._json(out)
        except agent_ops.AgentError as e:
            return self._json({"ok": False, "error": str(e)}, e.code)

    # ---- the render credential ---------------------------------------------
    # WAS: the caller's own session cookie, copied verbatim into a subprocess
    # argument and installed in a headless browser. That preserved the right
    # PROPERTY — a render can never see more than the agent that asked for it —
    # by the bluntest available means: the render browser became a full bearer
    # of the caller's session, for as long as that session lived, with every
    # capability the caller had including writes.
    #
    # NOW: a token derived from the caller that (a) names the same user, so
    # ownership resolves identically, (b) carries scope "read" so it cannot
    # write anything, (c) expires in 120 seconds, and (d) is deleted the moment
    # the render returns. The property is strengthened rather than preserved:
    # the render sees strictly LESS than its caller.
    #
    # It is also what lets a bearer-token caller render at all. The old code
    # looked for a COOKIE, so an MCP client authenticating with Authorization:
    # Bearer would have handed the browser an empty string and rendered as a
    # guest — a 401 that would have looked like a broken renderer.
    RENDER_TOKEN_TTL_S = 120

    def _mint_render_token(self):
        p = self._principal()
        if p is None:
            return ""
        return new_session(p["user"], p["role"], scope="read",
                           ttl=self.RENDER_TOKEN_TTL_S)

    def _api_render(self, req):
        """One frame of a scene, as a PNG. See agent_ops.render for why this
        drives a real browser instead of rendering the scene a second way.

        The browser talks to THIS server over loopback rather than whatever
        Host the caller used: the render must not depend on the agent's DNS,
        and 127.0.0.1 is the one address the page is certain to reach."""
        # Same rule as capture: agent_ops.render resolves the path, so the name
        # is authorised before the call. The derived token below then makes the
        # BROWSER re-authorise it independently over HTTP as a read-only
        # principal — belt and braces, and the braces are the interesting half,
        # because the browser is the thing that could be pointed elsewhere.
        if not self._authorize_project(req.get("project") or ""):
            return
        base = "http://127.0.0.1:%d" % self.server.server_address[1]
        token = self._mint_render_token()
        try:
            out = agent_ops.render(
                base=base, cookie=token,
                project=req.get("project"), scene=req.get("scene"),
                width=req.get("width", 1280), height=req.get("height", 720),
                play=bool(req.get("play")), settle=req.get("settle"),
                transparent=bool(req.get("transparent")),
                chrome=bool(req.get("chrome")),
                select=req.get("select"), gpu=req.get("gpu"),
                camera=req.get("camera"))
        except agent_ops.AgentError as e:
            return self._json({"ok": False, "error": str(e)}, e.code)
        finally:
            # In `finally` on purpose: a render that raises, times out, or is
            # abandoned must not leave a live credential behind. 120 seconds is
            # the backstop, not the mechanism.
            if token:
                drop_session(token)
        png = out.pop("png")
        # base64 for a caller that wants the metadata and the image in one
        # JSON reply (MCP, and anything speaking JSON end to end); raw bytes
        # by default, so `curl -o shot.png` just works and nothing pays for a
        # 33% encoding it did not ask for.
        if req.get("encoding") == "base64":
            out["png_b64"] = base64.b64encode(png).decode()
            return self._json({"ok": True, **out})
        self.send_response(200)
        self.send_header("Content-Type", "image/png")
        self.send_header("Content-Length", str(len(png)))
        # What was actually rendered, for a caller that only took the bytes.
        # A blank frame with the right dimensions is otherwise indistinguishable
        # from a correct one, and "objects: 0" says which it was.
        for k in ("scene", "objects", "project", "playing", "width", "height",
                  "backend", "lighting"):
            if out.get(k) is not None:
                self.send_header("X-Bliss-" + k.replace("_", "-"), str(out[k]))
        self.end_headers()
        self.wfile.write(png)

    # ---- login / register ---------------------------------------------------
    # the director ruled sign-up OPEN: anyone who can reach this server may register.
    # The model argued against that, and the argument was sound, so the
    # mitigations it implied are carried here rather than dropped along with
    # the recommendation:
    #
    #   * both routes are rate-limited per source address (users.LIMITS)
    #   * the failure response is byte-identical for "no such user" and "wrong
    #     password", and so is its TIMING (users.authenticate derives against a
    #     dummy hash for an unknown name). Identical bodies with a 200x timing
    #     difference is still a username oracle, and on an open-registration
    #     server the ability to enumerate who exists is the whole prize.
    #   * the first account is admin BY BEING FIRST, never by asking. There is
    #     no "role" field a registration can set.
    #   * the deployment caveat is documented at the top of this section and in
    #     docs/auth-model.md: HTTP on a LAN, do not expose publicly.
    #
    # THE PLAINTEXT RULE, restated where it is easiest to break: `pw` below is
    # a local, it is passed to users.py and nowhere else, and it appears in no
    # log line, no error message and no response. Failures are reported by
    # USERNAME and source address; the attempt itself is recorded nowhere.
    def _is_https(self):
        try:
            import ssl
            return isinstance(self.connection, ssl.SSLSocket)
        except (ImportError, AttributeError):
            return False

    def _set_session_cookie(self, token):
        # HttpOnly is safe here and verified: nothing in shell/, tools/ or
        # tests/ reads document.cookie. The editor learns its role from
        # GET /api/session, and Playwright's context.request shares the browser
        # cookie jar without needing script access.
        #
        # Secure is conditional, not omitted on principle: on plain HTTP a
        # Secure cookie is simply never sent back, which would break the LAN
        # box entirely. The day this serves TLS it turns itself on.
        # Max-Age deliberately OUTLIVES the session by a day. If the cookie
        # died at the same instant as the session, the browser would stop
        # presenting it and the server would see an ordinary guest — so the
        # user would be silently demoted, which is the exact failure §5 asks
        # us to avoid. Outliving it by a margin means the first request after
        # expiry still carries the token, the server recognises it as a session
        # it no longer has, and the editor can say "you expired, log in again"
        # instead of "you are a guest now".
        bits = [f"{COOKIE_NAME}={token}", "Path=/", "HttpOnly", "SameSite=Lax",
                f"Max-Age={SESSION_TTL_S + 86400}"]
        if self._is_https():
            bits.append("Secure")
        self.send_header("Set-Cookie", "; ".join(bits))

    def _auth_reply(self, user, role, token):
        body = json.dumps({"ok": True, "role": role, "user": user,
                           "expires_in": SESSION_TTL_S}).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self._set_session_cookie(token)
        self.end_headers()
        self.wfile.write(body)

    def _api_auth(self, route):
        registering = route == "/api/register"
        bucket = "register" if registering else "login"
        client = self._client()
        allowed, retry = users.rate_check(bucket, client)
        if not allowed:
            # 429 with Retry-After, so a human sees a real explanation and a
            # script backs off instead of hammering. The limit is per source
            # address and per bucket, so someone else fat-fingering their
            # password does not lock you out.
            body = json.dumps({"error": "too many attempts — wait %d seconds"
                               % retry, "retry_after": retry}).encode()
            self.send_response(429)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Retry-After", str(retry))
            self.end_headers()
            self.wfile.write(body)
            return
        try:
            req = json.loads(self.body or b"{}")
        except json.JSONDecodeError:
            return self._json({"error": "bad json"}, 400)
        name = str(req.get("user") or "").strip()
        pw = req.get("pass")
        if not isinstance(pw, str):
            pw = ""

        if registering:
            first = users.user_count() == 0
            try:
                rec = users.create_user(name, pw, role="user")
            except ValueError as e:
                # Safe to be specific here: "that username is taken" is not an
                # oracle when anyone may register, because trying to register
                # the name reveals the same fact by definition. The LOGIN path
                # is where the name must stay secret, and it does.
                return self._json({"error": str(e)}, 400)
            token = new_session(rec["user"], rec["role"])
            print("[bliss] account created: %s (%s)%s"
                  % (rec["user"], rec["role"],
                     "  ← first account, therefore admin" if first else ""),
                  flush=True)
            return self._auth_reply(rec["user"], rec["role"], token)

        rec = users.authenticate(name, pw)
        if rec is None:
            # ONE response for both "no such user" and "wrong password". Do not
            # split this, do not add a hint, do not make one of them 404.
            print("[bliss] failed login for %r from %s" % (name, client),
                  flush=True)
            return self._json({"error": "wrong username or password"}, 403)
        users.rate_reset(bucket, client)
        token = new_session(rec["user"], rec["role"])
        return self._auth_reply(rec["user"], rec["role"], token)

    # ---- accounts and tokens (the admin portal's backend) -------------------
    # Two audiences, one surface: an admin managing the box, and any user
    # managing their OWN credentials. The split is enforced per route rather
    # than per page, because the page is not the security boundary.

    def _owned_projects(self, username):
        """Which projects this account owns. Used to refuse a delete that
        would orphan work — an explicit refusal beats a cascade that silently
        destroys somebody's afternoon (auth-model §6)."""
        out = []
        for d, pdir in projects_dir.listing():
            pj = os.path.join(pdir, "project.json")
            try:
                with open(pj, encoding="utf-8") as f:
                    if json.load(f).get("owner") == username:
                        out.append(d)
            except (json.JSONDecodeError, OSError):
                continue
        return out

    def _api_users_get(self):
        if not self._require_cap(CAP_USERS, "managing accounts is admin-only"):
            return
        return self._json({"ok": True, "users": users.list_users()})

    def _api_users_post(self, req):
        """Admin creates an account. Note what is NOT here: this route does not
        exist to work around open registration, and the password still comes
        from the request rather than being invented and relayed. An admin who
        types a password FOR someone knows it, and it ends up in a chat log —
        which is why the front door is registration, where a person sets their
        own."""
        if not self._require_cap(CAP_USERS, "creating accounts is admin-only"):
            return
        try:
            rec = users.create_user(str(req.get("user") or ""),
                                    req.get("pass") if isinstance(
                                        req.get("pass"), str) else "",
                                    role=str(req.get("role") or "user"))
        except ValueError as e:
            return self._json({"ok": False, "error": str(e)}, 400)
        print("[bliss] account created by admin: %s (%s)"
              % (rec["user"], rec["role"]), flush=True)
        return self._json({"ok": True, "user": rec["user"],
                           "role": rec["role"]})

    def _api_user_role(self, req):
        if not self._require_cap(CAP_USERS, "changing roles is admin-only"):
            return
        name, role = str(req.get("user") or ""), str(req.get("role") or "")
        try:
            rec = users.set_role(name, role)
        except ValueError as e:
            return self._json({"ok": False, "error": str(e)}, 400)
        # A live session outliving a demotion is a demotion that did not
        # happen: the session record carries the role it was minted with.
        drop_sessions_for(rec["user"])
        return self._json({"ok": True, "user": rec["user"],
                           "role": rec["role"],
                           "note": "their sessions were ended"})

    def _api_user_password(self, req):
        """An admin may reset anyone's; anybody may change their own. Both go
        through users.set_password, so both get the same hashing and neither
        can store a short one."""
        p = self._principal()
        if p is None:
            return self._deny_unauthenticated()
        name = str(req.get("user") or p["user"])
        if name != p["user"] and CAP_USERS not in capabilities_of(p):
            return self._json({"error": "you may only change your own "
                                        "password"}, 403)
        try:
            users.set_password(name, req.get("pass") if isinstance(
                req.get("pass"), str) else "")
        except ValueError as e:
            return self._json({"ok": False, "error": str(e)}, 400)
        # Every OTHER session for that account dies, which is the point of a
        # password change after a scare. The caller's own session survives so
        # they are not logged out of the page they just used.
        mine = self._cookie(COOKIE_NAME)
        with SESSIONS_LOCK:
            for t, s in list(SESSIONS.items()):
                if s["user"] == name and t != mine:
                    del SESSIONS[t]
        print("[bliss] password changed for %s" % name, flush=True)
        return self._json({"ok": True, "user": name})

    def _api_user_delete(self, name):
        if not self._require_cap(CAP_USERS, "deleting accounts is admin-only"):
            return
        owned = self._owned_projects(name)
        if owned:
            return self._json({"ok": False, "error":
                               "%s still owns %d project(s): %s. Reassign or "
                               "delete them first." % (name, len(owned),
                                                       ", ".join(owned))}, 409)
        try:
            users.delete_user(name)
        except ValueError as e:
            return self._json({"ok": False, "error": str(e)}, 400)
        drop_sessions_for(name)
        return self._json({"ok": True, "deleted": name})

    def _api_project_owner(self, req):
        """Reassign a project. Admin-only, and the counterpart to refusing to
        delete an account that still owns work."""
        if not self._require_cap(CAP_USERS,
                                 "reassigning a project is admin-only"):
            return
        project = str(req.get("project") or "")
        owner = str(req.get("owner") or "")
        if not SAFE_PROJECT.match(project):
            return self._json({"ok": False, "error": "bad project name"}, 400)
        if users.get_user(owner) is None:
            return self._json({"ok": False, "error": "no such user"}, 400)
        pj, settings = read_project_json(project)
        if pj is None:
            return self._json({"ok": False, "error": "unknown project"}, 404)
        settings["owner"] = users.get_user(owner)["user"]
        write_project_json(pj, settings)
        return self._json({"ok": True, "project": project,
                           "owner": settings["owner"]})

    def _api_tokens_get(self):
        if not self._require_cap(CAP_TOKENS):
            return
        p = self._principal()
        return self._json({"ok": True, "user": p["user"],
                           "tokens": users.list_tokens(p["user"])})

    def _api_tokens_post(self, req):
        """Mint an API token on the caller's OWN account. Shown exactly once.

        A token is not a session: it belongs to a real account, carries that
        account's identity into every ownership check, and carries a SCOPE that
        is a ceiling on what that account could otherwise do. That is what makes
        a service account real — MCP holds `author` on an account that owns what
        it should touch, instead of holding the admin password."""
        if not self._require_cap(CAP_TOKENS):
            return
        p = self._principal()
        if p.get("scope") != "author":
            # A read-scoped token must not be able to mint an author-scoped
            # one, or the ceiling is a suggestion.
            return self._json({"error": "a read-scoped credential may not "
                                        "mint tokens"}, 403)
        scope = str(req.get("scope") or "read")
        try:
            display, rec = users.add_token(p["user"], req.get("label"), scope)
        except ValueError as e:
            return self._json({"ok": False, "error": str(e)}, 400)
        print("[bliss] API token minted for %s (scope=%s, id=%s)"
              % (p["user"], scope, rec["id"]), flush=True)
        return self._json({"ok": True, "token": display, "id": rec["id"],
                           "scope": rec["scope"], "label": rec["label"],
                           "note": "This is the only time this token is "
                                   "shown. Store it in $BLISS_API_TOKEN."})

    def _api_token_delete(self, tid):
        if not self._require_cap(CAP_TOKENS):
            return
        p = self._principal()
        owner = p["user"]
        if CAP_USERS in capabilities_of(p) and self._query().get("user"):
            owner = self._query()["user"]          # admin revoking anyone's
        try:
            users.revoke_token(owner, tid)
        except ValueError as e:
            return self._json({"ok": False, "error": str(e)}, 404)
        return self._json({"ok": True, "revoked": tid})

    def _api_author(self, req):
        ops = req.get("ops")
        if ops is None:
            return self._json({"ok": False,
                               "error": 'body needs {"project","scene","ops"}'},
                              400)
        # THE authoring endpoint, and the one that got missed on the first pass
        # of this change — it was gated on "are you logged in and allowed to
        # write" but never on WHICH project, so a plain user could author into
        # anyone's scene, and the 404-from-agent_ops even echoed the absolute
        # path back. It was caught by a test that asked whether a non-owner is
        # REFUSED rather than whether an owner gets in; a suite that only ever
        # checks the happy path would have shipped it.
        #
        # agent_ops.author resolves the project path itself, so the name is
        # authorised here, before the call, exactly like tree/capture/render.
        if not self._authorize_project(req.get("project", ""), write=True):
            return
        target = req.get("target", "headless")
        if target == "live":
            return self._author_live(req, ops)
        if target != "headless":
            return self._json({"ok": False,
                               "error": 'target must be "headless" or "live"'},
                              400)
        try:
            return self._json(agent_ops.author(
                req.get("project", ""), req.get("scene", ""), ops,
                new=req.get("new"), save=req.get("save", True),
                tree=bool(req.get("tree"))))
        except agent_ops.AgentError as e:
            return self._json({"ok": False, "error": str(e)}, e.code)

    # ---- in-editor model import (.glb/.gltf → .bmesh) -----------------------
    # THE artist gap this closes: bringing a NEW model into the game used to
    # mean running tools/mesh_compiler.py in a terminal. The editor posts the
    # dropped bytes here, the compiler runs behind server/mesh_runner.py
    # (argv list, temp files, verbatim error text), and the .bmesh lands in
    # projects/<project>/assets/ — a persisted, assignable, publishable asset.
    def _import_mesh(self, req):
        name = str(req.get("name", "")).strip()
        if not SAFE_MESH_NAME.match(name):
            return self._json({"ok": False, "error": "bad mesh name (letters, "
                                                     "digits, - and _ only)"}, 400)
        project = req.get("project", "")
        if project and not SAFE_PROJECT.match(project):
            return self._json({"ok": False, "error": "bad project name"}, 400)
        if project:
            adir = self._project_dir(project, "assets", write=True)
            if adir is None:
                return
        else:
            # No project named = import into the SHARED library, which every
            # project on the box can then reference by name. Box-wide content,
            # therefore CAP_REPO, therefore admin — the same rule as PUT
            # /api/assets/<name>.
            if not self._require_cap(
                    CAP_REPO, "importing into the shared asset library is "
                              "admin-only — pick a project to import into"):
                return
            adir = os.path.join(REPO, "assets")
        os.makedirs(adir, exist_ok=True)
        try:
            src_bytes = base64.b64decode(req.get("src_b64", ""), validate=True)
        except (ValueError, TypeError):
            return self._json({"ok": False, "error": "bad src_b64"}, 400)
        if not src_bytes:
            return self._json({"ok": False, "error": "empty model file"}, 400)
        try:
            # 0 = keep the model's authored size (a kit authored in metres)
            length = float(req.get("length", 4.5) if req.get("length") is not None else 4.5)
        except (TypeError, ValueError):
            return self._json({"ok": False, "error": "bad length"}, 400)
        if not (length == 0 or 0.01 <= length <= 10000):
            return self._json({"ok": False,
                               "error": "length must be 0 (as authored) or 0.01 – 10000"}, 400)
        # center (on the bounds, the default) or authored (keep the glTF origin)
        origin = req.get("origin") or "center"
        if origin not in ("center", "authored"):
            return self._json({"ok": False, "error": "origin is center or authored"}, 400)
        forward = req.get("forward") or "+z"
        if forward not in ("+x", "-x", "+z", "-z"):
            return self._json({"ok": False, "error": "bad forward axis"}, 400)
        with tempfile.TemporaryDirectory(prefix="bliss-mesh-") as td:
            src = os.path.join(td, "model.glb")
            dst = os.path.join(td, name + ".bmesh")
            rq = os.path.join(td, "request.json")
            with open(src, "wb") as f:
                f.write(src_bytes)
            with open(rq, "w", encoding="utf-8") as f:
                json.dump({"src": src, "dst": dst, "length": length,
                           "forward": forward, "origin": origin,
                           "texsize": int(req.get("texsize") or 512)}, f)
            try:
                r = subprocess.run(
                    [sys.executable, "server/mesh_runner.py", rq],
                    cwd=REPO, capture_output=True, text=True, timeout=180)
            except subprocess.TimeoutExpired:
                return self._json({"ok": False, "error": "import timed out"}, 500)
            try:
                out = json.loads(r.stdout.strip().splitlines()[-1])
            except (json.JSONDecodeError, IndexError):
                return self._json({"ok": False,
                                   "error": (r.stdout + r.stderr)[-4000:]}, 500)
            if not out.get("ok"):
                return self._json(out, 400)
            shutil.copyfile(dst, os.path.join(adir, name + ".bmesh"))
            # ...and its MATERIAL ASSET, when the model had one (tools/mesh_compiler.py
            # writes <name>.bmat and <name>_*.png/jpg beside the mesh)
            # ...and the model's further PARTS, one per extra material: <name>-1.bmesh …,
            # each with its own .bmat and maps
            extra = sorted(f for f in os.listdir(td)
                           if (f == name + ".bmat" or f == name + ".colliders.json"
                               or (f.startswith(name + "_") and f.lower().endswith((".png", ".jpg")))
                               or re.match(re.escape(name) + r"_LOD\d+\.bmesh$", f)
                               or (re.match(re.escape(name) + r"-\d+[._]", f)
                                   and f.lower().endswith((".bmesh", ".bmat", ".png", ".jpg"))))
                           and SAFE_PASSET.match(f))
            for f in extra:
                shutil.copyfile(os.path.join(td, f), os.path.join(adir, f))
            # a re-import with fewer levels of detail leaves none of the old ones behind
            for f in os.listdir(adir):
                if (re.match(re.escape(name) + r"(-\d+)?_LOD\d+\.bmesh$", f) and f not in extra):
                    os.remove(os.path.join(adir, f))
        return self._json({"ok": True, "name": name,
                           "bytes": out.get("bytes", 0),
                           "file": name + ".bmesh",
                           "material": (name + ".bmat") if (name + ".bmat") in extra else None,
                           # the model's collision proxies (COL_* nodes), for collider.from_mesh
                           "colliders": (name + ".colliders.json") if (name + ".colliders.json") in extra else None,
                           # every mesh the model became, the main one first
                           "parts": [name] + [f[:-len(".bmesh")] for f in extra
                                              if f.endswith(".bmesh") and not LOD_MESH.search(f)],
                           # their lower levels of detail (<part>_LOD<n>), drawn by distance
                           "lods": [f[:-len(".bmesh")] for f in extra if LOD_MESH.search(f)],
                           "origin": origin,
                           "material_files": extra,
                           "project": project,
                           "length": length, "forward": forward,
                           "log": out.get("log", "")})

    # ---- scene create / rename / delete -------------------------------------
    # Keeps .bscene, .bsb AND project.json (scenes[], default_scene) in step,
    # so nothing dangles behind a rename and a delete can't silently orphan the
    # game's starting scene.
    def _scene_op(self, route, req):
        project = req.get("project", "")
        if not SAFE_PROJECT.match(project):
            return self._json({"ok": False, "error": "bad project name"}, 400)
        pj, settings = read_project_json(project)
        if pj is None:
            return self._json({"ok": False, "error": "unknown project"}, 404)
        sdir = projects_dir.project_path(project, "scenes")
        os.makedirs(sdir, exist_ok=True)
        bare = lambda s: (s[:-len(".bscene")] if str(s).endswith(".bscene")
                          else str(s)).strip()

        if route == "/api/scene_new":
            sid = bare(req.get("name", ""))
            if not SAFE_SCENE_ID.match(sid):
                return self._json({"ok": False, "error": "bad scene name "
                                   "(letters, digits, - and _ only)"}, 400)
            src = os.path.join(sdir, sid + ".bscene")
            if os.path.exists(src):
                return self._json({"ok": False,
                                   "error": f'"{sid}.bscene" already exists'}, 409)
            title = str(req.get("title") or
                        sid.replace("_", " ").replace("-", " ").title())
            with open(src, "w", encoding="utf-8") as f:
                f.write(EMPTY_SCENE.format(name=title.replace('"', "'")))
            ok, log = compile_scene_file(src, os.path.join(sdir, sid + ".bsb"))
            if not ok:
                os.remove(src)
                return self._json({"ok": False, "error": log}, 500)
            scenes = list(settings.get("scenes") or [])
            if sid + ".bscene" not in scenes:
                scenes.append(sid + ".bscene")
                settings["scenes"] = scenes
            if not settings.get("default_scene"):
                settings["default_scene"] = sid + ".bscene"
            write_project_json(pj, settings)
            return self._json({"ok": True, "scene": sid + ".bscene",
                               "title": title, "scenes": settings["scenes"]})

        if route == "/api/scene_rename":
            old, new = bare(req.get("from", "")), bare(req.get("to", ""))
            if not SAFE_SCENE_ID.match(old) or not SAFE_SCENE_ID.match(new):
                return self._json({"ok": False, "error": "bad scene name"}, 400)
            if old == new:
                return self._json({"ok": False, "error": "same name"}, 400)
            src = os.path.join(sdir, old + ".bscene")
            if not os.path.isfile(src):
                return self._json({"ok": False,
                                   "error": f'"{old}.bscene" not found'}, 404)
            if os.path.exists(os.path.join(sdir, new + ".bscene")):
                return self._json({"ok": False,
                                   "error": f'"{new}.bscene" already exists'}, 409)
            os.rename(src, os.path.join(sdir, new + ".bscene"))
            if os.path.isfile(os.path.join(sdir, old + ".bsb")):
                os.rename(os.path.join(sdir, old + ".bsb"),
                          os.path.join(sdir, new + ".bsb"))
            rename_in_settings(settings, old, new)
            write_project_json(pj, settings)
            return self._json({"ok": True, "from": old + ".bscene",
                               "scene": new + ".bscene",
                               "scenes": settings.get("scenes") or []})

        # delete
        sid = bare(req.get("name", ""))
        if not SAFE_SCENE_ID.match(sid):
            return self._json({"ok": False, "error": "bad scene name"}, 400)
        src = os.path.join(sdir, sid + ".bscene")
        if not os.path.isfile(src):
            return self._json({"ok": False,
                               "error": f'"{sid}.bscene" not found'}, 404)
        used = scene_key_uses(settings, sid)
        if used:
            label = {"default_scene": "starting scene"}
            return self._json({"ok": False, "error":
                               f'"{sid}" is the project\'s '
                               + " and ".join(label[k] for k in used)
                               + " — point that at another scene in Project "
                                 "Settings first, then delete this one"}, 409)
        os.remove(src)
        bsb = os.path.join(sdir, sid + ".bsb")
        if os.path.isfile(bsb):
            os.remove(bsb)
        settings["scenes"] = [f for f in (settings.get("scenes") or [])
                              if f != sid + ".bscene"]
        write_project_json(pj, settings)
        return self._json({"ok": True, "deleted": sid + ".bscene",
                           "scenes": settings["scenes"]})

    def do_GET(self):
        route = self._route()
        if route == "/api/ping":
            # `node` rides along on the liveness check because liveness was
            # the lie: the crippled server of 2026-08-16 answered this route
            # perfectly while every scene op 500'd. Anything that pings to
            # decide "is the box healthy" can now see the difference without
            # having to create a scene to find out.
            return self._json({"ok": True, "bliss": "dev-server",
                               "node": node_bin.HAVE_NODE,
                               "node_path": NODE if node_bin.HAVE_NODE else None})
        if route == "/api/session":
            # `expired` is the field docs/auth-model.md §5 insists on. A
            # session that aged out gates exactly like a guest, but the editor
            # must be TOLD it expired rather than quietly demoted: a 401
            # arriving mid-edit on a page holding unsaved authoring work is the
            # worst way this feature can fail, and "you are a guest now" is an
            # explanation of the wrong thing.
            p = self._principal()
            if p is None:
                return self._json({"role": "guest", "user": None,
                                   "expires_in": 0,
                                   "expired": bool(getattr(
                                       self, "session_expired", False)),
                                   "registration": "open",
                                   "bootstrapped": users.user_count() > 0})
            out = {"role": p["role"], "user": p["user"], "expired": False,
                   "scope": p.get("scope", "author"),
                   "caps": sorted(capabilities_of(p))}
            if p.get("expires_at"):
                out["expires_in"] = max(0, int(p["expires_at"] - time.time()))
            return self._json(out)
        if route == "/api/users":
            return self._api_users_get()
        if route == "/api/tokens":
            return self._api_tokens_get()
        if route == "/api/agent":
            return self._json(agent_ops.agent_description(
                self.AGENT_ENDPOINTS, components=self._principal() is not None))
        if route == "/api/schema":
            # Opened from admin-only to any logged-in user (auth-model §4): it
            # describes components, it is documentation, and a `user` who can
            # author needs it.
            if not self._require_cap(CAP_SCHEMA):
                return
            try:
                return self._json({"ok": True,
                                   "field_kinds": agent_ops.FIELD_KINDS,
                                   **agent_ops.full_schema()})
            except agent_ops.AgentError as e:
                return self._json({"ok": False, "error": str(e)}, e.code)
        if route == "/api/tree":
            q = self._query()
            # agent_ops resolves the path itself, so authorise the NAME before
            # handing it over. This is the shape every agent_ops call site
            # takes: _authorize_project first, always, no exceptions.
            if not self._authorize_project(q.get("project", "")):
                return
            try:
                return self._json({"ok": True, "tree": agent_ops.scene_tree(
                    q.get("project", ""), unquote(q.get("scene", "")))})
            except agent_ops.AgentError as e:
                return self._json({"ok": False, "error": str(e)}, e.code)
        if route == "/api/projects":
            # The listing is now a FILTER, not a dump. This is the change with
            # the widest blast radius (the home screen, e2e_home, e2e_project,
            # e2e_tutorial all assert against it) and the one that makes
            # ownership visible: a user sees their own projects plus the
            # unowned repo content; an admin sees everything, each annotated
            # with who owns it.
            if not self._require_cap(CAP_PROJECT_READ):
                return
            p = self._principal()
            os.makedirs(projects_dir.primary(), exist_ok=True)
            out = []
            for d, pdir in projects_dir.listing():
                pj = os.path.join(pdir, "project.json")
                try:
                    with open(pj, encoding="utf-8") as f:
                        settings = json.load(f)
                except (json.JSONDecodeError, OSError):
                    settings = {"name": d}
                access = project_access(settings, p)
                if access is None:
                    continue
                settings.setdefault("name", d)
                if projects_dir.is_mounted(d):
                    # its folder is someone else's checkout (BLISS_PROJECTS_DIR):
                    # the editor offers no rename or delete for it
                    settings["name"] = d
                    settings["mounted"] = True
                settings["access"] = access
                out.append(settings)
            return self._json(out)
        if route == "/api/editor/status":
            if not self._require_cap(CAP_EDITOR):
                return
            return self._json(editor_status())
        if route == "/api/editor/poll":
            if not self._require_cap(CAP_EDITOR):
                return
            p = self._principal()
            batch = editor_take(user=p["user"] if p else None)
            return self._json(batch or {})
        if route == "/api/scripts":
            d = os.path.join(REPO, "game", "scripts")
            return self._json(sorted(
                f for f in os.listdir(d) if f.endswith(".cpp"))
                if os.path.isdir(d) else [])
        if route.startswith("/api/scripts/"):
            name = route[len("/api/scripts/"):]
            if not SAFE_SCRIPT.match(name):
                return self._json({"error": "bad name"}, 400)
            p = os.path.join(REPO, "game", "scripts", name)
            if not os.path.isfile(p):
                return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if route == "/api/assets":
            d = os.path.join(REPO, "assets")
            return self._json(sorted(
                f for f in os.listdir(d) if f.endswith(".bmesh"))
                if os.path.isdir(d) else [])
        # Same library, the halves that are not meshes. Open to guests exactly
        # as /api/assets is: these ship with the engine and a guest's editor
        # already downloads the files themselves to draw and play them.
        if route == "/api/sprites":
            return self._json(library_names("sprites", (".png",)))
        if route == "/api/audio":
            return self._json(library_names("audio", (".wav", ".ogg", ".mp3")))
        # THE OPEN PROJECT'S OWN CLIPS, for the editor (G8). The index says which
        # file each clip is (the project's copy wins, by name), so a page fetches
        # exactly that one; the bytes route serves a project clip to whoever may
        # read the project, and falls back to the shared library's file.
        if route == "/api/audio_index":
            project = self._query().get("project", "")
            if project and (not SAFE_PROJECT.match(project)
                            or not self._authorize_project(project)):
                if not SAFE_PROJECT.match(project):
                    return self._json({"error": "bad project"}, 400)
                return
            return self._json({"ext": audio_index(project or None)})
        if route.startswith("/api/project_audio/"):
            rest = route[len("/api/project_audio/"):].split("/")
            if len(rest) != 2 or not SAFE_PROJECT.match(rest[0]) or not SAFE_PASSET.match(rest[1]) \
                    or os.path.splitext(rest[1])[1].lower() not in AUDIO_TYPES:
                return self._json({"error": "bad name"}, 400)
            if not self._authorize_project(rest[0]):
                return
            p = projects_dir.project_path(rest[0], "assets", "audio", rest[1])
            if not os.path.isfile(p):
                p = os.path.join(REPO, "assets", "audio", rest[1])
            if not os.path.isfile(p):
                return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", AUDIO_TYPES[os.path.splitext(p)[1].lower()])
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        # A PROJECT FONT, by its path inside the project (project.json "fonts"[i].src): the editor's
        # copy of what publish stages for the player page. ?src= is URL-encoded (a variable font's
        # file is named like DisplaySerif[wght].ttf). Only font files, only inside the project.
        if route.startswith("/api/project_font/"):
            project = route[len("/api/project_font/"):]
            src = unquote(self._query().get("src", ""))
            if not SAFE_PROJECT.match(project) or not src or os.path.splitext(src)[1].lower() not in FONT_TYPES:
                return self._json({"error": "bad name"}, 400)
            if not self._authorize_project(project):
                return
            base = os.path.realpath(projects_dir.project_path(project))
            p = os.path.realpath(os.path.join(base, src.replace("\\", "/")))
            if not p.startswith(base + os.sep):
                return self._json({"error": "outside the project"}, 400)
            if not os.path.isfile(p):
                return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", FONT_TYPES[os.path.splitext(p)[1].lower()])
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if route.startswith("/api/assets/"):
            name = route[len("/api/assets/"):]
            if not SAFE_MESH.match(name):
                return self._json({"error": "bad name"}, 400)
            p = os.path.join(REPO, "assets", name)
            if not os.path.isfile(p):
                return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if route == "/api/passets":
            d = self._project_dir(self._query().get("project", ""), "assets")
            if d is None:
                return
            return self._json(sorted(
                f for f in os.listdir(d) if SAFE_PASSET.match(f)))
        if route.startswith("/api/psprites/"):
            # A PROJECT'S OWN SPRITES, live (2026-12-11, the editor-rooms test: the editor reads a project's sprites from
            # <web root>/projects/<name>/sprites, which only `publish_project.js --per-project` stages, and a game's own web
            # build does not -- its HUD art drew as nothing in the editor). Read-only, through the same authorised resolver
            # as the project's assets; a project is required (no fallback into the repo's folders)
            if not self._query().get("project"):
                return self._json({"error": "which project? (?project=)"}, 400)
            p = self._file_path("/api/psprites/", "sprites", SAFE_SPRITE)
            if p is None:
                return
            if not os.path.isfile(p):
                # not the project's own: the copy a per-project publish staged, then the shared library the web build
                # stages -- the editor's one request finds the art wherever it is (the gate of 12-11: its first try at
                # the staged folder was a 404 per HUD sprite). The name is SAFE_SPRITE (no separators) and the project
                # SAFE_PROJECT (resolved above), so neither path leaves the web root
                name = os.path.basename(p)
                root = os.path.realpath(self.directory)
                for alt in (os.path.join(root, "projects", self._query().get("project", ""), "sprites", name),
                            os.path.join(root, "sprites", name)):
                    if os.path.isfile(alt):
                        p = alt
                        break
                else:
                    return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if route.startswith("/api/passets/"):
            p = self._file_path("/api/passets/", "assets", SAFE_PASSET)
            if p is None:
                return
            if not os.path.isfile(p):
                return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if route == "/api/collections":
            d = self._project_dir(self._query().get("project", ""),
                                  "collections")
            if d is None:
                return
            return self._json(sorted(
                f for f in os.listdir(d) if f.endswith(".bcol")))
        if route.startswith("/api/collections/"):
            p = self._file_path("/api/collections/", "collections", SAFE_COL)
            if p is None:
                return
            if not os.path.isfile(p):
                return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", "application/xml")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if route.startswith("/api/dist/"):
            p = self._file_path("/api/dist/", "dist", SAFE_HTML)
            if p is None:
                return
            if not os.path.isfile(p):
                return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if route == "/api/signal" and "?" in self.path:
            q = dict(p.split("=", 1) for p in self.path.split("?", 1)[1].split("&") if "=" in p)
            room, since = q.get("room", ""), int(q.get("since", 0))
            if not SAFE_ROOM.match(room):
                return self._json({"error": "bad room"}, 400)
            with SIGNAL_LOCK:
                msgs = SIGNAL_ROOMS.get(room, [])
                return self._json({"msgs": msgs[since:], "n": len(msgs)})
        if route == "/api/scenes":
            d = self._project_dir(self._query().get("project", ""), "scenes")
            if d is None:
                return
            return self._json(sorted(
                f for f in os.listdir(d)
                if f.endswith(".bscene") or f.endswith(".bsb")))
        if route.startswith("/api/scenes/"):
            p = self._scene_path()
            if p is None:
                return
            if not os.path.isfile(p):
                return self._json({"error": "not found"}, 404)
            with open(p, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type",
                             "application/octet-stream" if p.endswith(".bsb")
                             else "application/xml")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        super().do_GET()

    def do_PUT(self):
        route = self._route()
        # Every PUT persists server-side, so every PUT needs a login. WHICH
        # project it may persist into is a second question, asked below by the
        # resolver — this is only the first gate.
        if not self._require_cap(CAP_PROJECT_WRITE):
            return
        cap = self.PUT_SCENE_MAX if route.startswith("/api/scenes/") else self.PUT_OTHER_MAX
        if len(self.body) > cap:
            return self._json({"error": "too large", "max_bytes": cap}, 413)
        if route.startswith("/api/assets/"):
            # The SHARED library, not a project's own assets: writing here
            # changes a mesh every project on the box can reference by name.
            # That is an operation on the repo, so it is admin-only, the same
            # reasoning that keeps /api/rebuild admin-only.
            if not self._require_cap(
                    CAP_REPO, "the shared asset library is admin-only — "
                              "import into your own project instead"):
                return
            name = route[len("/api/assets/"):]
            if not SAFE_MESH.match(name):
                return self._json({"error": "bad asset name"}, 400)
            p = os.path.join(REPO, "assets", name)
            with open(p, "wb") as f:
                f.write(self.body)
            return self._json({"ok": True, "saved": name})
        if route.startswith("/api/projects/"):
            name = route[len("/api/projects/"):]
            if not self._authorize_project(name, write=True):
                return
            if not SAFE_PROJECT.match(name):
                return self._json({"error": "bad project name"}, 400)
            base = projects_dir.project_path(name)
            pj = os.path.join(base, "project.json")
            if not os.path.isfile(pj):
                return self._json({"error": "unknown project"}, 404)
            try:
                req = json.loads(self.body)
            except json.JSONDecodeError:
                return self._json({"error": "bad json"}, 400)
            with open(pj, encoding="utf-8") as f:
                cur = json.load(f)
            # rename = move the project directory, keep everything else
            if "rename" in req:
                new = req["rename"]
                if not SAFE_PROJECT.match(new):
                    return self._json({"error": "bad new name"}, 400)
                if projects_dir.is_mounted(name):
                    return self._json({"error": f'"{name}" is mounted from '
                                       f'{base} (BLISS_PROJECTS_DIR); rename '
                                       'it there'}, 409)
                # a rename stays in the directory the project is in
                dest = os.path.join(os.path.dirname(base), new)
                if os.path.exists(dest) or projects_dir.find(new):
                    return self._json({"error": f'"{new}" already exists'}, 409)
                cur["name"] = new
                with open(pj, "w", encoding="utf-8") as f:
                    json.dump(cur, f, indent=2)
                os.rename(base, dest)
                return self._json({"ok": True, "renamed": new})
            # whitelisted settings only; heaps validated against the 2 GB cap
            for k in ("title", "default_scene", "scenes", "icon"):
                if k in req:
                    cur[k] = req[k]
            # the lighting model is project data (docs/decisions.md ▸ Lighting models)
            if "lighting_model" in req:
                if req["lighting_model"] not in ("simple", "advanced"):
                    return self._json({"error": "lighting_model is simple or advanced"}, 400)
                cur["lighting_model"] = req["lighting_model"]
            if "lighting" in req and isinstance(req["lighting"], dict):
                lt = dict(cur.get("lighting") or {})
                try:
                    for k, lo, hi in (("shadow_lights", 0, 32), ("cube_size", 64, 2048),
                                      ("cascade_size", 256, 4096), ("shaft_steps", 0, 32),
                                      ("shadow_updates", 1, 32), ("shadow_work", 0, 1000000),
                                      ("texture_fetches", 1, 32), ("prepass_instances", 1, 1000000)):
                        if k in req["lighting"]:
                            lt[k] = max(lo, min(hi, int(req["lighting"][k])))
                    # big rooms (docs/lighting.md ▸ Big rooms): fractional
                    for k, lo, hi in (("lod_bias", 0.125, 8.0), ("cull_pixels", 0.0, 16.0),
                                      # small casters (docs/lighting.md ▸ Small props at scale)
                                      ("small_caster", 0.0, 2.0), ("small_caster_reach", 0.0, 20.0),
                                      # ambient occlusion (docs/lighting.md ▸ Ambient occlusion)
                                      ("ao_strength", 0.0, 2.0), ("ao_radius", 0.05, 2.0),
                                      ("texture_release_s", 0.0, 3600.0),
                                      # auto-exposure (docs/lighting.md ▸ Auto-exposure)
                                      ("ae_key", 0.01, 2.0), ("ae_min", 0.05, 64.0), ("ae_max", 0.05, 64.0),
                                      ("ae_up_s", 0.0, 60.0), ("ae_down_s", 0.0, 60.0), ("ae_comp", -8.0, 8.0),
                                      ("ae_strength", 0.0, 1.0)):
                        if k in req["lighting"]:
                            lt[k] = max(lo, min(hi, float(req["lighting"][k])))
                    for k in ("region_fit", "room_fit"):          # (room_fit: its old name)
                        if k in req["lighting"]:
                            lt["region_fit"] = bool(req["lighting"][k])
                            lt.pop("room_fit", None)
                            break
                    if "specular_aa" in req["lighting"]:
                        lt["specular_aa"] = bool(req["lighting"]["specular_aa"])
                    # the depth prepass (docs/lighting.md ▸ Depth prepass): true, false or "auto"
                    if "depth_prepass" in req["lighting"]:
                        v = req["lighting"]["depth_prepass"]
                        lt["depth_prepass"] = "auto" if v == "auto" else bool(v)
                    if "auto_exposure" in req["lighting"]:
                        lt["auto_exposure"] = bool(req["lighting"]["auto_exposure"])
                except (TypeError, ValueError):
                    return self._json({"error": "bad lighting"}, 400)
                cur["lighting"] = lt
            # the sim tick rate is project data (Engine::set_sim_hz)
            if "sim_hz" in req:
                try:
                    cur["sim_hz"] = max(1, min(240, int(req["sim_hz"])))
                except (TypeError, ValueError):
                    return self._json({"error": "bad sim_hz"}, 400)
            # …and so is the lockstep input delay a hosted session uses (ticks, 1..6)
            if "net_input_delay_ticks" in req:
                try:
                    cur["net_input_delay_ticks"] = max(1, min(6, int(req["net_input_delay_ticks"])))
                except (TypeError, ValueError):
                    return self._json({"error": "bad net_input_delay_ticks"}, 400)
            # ...and so is the physics model ("simple" | "advanced") and its substeps
            if "physics_model" in req:
                if req["physics_model"] not in ("simple", "advanced"):
                    return self._json({"error": "bad physics_model"}, 400)
                cur["physics_model"] = req["physics_model"]
            if "physics_substeps" in req:
                try:
                    cur["physics_substeps"] = max(0, min(64, int(req["physics_substeps"])))
                except (TypeError, ValueError):
                    return self._json({"error": "bad physics_substeps"}, 400)
            if "physics_awake_budget" in req:
                try:
                    if req["physics_awake_budget"] is None:
                        cur.pop("physics_awake_budget", None)
                    else:
                        cur["physics_awake_budget"] = max(0, int(req["physics_awake_budget"]))
                except (TypeError, ValueError):
                    return self._json({"error": "bad physics_awake_budget"}, 400)
            if "heaps" in req and isinstance(req["heaps"], dict):
                h = {k: max(1, int(req["heaps"].get(k, d))) for k, d in
                     (("persistent", 64), ("sim", 512), ("asset", 1024),
                      ("frame", 64), ("debug", 256))}
                total = (h["persistent"] + h["sim"] + h["asset"] +
                         2 * h["frame"] + h["debug"])
                if total > 2048:
                    return self._json({"error": f"heaps total {total} MB "
                                                "exceeds the 2 GB cap"}, 400)
                cur["heaps"] = h
            cur["name"] = name
            with open(pj, "w", encoding="utf-8") as f:
                json.dump(cur, f, indent=2)
            return self._json({"ok": True, "saved": name})
        p = None
        # write=True on every one of these: this is a PUT. The resolver refuses
        # a project the caller does not own, and refuses a read-scoped token
        # outright, before any path is built.
        if route.startswith("/api/scenes/"):
            p = self._scene_path(write=True)
        elif route.startswith("/api/passets/"):
            p = self._file_path("/api/passets/", "assets", SAFE_PASSET,
                                write=True)
        elif route.startswith("/api/collections/"):
            p = self._file_path("/api/collections/", "collections", SAFE_COL,
                                write=True)
        elif route.startswith("/api/scripts/"):
            # Script assets land in game/scripts/ and compile into the game
            # on the next rebuild (see game/game_components.h for the
            # self-registration convention). Dev-tool trust model: the dev
            # server runs on the family LAN and rebuilds C++ by design.
            #
            # ADMIN-ONLY as of BE-38. This writes C++ into the shared engine
            # source tree, and the next /api/rebuild compiles it and runs it in
            # every session on the box. A plain `user` uploading a script here
            # would be arbitrary code execution wearing a project's clothes —
            # it is not a project operation at all, which is why it takes
            # CAP_REPO and not CAP_PROJECT_WRITE.
            if not self._require_cap(
                    CAP_REPO, "game/scripts is shared engine source — "
                              "admin only"):
                return
            name = route[len("/api/scripts/"):]
            if not SAFE_SCRIPT.match(name):
                return self._json({"error": "bad script name"}, 400)
            p = os.path.join(REPO, "game", "scripts", name)
        if p is None and not route.startswith(
                ("/api/scenes/", "/api/collections/", "/api/scripts/",
                 "/api/passets/")):
            return self._json({"error": "unknown endpoint"}, 404)
        if p is None:
            return
        with open(p, "wb") as f:
            f.write(self.body)
        return self._json({"ok": True, "saved": os.path.basename(p)})

    def do_DELETE(self):
        route = self._route()
        if route.startswith("/api/tokens/"):
            return self._api_token_delete(route[len("/api/tokens/"):])
        if route.startswith("/api/users/"):
            return self._api_user_delete(route[len("/api/users/"):])
        if not self._require_cap(CAP_PROJECT_WRITE):
            return
        if route.startswith("/api/projects/"):
            name = route[len("/api/projects/"):]
            if not self._authorize_project(name, write=True):
                return
            if not SAFE_PROJECT.match(name):
                return self._json({"error": "bad project name"}, 400)
            base = projects_dir.project_path(name)
            pj = os.path.join(base, "project.json")
            if not os.path.isfile(pj):
                return self._json({"error": "unknown project"}, 404)
            # Deleting is the one thing an "editor" (a future collaborator)
            # must not be able to do, so it asks project_access for the
            # strongest answer rather than settling for write access. This is
            # the only call site that needs the distinction, and it is here
            # rather than in the resolver precisely because it is the exception.
            try:
                with open(pj, encoding="utf-8") as f:
                    settings = json.load(f)
            except (json.JSONDecodeError, OSError):
                settings = {}
            if project_access(settings, self._principal()) != "owner":
                return self._json({"error": "only the owner may delete a "
                                            "project"}, 403)
            if projects_dir.is_mounted(name):
                # Its folder is a checkout somebody pointed the server at
                # (BLISS_PROJECTS_DIR) -- a game's repository, typically. Deleting
                # it from a browser would delete their working tree.
                return self._json({"error": f'"{name}" is mounted from {base} '
                                   "(BLISS_PROJECTS_DIR); remove it from that "
                                   "setting instead"}, 409)
            shutil.rmtree(base)
            return self._json({"ok": True, "deleted": name})
        self._json({"error": "unknown endpoint"}, 404)

    def do_POST(self):
        route = self._route()
        if route in ("/api/login", "/api/register"):
            return self._api_auth(route)
        if route == "/api/logout":
            # Unconditional, and it does not care whether the token was valid:
            # logging out is not an operation that can fail, and refusing it
            # would only ever strand somebody holding a stale cookie.
            drop_session(self._cookie(COOKIE_NAME))
            body = json.dumps({"ok": True, "role": "guest"}).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            # Clear it client-side too. Without this the browser keeps
            # presenting a dead token, /api/session answers "expired", and the
            # editor shows an expiry warning to somebody who deliberately
            # logged out.
            self.send_header("Set-Cookie", f"{COOKIE_NAME}=; Path=/; Max-Age=0"
                                           "; HttpOnly; SameSite=Lax")
            self.end_headers()
            self.wfile.write(body)
            return
        if route in ("/api/users", "/api/users/role", "/api/users/password",
                     "/api/tokens", "/api/project_owner"):
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"error": "bad json"}, 400)
            if route == "/api/users":
                return self._api_users_post(req)
            if route == "/api/users/role":
                return self._api_user_role(req)
            if route == "/api/users/password":
                return self._api_user_password(req)
            if route == "/api/project_owner":
                return self._api_project_owner(req)
            return self._api_tokens_post(req)
        if route in ("/api/editor/ops", "/api/editor/result"):
            # The live channel drives whatever scene the human has open, so it
            # is gated on the CHANNEL capability rather than on a project: the
            # server does not know which project the attached editor is in, and
            # the batch lands in the editor's CURRENT scene by design.
            if not self._require_cap(CAP_EDITOR):
                return
            if len(self.body) > 8 * 1024 * 1024:
                return self._json({"ok": False, "error": "too large"}, 413)
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"ok": False, "error": "bad json"}, 400)
            if route == "/api/editor/result":
                return self._json(editor_result(req,
                                                principal=self._principal()))
            ok, payload = editor_dispatch(
                req.get("ops"), float(req.get("timeout", EDITOR_OPS_TIMEOUT_S)),
                principal=self._principal())
            return self._json(payload, 200 if ok else 409)
        if route == "/api/author":
            if not self._require_cap(CAP_PROJECT_WRITE):
                return
            # a whole large scene in one batch: a game's slice at 29k bodies is 136k ops, 33 MB
            # as compact JSON (2026-11-30), so the batch may be as large as any body
            if len(self.body) > self.MAX_BODY:
                return self._json({"ok": False, "error": "too large"}, 413)
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"ok": False, "error": "bad json"}, 400)
            return self._api_author(req)
        if route == "/api/capture":
            if not self._require_cap(CAP_PROJECT_READ):
                return
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"ok": False, "error": "bad json"}, 400)
            return self._api_capture(req)
        if route == "/api/render":
            # Look at your own work. Everything else an agent can ask this
            # server returns numbers, and numbers cannot show you that the
            # engine wrote 5 floats per icon where the shell read 7.
            if not self._require_cap(CAP_PROJECT_READ):
                return
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"ok": False, "error": "bad json"}, 400)
            return self._api_render(req)
        if route == "/api/publish":
            # Publish for playtest: the project's scenes → what /game.html
            # loads. Without this a designer's saved edit is invisible in the
            # game, and "fix the level yourself" stops being true.
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"ok": False, "error": "bad json"}, 400)
            name = req.get("project", "")
            # Publish WRITES: it compiles the project's scenes and rewrites the
            # index that /game.html serves. Authorised as a write, therefore.
            if not self._authorize_project(name, write=True):
                return
            if not SAFE_PROJECT.match(name):
                return self._json({"ok": False, "error": "bad project name"}, 400)
            try:
                r = subprocess.run(
                    [NODE, "server/publish_runner.js", name,
                     os.path.join(os.path.abspath(self.directory), "published")],
                    cwd=REPO, capture_output=True, text=True, timeout=180)
            except subprocess.TimeoutExpired:
                return self._json({"ok": False, "error": "publish timed out"}, 500)
            except FileNotFoundError:
                return self._json({"ok": False, "error": "node not installed"}, 500)
            try:
                out = json.loads(r.stdout.strip().splitlines()[-1])
            except (json.JSONDecodeError, IndexError):
                return self._json({"ok": False,
                                   "error": (r.stdout + r.stderr)[-4000:]}, 500)
            return self._json(out, 200 if out.get("ok") else 500)
        if route in ("/api/import_mesh", "/api/scene_new", "/api/scene_rename",
                     "/api/scene_delete"):
            if not self._require_cap(CAP_PROJECT_WRITE):
                return
            if len(self.body) > 64 * 1024 * 1024:
                return self._json({"ok": False, "error": "too large"}, 413)
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"ok": False, "error": "bad json"}, 400)
            # All four take {"project": ...} in the BODY rather than the query
            # string, which is exactly the shape that makes a forgotten check
            # invisible. One authorisation here covers all four.
            if not self._authorize_project(req.get("project", ""), write=True):
                return
            if route == "/api/import_mesh":
                return self._import_mesh(req)
            return self._scene_op(route, req)
        if route == "/api/projects":
            if not self._require_cap(CAP_PROJECT_CREATE):
                return
            try:
                req = json.loads(self.body or b"{}")
                name = req["name"]
            except (json.JSONDecodeError, KeyError):
                return self._json({"error": "bad json"}, 400)
            if not SAFE_PROJECT.match(name):
                return self._json({"error": "bad project name (letters, "
                                            "digits, - and _ only)"}, 400)
            base = projects_dir.project_path(name)
            fresh = not os.path.isfile(os.path.join(base, "project.json"))
            # This route is idempotent — the editor calls it to "open or
            # create" — which used to mean anyone logged in could POST a name
            # that already belonged to somebody else and quietly get a handle
            # on it. When the project exists, authorise it as a WRITE before
            # touching anything; only a genuinely new name skips that.
            if not fresh and not self._authorize_project(name, write=True):
                return
            for sub in ("scenes", "collections", "dist", "assets"):
                os.makedirs(os.path.join(base, sub), exist_ok=True)
            pj = os.path.join(base, "project.json")
            if fresh:
                # THE moment ownership is recorded, and the only one. It lives
                # in project.json rather than a side database because
                # project.json is already the project's identity, it is already
                # versioned alongside the work, and a project restored from a
                # backup arrives owned instead of arriving orphaned. A separate
                # ownership DB is a second source of truth free to disagree
                # with the directory that actually exists.
                with open(pj, "w", encoding="utf-8") as f:
                    json.dump({"name": name,
                               "owner": self._principal()["user"],
                               "default_scene": req.get("default_scene", "")},
                              f, indent=2)
            return self._json({"ok": True, "name": name, "created": fresh,
                               "owner": self._principal()["user"] if fresh
                               else None})
        if route == "/api/build":
            # Scene → standalone game page: compile the .bsb, then bundle the
            # single-file engine + shell + assets + scene into one .html in
            # the project's dist/ (host it anywhere — it needs no server).
            if len(self.body) > 32 * 1024 * 1024:
                return self._json({"error": "too large"}, 413)
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"error": "bad json"}, 400)
            # ---- anon build: guest compute, zero server persistence -------
            # The guest's editor compiled its scenes to .bsb bytes CLIENT-side
            # (same wasm); the server just bundles them with the engine in a
            # temp dir and streams the result back. Nothing lands in projects/.
            if req.get("anon"):
                return self._build_anon(req)
            name = req.get("scene", "")
            project = req.get("project", "")
            # A project build writes into projects/<name>/dist/, so it is a
            # write. (The anon path above never touches projects/ at all, which
            # is why it stays open to guests — that is the whole guest story.)
            sdir = self._project_dir(project, "scenes", write=True)
            if sdir is None:
                return
            ddir = self._project_dir(project, "dist", write=True)
            if ddir is None:
                return
            # project settings steer the build (title/icon/heaps/scene list)
            settings = {}
            if project:
                pj = projects_dir.project_path(project, "project.json")
                if os.path.isfile(pj):
                    with open(pj, encoding="utf-8") as f:
                        settings = json.load(f)
            start = name or settings.get("default_scene", "")
            if not SAFE_NAME.match(start) or not start.endswith(".bscene"):
                return self._json({"error": "no valid starting scene (pass "
                                            "one or set it in Project "
                                            "Settings)"}, 400)
            include = settings.get("scenes") or [start]
            include = [f for f in include
                       if SAFE_NAME.match(f) and f.endswith(".bscene")
                       and os.path.isfile(os.path.join(sdir, f))]
            if start not in include:
                include.insert(0, start)
            if not include:
                return self._json({"error": "starting scene not found"}, 404)
            single = os.path.join(SINGLE_DIR[0], "bliss.js")
            if not os.path.isfile(single):
                return self._json({"ok": False, "log":
                    "single-file engine missing — build it once:\n"
                    "  emcmake cmake -B build/web-single -DBLISS_SINGLE_FILE=ON\n"
                    "  cmake --build build/web-single -j4"}, 500)
            out = os.path.join(ddir, start[:-len(".bscene")] + ".html")
            try:
                logs = []
                bsbs = []
                for f in include:
                    src = os.path.join(sdir, f)
                    bsb = src[:-len(".bscene")] + ".bsb"
                    r = subprocess.run(
                        [NODE, "tools/scene_compiler.js", src, bsb],
                        cwd=REPO, capture_output=True, text=True, timeout=60)
                    logs.append((r.stdout + r.stderr)[-800:])
                    if r.returncode != 0:
                        return self._json({"ok": False,
                                           "log": "\n".join(logs)[-3000:]})
                    bsbs.append(bsb)
                # shared library + the project's OWN meshes (imported in the
                # editor) — a build must carry what the scenes reference
                assets = build_asset_paths(project)

                # Paths RELATIVE to the repo (the command runs there): a
                # project with a few hundred sprites, in a checkout whose path
                # is long, passed Windows' 32 K command-line limit as absolute
                # paths and the build failed with FileNotFoundError.
                def rel(paths):
                    out_ = []
                    for p in paths:
                        try:
                            out_.append(os.path.relpath(p, REPO))
                        except ValueError:          # another drive
                            out_.append(p)
                    return out_
                cmd = [sys.executable, "tools/build_game.py",
                       SINGLE_DIR[0],
                       os.path.join(REPO, "shell", "editor.html"), out,
                       "--start", start[:-len(".bscene")],
                       "--scenes"] + rel(bsbs) + ["--assets"] + rel(assets) \
                      + ["--sprites"] + rel(build_sprite_paths(project)) \
                      + ["--audio"] + rel(build_audio_paths(project)) \
                      + ["--materials"] + rel(build_material_paths(project))
                if project:
                    # clips the build does not embed (project.json audio_boot) are
                    # fetched by the page; on this server, through the project route
                    cmd += ["--audio-base", "/api/project_audio/" + project + "/"]
                    pj = projects_dir.project_path(project, "project.json")
                    if os.path.isfile(pj):
                        cmd += ["--project-json", pj]
                r2 = subprocess.run(cmd, cwd=REPO, capture_output=True,
                                    text=True, timeout=120)
                logs.append((r2.stdout + r2.stderr)[-1500:])
                ok = r2.returncode == 0 and os.path.isfile(out)
                q = ("?project=" + project) if project else ""
                return self._json({
                    "ok": ok, "log": "\n".join(logs)[-4000:],
                    "out": os.path.basename(out),
                    "scenes": [os.path.basename(b) for b in bsbs],
                    "bytes": os.path.getsize(out) if ok else 0,
                    "url": "/api/dist/" + os.path.basename(out) + q})
            except subprocess.TimeoutExpired:
                return self._json({"ok": False, "log": "build timed out"}, 500)
            except FileNotFoundError:
                return self._json({"ok": False, "log": "node not installed"}, 500)
        if self.path == "/api/signal":
            if len(self.body) > 64 * 1024:
                return self._json({"error": "message too large"}, 413)
            try:
                req = json.loads(self.body)
                room, msg = req["room"], req["msg"]
            except (json.JSONDecodeError, KeyError):
                return self._json({"error": "bad json"}, 400)
            if not SAFE_ROOM.match(room):
                return self._json({"error": "bad room"}, 400)
            with SIGNAL_LOCK:
                box = SIGNAL_ROOMS.setdefault(room, [])
                # a new offer = a new session: stale mailbox contents die here
                if isinstance(msg, dict) and msg.get("t") == "offer":
                    del box[:]
                if len(box) > 256:
                    del box[:]
                box.append(msg)
                return self._json({"ok": True, "n": len(box)})
        if self.path == "/api/simulate":
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"error": "bad json"}, 400)
            args = [NODE, "tools/sim_runner.js",
                    "--ticks", str(int(req.get("ticks", 100)))]
            scene = req.get("scene")
            if scene:
                # /api/simulate was open to guests AND accepted a project name,
                # which made it a read door into any project on the box for
                # anyone who could reach the port. It reads a scene, so it now
                # authorises as a read. With no scene named it runs the default
                # and touches no project, so that path stays open — which is
                # what the networking tests actually use.
                if not SAFE_NAME.match(scene):
                    return self._json({"error": "bad scene name"}, 400)
                sdir = self._project_dir(req.get("project", ""), "scenes")
                if sdir is None:
                    return
                p = os.path.join(sdir, scene)
                if not os.path.isfile(p):
                    return self._json({"error": "scene not found"}, 404)
                args += ["--scene", p]
            cmds = req.get("commands")
            if cmds is not None:
                args += ["--commands-json", json.dumps(cmds)]
            try:
                r = subprocess.run(args, cwd=REPO, capture_output=True,
                                   text=True, timeout=120)
                try:
                    return self._json(json.loads(r.stdout.strip().splitlines()[-1]))
                except (json.JSONDecodeError, IndexError):
                    return self._json({"ok": False,
                                       "log": (r.stdout + r.stderr)[-4000:]}, 500)
            except subprocess.TimeoutExpired:
                return self._json({"ok": False, "log": "simulate timed out"}, 500)
            except FileNotFoundError:
                return self._json({"ok": False, "log": "node not installed"}, 500)
        if self.path == "/api/compile":
            # XML editor scene → .bsb compact binary, via the headless engine
            # (node runs the SAME wasm the browser runs — zero schema drift).
            try:
                req = json.loads(self.body or b"{}")
            except json.JSONDecodeError:
                return self._json({"error": "bad json"}, 400)
            name = req.get("scene", "")
            if not SAFE_NAME.match(name) or not name.endswith(".bscene"):
                return self._json({"error": "bad scene name"}, 400)
            # Compile WRITES the .bsb next to the .bscene, so: a write.
            sdir = self._project_dir(req.get("project", ""), "scenes",
                                     write=True)
            if sdir is None:
                return
            src = os.path.join(sdir, name)
            if not os.path.isfile(src):
                return self._json({"error": "scene not found"}, 404)
            out = src[:-len(".bscene")] + ".bsb"
            try:
                r = subprocess.run(
                    [NODE, "tools/scene_compiler.js", src, out],
                    cwd=REPO, capture_output=True, text=True, timeout=60)
                log = (r.stdout + r.stderr)[-4000:]
                ok = r.returncode == 0 and os.path.isfile(out)
                return self._json({
                    "ok": ok, "log": log,
                    "out": os.path.basename(out),
                    "bytes": os.path.getsize(out) if ok else 0})
            except subprocess.TimeoutExpired:
                return self._json({"ok": False, "log": "compile timed out"}, 500)
            except FileNotFoundError:
                return self._json({"ok": False, "log": "node not installed"}, 500)
        if self.path == "/api/run_tests":
            # Added so MCP has no reason to keep a local subprocess door of its
            # own. It builds and runs the NATIVE test binaries — an operation
            # on the box, like /api/rebuild, so it takes the same capability.
            if not self._require_cap(
                    CAP_REBUILD, "running the native test suite is admin-only"):
                return
            try:
                r = subprocess.run(["cmake", "--build", "build/native", "-j4"],
                                   cwd=REPO, capture_output=True, text=True,
                                   timeout=300)
                if r.returncode != 0:
                    return self._json({"ok": False,
                                       "log": (r.stdout + r.stderr)[-4000:]})
                logs = []
                okall = True
                for exe in ("bliss_tests", "bliss_smoke"):
                    p = os.path.join(REPO, "build", "native", exe)
                    for cand in (p, p + ".exe"):
                        if os.path.isfile(cand):
                            t = subprocess.run([cand], cwd=REPO,
                                               capture_output=True, text=True,
                                               timeout=180)
                            okall = okall and t.returncode == 0
                            logs.append("=== %s (exit %d) ===\n%s"
                                        % (exe, t.returncode,
                                           (t.stdout + t.stderr)[-3000:]))
                            break
                return self._json({"ok": okall,
                                   "log": "\n".join(logs)[-8000:]})
            except subprocess.TimeoutExpired:
                return self._json({"ok": False, "log": "tests timed out"}, 500)
        if self.path == "/api/rebuild":
            # Admin-only, and it stays admin-only (auth-model §4). This
            # recompiles the ENGINE that every other session on this box is
            # running. It is not a project operation.
            if not self._require_cap(
                    CAP_REBUILD, "rebuilding the engine is admin-only"):
                return
            try:
                r = subprocess.run(
                    # the build this server SERVES, so the reload runs the new engine
                    ["cmake", "--build", os.path.abspath(self.directory), "-j4"],
                    cwd=REPO, capture_output=True, text=True, timeout=300)
                log = (r.stdout + r.stderr)[-8000:]
                # a new engine may register new components: drop the cache
                agent_ops.invalidate_schema()
                return self._json({"ok": r.returncode == 0, "log": log})
            except subprocess.TimeoutExpired:
                return self._json({"ok": False, "log": "build timed out"}, 500)
        self._json({"error": "unknown endpoint"}, 404)


def _bootstrap_if_empty():
    """First start with no user store: create the `admin` account with the
    documented default password (users.DEFAULT_ADMIN_PASSWORD).

    docs/auth-model.md section 8, as the director reversed it (2026-12-08): a random
    password generated once at start and printed to a console nobody may be
    reading is a worse design than a documented default that is plainly noted
    and changed from the Account panel on a networked box. The account is not
    flagged must-change, so bots and test harnesses can use it.

    Against the open-registration ruling: the box is never in a state where it
    has projects and no administrator, so the first person to REGISTER is
    normally a plain user, which is the safer default of the two."""
    try:
        if users.user_count():
            return
    except RuntimeError as e:
        print("[bliss] FATAL: %s" % e, flush=True)
        sys.exit(3)
    name, _ = users.bootstrap_admin()
    print("[bliss] created the admin account '%s' with the documented default "
          "password (docs/auth-model.md section 8)" % name, flush=True)


def _note_default_password():
    """A note, never a block: name each admin still on the default password."""
    try:
        names = users.admins_on_default_password()
    except RuntimeError:
        return                      # an unreadable store is reported elsewhere
    for name in names:
        print("[bliss] %s is using the default password; change it in the "
              "Account panel for a networked box" % name, flush=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default="build/web")
    ap.add_argument("--single", default=None,
                    help="the single-file engine build /api/build bundles "
                         "(default build/web-single)")
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--projects-dir", metavar="DIR", action="append",
                    help="where projects live, searched before <engine>/projects "
                         "(repeatable). Each DIR is a directory of projects, or a "
                         "project itself (it holds project.json). Sets "
                         "BLISS_PROJECTS_DIR for this server and everything it "
                         "spawns, in front of any value already in the "
                         "environment. See server/projects_dir.py.")
    # LOOPBACK BY DEFAULT (2026-11-27). The default was 0.0.0.0, so every server a test or a
    # second agent started without --bind listened on every interface: on Windows each new
    # Python interpreter that did so put up a firewall prompt on the desktop, and the server
    # (plain HTTP, open sign-up: see THE DEPLOYMENT CAVEAT) was reachable from the LAN without
    # anyone deciding it should be. Reaching it from another machine is now a choice made on
    # the command line; `localhost` clients reach 127.0.0.1 as they reached 0.0.0.0.
    ap.add_argument("--bind", default="127.0.0.1",
                    help="the address to listen on (default 127.0.0.1: this machine only). "
                         "LAN: 0.0.0.0 (IPv4) or :: (IPv4 and IPv6)")
    ap.add_argument("--allow-no-node", action="store_true",
                    help="serve static files even with no working node. The "
                         "scene API will 500 on every request; only ever pass "
                         "this when that is what you actually want.")
    ap.add_argument("--reset-admin", metavar="USER", nargs="?", const="admin",
                    help="put an admin account (default: admin) back to the "
                         "documented default password, creating it if needed, "
                         "and exit. With --password, set that password "
                         "instead. Available only to whoever can run this "
                         "process, which is the correct authority for it.")
    ap.add_argument("--password", metavar="PASS", default=None,
                    help="with --reset-admin: the password to set instead of "
                         "the documented default (at least 8 characters)")
    args = ap.parse_args()

    if args.projects_dir:
        # In the ENVIRONMENT rather than a module global: the node tools this server
        # spawns (publish, author, compile, render) resolve projects themselves
        # (tools/projects_dir.js), and they must see exactly what the server sees.
        prior = os.environ.get(projects_dir.ENV, "")
        os.environ[projects_dir.ENV] = os.pathsep.join(
            [os.path.abspath(d) for d in args.projects_dir] + ([prior] if prior else []))

    if args.password is not None and not args.reset_admin:
        ap.error("--password goes with --reset-admin")
    if args.reset_admin:
        try:
            name, _ = users.reset_admin(args.reset_admin, args.password)
        except ValueError as e:
            ap.error(str(e))
        print("[bliss] admin account '%s' reset to %s" % (
            name, "the password given" if args.password is not None
            else "the documented default password"), flush=True)
        return

    # PREFLIGHT, before the socket. A server that binds the port and then 500s
    # every scene operation is worse than no server at all: it passes the
    # liveness check that everyone uses, so nothing downstream notices. Bind
    # only once we know the API can work. See server/node_bin.py for the
    # incident this is here to prevent.
    if not node_bin.require_node() and not args.allow_no_node:
        sys.exit(2)

    # Before the socket, for the same reason as the node preflight: a server
    # answering requests with no administrator is a server nobody can fix.
    _bootstrap_if_empty()
    _note_default_password()

    # The node tools this server runs (compile, publish, author, simulate, render) boot
    # the engine it SERVES, so a scene compiles with the same component set the page has.
    if args.single:
        SINGLE_DIR[0] = os.path.abspath(args.single)
    served_engine = os.path.abspath(os.path.join(args.root, "bliss.js"))
    if os.path.isfile(served_engine):
        os.environ["BLISS_ENGINE"] = served_engine
    handler = functools.partial(BlissHandler, directory=args.root)

    # An IPv6 bind address gets an IPv6 socket, dual-stack unless it is a
    # v6-only literal. ThreadingHTTPServer is AF_INET by default, so "--bind ::"
    # would otherwise raise, and an IPv4-only bind is invisible to any client
    # whose name lookup returns AAAA first — which is the normal case for a
    # Windows hostname on a network handing out IPv6.
    # THE LISTEN BACKLOG (2026-11-28, the co-op soak: four browsers booting a 54k-object game
    # at once had asset requests REFUSED). socketserver's default is 5 waiting connections;
    # past that the OS refuses the rest (Windows answers RST: net::ERR_CONNECTION_REFUSED), and
    # a page opens six or more at a time. 256 is what a few browsers on one machine need.
    class _Server(http.server.ThreadingHTTPServer):
        request_queue_size = 256

    server_cls = _Server
    if ":" in args.bind:
        class _V6(_Server):
            address_family = socket.AF_INET6

            def server_bind(self):
                # Accept IPv4-mapped connections on the same socket, so one
                # listener serves both families the way the published container
                # ports on this host already do.
                try:
                    self.socket.setsockopt(socket.IPPROTO_IPV6,
                                           socket.IPV6_V6ONLY, 0)
                except OSError:
                    pass                       # v6-only platform: still fine
                super().server_bind()

        server_cls = _V6

    with server_cls((args.bind, args.port), handler) as srv:
        # flush: this banner is the first thing anyone reads out of a redirected
        # log, and a server that never handles a request would otherwise never
        # flush it — leaving an empty log next to a process that looks alive.
        print(f"[bliss] dev server: {args.root} on http://{args.bind}:{args.port}"
              f" (COOP/COEP on · scenes in {SCENES_DIR})", flush=True)
        if args.bind in ("127.0.0.1", "localhost", "::1"):
            print("[bliss] listening on this machine only; for the LAN pass --bind 0.0.0.0 (or --bind ::)",
                  flush=True)
        for line in projects_dir.describe():
            print(f"[bliss] projects: {line}", flush=True)
        # Print the interpreter, not just "found". Two nodes on one box is a
        # real thing, and the version that answered the preflight is the one
        # every scene op will run.
        print(f"[bliss] node: {NODE}"
              + (f" ({node_bin.node_version(NODE)})" if node_bin.HAVE_NODE
                 else "  *** NOT VERIFIED — scene API will fail ***"), flush=True)
        srv.serve_forever()


if __name__ == "__main__":
    main()
