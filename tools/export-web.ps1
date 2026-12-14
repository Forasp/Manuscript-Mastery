# Export Manuscript Mastery as a static web bundle (any static or self-hosted web server), and check it.
#   . .\tools\dev-env.ps1
#   .\tools\export-web.ps1                  # build/web (Release), then build/web-export/ManuscriptMastery{,.zip}
#   .\tools\export-web.ps1 -SkipBuild       # export the current build/web as it is
# What it does (the engine's tool; bliss/docs/shipping.md):
#   1. builds the game's web engine in Release (build/web, the game compiled in);
#   2. exports project/ with bliss/tools/export_static.js, in packs of 20 MB (the web host
#      takes files under 25 MiB; docs/hosting.md). Its title, icon and entry page come
#      from project.json "export". The project's own files are not touched;
#   3. boots the bundle in Edge from a plain static server, with and without HTTP Range
#      (bliss/tests/static_boot.js), and fails on any /api request, any 404 or a blank frame.
# It never uploads or deploys anything: a v* release tag deploys the same bundle from CI
# (docs/hosting.md). This is the local gate to run on the commit before tagging.
param([switch]$SkipBuild)
# native tools write warnings to stderr; each step is judged by its exit code instead
$ErrorActionPreference = 'Continue'
$repo = Split-Path -Parent $PSScriptRoot
if (-not $env:BLISS_CHROMIUM) { throw 'BLISS_CHROMIUM is not set: dot-source tools\dev-env.ps1 first' }
if (-not $SkipBuild) {
    emcmake cmake -S $repo -B "$repo\build\web" -G Ninja -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE) { throw 'configure failed' }
    cmake --build "$repo\build\web" -j 8
    if ($LASTEXITCODE) { throw 'build failed' }
}
$env:BLISS_PROJECTS_DIR = "$repo\project"
$out = "$repo\build\web-export\ManuscriptMastery"
node "$repo\bliss\tools\export_static.js" --project ManuscriptMastery --engine-dir "$repo\build\web\bliss" `
    --out $out --zip "$out.zip" --report "$out.report.json" --pack-mb 20
if ($LASTEXITCODE) { throw 'export failed' }
node "$repo\bliss\tests\static_boot.js" $out --ticks 90 --timeout 240
if ($LASTEXITCODE) { throw 'the bundle did not boot from a static host (Range on)' }
node "$repo\bliss\tests\static_boot.js" $out --no-range --ticks 90 --timeout 240
if ($LASTEXITCODE) { throw 'the bundle did not boot from a static host (Range off)' }
"ready: $out.zip (see $out.report.json for sizes)"
