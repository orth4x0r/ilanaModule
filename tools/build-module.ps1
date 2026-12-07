# ilanaModule on Windows: build the plugin (VST3 + Standalone, Release) and
# optionally install the VST3.
#
#   powershell -ExecutionPolicy Bypass -File tools\build-module.ps1 [-Install]
#
# -Install copies ilanaModule.vst3 into C:\Program Files\Common Files\VST3
# (run from an administrator PowerShell for that). No Faust needed yet.
param([switch]$Install)
$ErrorActionPreference = "Stop"
$repo = Resolve-Path (Join-Path $PSScriptRoot "..")
Set-Location $repo

$cmake = "cmake"
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $cmake = Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
}

# No -G: CMake picks the newest Visual Studio installed (2022 or 2026).
& $cmake -B build-module -A x64 -DILANA_CLAP=OFF
if ($LASTEXITCODE -ne 0) { throw "configure failed" }
& $cmake --build build-module --config Release --parallel --target ilanaModule_VST3 ilanaModule_Standalone ilanaModuleUiTest
if ($LASTEXITCODE -ne 0) { throw "build failed" }

$test = Get-ChildItem -Recurse -Path build-module -Filter ilanaModuleUiTest.exe | Select-Object -First 1
& $test.FullName
if ($LASTEXITCODE -ne 0) { throw "canvas tests failed" }

$vst3 = Get-ChildItem -Recurse -Directory -Path build-module -Filter "ilanaModule.vst3" | Where-Object { $_.FullName -match "Release" } | Select-Object -First 1
if ($Install) {
    $dest = "C:\Program Files\Common Files\VST3\ilanaModule.vst3"
    if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
    Copy-Item -Recurse $vst3.FullName $dest
    Write-Host "Installed: $dest"
} else {
    Write-Host "VST3: $($vst3.FullName)"
}
