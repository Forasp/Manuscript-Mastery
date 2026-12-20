// SPDX-License-Identifier: CC-BY-NC-4.0
// deploy/web/api.js (docs/metrics.md): a good batch becomes data points; anything else is dropped and writes nothing.
// Run by tests/test_metrics_api.py.
import { parse, points, default as w } from "../deploy/web/api.js";
import assert from "node:assert/strict";
const ok = parse(JSON.stringify({ v: "0.1.17", visit: "new", s: 3, r: 2, h: 1, f: 0, ng: 0, t: "", u: ["keepers-bedroom", "keepers-bedroom", "stack"] }));
assert.deepEqual(ok.u, ["keepers-bedroom", "stack"]);
assert.equal(points(ok).length, 3);
for (const bad of [{ v: "x" }, { v: "0.1.17", ip: "1.2.3.4" }, { v: "0.1.17", s: -1 }, { v: "0.1.17", s: 1.5 }, { v: "0.1.17", s: 5000 },
  { v: "0.1.17", u: ["Bad Room"] }, { v: "0.1.17", visit: "hello" }, { v: "0.1.17", t: "7" }, { v: "0.1.17", f: 2 }, [1], null])
  assert.equal(parse(JSON.stringify(bad)), null, JSON.stringify(bad));
assert.equal(parse("not json"), null);
const got = [];
const env = { PLAY: { writeDataPoint: (d) => got.push(d) } };
let res = await w.fetch(new Request("https://x/api/m", { method: "POST", body: JSON.stringify({ v: "0.1.17", t: "15-30", s: 4 }) }), env);
assert.equal(res.status, 204); assert.equal(got.length, 1); assert.deepEqual(got[0].blobs, ["batch", "0.1.17", "", "15-30"]);
res = await w.fetch(new Request("https://x/api/m", { method: "POST", body: "x".repeat(3000) }), env);
assert.equal(res.status, 204); assert.equal(got.length, 1);
assert.equal((await w.fetch(new Request("https://x/api/m"), env)).status, 405);
assert.equal((await w.fetch(new Request("https://x/api/other", { method: "POST" }), env)).status, 404);
console.log("api.js ok");
