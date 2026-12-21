// SPDX-License-Identifier: CC-BY-NC-4.0
// Lets node import deploy/web/api.js: "cloudflare:workers" is the Workers runtime's own module, and node has
// none. `node --import ./tests/cf_workers_stub.mjs <test>` answers it with a DurableObject base that keeps
// ctx and env, as the runtime's does. Used by tests/test_metrics_api.py.
import { register } from "node:module";

const stub = 'export class DurableObject { constructor(ctx, env) { this.ctx = ctx; this.env = env; } }';
register("data:text/javascript," + encodeURIComponent(`
export async function resolve(spec, context, next) {
  if (spec === "cloudflare:workers") return { url: "data:text/javascript,${encodeURIComponent(stub)}", shortCircuit: true };
  return next(spec, context);
}`));
