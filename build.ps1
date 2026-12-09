<#
.SYNOPSIS
  Builds VocalRider end to end on Windows: engine DLL (CMake/MSVC), DSP tests, the WPF app
  (self-contained .NET 8) and, if Inno Setup is installed, the installer.

.EXAMPLE
  ./build.ps1                 # Release build + tests + installer
  ./build.ps1 -SkipInstaller  # stop after dist\
#>
param(
    [string]$Configuration = "Release",
    [switch]$SkipTests,
    [switch]$SkipInstaller
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$build = Join-Path $root "build\engine"
$dist = Join-Path $root "dist"

function Step($msg) { Write-Host "`n==> $msg" -ForegroundColor Cyan }

Step "Configuring engine (CMake, x64)"
cmake -S (Join-Path $root "engine") -B $build -A x64
if ($LASTEXITCODE) { throw "cmake configure failed" }

Step "Building engine ($Configuration)"
cmake --build $build --config $Configuration --parallel
if ($LASTEXITCODE) { throw "engine build failed" }

if (-not $SkipTests) {
    Step "Running DSP unit tests"
    ctest --test-dir $build -C $Configuration --output-on-failure
    if ($LASTEXITCODE) { throw "unit tests failed" }
}

$engineDll = Join-Path $build "$Configuration\vocalrider_engine.dll"
if (-not (Test-Path $engineDll)) { throw "engine DLL not found at $engineDll" }

Step "Publishing WPF app (self-contained win-x64)"
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
dotnet publish (Join-Path $root "app\VocalRider\VocalRider.csproj") -c $Configuration -r win-x64 --self-contained true `
    -p:EngineDll="$engineDll" -p:PublishReadyToRun=true -o $dist
if ($LASTEXITCODE) { throw "dotnet publish failed" }
Copy-Item $engineDll $dist -Force
Copy-Item (Join-Path $build "$Configuration\vgr_offline.exe") $dist -Force -ErrorAction SilentlyContinue

if (-not $SkipInstaller) {
    $iscc = @(
        (Get-Command iscc.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source),
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
        "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
    ) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
    if ($iscc) {
        Step "Building installer (Inno Setup)"
        & $iscc (Join-Path $root "installer\VocalRider.iss")
        if ($LASTEXITCODE) { throw "installer build failed" }
        Write-Host "Installer: $(Join-Path $root 'installer\Output')" -ForegroundColor Green
    } else {
        Write-Warning "Inno Setup 6 not found - skipping installer (winget install JRSoftware.InnoSetup)."
    }
}

Write-Host "`nDone. App: $dist\VocalRider.exe" -ForegroundColor Green
