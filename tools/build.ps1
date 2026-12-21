# Builds everything from a fresh copy of the repository:  powershell -ExecutionPolicy Bypass -File tools\build.ps1
# Needs git, Visual Studio 2022 with C++ (its CMake is used), Rust (cargo), Node.js, and Python 3.10+ with Pillow.
#
#   external\vicehook        ViceHook's SDK, as its author publishes it
#   external\vicerpf         the archive tool with patches\vicerpf.patch (models whose size changes)
#   external\vicerpf-carve   the same with patches\vicerpf-carve.patch (new characters)
#   build\                   VicePeds.asi, CustomCharacters.dll, vicerpf_mods.dll and the tests
#   VicePeds Importer\       VicePeds Importer.exe and all it needs
#   release\                 with -Package: the two .zip files of a release, and their SHA-256
param([switch]$Package, [switch]$SkipTests)
$ErrorActionPreference = "Stop"
$Root = Split-Path $PSScriptRoot -Parent
Set-Location $Root

function Invoke-Tool([string]$exe, [string[]]$list) {
  & $exe @list
  if ($LASTEXITCODE -ne 0) { throw "$exe $($list -join ' ') stopped with code $LASTEXITCODE" }
}
function Get-Source($folder, $url, $commit, $patch) {
  if (Test-Path "external\$folder") { return }
  Write-Host "== external\$folder"
  Invoke-Tool git @("-c", "core.autocrlf=false", "clone", "--quiet", $url, "external\$folder")
  Invoke-Tool git @("-C", "external\$folder", "config", "core.autocrlf", "false")
  Invoke-Tool git @("-C", "external\$folder", "-c", "advice.detachedHead=false", "checkout", "--quiet", $commit)
  if ($patch) { Invoke-Tool git @("-C", "external\$folder", "apply", "--whitespace=nowarn", "$Root\patches\$patch") }
}
Get-Source "vicehook" "https://github.com/0x000NULL/vicehook" "fc663c511fab191f57e7e3611dd71bf26bddc0fe" $null
Get-Source "vicerpf" "https://github.com/0x000NULL/vicerpf" "96f762cb0251befcc72c52c0fc0913248b900155" "vicerpf.patch"
Get-Source "vicerpf-carve" "https://github.com/0x000NULL/vicerpf" "96f762cb0251befcc72c52c0fc0913248b900155" "vicerpf-carve.patch"

# Rust writes the folders it was built in into the program. These keep the builder's user name out of it.
$cargoHome = if ($env:CARGO_HOME) { $env:CARGO_HOME } else { "$env:USERPROFILE\.cargo" }
$env:CARGO_ENCODED_RUSTFLAGS = @("--remap-path-prefix=$env:USERPROFILE=C:\user", "--remap-path-prefix=$cargoHome=C:\cargo", "--remap-path-prefix=$Root=C:\src") -join [char]0x1f
foreach ($dir in "external\vicerpf", "external\vicerpf-carve", "tools\characters\loader") {
  Write-Host "== $dir"
  Invoke-Tool cargo @("build", "--release", "--locked", "--quiet", "--manifest-path", "$dir\Cargo.toml", "--target-dir", "$dir\target")
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
# Newest first; one without its CMake part is passed over.
$bin = & $vswhere -products * -sort -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath |
  ForEach-Object { "$_\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin" } | Where-Object { Test-Path "$_\cmake.exe" } | Select-Object -First 1
if (-not $bin) { throw "Visual Studio 2022 with C++ and its CMake tools wasn't found" }
Write-Host "== the mod"
Invoke-Tool "$bin\cmake.exe" @("-S", ".", "-B", "build", "-A", "x64")
Invoke-Tool "$bin\cmake.exe" @("--build", "build", "--config", "Release", "--", "/v:quiet", "/nologo")
Invoke-Tool "$bin\cmake.exe" @("-S", "external\vicerpf\tools\modloader", "-B", "build\modloader", "-A", "x64")
Invoke-Tool "$bin\cmake.exe" @("--build", "build\modloader", "--config", "Release", "--target", "vicerpf_mods", "--", "/v:quiet", "/nologo")
if (-not $SkipTests) { Invoke-Tool "$bin\ctest.exe" @("--test-dir", "build", "-C", "Release", "--output-on-failure") }

Write-Host "== the importer"
Push-Location importer
try {
  if (-not (Test-Path node_modules)) { Invoke-Tool npm.cmd @("ci") }
  if (-not (Test-Path node_modules\electron\dist)) { Invoke-Tool node @("node_modules\electron\install.js") }
  if (-not (Test-Path test-assets)) { Invoke-Tool npm.cmd @("run", "test-models") }
  if (-not $SkipTests) { Invoke-Tool npm.cmd @("test") }
  Invoke-Tool npm.cmd @("run", "exe")
} finally { Pop-Location }

if ($Package) {
  Write-Host "== release"
  Invoke-Tool python @("-I", "tools\package.py")
}
