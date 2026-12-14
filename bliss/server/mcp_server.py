#!/usr/bin/env python3
"""Bliss Engine MCP server — the agent's door into the authoring protocol.

Same protocol as the REST server and the browser editor: ONE op vocabulary
(tools/scene_ops.js), applied by one executor against the same wasm engine.
An agent discovers components, authors a project scene with an op batch, and
the result lands in projects/<name>/scenes/ as a .bscene (format 3) plus its
compiled .bsb — exactly the files a human then opens in the editor. There is
no raw-XML write path, on purpose.

  bliss_component_schema  what components exist, and their fields
  bliss_list_projects     projects on this server
  bliss_list_scenes       scenes in a project
  bliss_scene_tree        a scene's hierarchy as JSON
  bliss_author            apply an op batch to a scene and save it  ← the one
  bliss_read_scene        the .bscene XML (read-only; author to change it)
  bliss_compile_scene     .bscene → .bsb
  bliss_simulate          deterministic headless run → state hash + summary
  bliss_frame_capture     per-frame profile: zones, percentiles, worst frame
  bliss_build_game        bundle a project into one standalone .html
  bliss_rebuild           rebuild the engine (cmake)
  bliss_run_tests         native unit tests

Register with an MCP client as a stdio server:
  { "command": "python3", "args": ["server/mcp_server.py"], "cwd": "<repo>",
    "env": { "BLISS_API_TOKEN": "..." } }

Transport: newline-delimited JSON-RPC 2.0 (MCP stdio framing).
No external dependencies.

---------------------------------------------------------------------------
BE-38: THIS IS NOW A REST CLIENT, NOT AN IN-PROCESS CALLER.

It used to import server/agent_ops and call it directly, straight onto the
filesystem. That was not "MCP without credentials" — it was MCP OUTSIDE the
security model: it read and wrote any project on the box with the authority of
whoever launched the process, and it had no idea who that was. Once projects
have owners, leaving it there means one door enforces ownership and another
ignores it, which is precisely the second write path docs/decisions.md forbids.

So every tool below is an HTTP call to the same dev server the editor uses,
authenticated with an API token belonging to a real account. Ownership,
capabilities and scopes are decided in exactly one place for every caller.

  BLISS_API_TOKEN   required. An API token minted from the editor
                    (Project menu -> API tokens) or from the REST API.
                    NEVER a password, and never committed — this file reads a
                    variable name, and docs/agent-api.md documents the variable
                    rather than any value.
  BLISS_SERVER      default http://127.0.0.1:8300

THE COST, STATED HONESTLY: MCP used to work with no dev server running, and now
it requires one. That is a real loss of convenience. It buys the property that
an agent cannot reach a project its account does not own — which cannot be true
while a second door exists — and it buys renders and the live editor channel
over MCP, which the in-process path could never offer.
"""
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SERVER = (os.environ.get("BLISS_SERVER") or "http://127.0.0.1:8300").rstrip("/")
TOKEN = os.environ.get("BLISS_API_TOKEN", "").strip()


class RestError(Exception):
    """A refusal from the server, relayed verbatim. Authorization failures
    arrive here as 401/403 and must stay legible: an agent that is told
    "that project is not yours to change" can act on it, whereas one told
    "error" will retry forever."""


def rest(method, path, body=None, timeout=300):
    """One HTTP call, with the token in the Authorization header.

    The credential goes in a HEADER, never in the URL and never in a cookie.
    A token in a query string lands in server logs, in shell history and in
    Referer headers, and none of those forget."""
    if not TOKEN:
        raise RestError(
            "BLISS_API_TOKEN is not set. Mint a token for your account "
            "(editor -> Project -> API tokens, or POST /api/tokens) and put it "
            "in that environment variable. This server no longer authors "
            "files directly; it is a client of " + SERVER + ".")
    data = None
    headers = {"Authorization": "Bearer " + TOKEN}
    if body is not None:
        data = json.dumps(body).encode()
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(SERVER + path, data=data, headers=headers,
                                 method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            raw = r.read()
            ctype = r.headers.get("Content-Type", "")
    except urllib.error.HTTPError as e:
        raw = e.read()
        try:
            msg = json.loads(raw).get("error") or raw.decode("utf-8", "replace")
        except (json.JSONDecodeError, ValueError):
            msg = raw.decode("utf-8", "replace")[:2000]
        if e.code in (401, 403):
            raise RestError("%s %s refused (%d): %s" % (method, path, e.code, msg))
        raise RestError("%s %s failed (%d): %s" % (method, path, e.code, msg))
    except urllib.error.URLError as e:
        raise RestError(
            "cannot reach the Bliss dev server at %s (%s). MCP is a client of "
            "the REST server now; start the dev server first, or "
            "`python server/serve.py --port 8300`." % (SERVER, e.reason))
    if "application/json" in ctype:
        return json.loads(raw or b"{}")
    return raw

PROJECT_ARG = {"type": "string",
               "description": "project directory name under projects/"}
SCENE_ARG = {"type": "string",
             "description": "scene name without extension (e.g. \"arena\")"}

AUTHOR_DOC = """Author a project scene: apply a batch of ops and save it.

THE op vocabulary (tools/scene_ops.js — the editor runs the same executor):
  scene.new {name} · scene.set {name?,speed?} · scene.finish {}
  object.create {parent?,name?,pos?,rot?,scale?,active?,components?,as?}
  object.set {id,name?,pos?,rot?,scale?,active?} · object.destroy {id}
  object.reparent {id,parent} · object.instantiate {src,parent?,as?}  (prefab)
  component.attach {id,type,fields?} · component.detach {id,type}
  component.set {id,type,fields}
  ui.add {parent?,type,fields?,text?,event?,as?}  type: canvas|panel|text|button
  ui.set {id,fields?,text?,event?} · ui.remove {id}
  query.tree {} · query.object {id} · query.find {name} · query.schema {}

Two things make a batch self-sufficient:
  SYMBOLIC REFS — any op may carry `as: "$hero"`; any later id/parent/src, and
  any entity-kind field value, may then be "$hero". One batch builds a whole
  hierarchy and wires references inside itself.
  TYPED FIELDS — component fields are addressed BY NAME with natural values:
  numbers in ENGINE UNITS (12.5, not 12500 milli), plain strings for string
  fields, an id or $ref for entity fields. Call bliss_component_schema first
  to see the field names (its min/max/def/step ARE milli; values you send are
  not).

Objects have no kinds: what an object IS follows from what it carries
(MeshRenderer = drawn, Collider = solid, Camera = viewpoint, ...).
End a batch with scene.finish so world transforms and baselines compose.

Saving writes BOTH projects/<project>/scenes/<scene>.bscene (format 3) and
the compiled .bsb. Pass new=true to create a scene that does not exist yet,
save=false for a dry run, tree=true to get the resulting hierarchy back.

Example ops:
  [{"op":"object.create","name":"Props","as":"$props"},
   {"op":"object.create","parent":"$props","name":"Crate","as":"$crate",
    "pos":[0,0,0],
    "components":{"MeshRenderer":{"mesh":"crate"},
                  "Collider":{"radius":1.5}}},
   {"op":"object.instantiate","src":"$crate","parent":"$props",
    "name":"Crate 2","pos":[10,0,0]},
   {"op":"scene.finish"}]"""

TOOLS = [
    {
        "name": "bliss_component_schema",
        "description": "The component schema straight from the engine: every "
                       "component type with its fields and each field's kind "
                       "(0 number / 1 string / 2 entity reference) and "
                       "def/min/max/step (those four are milli-quantized; the "
                       "values you author are in engine units). Also returns "
                       "the flat UI field surface used by ui.add / ui.set. "
                       "Call this BEFORE authoring — it is the only truth "
                       "about what can be attached and set.",
        "inputSchema": {"type": "object", "properties": {
            "refresh": {"type": "boolean",
                        "description": "re-read from the engine (after a "
                                       "rebuild)"}}},
    },
    {
        "name": "bliss_author",
        "description": AUTHOR_DOC,
        "inputSchema": {
            "type": "object", "required": ["project", "scene", "ops"],
            "properties": {
                "project": PROJECT_ARG, "scene": SCENE_ARG,
                "ops": {"type": "array", "items": {"type": "object"},
                        "description": "the op batch, applied in order"},
                "new": {"description": "create the scene if missing; a string "
                                       "sets its display name",
                        "type": ["boolean", "string"]},
                "save": {"type": "boolean", "default": True,
                         "description": "false = dry run, nothing written"},
                "tree": {"type": "boolean",
                         "description": "return the resulting hierarchy too"},
            },
        },
    },
    {
        "name": "bliss_scene_tree",
        "description": "A project scene's hierarchy as JSON: every object "
                       "with its id, name, active flag, position and attached "
                       "components with their field values in engine units. "
                       "This is how you read a scene before editing it.",
        "inputSchema": {"type": "object", "required": ["project", "scene"],
                        "properties": {"project": PROJECT_ARG,
                                       "scene": SCENE_ARG}},
    },
    {
        "name": "bliss_list_projects",
        "description": "Projects on this server (projects/<name>/ with a "
                       "project.json), with their settings.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "bliss_list_scenes",
        "description": "Scenes in a project: the bare scene names, and "
                       "whether each has a .bscene source and a compiled .bsb.",
        "inputSchema": {"type": "object", "required": ["project"],
                        "properties": {"project": PROJECT_ARG}},
    },
    {
        "name": "bliss_read_scene",
        "description": "The .bscene XML of a project scene (format 3: nested "
                       "<o name pos rot scale> objects carrying "
                       "<c n=\"Type\" field=milli/> components; all integers "
                       "are milli-quantized). READ ONLY — change scenes with "
                       "bliss_author, which speaks the op protocol and writes "
                       "this file for you.",
        "inputSchema": {"type": "object", "required": ["project", "scene"],
                        "properties": {"project": PROJECT_ARG,
                                       "scene": SCENE_ARG}},
    },
    {
        "name": "bliss_compile_scene",
        "description": "Compile a project scene's .bscene to the compact .bsb "
                       "the runtime loads, using the headless engine (the "
                       "same wasm the browser runs — one schema). Authoring "
                       "already writes both files; use this after a hand edit "
                       "of the XML.",
        "inputSchema": {"type": "object", "required": ["project", "scene"],
                        "properties": {"project": PROJECT_ARG,
                                       "scene": SCENE_ARG}},
    },
    {
        "name": "bliss_simulate",
        "description": "Run the DETERMINISTIC simulation headless: load a "
                       "project scene (omit for the engine's default scene), "
                       "inject game commands at exact ticks, run N ticks, get "
                       "a JSON summary with the state hash, the object counts "
                       "and sample positions. Same inputs always produce the same hash — "
                       "use it to verify an edit, test a scenario, or compare "
                       "variants.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "project": PROJECT_ARG,
                "scene": {"type": "string",
                          "description": "scene name; add .bsb to run the "
                                         "compiled binary instead of the XML"},
                "ticks": {"type": "integer", "default": 100},
                "commands": {
                    "type": "array",
                    "items": {"type": "object", "properties": {
                        "tick": {"type": "integer"},
                        "cmd": {"type": "string", "enum": ["game"]},
                        "op": {"type": "integer"},
                        "entity": {"type": "integer"},
                        "args": {"type": "array", "items": {"type": "integer"},
                                 "maxItems": 4}}},
                    "description": "game commands: an op the game registered, "
                                   "an entity, up to four integer args",
                },
            },
        },
    },
    {
        "name": "bliss_frame_capture",
        "description":
            "Profile the engine frame by frame. Runs a scene headless with "
            "the profiler on, then reads back the per-frame ring: for each "
            "frame its wall cost and every instrumented zone (sim.tick, "
            "sim.movement, scene.update_world, comps.tick, sim.hash, "
            "render.build_instances, render.build_sprites, "
            "view.export_entities, ui.solve...), plus a summary with p50/p95/"
            "p99/max distributions, the worst frame, and zones ranked by mean "
            "cost PER FRAME. Averages hide stutters; this keeps every frame, "
            "so a spike can be found and opened.\n\n"
            "SCOPE — read this before drawing conclusions. Headless means no "
            "page and no GPU, so this measures the C++ half of a frame ONLY. "
            "It cannot see GL submit cost, per-pass GPU time, or the 2D "
            "overlay, and those are usually what make RENDERING slow. If the "
            "engine zones here look cheap, that is evidence the bottleneck is "
            "elsewhere, not evidence the frame is fast. For the rendering "
            "half, open the editor, turn on Agent Control, and POST the same "
            "ops to /api/capture with target=\"live\" (or use its Performance "
            "▸ Capture panel) — a live capture adds js.* phases and gpu.* "
            "passes to the same document.\n\n"
            "Returns the summary by default; pass records=true for every "
            "frame (large).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "project": PROJECT_ARG,
                "scene": {"type": "string",
                          "description": "scene name; omit for the engine's "
                                         "built-in default scene"},
                "frames": {"type": "integer", "default": 240,
                           "description": "frames to read back (max 240 — the "
                                          "ring's depth)"},
                "run": {"type": "integer",
                        "description": "frames to run before reading "
                                       "(default: frames + 60 of warm-up)"},
                "records": {"type": "boolean", "default": False,
                            "description": "include the per-frame records, "
                                           "not just the summary"},
            },
        },
    },
    {
        "name": "bliss_build_game",
        "description": "Bundle a project into ONE standalone .html in "
                       "projects/<project>/dist/ — engine, shell, meshes and "
                       "compiled scenes inlined, hostable anywhere with no "
                       "server. Uses the project's default_scene and scene "
                       "list unless a starting scene is given.",
        "inputSchema": {"type": "object", "required": ["project"],
                        "properties": {"project": PROJECT_ARG,
                                       "scene": SCENE_ARG}},
    },
    {
        "name": "bliss_rebuild",
        "description": "Rebuild the engine (cmake --build build/web). Use "
                       "after editing C++ (e.g. game/game_components.cpp or a "
                       "script in game/scripts/); new components show up in "
                       "bliss_component_schema afterwards.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "bliss_run_tests",
        "description": "Build and run the native unit test suite. Admin only.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        # Only possible now that MCP speaks HTTP: rendering means driving a
        # real headless browser against a real server, which the in-process
        # path could never do. Every other tool here returns numbers, and
        # numbers cannot show you a rendering bug.
        "name": "bliss_render",
        "description": "LOOK AT YOUR OWN WORK: render one frame of a scene as "
                       "a PNG (base64) through a real headless browser — the "
                       "same WebGL2 view a person sees, with the 2D overlay "
                       "composited on. play=false renders the AUTHORED scene "
                       "(game components do not tick in an editor); play=true "
                       "presses Play first. select= picks an object by NAME "
                       "before the shutter, which is the only way to see an "
                       "authoring aid that draws for the selection. Seconds, "
                       "not milliseconds, and one at a time.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "project": PROJECT_ARG,
                "scene": SCENE_ARG,
                "width": {"type": "integer", "default": 1280},
                "height": {"type": "integer", "default": 720},
                "play": {"type": "boolean", "default": False},
                "settle": {"type": "integer",
                           "description": "ms to wait before the shutter"},
                "select": {"type": "string",
                           "description": "select this object by name first"},
                "camera": {"type": "array", "items": {"type": "number"},
                           "description": "[cx, cy, cz, yaw_deg, pitch_deg, dist]: "
                                          "where the view looks"},
                "gpu": {"type": "string", "enum": ["webgpu"],
                        "description": "render on the real GPU through WebGPU "
                                       "(needed to see the advanced lighting model)"},
            },
        },
    },
]


def _scene_file(scene):
    """The tools take a bare scene id ("arena"); the REST API takes a file."""
    s = str(scene or "")
    return s if s.endswith((".bscene", ".bsb")) else s + ".bscene"


def _q(**kw):
    return "?" + urllib.parse.urlencode({k: v for k, v in kw.items()
                                         if v not in (None, "")})


def call_tool(name, args):
    """Every branch is an HTTP call. There is no filesystem path left in this
    file, which is the point: the server decides who may touch what, once."""
    project = args.get("project")
    if name == "bliss_component_schema":
        return rest("GET", "/api/schema")
    if name == "bliss_author":
        return rest("POST", "/api/author", {
            "project": project, "scene": _scene_file(args.get("scene")),
            "ops": args.get("ops"), "new": args.get("new"),
            "save": args.get("save", True), "tree": bool(args.get("tree"))})
    if name == "bliss_scene_tree":
        return rest("GET", "/api/tree" + _q(project=project,
                                            scene=_scene_file(args.get("scene"))))
    if name == "bliss_list_projects":
        # Now returns only what the TOKEN'S ACCOUNT may see, which is the
        # visible half of this whole change: an agent's project list is its
        # own, not the box's.
        return {"ok": True, "projects": rest("GET", "/api/projects")}
    if name == "bliss_list_scenes":
        return {"ok": True,
                "scenes": rest("GET", "/api/scenes" + _q(project=project))}
    if name == "bliss_read_scene":
        raw = rest("GET", "/api/scenes/" + urllib.parse.quote(
            _scene_file(args.get("scene"))) + _q(project=project))
        if isinstance(raw, (bytes, bytearray)):
            return {"ok": True, "scene": args.get("scene"),
                    "xml": raw.decode("utf-8", "replace")}
        return raw
    if name == "bliss_compile_scene":
        return rest("POST", "/api/compile",
                    {"project": project, "scene": _scene_file(args.get("scene"))})
    if name == "bliss_simulate":
        return rest("POST", "/api/simulate", {
            "project": project, "scene": _scene_file(args.get("scene"))
            if args.get("scene") else None,
            "ticks": args.get("ticks", 100), "commands": args.get("commands")})
    if name == "bliss_frame_capture":
        return rest("POST", "/api/capture", {
            "project": project, "scene": _scene_file(args.get("scene"))
            if args.get("scene") else None,
            "frames": args.get("frames", 240), "run": args.get("run"),
            "records": bool(args.get("records"))})
    if name == "bliss_render":
        # NEW, and only possible because MCP speaks HTTP now: the in-process
        # path could never render, because rendering means driving a real
        # headless browser against a real server. LOOK AT YOUR OWN WORK.
        out = rest("POST", "/api/render", {
            "project": project, "scene": _scene_file(args.get("scene"))
            if args.get("scene") else None,
            "width": args.get("width", 1280), "height": args.get("height", 720),
            "play": bool(args.get("play")), "settle": args.get("settle"),
            "select": args.get("select"), "gpu": args.get("gpu"),
            "camera": args.get("camera"),
            "encoding": "base64"})
        return out
    if name == "bliss_build_game":
        return rest("POST", "/api/build",
                    {"project": project, "scene": _scene_file(args.get("scene"))})
    if name == "bliss_rebuild":
        # Admin-only server-side. A token on a plain user account gets a 403
        # here, with a message saying so — which is correct: rebuilding the
        # engine is an operation on the box, not on a project.
        return rest("POST", "/api/rebuild")
    if name == "bliss_run_tests":
        return rest("POST", "/api/run_tests")
    raise ValueError("unknown tool: " + name)


def reply(msg_id, result=None, error=None):
    out = {"jsonrpc": "2.0", "id": msg_id}
    if error is not None:
        out["error"] = error
    else:
        out["result"] = result
    sys.stdout.write(json.dumps(out) + "\n")
    sys.stdout.flush()


def preflight():
    """Warn on STDERR, never on stdout — stdout IS the JSON-RPC channel and a
    stray line on it corrupts the stream, which an MCP client shows as a dead
    server rather than as a message. Same reasoning as the node preflight this
    replaces (see server/node_bin.py); the difference is that node is now the
    dev server's dependency rather than ours.

    This warns and continues rather than exiting: an MCP client that sees the
    pipe close immediately reports nothing useful, whereas a client that gets a
    legible error out of the first tool call reports exactly what is wrong."""
    if not TOKEN:
        sys.stderr.write(
            "[bliss-mcp] BLISS_API_TOKEN is not set. Every tool will refuse "
            "until it is. Mint one in the editor (Project -> API tokens) and "
            "pass it in the MCP server's env block.\n")
    try:
        who = rest("GET", "/api/session", timeout=5)
        sys.stderr.write("[bliss-mcp] %s as %s (%s, scope=%s)\n" % (
            SERVER, who.get("user"), who.get("role"), who.get("scope")))
    except RestError as e:
        sys.stderr.write("[bliss-mcp] %s\n" % e)


def main():
    preflight()

    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except json.JSONDecodeError:
            continue
        method = msg.get("method", "")
        msg_id = msg.get("id")
        if method == "initialize":
            reply(msg_id, {
                "protocolVersion": msg.get("params", {}).get(
                    "protocolVersion", "2024-11-05"),
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "bliss-engine", "version": "0.2"},
            })
        elif method == "notifications/initialized":
            pass
        elif method == "tools/list":
            reply(msg_id, {"tools": TOOLS})
        elif method == "tools/call":
            params = msg.get("params", {})
            try:
                result = call_tool(params.get("name", ""),
                                   params.get("arguments", {}) or {})
                text = result if isinstance(result, str) else json.dumps(
                    result, indent=2)
                reply(msg_id, {"content": [{"type": "text", "text": text}]})
            except Exception as e:  # tool errors are results, not crashes
                reply(msg_id, {"content": [{"type": "text",
                                            "text": "error: " + str(e)}],
                               "isError": True})
        elif msg_id is not None:
            reply(msg_id, error={"code": -32601,
                                 "message": "method not found: " + method})


if __name__ == "__main__":
    main()
