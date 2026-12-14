# Dot-source this to get a shell with everything a Bliss build needs:
#   . .\tools\dev-env.ps1
# Emscripten (emcc/emcmake) from D:\Tools\emsdk, plus the MSVC x64 toolchain for native tests.

$emsdk = if ($env:EMSDK_ROOT) { $env:EMSDK_ROOT } else { 'D:\Tools\emsdk' }
if (-not (Test-Path "$emsdk\emsdk_env.ps1")) { throw "emsdk not found at $emsdk (set EMSDK_ROOT)" }
. "$emsdk\emsdk_env.ps1" | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -property installationPath
if ($vs) {
    Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64' | Out-Null
}
# Native builds: the engine's CMake uses GCC/Clang flags (-Wall -Wextra), which MSVC's
# cl rejects, so use the clang++ that ships with VS (links against the MSVC runtime).
# emcmake's toolchain file overrides these for web builds.
if ($vs -and (Test-Path "$vs\VC\Tools\Llvm\x64\bin\clang++.exe")) {
    $env:CC = "$vs\VC\Tools\Llvm\x64\bin\clang.exe"
    $env:CXX = "$vs\VC\Tools\Llvm\x64\bin\clang++.exe"
} else { Write-Warning "VS clang not found; install the 'C++ Clang tools' VS component for native builds" }

# Headless browser for /api/render and the e2e suites: use the Microsoft Edge that ships with
# Windows. Do NOT install Chrome or Playwright's Chromium on this machine (the director's call).
$edge = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
if (Test-Path $edge) { $env:BLISS_CHROMIUM = $edge } else { Write-Warning "Edge not found; /api/render and e2e need BLISS_CHROMIUM" }

# Pin CMake's FindPython3 to the interpreter that has Pillow (the model importer) and PyYAML
# (tools/import_writing.py); otherwise CMake may pick up any stray python on the machine, and a
# build without PyYAML silently ships no writing. MM_PYTHON overrides a cached interpreter
# (CMakeLists.txt); Python3_ROOT_DIR is only a hint for a fresh build directory.
$py = (& python -c "import sys, PIL, yaml; print(sys.executable)" 2>$null)
if ($py) { $env:Python3_ROOT_DIR = Split-Path -Parent $py; $env:MM_PYTHON = $py }
else { Write-Warning "python with Pillow and PyYAML not found; pip install Pillow PyYAML" }

"emcc: $((Get-Command emcc -ErrorAction SilentlyContinue).Source)"
"py:   $py"
"edge: $env:BLISS_CHROMIUM"
"cl:   $((Get-Command cl -ErrorAction SilentlyContinue).Source)"
