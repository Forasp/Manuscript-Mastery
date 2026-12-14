#!/usr/bin/env python3
"""Bliss Engine — the server's door into tools/mesh_compiler.py.

An artist drops a .glb into the editor's asset browser; the editor posts the
bytes to /api/import_mesh; this runner turns them into the runtime .bmesh.
Same shape as server/author_runner.js: one JSON request file in, exactly one
JSON line out, the tool's own error text kept VERBATIM so a bad export tells
the artist what is actually wrong with it instead of "import failed".

Usage:  python3 server/mesh_runner.py <request.json>

Request: {"src": "/tmp/x.glb", "dst": "/tmp/x.bmesh",
          "length": 4.5, "forward": "-x", "texsize": 512}
Reply:   {"ok": true, "bytes": 123456, "log": "<compiler stdout>"}
         {"ok": false, "error": "<compiler stderr, verbatim>"}
"""
import json
import os
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COMPILER = os.path.join(REPO, "tools", "mesh_compiler.py")


def main():
    emit = lambda o: sys.stdout.write(json.dumps(o) + "\n")
    try:
        with open(sys.argv[1]) as f:
            req = json.load(f)
    except (IndexError, OSError, json.JSONDecodeError) as e:
        return emit({"ok": False, "error": f"bad request file: {e}"})

    src, dst = req.get("src", ""), req.get("dst", "")
    if not os.path.isfile(src):
        return emit({"ok": False, "error": f"source model missing: {src}"})
    # argv list, never a shell string
    # --forward=-x, not --forward -x: argparse reads a leading "-x" as a flag
    cmd = [sys.executable, COMPILER, src, dst,
           "--length", str(float(req.get("length") if req.get("length") is not None else 4.5)),
           "--forward=" + str(req.get("forward") or "-x"),
           "--origin=" + ("authored" if req.get("origin") == "authored" else "center"),
           "--texsize", str(int(req.get("texsize") or 512))]
    try:
        r = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True,
                           timeout=120)
    except subprocess.TimeoutExpired:
        return emit({"ok": False, "error": "mesh compile timed out"})
    except OSError as e:
        return emit({"ok": False, "error": str(e)})
    if r.returncode != 0 or not os.path.isfile(dst):
        # the compiler's own words: assertion text ("not a GLB", "index
        # overflow: mesh needs u16 indices") is the useful part
        return emit({"ok": False,
                     "error": (r.stderr or r.stdout or "mesh compile failed"
                               ).strip()[-4000:]})
    return emit({"ok": True, "bytes": os.path.getsize(dst),
                 "log": (r.stdout or "").strip()[-2000:]})


if __name__ == "__main__":
    main()
