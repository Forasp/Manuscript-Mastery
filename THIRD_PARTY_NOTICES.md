# Third-party notices

This repository and the builds made from it contain the third-party material below. Everything not listed here is covered by `LICENSE`.

---

## 1. Fonts: SIL Open Font License 1.1

Each font sits beside its `OFL.txt` (in `art/fonts/<family>/`; the 10 families marked *shipped* are also in `project/assets/fonts/<family>/` and are in the game build). The fonts are unmodified. Fonts used only in `art/` are used to render book covers and documents into textures; rendered images are not restricted by the OFL.

| Family | Copyright | Reserved Font Name | In the build |
|---|---|---|---|
| Architects Daughter | © 2010 Kimberly Geswein | — | shipped |
| Caveat | © 2014 The Caveat Project Authors | — | shipped |
| Cedarville Cursive | © 2010 Kimberly Geswein | — | shipped |
| Cinzel | © 2020 The Cinzel Project Authors | — | shipped |
| Cormorant | © 2015 the Cormorant Project Authors | — | shipped |
| Courier Prime | © 2015 The Courier Prime Project Authors | — | art only |
| EB Garamond | © 2017 The EB Garamond Project Authors | — | shipped |
| Gochi Hand | © 2011 Juan Pablo del Peral | "Gochi", "Gochi Hand" | shipped |
| IM FELL English | © 2010 Igino Marini | — | art only |
| IM FELL English SC | © 2010 Igino Marini | — | art only |
| Kalam | © 2014 Indian Type Foundry | — | shipped |
| Kaushan Script | © 2011 Pablo Impallari, Igino Marini | "Kaushan Script" | shipped |
| Libre Baskerville | © 2012 The Libre Baskerville Project Authors | "Libre Baskerville" | art only |
| Space Grotesk | © 2020 The Space Grotesk Project Authors | — | shipped |
| Uncial Antiqua | © 2011 Brian J. Bonislawsky DBA Astigmatic | "Uncial Antiqua" | art only |
| UnifrakturMaguntia | © 2010 j. 'mach' wust; © 2009 Peter Wiegel | "UnifrakturMaguntia" | art only |

The full licence text is in each `OFL.txt`. (OFL condition: the fonts may be bundled and redistributed with software, but **may not be sold on their own**, and a modified version may not use a Reserved Font Name.)

## 2. Build-toolchain runtime (in the web and native builds, not in the repository)

The repository contains no third-party source code. The **web build** made with **Emscripten** includes the toolchain's runtime:

| Component | Licence |
|---|---|
| Emscripten JavaScript runtime and glue (`bliss.js`) | MIT / University of Illinois NCSA (dual) |
| musl libc (Emscripten's C library) | MIT |
| LLVM libc++, libc++abi, compiler-rt | Apache-2.0 WITH LLVM-exception |

Their notices go into a `THIRD_PARTY_NOTICES` file **shipped with each web build** (the itch/web package), copied from the Emscripten SDK version used (`emsdk/upstream/emscripten/LICENSE` and `system/lib/*/LICENSE*`). The web release package carries a copy of them, taken from the Emscripten SDK version used. Native builds link the platform's C++ runtime (MSVC on Windows, GCC/libstdc++ on Linux), whose terms allow distribution with programs.

## 3. Development tools (used by the repository, not distributed in builds)

| Tool | Licence | Used for |
|---|---|---|
| Playwright (npm `playwright`, the engine's `package.json`) | Apache-2.0 | Browser end-to-end tests (driving Microsoft Edge) |
| PyYAML | MIT | Writing import (`tools/import_writing.py`) and validators |
| NumPy | BSD-3-Clause | Art tools |
| Pillow | MIT-CMU (HPND) | The engine server's image handling |
| Blender | GPL-2.0-or-later (GPL-3 compatible) | Art build scripts (see `art/blender/scripts/LICENSE`) |
| CMake, Ninja, Python | BSD-3-Clause / Apache-2.0 / PSF | Build |

They are installed by the developer (none are vendored). **The Photon Realtime JavaScript SDK** is *not* included: `bliss/shell/photon_adapter.js` is our own adapter, and the SDK must be downloaded by whoever enables it, under Photon's terms.

## 4. Public-domain texts

The game's in-world library quotes real historical works, in extracts, as books on its shelves (for example the epilogue wing's 67 works and Flett's shelves). Each extract is either:
- **an old translation or edition that is in the public domain**: published before 1931, and its author and translator died long enough ago that the work is public domain by both the US and the life-plus-70 rule (each row's provenance records the death dates; for example, the 1880 Sayce revision was rejected because Sayce died in 1933); or
- **a new translation made for this project** from a public-domain source edition, where every English translation is still in copyright (marked "new tr." in the provenance, for example *The Pillow Book* from the 1674 Kigin edition). New translations are the project's own work and fall under `LICENSE`.

Each extract records its source edition and a scan or transcription URL (archive.org, Project Gutenberg, Wikimedia Commons, national-library scans). The full list, with sources, is in `CREDITS.md` § Public-domain texts.
Project Gutenberg is cited as a source of public-domain text only. No Project Gutenberg licence header, trademark or "eBook" boilerplate is reproduced (checked 12-13: no Gutenberg licence text in any tracked file).

## 5. Generated assets

Some art, 3D models, textures, voices, sound effects and music were made with generative tools (ElevenLabs, Tripo, Google AI, OpenAI image models), on plans that grant the creator **commercial ownership** of the output. They are original assets of this project and are covered, like the rest of the art and audio, by CC BY-NC 4.0 (see `LICENSE` and `REUSE.toml`). Their provenance is recorded in `CREDITS.md` § Generated assets. Many files carry the generator's own content-credential metadata (C2PA in the MP3 sources, IPTC "trainedAlgorithmicMedia" in some concept images), which is kept on purpose.
