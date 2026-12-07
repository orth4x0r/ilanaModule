# ilanaModule step 0 on Windows: get libfaust, build the proof plugin and the
# bench (Release), run the bench, and optionally install the VST3.
#
#   powershell -ExecutionPolicy Bypass -File tools\module-proof\build-proof.ps1 [-Install]
#
# -Install copies "ilanaModule Proof.vst3" into C:\Program Files\Common Files\VST3
# (run from an administrator PowerShell for that). Without it the script
# prints where the VST3 is.
#
# libfaust: the official Faust package (GitHub release Faust-<ver>-win64.exe)
# carries include\ and lib\libfaustwithllvm.lib (static, LLVM inside, /MD
# Release). The script unpacks it with 7-Zip when 7-Zip is installed, else
# runs the installer silently into ext\faust-win (may show a UAC prompt).
param(
    [switch]$Install,
    [string]$FaustVersion = "2.95.5"
)
$ErrorActionPreference = "Stop"
$repo = Resolve-Path (Join-Path $PSScriptRoot "..\..")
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
    if ($sevenZip) {
        Write-Host "Unpacking with 7-Zip..."
        & $sevenZip x -y "-o$faustDir" $exe "lib\libfaustwithllvm.lib" "include\*" | Out-Null
    } else {
        Write-Host "Running the Faust installer silently into $faustDir ..."
        Start-Process -FilePath $exe -ArgumentList "/S", "/D=$faustDir" -Wait
    }
    if (-not (Test-Path $faustLib)) { throw "libfaustwithllvm.lib not found under $faustDir after unpacking" }
}
Write-Host "libfaust: $faustLib"

$cmake = "cmake"
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $cmake = Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
}

# No -G: CMake picks the newest Visual Studio installed (2022 or 2026), as build-and-install.cmd does.
& $cmake -B build-proof -A x64 -DILANA_MODULE_PROOF=ON "-DILANA_FAUST_DIR=$faustDir" -DILANA_CLAP=OFF
if ($LASTEXITCODE -ne 0) { throw "configure failed" }
& $cmake --build build-proof --config Release --parallel --target ilanaModuleProof_VST3 ilanaModuleProof_Standalone ilanaModuleProofBench
if ($LASTEXITCODE -ne 0) { throw "build failed" }

Write-Host "`n=== Bench ==="
$bench = Get-ChildItem -Recurse -Path build-proof -Filter ilanaModuleProofBench.exe | Select-Object -First 1
& $bench.FullName
$vst3 = Get-ChildItem -Recurse -Directory -Path build-proof -Filter "ilanaModule Proof.vst3" | Where-Object { $_.FullName -match "Release" } | Select-Object -First 1
Write-Host "`nVST3: $($vst3.FullName)"
if ($Install) {
    $dest = "$env:CommonProgramFiles\VST3\ilanaModule Proof.vst3"
    if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
    Copy-Item -Recurse $vst3.FullName $dest
    Write-Host "Installed: $dest"
}
