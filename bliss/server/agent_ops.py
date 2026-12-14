#!/usr/bin/env python3
"""Bliss Engine — the authoring protocol, shared by both agent doors.

`tools/scene_ops.js` defines ONE op vocabulary; `tools/scene_api.js` applies
it to a project scene headlessly and saves the same two artifacts the editor
reads (`.bscene` format 3 + compiled `.bsb`). This module is the Python side
of that: the REST server (server/serve.py) and the MCP server
(server/mcp_server.py) both call in here, so there is exactly one
implementation of "author a scene" behind both.

Every engine call goes through `server/author_runner.js` as a subprocess
with an argv list (never a shell string) and the request in a temp file, so
op batches can be arbitrarily large and no caller data is ever interpreted
by a shell.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from node_bin import NODE            # one answer to "which node" — see node_bin
import projects_dir                  # one answer to "where is that project"

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RUNNER = os.path.join(REPO, "server", "author_runner.js")
RENDER_RUNNER = os.path.join(REPO, "server", "render_runner.js")
OPS_JS = os.path.join(REPO, "tools", "scene_ops.js")

SAFE_PROJECT = re.compile(r"^[\w\-]{1,32}$")
SAFE_SCENE = re.compile(r"^[\w\-. ]{1,64}$")

AUTHOR_TIMEOUT = 180
# A render is a browser launch, a project open, a scene load and a settle,
# through software GL. Minutes is the right ceiling, not seconds.
RENDER_TIMEOUT = 240
# One render at a time. Two browsers against one dev server is a documented
# way to corrupt a run (docs/status.md), and two renders are two browsers.
RENDER_LOCK = threading.Lock()


class AgentError(Exception):
    """A bad request or an engine refusal — the message is the engine's."""

    def __init__(self, message, code=400):
        super().__init__(message)
        self.code = code


# ---- names ------------------------------------------------------------------
def clean_project(name):
    if not SAFE_PROJECT.match(name or ""):
        raise AgentError("bad project name (letters, digits, - and _ only)")
    return name


def clean_scene(name):
    """Scenes are addressed by bare name; a .bscene/.bsb suffix is tolerated."""
    name = re.sub(r"\.(bscene|bsb)$", "", (name or "").strip())
    if not SAFE_SCENE.match(name):
        raise AgentError("bad scene name")
    return name


def scene_files(project, scene):
    d = projects_dir.project_path(project, "scenes")
    return (os.path.join(d, scene + ".bscene"), os.path.join(d, scene + ".bsb"))


# ---- the node door ----------------------------------------------------------
def _last_json(text):
    """The runner emits one JSON line, but the engine may have printed first
    (or a wasm abort may follow). Take the last value that parses."""
    dec = json.JSONDecoder()
    for line in reversed((text or "").splitlines()):
        line = line.strip()
        if not line or line[0] not in "{[":
            continue
        try:
            return dec.raw_decode(line)[0]
        except ValueError:
            continue
    return None


def run_runner(req, timeout=AUTHOR_TIMEOUT):
    """Drive server/author_runner.js. Returns its reply dict; raises
    AgentError carrying the engine's message verbatim on failure."""
    fd, path = tempfile.mkstemp(prefix="bliss-ops-", suffix=".json")
    try:
        with os.fdopen(fd, "w") as f:
            json.dump(req, f)
        try:
            r = subprocess.run([NODE, RUNNER, path], cwd=REPO,
                               capture_output=True, text=True, timeout=timeout)
        except subprocess.TimeoutExpired:
            raise AgentError("authoring timed out after %ds" % timeout, 504)
        except FileNotFoundError:
            raise AgentError("node is not installed on this server", 500)
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass
    reply = _last_json(r.stdout) or _last_json(r.stderr)
    if reply is None:
        raise AgentError((r.stdout + r.stderr)[-4000:].strip()
                         or "the engine produced no output", 500)
    if not reply.get("ok"):
        raise AgentError(reply.get("error", "unknown engine error"), 400)
    return reply


# ---- schema (cached; only the engine build changes it) ----------------------
_SCHEMA_LOCK = threading.Lock()
_SCHEMA = None


def full_schema(refresh=False):
    """{"components": {...}, "ui": {"types": [...], "fields": [...]}} straight
    from the engine. Cached in-process (it changes only when the engine is
    rebuilt) — drop it with `invalidate_schema()`."""
    global _SCHEMA
    with _SCHEMA_LOCK:
        if _SCHEMA is None or refresh:
            r = run_runner({"mode": "schema"}, 120)
            _SCHEMA = {"components": r["components"], "ui": r.get("ui", {})}
        return _SCHEMA


def component_schema(refresh=False):
    """{name: {id, name, unique, fields:[{name,kind,def,min,max,step}],
    index}} — what component.attach / component.set can address."""
    return full_schema(refresh)["components"]


def invalidate_schema():
    global _SCHEMA
    with _SCHEMA_LOCK:
        _SCHEMA = None


FIELD_KINDS = {
    0: "number — engine units, e.g. 12.5 (the sim stores milli ints; "
       "min/max/def/step in the schema ARE milli)",
    1: "string — pass a plain string; it is interned into the scene DataTable",
    2: "entity — pass an object id or a symbolic $ref from this batch "
       "(null clears it)",
}


# ---- the operations ---------------------------------------------------------
def author(project, scene, ops, new=None, save=True, tree=False):
    """Apply an op batch to projects/<project>/scenes/<scene>.bscene.

    `new` (truthy) creates the scene when it does not exist; pass a string to
    set its display name. `save` writes both the .bscene (format 3) and the
    compiled .bsb; save=False is a dry run against a throwaway session."""
    project, scene = clean_project(project), clean_scene(scene)
    if not isinstance(ops, list):
        raise AgentError("ops must be a JSON array of op objects")
    create = None
    if new:
        create = new if isinstance(new, str) else scene
    reply = run_runner({"mode": "apply", "project": project, "scene": scene,
                        "new": create, "ops": ops, "save": bool(save),
                        "tree": bool(tree)})
    saved = reply.get("saved")
    if saved:                                     # repo-relative for callers
        saved = {**saved,
                 "scene": projects_dir.display(saved["scene"]),
                 "bsb": projects_dir.display(saved["bsb"])}
    out = {"ok": True, "project": project, "applied": reply.get("applied", 0),
           "results": reply.get("results", []), "saved": saved}
    if tree:
        out["tree"] = reply.get("tree")
    return out


def capture(project=None, scene=None, frames=240, run=None, dt=None,
            records=True):
    """Frame capture: per-frame cost and per-zone timings for the last
    `frames` frames, plus the ranked summary.

    HEADLESS ONLY — this door boots the engine with no page and no GPU, so
    what comes back is the C++ half of a frame: sim, scene and draw-list-build
    zones. It answers "is the engine the bottleneck?" and nothing else.
    Rendering questions (GL submit cost, per-pass GPU time, overlay 2D) need a
    live editor: send the SAME ops to POST /api/editor/ops, which runs them in
    an attached browser where those halves exist.

    `run` is how many frames to step before reading (default: enough to fill
    the window). `records=False` returns just the summary — a full 240-frame
    capture is a few hundred KB of JSON, which is a lot to hand a model that
    only needs the ranking."""
    frames = max(1, min(240, int(frames or 240)))
    req = {"mode": "capture", "frames": frames,
           "run": max(1, min(2000, int(run))) if run else frames + 60}
    if dt is not None:
        req["dt"] = float(dt)
    if project and scene:
        req["project"], req["scene"] = clean_project(project), clean_scene(scene)
        bscene, _ = scene_files(req["project"], req["scene"])
        if not os.path.isfile(bscene):
            raise AgentError("scene not found: %s"
                             % projects_dir.display(bscene), 404)
    reply = run_runner(req)
    cap = reply.get("capture") or {}
    if not records:
        cap.pop("records", None)
    return {"ok": True, "ran": reply.get("ran"), "capture": cap}


def render(base, cookie, project=None, scene=None, width=1280, height=720,
           play=False, settle=None, transparent=False, chrome=False,
           select=None, gpu=None, camera=None):
    """Render one frame of a project scene headlessly and return the PNG bytes.

    THE POINT: an agent that can only read numbers out of the engine is
    checking its own arithmetic. This is how it checks its own OUTPUT. The
    5-floats-written / 7-floats-read icon bug was invisible to every test in
    the repo and obvious in a single frame.

    NOT the headless door the rest of this module uses. `capture` and `author`
    boot the wasm engine with no page and no GPU, which is exactly why they are
    cheap — and exactly why they cannot answer "what does it look like?". A
    picture needs the real renderer, so this drives the real editor page in
    headless Chromium (server/render_runner.js) against THIS server. It is
    therefore the expensive door: a browser launch, a project open, a scene
    load and a settle, seconds rather than milliseconds.

    Serialized by RENDER_LOCK. Two browsers against one dev server is a
    documented way to corrupt a run (docs/status.md ▸ Running the suite
    honestly), and the same hazard applies to two renders."""
    if project:
        project = clean_project(project)
    if scene:
        scene = clean_scene(scene)
        if not project:
            raise AgentError("scene needs a project")
        bscene, _ = scene_files(project, scene)
        if not os.path.isfile(bscene):
            raise AgentError("scene not found: %s"
                             % projects_dir.display(bscene), 404)
    width = max(64, min(3840, int(width or 1280)))
    height = max(64, min(2160, int(height or 720)))
    # Software GL needs real wall time to get the first frames out, and a
    # played scene needs more still, so the default is generous rather than
    # tight. A caller chasing a specific moment sets it explicitly.
    settle = 2500 if settle is None else max(0, min(60000, int(settle)))

    fd, out = tempfile.mkstemp(prefix="bliss-render-", suffix=".png")
    os.close(fd)
    # The page loads scenes by FILE name (that is what /api/scenes/<file>
    # serves and what the editor's own scene menu passes); this module takes
    # them bare, like every other endpoint here. Convert once, here.
    req = {"base": base, "cookie": cookie, "project": project,
           "scene_file": (scene + ".bscene") if scene else None,
           "width": width, "height": height, "play": bool(play),
           "settle": settle, "transparent": bool(transparent),
           "chrome": bool(chrome), "select": select or None, "out": out,
           # "webgpu": the real GPU (the advanced lighting model needs it)
           "gpu": "webgpu" if gpu == "webgpu" else None,
           # [cx, cy, cz, yaw_deg, pitch_deg, dist]: where the view looks
           "camera": [float(x) for x in camera][:6]
                     if isinstance(camera, (list, tuple)) and len(camera) >= 6 else None}
    fd, rq = tempfile.mkstemp(prefix="bliss-render-", suffix=".json")
    try:
        with os.fdopen(fd, "w") as f:
            json.dump(req, f)
        with RENDER_LOCK:
            try:
                r = subprocess.run([NODE, RENDER_RUNNER, rq], cwd=REPO,
                                   capture_output=True, text=True,
                                   timeout=RENDER_TIMEOUT)
            except subprocess.TimeoutExpired:
                raise AgentError("render timed out after %ds — headless GL is "
                                 "software and slow; try a smaller width/"
                                 "height or a shorter settle" % RENDER_TIMEOUT,
                                 504)
            except FileNotFoundError:
                raise AgentError("node is not installed on this server", 500)
        reply = _last_json(r.stdout) or _last_json(r.stderr)
        if reply is None:
            raise AgentError((r.stdout + r.stderr)[-4000:].strip()
                             or "the renderer produced no output", 500)
        if not reply.get("ok"):
            err = reply.get("error", "unknown render error")
            # The browser is not in node_modules; "Executable doesn't exist" is
            # otherwise a puzzle. The answer is BLISS_CHROMIUM (tests/chromium_path.js),
            # never a download: on Windows it is Microsoft Edge.
            if "xecutable" in err and "exist" in err:
                err += ("  (no headless browser: set BLISS_CHROMIUM to a Chromium-engine"
                        " browser — on Windows, Microsoft Edge's msedge.exe)")
            raise AgentError(err, 500)
        with open(out, "rb") as f:
            png = f.read()
        if not png:
            raise AgentError("the renderer wrote an empty PNG", 500)
        # A frame with no GL context is a picture of nothing, and returning it
        # as a success is worse than failing: the agent would trust it.
        if reply.get("gl") is False:
            raise AgentError("no renderer (WebGL2 or WebGPU) came up in the "
                             "headless browser — the frame would be blank", 500)
        reply["png"] = png
        return reply
    finally:
        for p in (rq, out):
            try:
                os.unlink(p)
            except OSError:
                pass


def scene_tree(project, scene):
    project, scene = clean_project(project), clean_scene(scene)
    bscene, _ = scene_files(project, scene)
    if not os.path.isfile(bscene):
        raise AgentError("scene not found: %s" % projects_dir.display(bscene),
                         404)
    return run_runner({"mode": "tree", "project": project, "scene": scene})["tree"]


def read_scene(project, scene):
    project, scene = clean_project(project), clean_scene(scene)
    bscene, _ = scene_files(project, scene)
    if not os.path.isfile(bscene):
        raise AgentError("scene not found: %s" % projects_dir.display(bscene),
                         404)
    with open(bscene, "r", encoding="utf-8") as f:
        return f.read()


def list_projects():
    out = []
    for d, pdir in projects_dir.listing():
        try:
            with open(os.path.join(pdir, "project.json"), encoding="utf-8") as f:
                meta = json.load(f)
        except (OSError, json.JSONDecodeError):
            meta = {"name": d}
        meta["name"] = meta.get("name", d)
        out.append(meta)
    return out


def list_scenes(project):
    project = clean_project(project)
    d = projects_dir.project_path(project, "scenes")
    if not os.path.isdir(d):
        raise AgentError("unknown project: %s" % project, 404)
    names = sorted({f.rsplit(".", 1)[0] for f in os.listdir(d)
                    if f.endswith((".bscene", ".bsb"))})
    return [{"scene": n,
             "bscene": os.path.isfile(os.path.join(d, n + ".bscene")),
             "bsb": os.path.isfile(os.path.join(d, n + ".bsb"))}
            for n in names]


def compile_scene(project, scene):
    """.bscene → .bsb through the headless engine (the same wasm the browser
    runs). Authoring already does this on save; this is for hand edits."""
    project, scene = clean_project(project), clean_scene(scene)
    src, out = scene_files(project, scene)
    if not os.path.isfile(src):
        raise AgentError("scene not found: %s" % projects_dir.display(src), 404)
    r = subprocess.run([NODE, "tools/scene_compiler.js", src, out], cwd=REPO,
                       capture_output=True, text=True, timeout=120)
    ok = r.returncode == 0 and os.path.isfile(out)
    return {"ok": ok, "out": projects_dir.display(out),
            "bytes": os.path.getsize(out) if ok else 0,
            "log": (r.stdout + r.stderr)[-4000:]}


def _class_paths(sub, ext, project):
    """Shared library + the project's own, for one non-mesh asset class.

    Same ownership rule the meshes use: the repo's assets/<sub> is the library
    every project may name, projects/<p>/assets/<sub> is what one project owns,
    and where both define a name the project's copy wins. serve.py has the same
    helper for its own two build endpoints; the two are deliberately separate
    because agent_ops must not import the HTTP server.
    """
    def listing(d):
        if not os.path.isdir(d):
            return []
        return [os.path.join(d, f) for f in sorted(os.listdir(d))
                if f.lower().endswith(ext)]
    proj = listing(projects_dir.project_path(project, "assets", sub))
    owned = {os.path.basename(p) for p in proj}
    return [p for p in listing(os.path.join(REPO, "assets", sub))
            if os.path.basename(p) not in owned] + proj


def build_game(project, scene=None):
    """Bundle a project into one standalone .html in projects/<p>/dist/ —
    engine + shell + assets + compiled scenes, hostable anywhere."""
    project = clean_project(project)
    base = projects_dir.project_path(project)
    if not os.path.isfile(os.path.join(base, "project.json")):
        raise AgentError("unknown project: %s" % project, 404)
    with open(os.path.join(base, "project.json")) as f:
        settings = json.load(f)
    start = clean_scene(scene or settings.get("default_scene", ""))
    sdir = os.path.join(base, "scenes")
    if not os.path.isfile(os.path.join(sdir, start + ".bscene")):
        raise AgentError("no starting scene (pass one or set default_scene)",
                         404)
    include = [clean_scene(s) for s in (settings.get("scenes") or [])]
    include = [s for s in include
               if os.path.isfile(os.path.join(sdir, s + ".bscene"))]
    if start not in include:
        include.insert(0, start)
    single = os.path.join(REPO, "build", "web-single", "bliss.js")
    if not os.path.isfile(single):
        raise AgentError("single-file engine missing — build it once:\n"
                         "  emcmake cmake -B build/web-single "
                         "-DBLISS_SINGLE_FILE=ON\n"
                         "  cmake --build build/web-single -j4", 500)
    logs, bsbs = [], []
    for s in include:
        c = compile_scene(project, s)
        logs.append(c["log"])
        if not c["ok"]:
            return {"ok": False, "log": "\n".join(logs)[-4000:]}
        bsbs.append(os.path.join(sdir, s + ".bsb"))
    dist = os.path.join(base, "dist")
    os.makedirs(dist, exist_ok=True)
    out = os.path.join(dist, start + ".html")
    assets_dir = os.path.join(REPO, "assets")
    assets = sorted(os.path.join(assets_dir, f) for f in os.listdir(assets_dir)
                    if f.endswith(".bmesh")) if os.path.isdir(assets_dir) else []
    # A standalone build carries its 2D art and its sound as well as its
    # meshes: see the header of tools/build_game.py. Without these two lists a
    # built 2D game renders an empty board anywhere it is served from a
    # directory that has no sprites/ beside it.
    sprites = sorted(_class_paths("sprites", ".png", project))
    clips = sorted(_class_paths("audio", ".wav", project))
    # the project's materials (.bmat) — build_game.py embeds their maps with them
    pa = os.path.join(base, "assets")
    mats = sorted(os.path.join(pa, f) for f in os.listdir(pa)
                  if f.lower().endswith(".bmat")) if os.path.isdir(pa) else []
    cmd = [sys.executable, "tools/build_game.py",
           os.path.join(REPO, "build", "web-single"),
           os.path.join(REPO, "shell", "editor.html"), out,
           "--start", start, "--scenes"] + bsbs + ["--assets"] + assets + \
          ["--sprites"] + sprites + ["--audio"] + clips + \
          ["--materials"] + mats + \
          ["--project-json", os.path.join(base, "project.json")]
    r = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True,
                       timeout=300)
    logs.append((r.stdout + r.stderr)[-2000:])
    ok = r.returncode == 0 and os.path.isfile(out)
    return {"ok": ok, "out": projects_dir.display(out),
            "scenes": include, "bytes": os.path.getsize(out) if ok else 0,
            "log": "\n".join(logs)[-4000:]}


def simulate(project=None, scene=None, ticks=100, commands=None):
    """Deterministic headless run: same scene + same commands ⇒ same hash."""
    args = [NODE, "tools/sim_runner.js",
            "--ticks", str(max(1, min(36000, int(ticks or 100))))]
    if scene:
        name = clean_scene(scene)
        if project:
            p = projects_dir.project_path(clean_project(project), "scenes",
                             name + (".bsb" if str(scene).endswith(".bsb")
                                     else ".bscene"))
        else:
            p = os.path.join(REPO, "scenes", os.path.basename(str(scene)))
        if not os.path.isfile(p):
            raise AgentError("scene not found: %s" % projects_dir.display(p),
                             404)
        args += ["--scene", p]
    if commands is not None:
        args += ["--commands-json", json.dumps(commands)]
    r = subprocess.run(args, cwd=REPO, capture_output=True, text=True,
                       timeout=300)
    out = _last_json(r.stdout)
    if out is None:
        raise AgentError((r.stdout + r.stderr)[-4000:].strip()
                         or "the simulation produced no output", 500)
    return out


# ---- self-description -------------------------------------------------------
def op_vocabulary():
    """The op list, read out of tools/scene_ops.js' header at call time, so
    this can never drift from the executor that implements it."""
    ops = []
    try:
        with open(OPS_JS, encoding="utf-8") as f:
            src = f.read()
    except OSError:
        return ops
    block = re.search(r"---- the vocabulary -+\n(.*?)\n//\s*\n", src, re.S)
    if not block:
        return ops
    cur = None
    for line in block.group(1).splitlines():
        line = line.lstrip("/").strip()
        m = re.match(r"^([\w.]+)\s*(\{.*?\})\s*(.*)$", line)
        if m:
            cur = {"op": m.group(1), "args": m.group(2),
                   "doc": m.group(3).strip()}
            ops.append(cur)
        elif line and cur:                        # wrapped doc line
            cur["doc"] = (cur["doc"] + " " + line).strip()
    # ops the executor handles but the header block does not spell out
    listed = {o["op"] for o in ops}
    for name in re.findall(r"case '([\w.]+)':", src):
        if name not in listed:
            listed.add(name)
            ops.append({"op": name, "args": "{...}", "doc": ""})
    return ops


WORKED_EXAMPLE = {
    "request": "POST /api/author",
    "body": {
        "project": "apitest",
        "scene": "arena",
        "new": "Arena",
        "ops": [
            {"op": "scene.set", "name": "Arena", "speed": 1},
            {"op": "object.create", "name": "Camera", "pos": [0, 40, -60],
             "components": {"Camera": {"enabled": 1, "dist": 60,
                                       "height": 40}}},
            {"op": "object.create", "name": "Props", "as": "$props"},
            {"op": "object.create", "parent": "$props", "name": "Crate",
             "pos": [0, 0, 0], "as": "$crate",
             "components": {"MeshRenderer": {"mesh": "crate"},
                            "Collider": {"radius": 1.5}}},
            {"op": "object.instantiate", "src": "$crate", "parent": "$props",
             "name": "Crate 2", "pos": [10, 0, 0]},
            {"op": "ui.add", "type": "canvas", "as": "$hud"},
            {"op": "ui.add", "parent": "$hud", "type": "text",
             "text": "Ready",
             "fields": {"anchor_min_x": 0, "anchor_min_y": 0,
                        "anchor_max_x": 0, "anchor_max_y": 0,
                        "offset_l": 20, "offset_t": 20,
                        "offset_r": 220, "offset_b": 52, "text_size": 20}},
            {"op": "scene.finish"},
        ],
    },
    "reply": {"ok": True, "applied": 8,
              "results": ["one entry per op, in order — object.create and "
                          "ui.add return {id}"],
              "saved": {"scene": "projects/apitest/scenes/arena.bscene",
                        "bsb": "projects/apitest/scenes/arena.bsb",
                        "bytes": 512, "objects": 6}},
    "then": ["GET /api/tree?project=apitest&scene=arena",
             'POST /api/simulate {"project":"apitest",'
             '"scene":"arena.bsb","ticks":30}'],
}

PROTOCOL_NOTES = [
    "One op vocabulary drives everything: this API, the MCP server, the "
    "headless session (tools/scene_api.js) and the browser editor all run "
    "tools/scene_ops.js against the same engine exports.",
    "SYMBOLIC REFS: any op may carry `as: \"$name\"`; any id/parent/src and "
    "any entity-kind field may then be that string, so one batch builds a "
    "hierarchy and wires references inside itself.",
    "TYPED FIELDS: component fields are addressed BY NAME and take natural "
    "values — numbers in ENGINE UNITS (not milli), plain strings for string "
    "fields, ids or $refs for entity fields.",
    "Discover components with GET /api/schema before authoring; field `kind` "
    "is 0 number / 1 string / 2 entity, and min/max/def/step are milli.",
    "Finish a batch with `scene.finish` so world transforms and baselines are "
    "composed before the save.",
    "Saving writes BOTH artifacts into projects/<project>/scenes/: the "
    "editable .bscene (format 3) and the compiled .bsb the runtime loads.",
]


def agent_description(endpoints, components=True):
    """The machine-readable /api/agent blob. Everything that can be derived
    is derived: ops from scene_ops.js, components from the engine.

    `components=False` leaves out the component listing (it costs an engine
    boot on a cold cache) — callers use it for unauthenticated requests."""
    doc = {
        "bliss": "authoring API",
        "protocol": {
            "source": "tools/scene_ops.js",
            "ops": op_vocabulary(),
            "field_kinds": FIELD_KINDS,
            "notes": PROTOCOL_NOTES,
        },
        "endpoints": endpoints,
        "example": WORKED_EXAMPLE,
        "mcp": {"command": sys.executable, "args": ["server/mcp_server.py"],
                "cwd": REPO},
    }
    if not components:
        doc["components"] = "GET /api/schema (admin session) for the " \
                            "component schema"
        return doc
    try:
        doc["components"] = {
            name: [f["name"] for f in c["fields"]]
            for name, c in sorted(component_schema().items())}
    except AgentError as e:
        doc["components_error"] = str(e)
    return doc
