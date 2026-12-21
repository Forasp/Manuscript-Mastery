// SPDX-License-Identifier: CC-BY-NC-4.0
// Writes the site Worker as Cloudflare Build Output (.cloudflare/output/v1/), so `cf deploy --prebuilt`
// uploads the checked game bundle as its static assets and api.js as its one module (docs/hosting.md,
// docs/metrics.md). cf builds a Worker that has code only through a bundler (Vite or Wrangler); api.js
// is one plain module whose only import is the runtime's own "cloudflare:workers", so it is written as is and
// no bundler is needed. Its Durable Object class (SignalRoom, docs/multiplayer.md) comes in through the config's
// `exports`, which the Worker config written here carries.
//
//   node build_output.mjs <bundle dir>      (run in deploy/web, after `npm install cf@<pinned>`)
import { copyFile, mkdir, readFile } from "node:fs/promises";
import { existsSync } from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));

// cf's own packages: hoisted next to cf by npm, or inside it
async function cfPackage(name) {
  for (const base of [path.join(here, "node_modules"), path.join(here, "node_modules", "cf", "node_modules")]) {
    const dir = path.join(base, ...name.split("/"));
    if (!existsSync(dir)) continue;
    const pkg = JSON.parse(await readFile(path.join(dir, "package.json"), "utf8"));
    const entry = pkg.exports?.["."]?.import ?? pkg.exports?.["."]?.default ?? pkg.module ?? pkg.main;
    return import(pathToFileURL(path.join(dir, entry)).href);
  }
  throw new Error(`${name} not found: install cf in deploy/web first`);
}

const bundle = process.argv[2];
if (!bundle || !existsSync(path.join(bundle, "index.html"))) {
  console.error("usage: node build_output.mjs <bundle dir> (the checked web bundle, with index.html)");
  process.exit(2);
}

const config = await cfPackage("@cloudflare/config");
const out = await cfPackage("@cloudflare/build-output-utils");

const { config: parsed } = await config.loadAndParseConfig(path.join(here, "cloudflare.config.ts"), { isPreview: false });
const { entrypoint, ...worker } = parsed.worker;
if (entrypoint !== "./api.js") throw new Error(`the entrypoint must be ./api.js (got ${JSON.stringify(entrypoint)})`);

const root = here;
await out.cleanBuildOutputDir(root);
await out.writeAssets({ root, sourceDirectory: path.resolve(bundle) });
const bundleDir = out.getWorkerBundleDir(root);
await mkdir(bundleDir, { recursive: true });
await copyFile(path.join(here, "api.js"), path.join(bundleDir, "api.js"));
await out.writeWorkerConfig({
  root,
  config: worker,
  manifest: { type: "complete", mainModule: "api.js", modules: { "api.js": { type: "esm" } } },
});
await out.writeRootConfig({ root, buildContext: { isPreview: false }, producer: { name: "manuscript-mastery deploy/web/build_output.mjs", version: "1" } });
console.log(`build output written: ${path.relative(process.cwd(), path.join(root, ".cloudflare", "output"))} (assets from ${bundle}, module api.js)`);
