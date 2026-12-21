<!-- SPDX-License-Identifier: CC-BY-NC-4.0 -->
# Hosting: how a release reaches the web

The browser version of Manuscript Mastery is played at **https://manuscriptmastery.app** (HTTPS
only; `www.manuscriptmastery.app` redirects there). It is a static site: the engine's static bundle
(`bliss/docs/shipping.md`), served by a Cloudflare Worker from static assets: no code runs for any
game file. The one exception is `/api/*`: `deploy/web/api.js`, which takes the game's anonymous
play counts and writes them to Workers Analytics Engine (`docs/metrics.md`), and hands out co-op
room codes (`/api/signal`, `docs/multiplayer.md`).

**"/" is the browser gate, then the game.** The bundle's `index.html` is the engine's browser gate
(`bliss/shell/gate.html`): a small page that checks the browser can run the engine (WebGPU and
WebAssembly) before anything heavy is fetched. A browser that can goes straight on to `play.html`,
the shipped player page (the engine's `game.html`, with the project, its title and its packs
written in by the export), which opens at the title screen. One that cannot gets a splash naming
the supported browsers. No editor, engine landing page or project picker ships;
`tools/check_web_bundle.py` fails on any page but these two, and the smoke check fails if
`/editor.html` or `/game.html` answers. The
public build is made with `-DMM_PUBLIC_BUILD=ON`, which compiles out the developer keys, so no
browser setting can turn them on.

## What triggers a deploy

- **A release tag** `v*` (for example `v0.1.0`) pushed to GitHub. Only the owner can create `v*`
  tags (a tag ruleset), and the `production` environment admits only `v*` tags. The tag is the
  approval.
- **A manual run** of the *Deploy web* workflow, from a `v*` tag.
- Never a merge or a pull request.

Before tagging, run the local gate on the commit: `tools/export-web.ps1` exports the same bundle
(the same packs) and boots it in a browser from a plain static server, with and without HTTP Range.
CI has no GPU, so it cannot boot the game itself.

## What the workflow does (`.github/workflows/deploy-web.yml`)

1. **Build** (no secrets):
   - pulls only the LFS files the export reads (the project's material maps, audio, sprites and
     fonts), restoring earlier pulls from the Actions cache, so only changed art is fetched. A pull
     over 3 GB stops the build;
   - builds the web engine (Emscripten, Release);
   - exports the bundle in packs of the size `project/project.json` sets (`export.pack_mb`; Cloudflare
     allows 25 MiB a file);
   - copies `deploy/web/_headers` into it;
   - checks it with `tools/check_web_bundle.py`: no file of 25 MiB or more, under 90,000 files, no
     source maps or source files, the packs' directory (`data/dir-<hash>.json`) consistent and every pack named by its own content, the host config assets-only, and no
     personal data (`tools/prepush_scan.py`).
2. **Deploy** (the `production` environment):
   - `cf deploy --dry-run` checks the config and the file sizes;
   - the new version is uploaded without being deployed (`cf workers versions create`; only the
     files Cloudflare does not already hold are sent);
   - it is deployed at **0%** beside the old version at 100%. Players still get the old one;
   - the smoke check (`tools/smoke_web.sh --version <id>`) asks for the new version with the
     `Cloudflare-Workers-Version-Overrides` header. It waits until the page is this build (its
     `project_commit`), because for some seconds after a deployment changes the old version still
     answers. Then every file must answer 200 with the bundle's own bytes
     (`tools/smoke_files.py`). After an upload Cloudflare can answer 500 with an empty body for a
     few fresh files for some minutes, so the files that are wrong are asked for again every 20
     seconds, for up to 15 minutes in all, and reported with their status and length;
   - only when every file is right does the new version get 100%. A short check without the header
     follows: the pages, the headers, the first-load packs and every file that is not a pack. It
     asks again for up to 10 minutes, because this switch spreads like the first one;
   - what is expected always comes from the bundle the run built, never from the live site: while a
     deployment spreads, one answer can be one version's and the next the other's;
   - on a failure or a cancelled run the old version is at 100%, alone, and the run fails.

   The check runs from one place (the GitHub runner), so it cannot prove that every Cloudflare
   location already has every fresh file. Workers static assets answer a Range request with 200 and
   the whole file, so the engine loads whole packs; that is expected, since the deploy stays
   script-free (a Worker slicing files would make every pack request a billed invocation).

   The very first deploy of a Worker has no old version: `cf deploy` sends it straight to 100% and
   the full check follows. **A release that changes the Durable Object classes** (the `exports` of
   `cloudflare.config.ts`; the first was the co-op rooms' `SignalRoom`) cannot be staged: Cloudflare
   refuses a deployment whose versions disagree on them (APIError 100405). The run catches that answer,
   sends the release out with `cf deploy` at 100% at once, and gives it the full check. It cannot be
   rolled back past (Cloudflare allows no rollback across such a change), so a failed check there is
   fixed forward with a new tag. If the live version cannot be read for any other reason, the run stops
   before it uploads anything.

   Uploading a version does not apply the Worker's address settings (`workersDev`, domains, routes,
   preview URLs). They stay as they are; after changing one in `cloudflare.config.ts`, apply it once
   by hand with `cf deploy`, or in the dashboard.
3. **Every 6 days** a small job only reads the LFS cache, so GitHub does not evict it.

## Checking the live site

Run *Deploy web* by hand from the live version's `v*` tag with `smoke_only` on. It builds the bundle
again, so files are compared by size, not by content, and it deploys nothing.

## Rolling back

- Run *Deploy web* by hand from a `v*` tag with `rollback_to_version` set to a version id (the
  Cloudflare dashboard lists them under the Worker's Deployments). A version carries its files, so
  the old site comes back whole. Not to a version from before a Durable Object class change (the
  co-op rooms came with v0.1.22): Cloudflare refuses that, and a fix goes forward instead.
- Or roll back in the Cloudflare dashboard (the Worker, Deployments).

## The host's settings (`deploy/web/`)

- `cloudflare.config.ts`: the Worker's name and settings. The domain is attached: in Cloudflare,
  `manuscriptmastery.app` is a Custom Domain of the `manuscript-mastery` Worker, and
  `www.manuscriptmastery.app` is a proxied placeholder record (`AAAA 100::`) that a zone Redirect
  Rule sends to the apex with a 301, keeping the path and query. These live in Cloudflare, not in
  this file, so the deploy token needs no permission on the domain, and a deploy leaves them as
  they are (cf changes custom domains or routes only when the file lists some). The `workers.dev`
  address is off (`workersDev: false`); the `production` environment's `WEB_URL`, which the smoke
  check reads, is `https://manuscriptmastery.app`. One entrypoint, `api.js`, run first for
  `/api/*` only; one binding, `PLAY`, the Analytics Engine dataset `mm_play` (`docs/metrics.md`);
  and one export, `SignalRoom`, the Durable Object class that holds one co-op room in memory
  (`docs/multiplayer.md`). No other storage, database or binding, and `tools/check_web_bundle.py`
  refuses any other. Two optional Worker secrets, `TURN_KEY_ID` and `TURN_KEY_API_TOKEN` (a
  Cloudflare Realtime TURN key), turn on the co-op relay; they are set in the dashboard, not in the file.
  Observability off, preview URLs off. It holds no account details:
  those are the `production` environment's secrets.
- **The deploy token** (`CLOUDFLARE_API_TOKEN`, with `CLOUDFLARE_ACCOUNT_ID`, both secrets of the
  `production` environment, which admits only `v*` tags) is an account API token with the
  **Workers Admin** permission on this one account (Cloudflare has retired the narrower "Workers
  Scripts: Edit"), no zone permissions, and an expiry date. Rotate it before it expires.
- `_headers`: HSTS, `nosniff`, a referrer policy, a permissions policy and a content security policy
  (report-only for now). No cross-origin isolation headers: the engine uses no threads.
  Caching stays at Cloudflare's default (revalidate with an ETag), so files from two releases never
  mix.

## Costs

The host is Workers Paid. Requests for static assets are free and unmetered, and run no code. The
anonymous play counts (`/api/m`, `docs/metrics.md`) are a few small requests per player an hour,
far inside the plan's 10 million Worker requests and 10 million Analytics Engine data points a
month, so the hosting adds nothing beyond the plan's monthly fee. Co-op room codes cost about 3,150
requests an hour while a house is open (a host alone polls its mailbox every 1.2 s), each also a
Durable Object request, and the room's object stays awake meanwhile: the plan's million requests and
400,000 GB-seconds cover about 320 and 890 open-house hours a month, and $5 buys about 800 hours more
(`docs/multiplayer.md`, "What a room costs"). The TURN relay's first 1,000 GB a month are free, then
$0.05/GB; a join sends a few MB once, and play itself is tiny. The domain is a yearly registration.
