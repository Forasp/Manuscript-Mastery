# Make the Bliss dev server see this game's project.
#
#   . .\tools\link-project.ps1          # dot-source: sets BLISS_PROJECTS_DIR in this shell
#   .\tools\link-project.ps1 -Unlink    # remove the old junction (engine has the setting)
#
# PREFERRED (engine with BLISS_PROJECTS_DIR, bliss/server/projects_dir.py present):
# point the server at project/ instead of junctioning it into the engine. project/
# holds project.json, so Bliss mounts it as ONE project named by its "name"
# (ManuscriptMastery). Either keep the variable in the shell that starts serve.py, or
# pass the folder on the command line:
#
#   python bliss\server\serve.py --root bliss\build\web --projects-dir project --port 8313
#
# The editor will not rename or delete a mounted project; its folder is this checkout.
#
# FALLBACK (an older engine pin without the setting): junction
# bliss/projects/ManuscriptMastery -> ../../project. The engine ignores projects/*,
# so the engine folder stays clean. Junctions need no admin rights.
param([switch]$Unlink, [switch]$Junction)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$target = Join-Path $root 'project'
$projects = Join-Path $root 'bliss\projects'
$link = Join-Path $projects 'ManuscriptMastery'
$hasSetting = Test-Path (Join-Path $root 'bliss\server\projects_dir.py')

function Remove-ProjectJunction {
    if (-not (Test-Path $link)) { return }
    $item = Get-Item $link -Force
    if ($item.LinkType -ne 'Junction') { throw "$link exists and is not a junction; refusing to touch it." }
    # Removing a junction removes the link only, never the folder it points at.
    [System.IO.Directory]::Delete($link)
    "Removed junction $link"
}

if ($hasSetting -and -not $Junction) {
    if ($Unlink) { Remove-ProjectJunction; return }
    $sep = [System.IO.Path]::PathSeparator
    $parts = @($target) + @(($env:BLISS_PROJECTS_DIR -split [regex]::Escape($sep)) |
        Where-Object { $_ -and ($_ -ne $target) })
    $env:BLISS_PROJECTS_DIR = $parts -join $sep
    "BLISS_PROJECTS_DIR = $env:BLISS_PROJECTS_DIR"
    "(dot-source this script to keep it in your shell, or pass --projects-dir project to serve.py)"
    if (Test-Path $link) {
        "Note: the old junction $link is still there and would shadow nothing (the setting is"
        "searched first), but it is no longer needed: .\tools\link-project.ps1 -Unlink"
    }
    return
}

# fallback: the engine pin predates BLISS_PROJECTS_DIR
if ($Unlink) { Remove-ProjectJunction; return }
if (-not (Test-Path $projects)) { New-Item -ItemType Directory $projects | Out-Null }
if (Test-Path $link) {
    $item = Get-Item $link -Force
    if ($item.LinkType -eq 'Junction') { "Already linked: $link -> $($item.Target)"; return }
    throw "$link exists and is not a junction; refusing to touch it."
}
New-Item -ItemType Junction -Path $link -Target $target | Out-Null
if ($Junction) { "Linked $link -> $target" }
else { "Linked $link -> $target (this engine pin has no BLISS_PROJECTS_DIR yet)" }
