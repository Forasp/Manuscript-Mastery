// SPDX-License-Identifier: CC-BY-NC-4.0
// The web game's host: a Cloudflare Worker that only serves static assets (docs/hosting.md).
// No entrypoint: no code runs, so asset requests use no CPU and no billed requests.
// No bindings of any kind (no R2, KV, D1, Durable Objects, AI, queues): tools/check_web_bundle.py
// fails the deploy if one appears here. No account ID, routes or zone either: the account
// comes from the CLOUDFLARE_ACCOUNT_ID secret. The game's address, https://manuscriptmastery.app,
// is attached to this Worker as a Custom Domain in the dashboard (docs/hosting.md), not here, so
// the deploy token needs no permission on the domain's zone. A deploy leaves it alone: cf changes a
// Worker's custom domains or routes only when this file lists some.
import { defineConfig } from "cf/config";

export default defineConfig({
  worker: {
    name: "manuscript-mastery",
    compatibilityDate: "2026-12-01",
    assets: {
      htmlHandling: "auto-trailing-slash",
      notFoundHandling: "404-page",
      runWorkerFirst: false,
    },
    // a guard only: an assets-only Worker runs no code
    limits: { cpuMs: 10 },
    observability: { enabled: false },
    // the custom domain serves the game, so the workers.dev address is off (docs/hosting.md)
    workersDev: false,
    previewUrls: false,
  },
});
