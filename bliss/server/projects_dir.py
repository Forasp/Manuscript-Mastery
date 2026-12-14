"""WHERE PROJECTS LIVE — the one answer every Python door uses.

For most of the engine's life the answer was `<engine>/projects/`, written as a
literal in serve.py, agent_ops.py, the node tools and the suites. A game that
lives in its own repository (Bliss as a submodule) keeps its project in ITS
tree, so it had to junction a folder into the engine's to be seen at all.

`BLISS_PROJECTS_DIR` (or `serve.py --projects-dir`, which sets it for every
child process the server spawns) is a list of entries, separated by the
platform's path separator (`;` on Windows, `:` elsewhere). Each entry is
either

  * a directory OF projects (each sub-directory with a project.json is one,
    named by its directory), or
  * a project itself (it holds project.json): one project, named by the
    `name` in its project.json, falling back to its directory's name.

`<engine>/projects/` is always searched LAST, so setting the variable adds
places and never hides anything that was visible before. A name is looked up
in order and the first entry that has it wins. New projects (the editor's
"new project", the suites' scratch clones) are created in the FIRST directory
of projects in the list, which is `<engine>/projects/` unless an entry names
another.

A project mounted as an entry of its own cannot be renamed or deleted through
the server: its folder belongs to whoever pointed the server at it (a game's
repository, typically), and moving or removing it would edit their checkout.

tools/projects_dir.js is this module's twin for the node side and must agree
with it rule for rule; tests/e2e_projects_dir.js holds them to that.
"""
import json
import os
import re

ENV = "BLISS_PROJECTS_DIR"
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT = os.path.join(REPO, "projects")
SAFE_PROJECT = re.compile(r"^[\w\-]{1,32}$")


def _norm(p):
    return os.path.normcase(os.path.abspath(p))


def entries():
    """The configured entries, absolute, in search order, <engine>/projects
    last and never twice."""
    raw = os.environ.get(ENV, "")
    out, seen = [], set()
    for e in raw.split(os.pathsep) + [DEFAULT]:
        e = e.strip()
        if not e:
            continue
        e = os.path.abspath(os.path.expanduser(e))
        if _norm(e) in seen:
            continue
        seen.add(_norm(e))
        out.append(e)
    return out


def _mounted_name(d):
    """The name of a project that is an entry by itself, or None if `d` is
    not one."""
    pj = os.path.join(d, "project.json")
    if not os.path.isfile(pj):
        return None
    try:
        with open(pj, encoding="utf-8") as f:
            name = json.load(f).get("name")
    except (OSError, ValueError, AttributeError):
        name = None
    if isinstance(name, str) and SAFE_PROJECT.match(name):
        return name
    base = os.path.basename(os.path.normpath(d))
    return base if SAFE_PROJECT.match(base) else None


def roots():
    """[(path, kind)] with kind "dir" (holds projects) or "project" (is one)."""
    out = []
    for e in entries():
        out.append((e, "project" if _mounted_name(e) else "dir"))
    return out


def primary():
    """Where a NEW project is created: the first directory of projects."""
    for path, kind in roots():
        if kind == "dir":
            return path
    return DEFAULT


def find(name):
    """The directory of an EXISTING project called `name`, or None."""
    if not SAFE_PROJECT.match(name or ""):
        return None
    for path, kind in roots():
        if kind == "project":
            if _mounted_name(path) == name:
                return path
        else:
            d = os.path.join(path, name)
            if os.path.isdir(d):
                return d
    return None


def project_path(name, *sub):
    """Where project `name` is — or, for a name no entry has, where it would
    be created. The drop-in for the old os.path.join(PROJECTS_DIR, name, ...).
    The caller validates the name (SAFE_PROJECT) as it always did."""
    base = find(name) or os.path.join(primary(), name)
    return os.path.join(base, *sub) if sub else base


def is_mounted(name):
    """True when `name` is an entry of its own (rename/delete refused)."""
    d = find(name)
    if d is None:
        return False
    return any(kind == "project" and _norm(path) == _norm(d)
               for path, kind in roots())


def listing():
    """[(name, dir)] of every project with a project.json, in search order,
    the first of each name only."""
    out, seen = [], set()
    for path, kind in roots():
        if kind == "project":
            name = _mounted_name(path)
            if name and name not in seen:
                seen.add(name)
                out.append((name, path))
            continue
        if not os.path.isdir(path):
            continue
        for d in sorted(os.listdir(path)):
            full = os.path.join(path, d)
            if d in seen or not os.path.isfile(os.path.join(full, "project.json")):
                continue
            seen.add(d)
            out.append((d, full))
    return out


def display(p):
    """A path for a message: relative to the engine when it is inside it,
    absolute otherwise (os.path.relpath raises across Windows drives)."""
    try:
        rel = os.path.relpath(p, REPO)
    except ValueError:
        return p
    return p if rel.startswith("..") else rel


def describe():
    """One line per entry, for the server's start-up banner."""
    return ["%s (%s)" % (path, "project " + _mounted_name(path)
                         if kind == "project" else "projects")
            for path, kind in roots()]


if __name__ == "__main__":
    # `python server/projects_dir.py [name ...]` prints the resolution as JSON, in the
    # shape tools/projects_dir.js prints it, so the suite can compare the twins.
    import sys
    print(json.dumps({
        "roots": [{"path": p, "kind": k} for p, k in roots()],
        "primary": primary(),
        "listing": [{"name": n, "dir": d} for n, d in listing()],
        "find": {n: find(n) for n in sys.argv[1:]},
    }))
