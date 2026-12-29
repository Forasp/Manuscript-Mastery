# ONE COMPLETABILITY RUN, WITH ITS SHOTS (design ruling: "keep a couple runs worth of screenshots and take
# screenshots each run of the bot, we can delete older ones as newer ones come in").
#   . .\tools\dev-env.ps1
#   .\tools\complete-run.ps1                 # the bot from New Game, then its shots; keeps the newest 3 runs
#   .\tools\complete-run.ps1 -Keep 5 -NoShots
# What it does:
#   1. runs build/native/mm_complete (the playthrough bot) with MM_COMPLETE_SHOTS: a snapshot at each milestone;
#   2. shoots them in the web build in Edge (tools/bot_shots.js: build/web must be built from the same sources);
#   3. writes them to <main checkout>\build\review-shots\bot-run-<yyyymmdd-hhmm>-<game head>\ with index.md (what
#      each shot shows, and where the bot got to) and the bot's log;
#   4. keeps the newest -Keep (3) bot-run-* folders there and deletes older ones: only bot-run-* folders, nothing
#      else; and writes build\review-shots\latest.md pointing at the newest.
# Exit code: the bot's (0 finished, 1 blocked, 2 could not start); 4 when the bot finished or blocked but the shots
# could not all be taken. Edge only, servers on 127.0.0.1; it stops only processes it started (by PID).
param(
    [int]$Keep = 3,
    [string]$Test = '',            # a test's name (vestibule, fast, jump-pct25 ...): its folder bot-run-<stamp>-<test>, kept per test
    [string]$ShotsRoot = '',
    [switch]$NoShots,
    [int]$SimHz = 30,
    [string]$Exe = ''
)
$ErrorActionPreference = 'Continue'
$repo = Split-Path -Parent $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $repo 'build\native\mm_complete.exe' }
if (-not (Test-Path $Exe)) { Write-Host "no $Exe (cmake --build build/native --target mm_complete)"; exit 2 }
# the MAIN checkout's build\review-shots (browsed there), from a worktree too
if (-not $ShotsRoot) {
    $common = (git -C $repo rev-parse --path-format=absolute --git-common-dir) 2>$null
    $main = if ($common) { Split-Path -Parent $common } else { $repo }
    $ShotsRoot = Join-Path $main 'build\review-shots'
}
$head = (git -C $repo rev-parse --short HEAD) 2>$null
$stamp = (Get-Date).ToString('yyyyMMdd-HHmm')
$runDir = Join-Path $ShotsRoot $(if ($Test) { "bot-run-$stamp-$Test" } else { "bot-run-$stamp-$head" })
$snaps = Join-Path $repo "build\bot-snaps\$stamp-$(if ($Test) { $Test } else { 'full' })"
New-Item -ItemType Directory -Force $runDir, $snaps | Out-Null
$log = Join-Path $runDir 'mm_complete.log'
# latest.md points at this run while it plays (the folder can be opened as the shots land), and again at the end
$runName = Split-Path $runDir -Leaf
[IO.File]::WriteAllLines((Join-Path $ShotsRoot 'latest.md'), [string[]]@('# The bot''s playthrough shots', '',
    "Newest: [$runName]($runName/) (playing now: its shots land as the bot reaches each milestone; index.md is written at the end)"),
    (New-Object System.Text.UTF8Encoding($false)))
# no real pointer lock in the shooter's Edge (the shared fake, loaded first: tests/lib/no_real_pointer_lock.js)
$env:NODE_OPTIONS = "--require=$(Join-Path $repo 'tests\lib\no_real_pointer_lock.js')"

# ---- 1. the shooter, following the bot (each snapshot shot and deleted as it comes: a run's are gigabytes) ----
$shotCode = 0
$shooter = $null
if (-not $NoShots) {
    $env:NODE_PATH = Join-Path $repo 'bliss\node_modules'
    $shotLog = Join-Path $runDir 'bot_shots.log'
    $shooter = Start-Process -FilePath 'node' -NoNewWindow -PassThru -WorkingDirectory $repo `
        -ArgumentList ('"' + (Join-Path $repo 'tools\bot_shots.js') + '" --follow --snaps "' + $snaps + '" --out "' + $runDir + '" --title "The bot''s playthrough, ' + $stamp + ' (game ' + $head + ')"') `
        -RedirectStandardOutput $shotLog -RedirectStandardError "$shotLog.err"
    $null = $shooter.Handle                                  # (keeps ExitCode readable)
}

# ---- 2. the bot ----
$env:MM_SIM_HZ = "$SimHz"
if (-not $NoShots) { $env:MM_COMPLETE_SHOTS = $snaps }
$env:MM_COMPLETE_SAVE = Join-Path $repo 'build\bot-blocked.save'   # (blocked: the state, for MM_COMPLETE_RESUME while a fix is made)
$t0 = Get-Date
& $Exe *> $log
$botCode = $LASTEXITCODE
Remove-Item Env:MM_COMPLETE_SHOTS, Env:MM_COMPLETE_SAVE -ErrorAction SilentlyContinue
$botMin = [math]::Round(((Get-Date) - $t0).TotalMinutes, 1)
Write-Host "mm_complete: exit $botCode after $botMin min (log $log)"
if ($shooter) {
    Set-Content -Path (Join-Path $snaps 'done') -Value "$botCode" -Encoding ascii   # the shooter finishes what is left and stops
    if (-not $shooter.WaitForExit(60 * 60 * 1000)) { Stop-Process -Id $shooter.Id -Force -ErrorAction SilentlyContinue }
    $shotCode = $shooter.ExitCode
    if (Test-Path "$shotLog.err") { Get-Content "$shotLog.err" -Raw | Add-Content $shotLog; Remove-Item "$shotLog.err" }
    Write-Host "bot_shots: exit $shotCode ($((Get-ChildItem $runDir -Filter *.png).Count) shots)"
}
Remove-Item -Recurse -Force $snaps -ErrorAction SilentlyContinue

# ---- 3. where the bot got to, at the top of the index ----
$lines = Get-Content $log -Encoding UTF8 -ErrorAction SilentlyContinue
$summary = New-Object System.Collections.ArrayList
[void]$summary.Add("## Where the bot got to")
[void]$summary.Add('')
$verdict = if ($Test -and $Test -ne 'full') { switch ($botCode) { 0 { 'PASS' } 1 { 'FAIL (see below)' } 5 { 'CHUNK DONE (it stopped at its time; the next chunk resumes)' } default { "it did not run to an end (exit $botCode)" } } } else { switch ($botCode) { 0 { 'it FINISHED the game (the Turning, then New Game Plus)' } 1 { 'it was BLOCKED' } default { "it did not run to an end (exit $botCode)" } } }
[void]$summary.Add("Game $head, $botMin min: $verdict.")
$lastPass = $lines | Where-Object { $_ -match '^pass ' } | Select-Object -Last 1
$checks = $lines | Where-Object { $_ -match '^(CHECK |ROOM |jump-in|state |  ending |THE TURNING|NEW GAME PLUS|CHUNK DONE|resumed from)' }
if ($lastPass) { [void]$summary.Add("The last pass: $lastPass") }
if ($checks) { [void]$summary.Add(''); [void]$summary.Add('```'); foreach ($c in $checks) { [void]$summary.Add($c) }; [void]$summary.Add('```') }
$at = -1
for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match '^BLOCKED') { $at = $i; break } }
if ($at -ge 0) {
    [void]$summary.Add('')
    [void]$summary.Add('```')
    foreach ($l in $lines[$at..([math]::Min($at + 8, $lines.Count - 1))]) { [void]$summary.Add($l) }
    [void]$summary.Add('```')
    [void]$summary.Add('(the whole chain and every gate out of the rooms reached: `mm_complete.log`)')
}
[void]$summary.Add('')
$idx = Join-Path $runDir 'index.md'
$body = if (Test-Path $idx) { Get-Content $idx -Encoding UTF8 } else { @("# The bot's playthrough, $stamp (game $head)", '', '(no shots)') }
# the summary goes after the index's title line
$out = @($body[0], '') + $summary + ($body | Select-Object -Skip 1)
[IO.File]::WriteAllLines($idx, [string[]]$out, (New-Object System.Text.UTF8Encoding($false)))

# ---- 4. retention: the newest -Keep bot-run-* folders; latest.md ----
# kept per test: this test's own runs (a full run's are named for the game's head)
# (the fast run's chunks, fast-1 fast-2 ..., are kept together: the newest 12 of them)
$chunked = $Test -match '^fast-\d+$'
$runs = Get-ChildItem $ShotsRoot -Directory -Filter $(if ($chunked) { 'bot-run-*-fast-*' } elseif ($Test) { "bot-run-*-$Test" } else { 'bot-run-*' }) | Where-Object { $Test -or $_.Name -notmatch '-(vestibule|fast|fast-\d+|jump-.+)$' } | Sort-Object Name -Descending
$keepN = if ($chunked) { [math]::Max($Keep, 12) } else { [math]::Max(1, $Keep) }
foreach ($old in ($runs | Select-Object -Skip $keepN)) {
    if ($old.Name -like 'bot-run-*' -and $old.Parent.FullName -eq (Get-Item $ShotsRoot).FullName) {
        Remove-Item -Recurse -Force $old.FullName
        Write-Host "deleted the older run $($old.Name)"
    }
}
$newest = (Get-ChildItem $ShotsRoot -Directory -Filter 'bot-run-*' | Sort-Object Name -Descending | Select-Object -First 1).Name
$latest = @('# The bot''s playthrough shots', '', "Newest: [$newest]($newest/index.md)", '',
            "The newest $Keep runs are kept (tools/complete-run.ps1 -Keep):", '') +
          (Get-ChildItem $ShotsRoot -Directory -Filter 'bot-run-*' | Sort-Object Name -Descending | ForEach-Object { "- [$($_.Name)]($($_.Name)/index.md)" })
[IO.File]::WriteAllLines((Join-Path $ShotsRoot 'latest.md'), [string[]]$latest, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "shots: $runDir (latest.md updated)"

if ($botCode -ne 0) { exit $botCode }
if ($shotCode -ne 0) { exit 4 }
exit 0
