# The CI gate on Windows, the twin of tools/verify.sh: build every target,
# then the unit tests, the FX plugin tests, the UI test, the preset
# fingerprints and pluginval at strictness 10 on both plugins. Stops at the
# first failure. The self-hosted runner workflow (.github/workflows/
# self-hosted.yml) runs this; it works the same from a terminal.
#
#   powershell -ExecutionPolicy Bypass -File tools\verify.ps1            everything
#   powershell -ExecutionPolicy Bypass -File tools\verify.ps1 -Quick     skip pluginval
#   ... -Jobs 2                                                           build parallelism
#
# Jobs defaults to 1 (one project at a time): this PC runs out of memory
# with more. Needs CMake and Visual Studio (2022 or later, Build Tools
# will do: CMake picks the newest one installed); Python for the fingerprint
# check (skipped without it). pluginval is fetched once into build\pluginval.
param(
    [switch] $Quick,
    [int] $Jobs = 1
)

$ErrorActionPreference = "Stop"
Set-Location (Join-Path $PSScriptRoot "..")
$env:ILANA_CI = "1"

function Step($name) { Write-Host ""; Write-Host "=== $name" }
function Check($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)" } }

$release = "build\{0}_artefacts\Release\{0}.exe"

Step "Build"
if (-not (Test-Path build\CMakeCache.txt)) {
    cmake -B build -A x64; Check "configure"
}
cmake --build build --config Release --parallel $Jobs --target ilanaSynth_VST3 ilanaSynthFX_VST3 ilanaTableTest ilanaFxTest ilanaSnapshot ilanaFingerprint; Check "build"

$python = Get-Command python -ErrorAction SilentlyContinue
if ($python) {
    Step "Doc paths"
    python tools\check_doc_paths.py; Check "doc paths"

    Step "Layout literal ratchet"
    python tools\layout_literal_ratchet.py; Check "layout literal ratchet"
}

Step "Unit tests"
& ($release -f "ilanaTableTest") | Tee-Object -FilePath build\table-test.txt | Select-String -Pattern "^FAIL|TESTS"
if (-not (Select-String -Path build\table-test.txt -Pattern "ALL TESTS PASSED" -Quiet)) { throw "unit tests failed (build\table-test.txt)" }

Step "FX plugin tests"
& ($release -f "ilanaFxTest") | Tee-Object -FilePath build\fx-test.txt | Select-Object -Last 1
if ($LASTEXITCODE -ne 0) { Get-Content build\fx-test.txt -Tail 25; throw "FX plugin tests failed (exit $LASTEXITCODE)" }

Step "UI tests"
& ($release -f "ilanaSnapshot") --uitest | Tee-Object -FilePath build\ui-test.txt | Select-Object -Last 1
if ($LASTEXITCODE -ne 0) { Get-Content build\ui-test.txt -Tail 25; throw "UI tests failed (exit $LASTEXITCODE)" }

Step "Preset fingerprints"
& ($release -f "ilanaFingerprint") build\fingerprints.csv | Out-Null; Check "fingerprints"
# Fingerprints differ in the last bits between platforms: compare against a
# Windows baseline when one is committed (copy build\fingerprints.csv to
# tests\fingerprints-windows.csv to make one).
if ((Test-Path tests\fingerprints-windows.csv) -and $python) {
    python tools\compare_fingerprints.py tests\fingerprints-windows.csv build\fingerprints.csv --fail | Select-Object -Last 3
    Check "fingerprint comparison"
} else {
    Write-Host "written to build\fingerprints.csv (no Windows baseline or no Python: not compared)"
}

if (-not $Quick) {
    Step "pluginval (strictness 10)"
    $pv = if ($env:PLUGINVAL) { $env:PLUGINVAL } else { "build\pluginval\pluginval.exe" }
    if (-not (Test-Path $pv)) {
        New-Item -ItemType Directory -Force build\pluginval | Out-Null
        Invoke-WebRequest -Uri https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_Windows.zip -OutFile build\pluginval\pluginval.zip
        Expand-Archive -Force build\pluginval\pluginval.zip build\pluginval
    }
    foreach ($plugin in @("build\ilanaSynth_artefacts\Release\VST3\ilanaSynth.vst3", "build\ilanaSynthFX_artefacts\Release\VST3\ilanaSynth FX.vst3")) {
        # pluginval.exe is a GUI program: PowerShell doesn't wait for one run
        # with "&", so this step reported a pass before pluginval had a
        # result (2026-12-03). Start-Process -Wait waits and gives the exit code.
        $run = Start-Process -FilePath $pv -Wait -PassThru -NoNewWindow `
            -ArgumentList @("--strictness-level", "10", "--validate-in-process", "--timeout-ms", "600000", "`"$plugin`"") `
            -RedirectStandardOutput build\pluginval.txt -RedirectStandardError build\pluginval-err.txt
        if ($run.ExitCode -ne 0) { Get-Content build\pluginval.txt -Tail 30; Get-Content build\pluginval-err.txt -Tail 10; throw "pluginval failed on $plugin (exit $($run.ExitCode))" }
        Write-Host "${plugin}: $(Select-String -Path build\pluginval.txt -Pattern 'SUCCESS|FAILED' | Select-Object -Last 1)"
    }
}

Step "All checks passed"
