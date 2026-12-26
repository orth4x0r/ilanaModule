# ilanaModule on Windows: build the plugin (VST3 + Standalone, Release) and
# optionally install the VST3.
#
#   powershell -ExecutionPolicy Bypass -File tools\build-module.ps1 [-Install]
#
# -Install copies ilanaModule.vst3 into C:\Program Files\Common Files\VST3
# (run from an administrator PowerShell for that).
#
# The compiler (split blocks, step 2) needs libfaust: the official Faust
# package's lib\libfaustwithllvm.lib in ext\faust-win, fetched the first time
# (as tools\module-proof\build-proof.ps1 does; about 140 MB).
param([switch]$Install, [string]$FaustVersion = "2.95.5")
$ErrorActionPreference = "Stop"
$repo = Resolve-Path (Join-Path $PSScriptRoot "..")
Set-Location $repo

$faustDir = Join-Path $repo "ext\faust-win"
$faustLib = Join-Path $faustDir "lib\libfaustwithllvm.lib"
if (-not (Test-Path $faustLib)) {
    New-Item -ItemType Directory -Force -Path (Join-Path $repo "ext") | Out-Null
    $exe = Join-Path $repo "ext\Faust-$FaustVersion-win64.exe"
    if (-not (Test-Path $exe)) {
        $url = "https://github.com/grame-cncm/faust/releases/download/$FaustVersion/Faust-$FaustVersion-win64.exe"
        Write-Host "Downloading $url (about 140 MB)..."
        Invoke-WebRequest -Uri $url -OutFile $exe
    }
    $sevenZip = @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
    if ($sevenZip) { & $sevenZip x -y "-o$faustDir" $exe "lib\libfaustwithllvm.lib" "include\*" "share\faust\*" | Out-Null }
    else { Start-Process -FilePath $exe -ArgumentList "/S", "/D=$faustDir" -Wait }
    if (-not (Test-Path $faustLib)) { throw "libfaustwithllvm.lib not found under $faustDir after unpacking" }
}

$cmake = "cmake"
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $cmake = Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
}

# No -G: CMake picks the newest Visual Studio installed (2022 or 2026).
& $cmake -B build-module -A x64 -DILANA_CLAP=OFF "-DILANA_FAUST_DIR=$faustDir"
if ($LASTEXITCODE -ne 0) { throw "configure failed" }
& $cmake --build build-module --config Release --parallel --target ilanaModule_VST3 ilanaModule_Standalone ilanaModuleUiTest ilanaModulePluginTest
if ($LASTEXITCODE -ne 0) { throw "build failed" }

$test = Get-ChildItem -Recurse -Path build-module -Filter ilanaModuleUiTest.exe | Select-Object -First 1
& $test.FullName
if ($LASTEXITCODE -ne 0) { throw "canvas tests failed" }

$vst3 = Get-ChildItem -Recurse -Directory -Path build-module -Filter "ilanaModule.vst3" | Where-Object { $_.FullName -match "Release" } | Select-Object -First 1
# The finished plugin: does it have the compiler?
$pluginTest = Get-ChildItem -Recurse -Path build-module -Filter ilanaModulePluginTest.exe | Select-Object -First 1
& $pluginTest.FullName $vst3.FullName
if ($LASTEXITCODE -ne 0) { throw "the built plugin's test failed" }
if ($Install) {
    $dest = "C:\Program Files\Common Files\VST3\ilanaModule.vst3"
    if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
    Copy-Item -Recurse $vst3.FullName $dest
    Write-Host "Installed: $dest"
    # Faust's libraries, for CODE boxes that import("stdfaust.lib").
    $libs = Join-Path $faustDir "share\faust"
    $sevenZip = @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not (Test-Path (Join-Path $libs "stdfaust.lib")) -and $sevenZip) {
        $exe = Join-Path $repo "ext\Faust-$FaustVersion-win64.exe"
        if (Test-Path $exe) { & $sevenZip x -y "-o$faustDir" $exe "share\faust\*" | Out-Null }
    }
    if (Test-Path (Join-Path $libs "stdfaust.lib")) {
        $libDest = Join-Path $env:APPDATA "ilanaModule\faustlibraries"
        New-Item -ItemType Directory -Force -Path $libDest | Out-Null
        Copy-Item -Force (Join-Path $libs "*.lib") $libDest
        Write-Host "Faust libraries: $libDest"
    } else { Write-Host "Faust libraries not found: CODE boxes work without import()" }
} else {
    Write-Host "VST3: $($vst3.FullName)"
}
