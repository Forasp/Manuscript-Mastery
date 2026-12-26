#!/usr/bin/env python3
"""Bliss Engine game builder — project scenes → one self-contained .html.

Bundles the single-file engine (bliss.js with the wasm inlined), the shell
page, the mesh assets, THE SPRITES, THE AUDIO CLIPS, and one or more compiled
.bsb scenes into a single HTML file that boots STRAIGHT INTO PLAY MODE on the
starting scene. Project settings (title, icon, heap budgets) come from
project.json when given. Host the output on any static web server — it needs
nothing else.

WHY SPRITES AND AUDIO ARE IN THAT LIST, AND WERE NOT
---------------------------------------------------
"Self-contained" was true of a 3D game and quietly false of a 2D one. Meshes
and scenes were embedded; sprites were not mentioned in this file at all, so a
built page still fetched `sprites/<name>.png` RELATIVELY, and a 2D game rendered
a blank board anywhere the output did not happen to sit next to a sprite
directory. Audio had the same shape: `audio/<name>.wav`, same relative fetch.

That was live and visible. The same built file rendered correctly out of
build/web/ — where a publish had staged sprites for other reasons — and gave 400
on every texture out of /api/dist/. One file, two behaviours, decided by a
directory it was never told about.

It is engine work rather than one game's problem, and the standing test settles
it in one line: any game cannot ship a standalone build at all without this.
Nothing here knows what any game is.

Bytes: base64 costs the usual 4/3 of whatever is given, so the page is as big as
its assets — a game's art and voice decide it. --sprites takes .png AND .webp (a
lossy WebP of painted art is a tenth of its PNG; the shells name the data: URI's
type from the bytes, so either works), and a sprite named in both ships the
smaller, exactly as a clip does. Which art may be lossy is the game's call, made
where it compresses its masters, not here. MUSIC should not be WAV: a few minutes of score made
a page tens of MB, so --audio takes .ogg (Opus) and .mp3 as well — the shells
decode whatever bytes they are given (decodeAudioData) — and a clip named in
two formats ships the smaller. A pack is embedded whole rather than filtered
against the scenes because a sprite name is a DataTable string inside a .bsb and
a clip name likewise — reading them back out would put a second, silent copy of
the shells' name resolution in here, and the failure mode of getting it wrong is
an asset missing from a shipped build.

Usage:
  python3 tools/build_game.py <single_file_build_dir> <shell.html> <out.html>
          --start <scene_name> --scenes <a.bsb> [b.bsb ...]
          [--assets <x.bmesh> ...] [--sprites <x.png|x.webp> ...]
          [--audio <x.wav|x.ogg|x.mp3> ...] [--materials <x.bmat> ...]
          [--project-json <project.json>] [--audio-base <url>]

AUDIO BOOT SET (G11). A project.json `audio_boot` list names the clips to EMBED; every
other clip is written beside the page (<out dir>/audio/<file>) and fetched when first
played, so a game with an hour of room audio does not carry all of it in base64 at boot.
Without `audio_boot` every clip is embedded (a page that must open from disk with no
server). --audio-base adds a URL the page tries first for those files (the dev server's
project route). The page gets an index of which file each clip is (BLISS_AUDIO_FILES),
so it fetches exactly that one.
"""
import base64
import json
import os
import re
import sys
from html import escape as html_escape

# project.json keys the game SHELL reads (window.BLISS_PROJECT): the project's
# action table and its caps (the engine's pool sizes, set before boot).
# publish_project.js copies the same keys into the dev server's published index.
# See docs/project-json.md.
PROJECT_SHELL_KEYS = ("actions", "caps", "nav", "camera", "lighting_model", "lighting", "name", "title", "captions", "accessibility", "web", "residency", "audio_stream")


def parse_args(argv):
    build_dir, page, out = argv[1:4]
    args = {"scenes": [], "assets": [], "sprites": [], "audio": [], "audio_base": None,
            "materials": [], "start": "", "project_json": ""}
    lists = ("scenes", "assets", "sprites", "audio", "materials")
    key = None
    for a in argv[4:]:
        if a == "--scenes":
            key = "scenes"
        elif a == "--assets":
            key = "assets"
        elif a == "--sprites":
            key = "sprites"
        elif a == "--audio":
            key = "audio"
        elif a == "--materials":
            key = "materials"
        elif a == "--audio-base":
            key = "audio_base"
        elif a == "--start":
            key = "start"
        elif a == "--project-json":
            key = "project_json"
        elif key in lists:
            args[key].append(a)
        elif key:
            args[key] = a
            key = None
    return build_dir, page, out, args


def main():
    if len(sys.argv) < 5:
        print(__doc__)
        sys.exit(2)
    build_dir, page, out, args = parse_args(sys.argv)
    if not args["scenes"]:
        print("error: no scenes given")
        sys.exit(2)

    settings = {}
    if args["project_json"] and os.path.isfile(args["project_json"]):
        with open(args["project_json"], encoding="utf-8") as f:
            settings = json.load(f)

    # UTF-8 explicitly: the shells and the op executor contain non-ASCII, and
    # the platform default is cp1252 on Windows.
    html = open(page, encoding="utf-8").read()
    js = open(os.path.join(build_dir, "bliss.js"), encoding="utf-8").read()
    marker = '<script src="bliss.js"></script>'
    assert marker in html, f"marker not found in {page}"

    def pack(paths):
        """{stem: base64} — the shells resolve every asset class by NAME, so the
        stem is the key, exactly as a directory of files would give.

        A stem given twice (clip.wav AND clip.ogg, art.png AND art.webp) keeps
        the SMALLER file: the shells hand clip bytes to decodeAudioData, which
        takes WAV, Ogg Opus and MP3 alike, and name a sprite's data: URI from its
        signature, so the compressed twin is the one worth shipping."""
        out, size = {}, {}
        for p in paths:
            if not os.path.isfile(p):
                continue
            stem = os.path.splitext(os.path.basename(p))[0]
            n = os.path.getsize(p)
            if stem in size and size[stem] <= n:
                continue
            size[stem] = n
            out[stem] = base64.b64encode(open(p, "rb").read()).decode()
        return out

    meshes = pack(args["assets"])
    sprites = pack(args["sprites"])
    # THE BOOT SET (G11): embed what the project names in audio_boot; ship the rest
    # beside the page and let it fetch them. No audio_boot: embed everything, as before.
    boot = settings.get("audio_boot")
    audio_files = {}
    if isinstance(boot, list):
        keep = set(str(n) for n in boot)
        best = {}
        for p in args["audio"]:
            if not os.path.isfile(p):
                continue
            stem = os.path.splitext(os.path.basename(p))[0]
            if stem not in best or os.path.getsize(p) < os.path.getsize(best[stem]):
                best[stem] = p
        lazy_dir = os.path.join(os.path.dirname(os.path.abspath(out)), "audio")
        for stem, p in best.items():
            if stem in keep:
                continue
            os.makedirs(lazy_dir, exist_ok=True)
            dst = os.path.join(lazy_dir, os.path.basename(p))
            with open(p, "rb") as fi, open(dst, "wb") as fo:
                fo.write(fi.read())
            audio_files[stem] = os.path.basename(p)
        audio = pack([best[s] for s in best if s in keep])
    else:
        audio = pack(args["audio"])
    # MATERIALS (.bmat, docs/decisions.md > Materials) and the image maps each names, which
    # live beside it. A map becomes a data: URI keyed by its file name, the same name the
    # .bmat uses, so the shells resolve it exactly as they resolve a published file.
    materials, textures = {}, {}
    mime = {".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".webp": "image/webp", ".avif": "image/avif"}
    for p in args["materials"]:
        if not os.path.isfile(p):
            continue
        try:
            d = json.load(open(p, encoding="utf-8"))
        except ValueError:
            print(f"warning: {p} is not valid JSON; skipped")
            continue
        materials[os.path.splitext(os.path.basename(p))[0]] = d
        names = [d.get(k) or "" for k in ("base_map", "normal_map", "orm_map", "emissive_map")]
        for k in ("base_maps", "normal_maps", "orm_maps", "emissive_maps"):     # variants
            names += [f for f in (d.get(k) or []) if isinstance(f, str)]
        w = d.get("wear")                                                       # the wear layer's mask (docs/lighting.md ▸ Wear)
        if isinstance(w, dict) and isinstance(w.get("map"), str):
            names.append(w["map"])
        for f in names:
            src = os.path.join(os.path.dirname(p), f)
            ext = os.path.splitext(f)[1].lower()
            if (f and f not in textures and ext in mime and os.path.basename(f) == f
                    and os.path.isfile(src)):
                textures[f] = ("data:" + mime[ext] + ";base64,"
                               + base64.b64encode(open(src, "rb").read()).decode())
    scenes = {os.path.splitext(os.path.basename(s))[0]:
              base64.b64encode(open(s, "rb").read()).decode()
              for s in args["scenes"]}
    start = args["start"] or next(iter(scenes))
    title = settings.get("title") or start
    heaps = settings.get("heaps") or {}
    icon = settings.get("icon") or ""
    # What a project declares for the SHELL (not the engine): passed through as
    # data, never interpreted here. See engine docs/project-json.md.
    project_shell = {k: settings[k] for k in PROJECT_SHELL_KEYS if settings.get(k) is not None}
    # PROJECT FONTS (docs/project-json.md ▸ Fonts): a built page carries each file's bytes
    # (BLISS_PROJECT.fonts[i].data, base64), nothing fetched. A missing one is left out, with a
    # warning; the page then draws that text in its UI font.
    if isinstance(settings.get("fonts"), list) and args["project_json"]:
        proj_dir = os.path.realpath(os.path.dirname(os.path.abspath(args["project_json"])))
        fonts = []
        for f in settings["fonts"]:
            family, src = str((f or {}).get("family", "")).strip(), str((f or {}).get("src", ""))
            p = os.path.realpath(os.path.join(proj_dir, src))
            if (not family or not src or not p.startswith(proj_dir + os.sep)
                    or os.path.splitext(p)[1].lower() not in (".ttf", ".otf", ".woff", ".woff2")
                    or not os.path.isfile(p)):
                print(f"warning: font {family!r} ({src}) left out: missing, outside the project or not a font")
                continue
            e = {"family": family, "src": src,
                 "data": base64.b64encode(open(p, "rb").read()).decode()}
            for k in ("weight", "style"):
                if f.get(k) is not None:
                    e[k] = str(f[k])
            if f.get("features") is not None:
                e["features"] = f["features"]         # OpenType features (the shells read them)
            if f.get("after_boot"):
                e["after_boot"] = True              # registered once the first frame is up (game.html)
            fonts.append(e)
        project_shell["fonts"] = fonts
    # THE DOCUMENT VIEW'S LAYOUTS (docs/docview.md): assets/docview/<name>.json, carried whole as
    # BLISS_PROJECT.docview.layouts (their images are sprites, embedded with the rest)
    if args["project_json"]:
        rdir = os.path.join(os.path.dirname(os.path.abspath(args["project_json"])), "assets", "docview")
        layouts = {}
        for f in sorted(os.listdir(rdir)) if os.path.isdir(rdir) else []:
            if f.endswith(".json"):
                try:
                    with open(os.path.join(rdir, f), encoding="utf-8") as fh:
                        layouts[f[:-5]] = json.load(fh)
                except ValueError as e:
                    print(f"warning: document layout {f} is not JSON ({e}); left out")
        # the backgrounds' sidecars beside the sprites, with the image's pixel size (tools/publish_project.js)
        sdir = os.path.join(os.path.dirname(os.path.abspath(args["project_json"])), "assets", "sprites")
        for f in sorted(os.listdir(sdir)) if os.path.isdir(sdir) else []:
            if not f.endswith(".docview.json"):
                continue
            name = f[:-len(".docview.json")]
            png = os.path.join(sdir, name + ".png")
            size = None
            try:
                with open(png, "rb") as fh:
                    head = fh.read(24)
                if len(head) == 24 and head[12:16] == b"IHDR":
                    size = [int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")]
            except OSError:
                pass
            if not size:
                print(f"warning: document layout {f}: no {name}.png beside it; left out")
                continue
            try:
                with open(os.path.join(sdir, f), encoding="utf-8") as fh:
                    lay = json.load(fh)
                layouts[name] = dict({"image": name}, **lay, size=size)
            except ValueError as e:
                print(f"warning: document layout {f} is not JSON ({e}); left out")
        # ...and the project's own forms and fonts for them (project.json "docview")
        with open(args["project_json"], encoding="utf-8") as fh:
            own = json.load(fh).get("docview") or {}
        if layouts or own:
            project_shell["docview"] = {**own, "layouts": layouts}

    # a build with a data pack has it beside bliss.js (CMakeLists ▸ BLISS_DATA_PACK)
    data_pack = os.path.join(build_dir, "game_data.bdp")
    data_pack = data_pack if os.path.isfile(data_pack) else None
    embed = ("<script>\n"
             f"window.BLISS_EMBEDDED_ASSETS = {json.dumps(meshes)};\n"
             + (f"window.BLISS_EMBEDDED_SPRITES = {json.dumps(sprites)};\n"
                if sprites else "")
             + (f"window.BLISS_EMBEDDED_AUDIO = {json.dumps(audio)};\n"
                if audio else "")
             + (f"window.BLISS_EMBEDDED_MATERIALS = {json.dumps(materials)};\n"
                f"window.BLISS_EMBEDDED_TEXTURES = {json.dumps(textures)};\n"
                if materials else "")
             + (f"window.BLISS_AUDIO_FILES = {json.dumps(audio_files)};\n"
                if audio_files else "")
             + (f"window.BLISS_AUDIO_BASES = {json.dumps([args['audio_base'], 'audio/'])};\n"
                if args["audio_base"] and audio_files else "")
             # the game's DATA PACK (docs/shipping.md ▸ The data pack), inline: nothing fetched
             + (f"window.BLISS_DATA_PACK_B64 = {json.dumps(base64.b64encode(open(data_pack, 'rb').read()).decode())};\n"
                if data_pack else "")
             + f"window.BLISS_EMBEDDED_SCENES = {json.dumps(scenes)};\n"
             f"window.BLISS_START_SCENE = {json.dumps(start)};\n"
             f"window.BLISS_GAME_TITLE = {json.dumps(title)};\n"
             # the project's own shell data: its action table and caps
             # (game.html ▸ projectCfg); screens are the game's, not data here
             + (f"window.BLISS_PROJECT = {json.dumps(project_shell)};\n" if project_shell else "")
             + (f"window.BLISS_HEAPS = {json.dumps(heaps)};\n" if heaps else "")
             + f"window.BLISS_SIM_HZ = {int(settings.get('sim_hz') or 10)};\n"
             + f"window.BLISS_NET_DELAY = {max(1, min(6, int(settings.get('net_input_delay_ticks') or 2)))};\n"
             # the physics model (project.json "physics_model": "simple" | "advanced")
             + f"window.BLISS_PHYSICS_MODEL = {json.dumps('advanced' if settings.get('physics_model') == 'advanced' else 'simple')};\n"
             + f"window.BLISS_PHYSICS_SUBSTEPS = {max(0, min(64, int(settings.get('physics_substeps') or 0)))};\n"
             # the settle budget; null keeps the engine's default
             + f"window.BLISS_PHYSICS_AWAKE_BUDGET = {json.dumps(None if settings.get('physics_awake_budget') is None else max(0, int(settings.get('physics_awake_budget'))))};\n"
             + "</script>\n")

    # the WebGPU backend ships inline for the same reason — and the advanced lighting
    # model beside it (shell/rhi_lighting.js)
    for name in ("rhi_webgpu.js", "rhi_lighting.js"):
        gpu_tag = f'<script src="{name}"></script>'
        gpu_src = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                               "shell", name)
        if gpu_tag in html and os.path.isfile(gpu_src):
            html = html.replace(gpu_tag, "<script>\n" + open(gpu_src, encoding="utf-8").read()
                                + "\n</script>", 1)

    # …and the drop-in session transport (shell/bliss_net.js), for the same reason
    net_tag = '<script src="bliss_net.js"></script>'
    net_src = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                           "shell", "bliss_net.js")
    if net_tag in html and os.path.isfile(net_src):
        html = html.replace(net_tag, "<script>\n" + open(net_src, encoding="utf-8").read()
                            + "\n</script>", 1)

    # the audio layer (shell/bliss_audio.js, shared by both shells) ships inline too
    aud_tag = '<script src="bliss_audio.js"></script>'
    aud_src = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                           "shell", "bliss_audio.js")
    if aud_tag in html and os.path.isfile(aud_src):
        html = html.replace(aud_tag, "<script>\n" + open(aud_src, encoding="utf-8").read()
                            + "\n</script>", 1)

    # ...the downloads' pool (shell/bliss_downloads.js: every request in 64 slots)
    dl_tag = '<script src="bliss_downloads.js"></script>'
    dl_src = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                          "shell", "bliss_downloads.js")
    if dl_tag in html and os.path.isfile(dl_src):
        html = html.replace(dl_tag, "<script>\n" + open(dl_src, encoding="utf-8").read()
                            + "\n</script>", 1)

    # ...and the player page's diagnostics (shell/bliss_diag.js: messages, copy details)
    diag_tag = '<script src="bliss_diag.js"></script>'
    diag_src = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                            "shell", "bliss_diag.js")
    if diag_tag in html and os.path.isfile(diag_src):
        html = html.replace(diag_tag, "<script>\n" + open(diag_src, encoding="utf-8").read()
                            + "\n</script>", 1)

    # the op executor ships inline too — a built page has no server to fetch it
    ops_tag = '<script src="scene_ops.js"></script>'
    ops_src = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           "scene_ops.js")
    if ops_tag in html and os.path.isfile(ops_src):
        html = html.replace(ops_tag, "<script>\n" + open(ops_src, encoding="utf-8").read()
                            + "\n</script>", 1)

    # THE TITLE IS THE GAME'S. This used to PREPEND, so a built game's tab
    # read "<game> — Bliss Editor": the engine's name, in the window
    # title, of a game handed to a player. Which shell the page was built
    # from is an internal detail of how it was made and belongs nowhere a
    # player can see.
    html = re.sub(r"<title>.*?</title>",
                  lambda m: "<title>" + html_escape(title) + "</title>",
                  html, count=1, flags=re.S)

    # WHAT MAKES A PAGE A SHIPPED GAME, SAID EARLY. The embed block below
    # lands where bliss.js was, at the END of the body, and everything before
    # it has already been parsed and can already have been painted — which is
    # how a player opening a built game spent the first second and a half
    # looking at the Bliss editor's menu bar, scene graph and inspector
    # before the shell's own boot code hid them. The shells decide their
    # chrome off this flag, so the flag has to exist before there is any
    # chrome to decide about, and the only place earlier than 'the first
    # element of the body' is <head>.
    #
    # BLISS_GAME_TITLE rides along for the same reason: the boot curtain
    # names the game, and it is on screen long before the embed block is.
    head_early = ("<script>\n"
                  "window.BLISS_SHIPPED = 1;\n"
                  f"window.BLISS_GAME_TITLE = {json.dumps(title)};\n"
                  "</script>\n")
    if icon.startswith("data:image/"):
        head_early += f'<link rel="icon" href="{icon}">\n'
    html = html.replace("</head>", head_early + "</head>", 1)
    open(out, "w", encoding="utf-8").write(
        html.replace(marker, embed + "<script>\n" + js + "\n</script>"))
    print(f"built {out} ({os.path.getsize(out)//1024} KB: engine + "
          f"{len(meshes)} assets + {len(sprites)} sprites + "
          f"{len(audio)} clips" + (f" (+{len(audio_files)} beside the page)" if audio_files else "")
          + f" + {len(materials)} materials + {len(scenes)} scene(s), start '{start}'"
          + (", custom heaps" if heaps else "")
          + (", icon" if icon else "") + ")")


if __name__ == "__main__":
    main()
