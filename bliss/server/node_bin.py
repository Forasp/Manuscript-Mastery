#!/usr/bin/env python3
"""Where `node` is — resolved ONCE, verified, and never assumed.

WHY THIS FILE EXISTS
--------------------
On 2026-08-16 an agent stopped the dev server and restarted it "detached, with
the same arguments". The arguments were identical; the PATH was not. The new
process inherited a shell with no `node` on it. `serve.py` shells out to node
for every scene operation — compile, publish, author, sim, render — so the
server came up, answered `GET /api/ping` with `{"ok": true}`, and then returned

    HTTP 500 {"ok": false, "error": "node not installed"}

for every request that mattered. The agent's own suite had already finished
against the healthy server, so it honestly reported 20/20 and left the box in
the single worst state available: green on the liveness check, dead on the API.
It cost the next session a full diagnostic cycle to find.

The lesson is not "remember to start it from the right shell". A dependency
that is discovered at the point of use, one request at a time, will always be
discovered by whoever is least equipped to interpret the error. So:

  1. `find_node()` looks in more places than PATH, because PATH is exactly the
     thing that goes missing. On this host node lives at
     C:\\Program Files\\nodejs and is NOT on the default PATH.
  2. It VERIFIES by running `node --version`. A name on PATH that does not
     execute (a Windows Store stub, a stale shim, a dead symlink) is not node.
     This is the same failure shape as `python3` on this box, which resolves to
     a Store-install stub and is why serve.py spawns `sys.executable`.
  3. `serve.py` calls `require_node()` BEFORE it binds the port, so the process
     either serves a working API or does not exist. There is no third state.

Everything that spawns node goes through `NODE` from here, so there is one
answer to "which node" and the answer is an absolute path — which means the
child does not depend on the parent's PATH either.

Override with BLISS_NODE=/full/path/to/node when you need a specific one.
"""
import os
import shutil
import subprocess
import sys

# Well-known install locations, tried in order after PATH. Absolute paths only:
# the whole point is to not need PATH. Windows first — this repo's dev box and
# the deploy host are both Windows — then the usual POSIX prefixes so the CI
# container and any Linux clone keep working.
FALLBACKS = [
    r"C:\Program Files\nodejs\node.exe",
    r"C:\Program Files (x86)\nodejs\node.exe",
    os.path.expandvars(r"%LOCALAPPDATA%\Programs\nodejs\node.exe"),
    "/usr/local/bin/node",
    "/usr/bin/node",
    "/opt/homebrew/bin/node",
]


def _works(path):
    """True when `path --version` actually runs and prints something.

    Existence is not enough and being on PATH is not enough: the failure this
    module exists to prevent is a name that resolves and then does not work.
    """
    if not path:
        return False
    try:
        r = subprocess.run([path, "--version"], capture_output=True, text=True,
                           timeout=20)
    except (OSError, subprocess.SubprocessError):
        return False
    return r.returncode == 0 and r.stdout.strip().startswith("v")


def find_node():
    """Absolute path to a node that runs, or None. Order: BLISS_NODE, PATH,
    then the well-known installs."""
    env = os.environ.get("BLISS_NODE")
    if env and _works(env):
        return os.path.abspath(env)
    on_path = shutil.which("node")
    if on_path and _works(on_path):
        return os.path.abspath(on_path)
    for cand in FALLBACKS:
        if cand and os.path.isfile(cand) and _works(cand):
            return os.path.abspath(cand)
    return None


def node_version(path):
    try:
        r = subprocess.run([path, "--version"], capture_output=True, text=True,
                           timeout=20)
        return r.stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return "?"


# Resolved at import. Callers spawn `[NODE, script, ...]`; when nothing was
# found this stays the bare name so the existing FileNotFoundError handling
# still produces its "node not installed" message rather than a TypeError.
# serve.py refuses to start in that case, so in the supported path NODE is
# always an absolute, verified interpreter.
NODE = find_node() or "node"
HAVE_NODE = NODE != "node"


def require_node(stream=sys.stderr):
    """Startup gate. True when node is usable; otherwise print the whole story
    and let the caller refuse to start.

    Loud on purpose. The state this prevents is a silent one, so its
    replacement must be impossible to skim past.
    """
    if HAVE_NODE:
        return True
    stream.write(
        "\n"
        "  ############################################################\n"
        "  ##  REFUSING TO START: no working `node` found.           ##\n"
        "  ############################################################\n"
        "\n"
        "  The dev server shells out to node for EVERY scene operation:\n"
        "  compile, publish, author, sim and render. Without it this process\n"
        "  would answer /api/ping happily and return\n"
        "      HTTP 500 {\"ok\": false, \"error\": \"node not installed\"}\n"
        "  for every request that does real work. That state has already cost\n"
        "  this project a full diagnostic cycle (see server/node_bin.py), so\n"
        "  the server does not enter it.\n"
        "\n"
        "  Looked at, in order: $BLISS_NODE, `node` on PATH, then\n"
        + "".join(f"      {c}\n" for c in FALLBACKS) +
        "\n"
        "  FIX (pick one):\n"
        "    * Start the server the ONE supported way, which sets the PATH up\n"
        "      for you:   the host's start-up script (see docs/shipping.md)\n"
        "    * Or point this run at an interpreter directly:\n"
        "        BLISS_NODE=\"C:\\Program Files\\nodejs\\node.exe\" \\\n"
        "          python server/serve.py --root build/web --port 8300\n"
        "\n"
        "  Static-only serving with a dead API is available on purpose with\n"
        "  --allow-no-node. Do not use it to make this message go away.\n"
        "\n")
    stream.flush()
    return False
