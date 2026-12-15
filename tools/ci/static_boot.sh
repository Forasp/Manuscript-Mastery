#!/usr/bin/env bash
# The static export booted from a plain host, as the release gate's "export" step (tools/release-gate.ps1):
# the PUBLIC build (build/web-public, -DMM_PUBLIC_BUILD=ON) exported as deploy-web.yml does (the packs sized by project.json, under
# 25 MiB), checked, then booted by
# bliss/tests/static_boot.js with HTTP Range and without. CI: .github/workflows/e2e.yml.
#   bash tools/ci/static_boot.sh <shots dir>     (needs build/web-public, the runtime LFS files, BLISS_CHROMIUM, NODE_PATH)
set -euo pipefail
shots="${1:-build/ci-shots/static-boot}"
mkdir -p "$shots"
out=build/web-export
rm -rf "$out"
BLISS_PROJECTS_DIR="$PWD/project" node bliss/tools/export_static.js --project ManuscriptMastery --engine-dir build/web-public/bliss \
  --out "$out/bundle" --report "$out/report.json"
rm -f "$out/bundle/.bliss-export"
cp deploy/web/_headers "$out/bundle/_headers"
python3 -I tools/check_web_bundle.py "$out/bundle" --config deploy/web/cloudflare.config.ts
cp "$out/report.json" "$shots/export-report.json"
# the gate (index.html) hands its query on to the game: BLISS_E2E_QUERY (CI: gpu=webgl2) reaches play.html
entry="index.html${BLISS_E2E_QUERY:+?${BLISS_E2E_QUERY#[?&]}}"
rc=0
node bliss/tests/static_boot.js "$out/bundle" --entry "$entry" --shot "$shots/static_range.png" || rc=1
node bliss/tests/static_boot.js "$out/bundle" --entry "$entry" --no-range --shot "$shots/static_no_range.png" || rc=1
exit $rc
