# THE RELEASE GATE: one command, every check a release of the game must pass (Windows, Edge only).
#   . .\tools\dev-env.ps1
#   .\tools\release-gate.ps1                       # everything; exit 0 only if every step passed
#   .\tools\release-gate.ps1 -SkipBuild            # use build/native and build/web as they are
#   .\tools\release-gate.ps1 -Only native,export   # some of: native, web, e2e, export
# Steps, in order:
#   1. preflight: Edge (BLISS_CHROMIUM), the toolchain, the engine's playwright, the bliss pin;
#   2. native: build build/native, then bliss_tests, bliss_smoke, mm_tests, mm_world and mm_slice
#      (the last two at -SimHz, 30 by default, through MM_SIM_HZ);
#   3. web: build build/web at -Config (Release);
#   4. e2e: every tests/e2e_*.js (boot, coop, coop4, novel, and any added later), in Edge;
#   5. export: bliss/tools/export_static.js to build/release-gate/<run>/bundle (+ zip), then
#      bliss/tests/static_boot.js against it with HTTP Range and without (the export's size
#      report is kept beside the log; no host's limits are checked).
# Rules it keeps:
#   * FLAKE-AWARE: a failed e2e suite (they are timing-sensitive) is run once more, alone, after
#     everything else; the report gives both results. A suite that passes the second time is
#     FLAKY, not a failure. Native suites are deterministic and are not rerun.
#   * IT KILLS ONLY ITS OWN PROCESSES: every step runs as a child process whose whole tree (the
#     dev servers and Edge instances a suite starts, and their children) is recorded while it runs;
#     whatever of that tree is still alive afterwards is stopped by PID, checked against its
#     creation time. Never anything by name.
#   * Servers bind 127.0.0.1 only (the suites start serve.py with --bind 127.0.0.1; static_boot's
#     server binds loopback). Edge only: never a downloaded Chromium, never Chrome.
#   * LIMITS: each step stops at -StepMinutes (30), mm_slice at -SliceMinutes (120: it plays the
#     whole game, 60-70 min at 30 Hz), and any step that writes nothing for -IdleMinutes (20) is
#     stuck. The report says which limit stopped it.
#   * A markdown report: build/release-gate/<run>/report.md, with every step's log beside it.
param(
    [switch]$SkipBuild,
    [string[]]$Only = @('native', 'web', 'e2e', 'export'),
    [string]$Config = 'Release',
    [int]$SimHz = 30,
    [int]$StepMinutes = 30,
    [int]$SliceMinutes = 120,      # mm_slice plays the whole game: 60-70 min at 30 Hz
    [int]$IdleMinutes = 20,        # a step that writes nothing for this long is stuck (0 = off)
    [switch]$NoRerun
)
# native tools write warnings to stderr; every step is judged by its exit code
$ErrorActionPreference = 'Continue'
$repo = Split-Path -Parent $PSScriptRoot
$runId = (Get-Date).ToString('yyyyMMdd-HHmmss')
$outDir = Join-Path $repo "build\release-gate\$runId"
New-Item -ItemType Directory -Force $outDir | Out-Null
$results = New-Object System.Collections.ArrayList
$started = Get-Date

function Add-Result([string]$group, [string]$name, [string]$status, [double]$seconds, [string]$notes, [string]$log) {
    [void]$results.Add([pscustomobject]@{ Group = $group; Name = $name; Status = $status; Seconds = [math]::Round($seconds, 1);
                                          Notes = $notes; Log = $log })
    $color = 'Green'
    if ($status -match 'FAIL|MISSING') { $color = 'Red' } elseif ($status -match 'FLAKY|SKIP') { $color = 'Yellow' }
    Write-Host ("  {0,-8} {1,-34} {2,7}s  {3}" -f $status, "$group/$name", [math]::Round($seconds, 1), $notes) -ForegroundColor $color
}

# ---- process ownership: a step's tree, recorded while it runs, cleaned up by PID afterwards ----
function Get-ProcTable {
    $t = @{}
    foreach ($p in (Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, Name, CreationDate)) {
        $t[[int]$p.ProcessId] = $p
    }
    return $t
}
function Add-Descendants($table, [int]$root, $seen) {
    $queue = New-Object System.Collections.Queue
    $queue.Enqueue($root)
    while ($queue.Count -gt 0) {
        $id = $queue.Dequeue()
        foreach ($p in $table.Values) {
            if ([int]$p.ParentProcessId -eq $id -and -not $seen.ContainsKey([int]$p.ProcessId)) {
                # a child must be younger than its parent (Windows reuses PIDs)
                $parent = $table[$id]
                if ($parent -and $p.CreationDate -lt $parent.CreationDate) { continue }
                $seen[[int]$p.ProcessId] = $p
                $queue.Enqueue([int]$p.ProcessId)
            }
        }
    }
}
function Quote-Arg([string]$a) { if ($a -match '[\s"]') { return '"' + ($a -replace '"', '\"') + '"' } return $a }

# Runs one step as a tracked child; returns @{ Code; Seconds; Orphans; TimedOut }
function Invoke-Tracked([string]$file, [string[]]$argList, [string]$log, [hashtable]$envs, [int]$minutes, [int]$idle = $IdleMinutes) {
    $saved = @{}
    foreach ($k in $envs.Keys) { $saved[$k] = [Environment]::GetEnvironmentVariable($k, 'Process'); [Environment]::SetEnvironmentVariable($k, $envs[$k], 'Process') }
    $t0 = Get-Date
    $sp = @{ FilePath = $file; WorkingDirectory = $repo; NoNewWindow = $true; PassThru = $true;
             RedirectStandardOutput = $log; RedirectStandardError = "$log.err" }
    $argText = ($argList | ForEach-Object { Quote-Arg $_ }) -join ' '
    if ($argText) { $sp.ArgumentList = $argText }               # an empty -ArgumentList is refused
    $p = Start-Process @sp
    foreach ($k in $envs.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
    $null = $p.Handle                                   # keep the handle so ExitCode is readable
    $seen = @{}
    $deadline = $t0.AddMinutes($minutes)
    $timedOut = $false; $why = ''
    $lastLen = -1; $lastGrew = Get-Date
    while (-not $p.HasExited) {
        $table = Get-ProcTable
        if ($table.ContainsKey($p.Id)) { $seen[$p.Id] = $table[$p.Id] }
        Add-Descendants $table $p.Id $seen
        if ((Get-Date) -gt $deadline) { $timedOut = $true; $why = "ran past $minutes min"; break }
        # STUCK: nothing written for $idle minutes (stdout to a file is block-buffered, so the bar is wide)
        if ($idle -gt 0) {
            $len = (Get-Item $log -ErrorAction SilentlyContinue).Length + (Get-Item "$log.err" -ErrorAction SilentlyContinue).Length
            if ($len -ne $lastLen) { $lastLen = $len; $lastGrew = Get-Date }
            elseif (((Get-Date) - $lastGrew).TotalMinutes -gt $idle) { $timedOut = $true; $why = "wrote nothing for $idle min"; break }
        }
        Start-Sleep -Milliseconds 1000
    }
    if ($timedOut) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {} }
    $p.WaitForExit()
    $code = if ($timedOut) { 124 } else { $p.ExitCode }
    # what of the step's tree is still alive: ours, by PID and creation time
    $orphans = 0
    $now = Get-ProcTable
    foreach ($id in @($seen.Keys)) {
        if ($id -eq $p.Id) { continue }
        $was = $seen[$id]; $is = $now[$id]
        if ($is -and $is.CreationDate -eq $was.CreationDate) {
            try { Stop-Process -Id $id -Force -ErrorAction Stop; $orphans++ } catch {}
        }
    }
    if (Test-Path "$log.err") { Get-Content "$log.err" -Raw | Add-Content $log; Remove-Item "$log.err" }
    return @{ Code = $code; Seconds = ((Get-Date) - $t0).TotalSeconds; Orphans = $orphans; TimedOut = $timedOut; Why = $why }
}
function Tail([string]$log, [int]$n = 4) {
    if (-not (Test-Path $log)) { return '' }
    $lines = Get-Content $log | Where-Object { $_ -match '(^|\s)FAIL\b|ASSERT|Assertion|error:|Error:|failed\b' -and $_ -notmatch 'not failed|NativeCommandError|CategoryInfo' } |
             Select-Object -Last $n
    return (($lines | ForEach-Object { ($_ -replace '\|', '/').Trim() }) -join ' / ')
}
function Want([string]$what) { return $Only -contains $what }

Write-Host "release gate: $repo  (run $runId)"

# ---- 1. preflight ----------------------------------------------------------------------------
$pre = @()
$edge = $env:BLISS_CHROMIUM
if (-not $edge -or -not (Test-Path $edge) -or ($edge -notmatch 'msedge')) { $pre += 'BLISS_CHROMIUM is not Microsoft Edge (dot-source tools\dev-env.ps1)' }
foreach ($tool in 'cmake', 'node', 'python') { if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) { $pre += "$tool not on PATH" } }
if ((Want 'web') -and -not (Get-Command emcmake -ErrorAction SilentlyContinue)) { $pre += 'emcmake not on PATH (dev-env.ps1)' }
$nodeModules = Join-Path $repo 'bliss\node_modules'
if (((Want 'e2e') -or (Want 'export')) -and -not (Test-Path (Join-Path $nodeModules 'playwright'))) {
    $pre += 'bliss\node_modules has no playwright (npm install in bliss with PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1)'
}
$head = (git -C $repo rev-parse --short HEAD) 2>$null
$pin = ((git -C $repo ls-tree HEAD bliss) -split '\s+')[2]
$blissAt = (git -C (Join-Path $repo 'bliss') rev-parse HEAD) 2>$null
$pinNote = if ($pin -and $blissAt -and $blissAt -ne $pin) { "bliss is at $($blissAt.Substring(0,9)), the pin is $($pin.Substring(0,9))" } else { 'bliss at its pin' }
if ($pre.Count) { Add-Result 'preflight' 'tools' 'FAIL' 0 ($pre -join '; ') '' } else { Add-Result 'preflight' 'tools' 'PASS' 0 "Edge, cmake, node, python; $pinNote" '' }
# EVERY COMMITTED MESH IS WHAT ITS GLB COMPILES TO (the lead, round 43: the hands and SM_Orrery-1 were days stale behind
# their glbs). tools/check_bmesh_fresh.py recompiles each kit piece as the importer does; a piece that passed before and
# has not changed is skipped (build/bmesh-fresh-cache.json), so after the first run this costs seconds. A stale mesh fails
# the step (the list is in its log) but the gate goes on
if (Get-Command python -ErrorAction SilentlyContinue) {
    $log = Join-Path $outDir 'preflight-meshes.log'
    $r = Invoke-Tracked 'python' @('tools\check_bmesh_fresh.py', '--jobs', '2') $log @{} $StepMinutes
    $sum = (Get-Content $log -ErrorAction SilentlyContinue | Where-Object { $_ -match '^bmesh freshness: \d+ stale' } | Select-Object -Last 1)
    $st = if ($r.Code -eq 0) { 'PASS' } else { 'FAIL' }
    Add-Result 'preflight' 'meshes' $st $r.Seconds ("$sum" + $(if ($r.TimedOut) { " (stopped: $($r.Why))" } else { '' })) $log
}

if (-not $pre.Count) {
# ---- 2. native -------------------------------------------------------------------------------
if (Want 'native') {
    $nat = Join-Path $repo 'build\native'
    $ok = $true
    if (-not $SkipBuild) {
        $log = Join-Path $outDir 'native-build.log'
        $t0 = Get-Date
        # (optimised, asserts kept: CMakeLists strips -DNDEBUG from RelWithDebInfo; design ruling 2026-12-10)
        & cmake -S $repo -B $nat -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo *> $log
        if ($LASTEXITCODE -eq 0) { & cmake --build $nat -j 8 *>> $log }
        $ok = ($LASTEXITCODE -eq 0)
        Add-Result 'native' 'build' $(if ($ok) { 'PASS' } else { 'FAIL' }) ((Get-Date) - $t0).TotalSeconds $(if ($ok) { '' } else { Tail $log }) $log
    }
    if ($ok) {
        $suites = @(
            @{ Name = 'bliss_tests'; Exe = "$nat\bliss\bliss_tests.exe"; Env = @{} },
            @{ Name = 'bliss_smoke'; Exe = "$nat\bliss\bliss_smoke.exe"; Env = @{} },
            @{ Name = 'mm_tests';    Exe = "$nat\mm_tests.exe";          Env = @{} },
            @{ Name = "mm_world ($SimHz Hz)"; Exe = "$nat\mm_world.exe"; Env = @{ MM_SIM_HZ = "$SimHz" } },
            @{ Name = "mm_slice ($SimHz Hz)"; Exe = "$nat\mm_slice.exe"; Env = @{ MM_SIM_HZ = "$SimHz" }; Minutes = $SliceMinutes })
        foreach ($s in $suites) {
            $log = Join-Path $outDir ("native-" + ($s.Name -replace '[^\w]+', '_') + '.log')
            if (-not (Test-Path $s.Exe)) { Add-Result 'native' $s.Name 'MISSING' 0 "$($s.Exe) not built" ''; continue }
            $limit = if ($s.ContainsKey('Minutes')) { $s.Minutes } else { $StepMinutes }   # (strict mode: a missing key throws)
            $r = Invoke-Tracked $s.Exe @() $log $s.Env $limit
            $note = if ($r.TimedOut) { "stopped: $($r.Why)" } else { "exit $($r.Code)" }
            if ($r.Code -ne 0) { $note += '; ' + (Tail $log) }
            Add-Result 'native' $s.Name $(if ($r.Code -eq 0) { 'PASS' } else { 'FAIL' }) $r.Seconds $note $log
        }
    }
}

# ---- 3. web ----------------------------------------------------------------------------------
$web = Join-Path $repo 'build\web'
if ((Want 'web') -and -not $SkipBuild) {
    $log = Join-Path $outDir 'web-build.log'
    $t0 = Get-Date
    & emcmake cmake -S $repo -B $web -G Ninja "-DCMAKE_BUILD_TYPE=$Config" *> $log
    if ($LASTEXITCODE -eq 0) { & cmake --build $web -j 8 *>> $log }
    $ok = ($LASTEXITCODE -eq 0)
    Add-Result 'web' "build ($Config)" $(if ($ok) { 'PASS' } else { 'FAIL' }) ((Get-Date) - $t0).TotalSeconds $(if ($ok) { '' } else { Tail $log }) $log
}
$webBuilt = Test-Path (Join-Path $web 'bliss\bliss.wasm')

# ---- 4. e2e ----------------------------------------------------------------------------------
$failedE2E = @()
if (Want 'e2e') {
    if (-not $webBuilt) { Add-Result 'e2e' 'all' 'FAIL' 0 'no web build (build/web/bliss/bliss.wasm)' '' }
    else {
        $suites = Get-ChildItem (Join-Path $repo 'tests') -Filter 'e2e_*.js' | Sort-Object Name
        foreach ($f in $suites) {
            $log = Join-Path $outDir ("e2e-" + $f.BaseName + '.log')
            $r = Invoke-Tracked 'node' @($f.FullName) $log @{ NODE_PATH = $nodeModules; BLISS_CHROMIUM = $edge } $StepMinutes
            $note = if ($r.TimedOut) { "stopped: $($r.Why)" } else { "exit $($r.Code)" }
            if ($r.Orphans) { $note += "; stopped $($r.Orphans) leftover process(es) of its own" }
            if ($r.Code -ne 0) { $note += '; ' + (Tail $log 2); $failedE2E += $f }
            Add-Result 'e2e' $f.BaseName $(if ($r.Code -eq 0) { 'PASS' } else { 'FAIL' }) $r.Seconds $note $log
        }
    }
}

# ---- 5. export + static boot + size ------------------------------------------------------------
if (Want 'export') {
    $exporter = Join-Path $repo 'bliss\tools\export_static.js'
    $booter = Join-Path $repo 'bliss\tests\static_boot.js'
    if (-not (Test-Path $exporter) -or -not (Test-Path $booter)) {
        Add-Result 'export' 'static bundle' 'MISSING' 0 'this engine has no tools/export_static.js or tests/static_boot.js (engine mm/static-export)' ''
    } elseif (-not $webBuilt) {
        Add-Result 'export' 'static bundle' 'FAIL' 0 'no web build' ''
    } else {
        $bundle = Join-Path $outDir 'bundle'
        $report = Join-Path $outDir 'bundle.report.json'
        $log = Join-Path $outDir 'export.log'
        $r = Invoke-Tracked 'node' @($exporter, '--project', 'ManuscriptMastery', '--engine-dir', (Join-Path $web 'bliss'),
                                     '--out', $bundle, '--zip', (Join-Path $outDir 'bundle.zip'), '--report', $report) $log `
                                     @{ BLISS_PROJECTS_DIR = (Join-Path $repo 'project') } $StepMinutes
        Add-Result 'export' 'static bundle' $(if ($r.Code -eq 0) { 'PASS' } else { 'FAIL' }) $r.Seconds $(if ($r.Code -eq 0) { (Get-Content $log | Where-Object { $_ -match '^exported' }) -replace '^exported .*?: (\d+ files)', '$1' } else { Tail $log }) $log
        if ($r.Code -eq 0) {
            foreach ($mode in @('range', 'no-range')) {
                $blog = Join-Path $outDir "static-boot-$mode.log"
                $bootArgs = @($booter, $bundle, '--ticks', '90', '--timeout', '240')
                if ($mode -eq 'no-range') { $bootArgs += '--no-range' }
                $b = Invoke-Tracked 'node' $bootArgs $blog @{ NODE_PATH = $nodeModules; BLISS_CHROMIUM = $edge } $StepMinutes
                $line = (Get-Content $blog | Where-Object { $_ -match '^(OK|FAIL):' } | Select-Object -First 1) -replace '^(OK|FAIL): \S+ ', ''
                if ($b.Code -ne 0) { $failedE2E += @{ Boot = $mode; Args = $bootArgs } }
                Add-Result 'export' "static boot ($mode)" $(if ($b.Code -eq 0) { 'PASS' } else { 'FAIL' }) $b.Seconds $line $blog
            }
        }
    }
}

# ---- flakes: each failed browser suite once more, alone -----------------------------------------
if (-not $NoRerun -and $failedE2E.Count) {
    Write-Host 'rerunning failed browser suites, one at a time:'
    foreach ($f in $failedE2E) {
        if ($f -is [System.IO.FileInfo]) {
            $log = Join-Path $outDir ("e2e-" + $f.BaseName + '.rerun.log')
            $r = Invoke-Tracked 'node' @($f.FullName) $log @{ NODE_PATH = $nodeModules; BLISS_CHROMIUM = $edge } $StepMinutes
            $row = $results | Where-Object { $_.Group -eq 'e2e' -and $_.Name -eq $f.BaseName } | Select-Object -First 1
            $name = $f.BaseName
        } else {
            $log = Join-Path $outDir ("static-boot-" + $f.Boot + '.rerun.log')
            $r = Invoke-Tracked 'node' $f.Args $log @{ NODE_PATH = $nodeModules; BLISS_CHROMIUM = $edge } $StepMinutes
            $row = $results | Where-Object { $_.Group -eq 'export' -and $_.Name -eq "static boot ($($f.Boot))" } | Select-Object -First 1
            $name = $row.Name
        }
        if ($r.Code -eq 0) { $row.Status = 'FLAKY'; $row.Notes = "failed, then passed alone ($([math]::Round($r.Seconds,1)) s): " + $row.Notes }
        else { $row.Notes = "failed twice (the second time alone): " + $row.Notes }
        Write-Host ("  rerun {0}: {1}" -f $name, $(if ($r.Code -eq 0) { 'passed (FLAKY)' } else { 'failed again' }))
    }
}
}

# ---- the report --------------------------------------------------------------------------------
$failed = @($results | Where-Object { $_.Status -match 'FAIL|MISSING' })
$flaky = @($results | Where-Object { $_.Status -eq 'FLAKY' })
$verdict = if ($failed.Count) { 'FAILED' } elseif ($flaky.Count) { 'PASSED (with flaky suites)' } else { 'PASSED' }
$md = New-Object System.Collections.ArrayList
[void]$md.Add("# Release gate: $verdict")
[void]$md.Add('')
[void]$md.Add("- Run: $runId, $([math]::Round(((Get-Date) - $started).TotalMinutes, 1)) min")
[void]$md.Add("- Game commit: $head; $pinNote")
[void]$md.Add("- Web build: $Config; sim rate for mm_world / mm_slice: $SimHz Hz")
[void]$md.Add("- Steps: $($Only -join ', ')$(if ($SkipBuild) { ' (builds skipped)' })")
[void]$md.Add('')
[void]$md.Add('| Step | Result | Seconds | Notes | Log |')
[void]$md.Add('|---|---|---|---|---|')
foreach ($r in $results) {
    $logRef = if ($r.Log) { '`' + (Split-Path -Leaf $r.Log) + '`' } else { '' }
    [void]$md.Add(("| {0}/{1} | {2} | {3} | {4} | {5} |" -f $r.Group, $r.Name, $r.Status, $r.Seconds, ($r.Notes -replace '\|', '/'), $logRef))
}
[void]$md.Add('')
[void]$md.Add("$($failed.Count) failed, $($flaky.Count) flaky, $(@($results | Where-Object { $_.Status -eq 'PASS' }).Count) passed. Logs beside this report.")
$reportPath = Join-Path $outDir 'report.md'
$md | Set-Content -Path $reportPath -Encoding utf8
Write-Host ''
Write-Host "release gate: $verdict  ($reportPath)"
if ($failed.Count) { exit 1 } else { exit 0 }
