// SPDX-License-Identifier: CC-BY-NC-4.0
// The web game's host: a Cloudflare Worker that serves static assets (docs/hosting.md).
// Asset requests run no code, so they use no CPU and no billed requests. The one exception is
// /api/* (runWorkerFirst below): api.js, which takes the game's anonymous play counts and writes them
// to Workers Analytics Engine (docs/metrics.md). Its one binding, PLAY, is that dataset; no other
// binding (no R2, KV, D1, Durable Objects, AI, queues): tools/check_web_bundle.py fails the deploy
// if one appears here. No account ID, routes or zone either: the account
// comes from the CLOUDFLARE_ACCOUNT_ID secret. The game's address, https://manuscriptmastery.app,
// is attached to this Worker as a Custom Domain in the dashboard (docs/hosting.md), not here, so
// the deploy token needs no permission on the domain's zone. A deploy leaves it alone: cf changes a
// Worker's custom domains or routes only when this file lists some.
import { bindings, defineConfig } from "cf/config";

export default defineConfig({
  worker: {
    name: "manuscript-mastery",
    compatibilityDate: "2026-12-01",
    entrypoint: "./api.js",
    env: {
      // anonymous play counts (docs/metrics.md); the dataset is made on the first write
      PLAY: bindings.analyticsEngineDataset({ name: "mm_play" }),
    },
    assets: {
      htmlHandling: "auto-trailing-slash",
      // a path with no file gets the 404 page from the assets: it never reaches api.js
      notFoundHandling: "404-page",
      runWorkerFirst: ["/api/*"],
    },
    // a guard: api.js checks one small JSON body
    limits: { cpuMs: 10 },
    observability: { enabled: false },
    // the custom domain serves the game, so the workers.dev address is off (docs/hosting.md)
    workersDev: false,
    previewUrls: false,
  },
});
