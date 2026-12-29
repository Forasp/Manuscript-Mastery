# THE BOT'S CHUNKED TESTS (design ruling: "Don't need the bot to fully run through the entire game, just to test
# all the core mechanics, and that things are not horribly broken"). Each test is one tools/complete-run.ps1 run with
# its own shots folder (build\review-shots\bot-run-<stamp>-<test>, the newest 3 kept per test), one at a time:
#   1. vestibule   the first room by play: every book home, every puzzle solved (MM_COMPLETE_MODE=room:vestibule)
#   2. fast        the house by the game's debug shelve, the gates, puzzles, all three endings and the Turning by play,
#                  saving the jump-in states on the way (build\bot-states: pct25 pct50 pct75 pct95 pre-ending ngplus)
#   3. jump-<state> for each state: the core mechanics checked from there (shelving, the bag, a puzzle, spells, curses,
#                  doors, the journal and hints, save and load, Novel); a check passes when nothing is broken
#   . .\tools\dev-env.ps1
#   .\tools\bot-tests.ps1                    # all of them
#   .\tools\bot-tests.ps1 -Only fast,jump    # some
#   .\tools\bot-tests.ps1 -Only fast-chunk   # ONE CHUNK of the fast run, at most -StopMin (50) minutes of play: the first
#        starts fresh (build\bot-states emptied), each next one resumes from build\bot-states\chunk.save. Exit 5 and
#        "TEST fast-<n> CHUNK DONE": more to do, run it again; exit 0: the fast run finished (the Turning, NG+), the
#        jump-in states are all saved; exit 1: blocked (FAIL). After 0 or 1 the next fast-chunk starts a new run.
param([string[]]$Only = @('vestibule', 'fast', 'jump'), [int]$StopMin = 50)
$ErrorActionPreference = 'Continue'
$repo = Split-Path -Parent $PSScriptRoot
$states = Join-Path $repo 'build\bot-states'
$results = New-Object System.Collections.ArrayList
function Run-Test([string]$test, [hashtable]$envs) {
    foreach ($k in 'MM_COMPLETE_MODE', 'MM_COMPLETE_STATES', 'MM_COMPLETE_RESUME', 'MM_COMPLETE_STOP_MIN', 'MM_COMPLETE_CHUNK') { Remove-Item "Env:$k" -ErrorAction SilentlyContinue }
    foreach ($k in $envs.Keys) { Set-Item "Env:$k" $envs[$k] }
    $t0 = Get-Date
    & (Join-Path $PSScriptRoot 'complete-run.ps1') -Test $test *> (Join-Path $repo "build\bot-test-$test.log")
    $code = $LASTEXITCODE
    $dir = (Get-ChildItem (Join-Path (Split-Path -Parent (git -C $repo rev-parse --path-format=absolute --git-common-dir)) 'build\review-shots') -Directory -Filter "bot-run-*-$test" |
            Sort-Object Name -Descending | Select-Object -First 1 | ForEach-Object { $_.FullName })
    $min = [math]::Round(((Get-Date) - $t0).TotalMinutes, 1)
    $verdict = switch ($code) { 0 { 'PASS' } 1 { 'FAIL' } 4 { 'PASS (shots incomplete)' } 5 { 'CHUNK DONE' } default { "ERROR $code" } }
    [void]$results.Add([pscustomobject]@{ Test = $test; Result = $verdict; Minutes = $min; Folder = $dir })
    Write-Host ("TEST {0,-18} {1,-24} {2,6} min  {3}" -f $test, $verdict, $min, $dir)
    foreach ($k in $envs.Keys) { Remove-Item "Env:$k" -ErrorAction SilentlyContinue }
    return $code
}
if ($Only -contains 'fast-chunk') {
    $chunk = Join-Path $states 'chunk.save'
    $nfile = Join-Path $states 'chunk.n'
    if (-not (Test-Path $chunk)) {                          # a new fast run: its states from scratch
        if (Test-Path $states) { Get-ChildItem $states -File | Remove-Item -Force }
        New-Item -ItemType Directory -Force $states | Out-Null
        Set-Content -Path $nfile -Value '0' -Encoding ascii
    }
    $n = 1 + [int](Get-Content $nfile -ErrorAction SilentlyContinue | Select-Object -First 1)
    Set-Content -Path $nfile -Value "$n" -Encoding ascii
    $envs = @{ MM_COMPLETE_MODE = 'fast'; MM_COMPLETE_STATES = $states; MM_COMPLETE_STOP_MIN = "$StopMin"; MM_COMPLETE_CHUNK = $chunk }
    if (Test-Path $chunk) { $envs.MM_COMPLETE_RESUME = $chunk }
    # (the resume reads chunk.save while this chunk writes a new one: copy it aside first)
    if ($envs.ContainsKey('MM_COMPLETE_RESUME')) {
        foreach ($x in '', '.reached', '.chunk') { if (Test-Path "$chunk$x") { Copy-Item -Force "$chunk$x" (Join-Path $states "resume.save$x") } }
        $envs.MM_COMPLETE_RESUME = Join-Path $states 'resume.save'
    }
    $code = Run-Test "fast-$n" $envs
    if ($code -ne 5) { foreach ($x in '', '.reached', '.chunk') { Remove-Item -Force "$chunk$x" -ErrorAction SilentlyContinue } }
    exit $code
}
if ($Only -contains 'vestibule') { $null = Run-Test 'vestibule' @{ MM_COMPLETE_MODE = 'room:vestibule' } }
if ($Only -contains 'fast') {
    New-Item -ItemType Directory -Force $states | Out-Null
    $null = Run-Test 'fast' @{ MM_COMPLETE_MODE = 'fast'; MM_COMPLETE_STATES = $states }
}
if ($Only -contains 'jump') {
    foreach ($s in 'pct25', 'pct50', 'pct75', 'pct95', 'pre-ending', 'ngplus') {
        $save = Join-Path $states "$s.save"
        if (-not (Test-Path $save)) { [void]$results.Add([pscustomobject]@{ Test = "jump-$s"; Result = 'NO STATE'; Minutes = 0; Folder = '' }); Write-Host "TEST jump-$s  NO STATE ($save)"; continue }
        $null = Run-Test "jump-$s" @{ MM_COMPLETE_MODE = 'jump'; MM_COMPLETE_RESUME = $save }
    }
}
Write-Host ''
$results | Format-Table -AutoSize | Out-String -Width 220 | Write-Host
