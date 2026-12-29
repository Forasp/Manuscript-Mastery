#!/usr/bin/env python3
"""The dev server's write caps and project assets (python tests/serve_put_cap_test.py).

2026-12-11, the editor-rooms test on a game's 32-room house:
  - the editor's save of the game's main scene (its .bscene XML, 42.7 MB) was refused 413 at an 8 MB cap for every PUT;
  - the game's cover maps (cover_<book>_normal.avif / _orm / _unid, a book id up to 43 characters) were refused 400 as
    "bad name": .avif was not a project asset type and names were capped at 64 characters.
Checks, on a server run in this process over a temporary user store and a temporary project (the box's own
server/users.json and projects are never read or written):
  1. a 25 MB scene PUT is saved, byte for byte;
  2. a 9 MB PUT that is not a scene is still refused 413 (the 8 MB cap for everything else stands), and says its cap;
  3. a project asset .avif with a long name is served (200, its bytes); a missing one answers 404, not 400;
  4. a name that is not an asset type still answers 400;
  5. GET /api/psprites/<name>.png?project=P serves the project's own sprite (the editor's fallback: a game's web build
     stages no projects/<name>/sprites); a missing one 404, no project or a non-.png name 400.
"""
import functools
import http.client
import http.server
import json
import os
import shutil
import sys
import tempfile
import threading

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "server"))


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


def ok(msg):
    print("  ok - " + msg)


def main():
    tmp = tempfile.mkdtemp(prefix="bliss_put_cap_")
    try:
        proj = os.path.join(tmp, "Capped")
        for sub in ("scenes", "assets", "sprites"):
            os.makedirs(os.path.join(proj, sub))
        with open(os.path.join(proj, "project.json"), "w", encoding="utf-8") as f:
            json.dump({"name": "Capped"}, f)
        long_name = "cover_narrative-of-the-life-of-frederick-douglass_normal_unid.avif"   # 66 characters
        avif = os.urandom(4096)
        with open(os.path.join(proj, "assets", long_name), "wb") as f:
            f.write(avif)
        png = b"\x89PNG\r\n\x1a\n" + os.urandom(512)
        with open(os.path.join(proj, "sprites", "hud_menu_bag.png"), "wb") as f:
            f.write(png)

        import projects_dir
        os.environ[projects_dir.ENV] = proj
        import users
        users.STORE = os.path.join(tmp, "users.json")
        users.bootstrap_admin()
        import serve

        web = os.path.join(tmp, "web")
        os.makedirs(web)
        handler = functools.partial(serve.BlissHandler, directory=web)
        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        port = srv.server_address[1]
        threading.Thread(target=srv.serve_forever, daemon=True).start()

        def req(method, path, body=None, headers=None):
            c = http.client.HTTPConnection("127.0.0.1", port, timeout=120)
            c.request(method, path, body=body, headers=headers or {})
            r = c.getresponse()
            data = r.read()
            hdrs = dict(r.getheaders())
            c.close()
            return r.status, data, hdrs

        st, data, hdrs = req("POST", "/api/login", json.dumps({"user": "admin", "pass": "password"}),
                             {"Content-Type": "application/json"})
        cookie = hdrs.get("Set-Cookie", "").split(";", 1)[0]
        if st != 200 or not cookie:
            fail("login as admin / password: %d %r" % (st, data[:200]))
        auth = {"Cookie": cookie}

        # 1. a 25 MB scene
        scene = (b"<scene name=\"big\">\n" + b"<o name=\"x\" pos=\"0 0 0\"/>\n" * 1000000)[:25 * 1024 * 1024]
        scene = scene + b" " * (25 * 1024 * 1024 - len(scene))
        st, data, _ = req("PUT", "/api/scenes/big.bscene?project=Capped", scene,
                          dict(auth, **{"Content-Type": "application/octet-stream"}))
        if st != 200:
            fail("a 25 MB scene PUT: %d %r" % (st, data[:200]))
        with open(os.path.join(proj, "scenes", "big.bscene"), "rb") as f:
            if f.read() != scene:
                fail("the 25 MB scene was not saved byte for byte")
        ok("a 25 MB scene is saved, byte for byte (the editor's save of a game's main scene)")

        # 2. anything else over 8 MB is still refused
        st, data, _ = req("PUT", "/api/passets/huge.png?project=Capped", b"\0" * (9 * 1024 * 1024),
                          dict(auth, **{"Content-Type": "application/octet-stream"}))
        if st != 413:
            fail("a 9 MB asset PUT: %d, want 413" % st)
        if json.loads(data.decode("utf-8")).get("max_bytes") != 8 * 1024 * 1024:
            fail("the 413 does not name the 8 MB cap: %r" % data[:200])
        ok("a 9 MB asset PUT is still refused 413, naming its 8 MB cap")

        # 3. a long-named .avif asset is served; a missing one is 404
        st, data, _ = req("GET", "/api/passets/%s?project=Capped" % long_name, headers=auth)
        if st != 200 or data != avif:
            fail("GET the %d-character .avif asset: %d" % (len(long_name), st))
        st, _, _ = req("GET", "/api/passets/cover_missing-book_orm.avif?project=Capped", headers=auth)
        if st != 404:
            fail("GET a missing .avif asset: %d, want 404" % st)
        ok("a %d-character .avif project asset is served; a missing one answers 404" % len(long_name))

        # 4. not an asset type: still a bad name
        st, _, _ = req("GET", "/api/passets/notes.exe?project=Capped", headers=auth)
        if st != 400:
            fail("GET a .exe 'asset': %d, want 400" % st)
        ok("a name that is no asset type still answers 400")

        # 5. a project's own sprite, live (the editor's fallback when no per-project publish staged it)
        st, data, hdrs = req("GET", "/api/psprites/hud_menu_bag.png?project=Capped", headers=auth)
        if st != 200 or data != png or hdrs.get("Content-Type") != "image/png":
            fail("GET a project sprite: %d %r" % (st, hdrs.get("Content-Type")))
        st, _, _ = req("GET", "/api/psprites/hud_res_silver.png?project=Capped", headers=auth)
        if st != 404:
            fail("GET a missing project sprite: %d, want 404" % st)
        st, _, _ = req("GET", "/api/psprites/hud_menu_bag.png", headers=auth)
        if st != 400:
            fail("GET a sprite with no project: %d, want 400" % st)
        st, _, _ = req("GET", "/api/psprites/notes.exe?project=Capped", headers=auth)
        if st != 400:
            fail("GET a non-png 'sprite': %d, want 400" % st)
        ok("a project's own sprite is served (image/png); missing 404; no project or not a .png 400")

        # 6. not the project's own: the staged copy, then the shared library (the editor's one request finds it)
        staged = b"\x89PNG staged"
        shared = b"\x89PNG shared"
        os.makedirs(os.path.join(web, "projects", "Capped", "sprites"))
        os.makedirs(os.path.join(web, "sprites"))
        with open(os.path.join(web, "projects", "Capped", "sprites", "hud_res_gold.png"), "wb") as f:
            f.write(staged)
        for n, b in (("hud_res_gold.png", shared), ("circle.png", shared), ("hud_menu_bag.png", shared)):
            with open(os.path.join(web, "sprites", n), "wb") as f:
                f.write(b)
        st, data, _ = req("GET", "/api/psprites/hud_res_gold.png?project=Capped", headers=auth)
        if st != 200 or data != staged:
            fail("GET a sprite only staged: %d %r" % (st, data[:20]))
        st, data, _ = req("GET", "/api/psprites/circle.png?project=Capped", headers=auth)
        if st != 200 or data != shared:
            fail("GET a shared-library sprite: %d %r" % (st, data[:20]))
        st, data, _ = req("GET", "/api/psprites/hud_menu_bag.png?project=Capped", headers=auth)
        if st != 200 or data != png:
            fail("the project's own sprite no longer wins over the shared one: %d %r" % (st, data[:20]))
        st, _, _ = req("GET", "/api/psprites/hud_res_silver.png?project=Capped", headers=auth)
        if st != 404:
            fail("GET a sprite missing everywhere: %d, want 404" % st)
        st, _, _ = req("GET", "/api/psprites/circle.png?project=..", headers=auth)
        if st == 200:
            fail("GET with project=.. served a file")
        ok("not the project's own: the staged copy, then the shared library; the project's own wins; missing everywhere 404")

        srv.shutdown()
        print("PASS")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
