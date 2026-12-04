param(
    [ValidateSet("Release", "Debug")]
    [string]$Configuration = "Release",
    [switch]$InstallVst3,
    [switch]$InstallBuildTools
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $ProjectRoot

Write-Host "=== CastingCouch Build & Packaging Script ===" -ForegroundColor Cyan

function Resolve-CMakePath {
    $vsCmakePaths = @(
        "C:\Program Files\CMake\bin\cmake.exe",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe",
        "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    )
    foreach ($p in $vsCmakePaths) {
        if (Test-Path $p) {
            $dir = Split-Path $p
            if ($env:PATH -notlike "*$dir*") {
                $env:PATH = "$dir;$env:PATH"
            }
            return $p
        }
    }
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

function Test-VcToolsInstalled {
    $msvcDirs = @(
        "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC",
        "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\MSVC"
    )
    foreach ($d in $msvcDirs) {
        if (Test-Path $d) {
            $cl = Get-ChildItem $d -Recurse -Filter "cl.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($cl) { return $true }
        }
    }
    return $false
}

# 1. Locate CMake
$cmakeExe = Resolve-CMakePath

# 2. Check for MSVC C++ compiler (cl.exe)
$hasVcTools = Test-VcToolsInstalled

if (-not $hasVcTools -or -not $cmakeExe) {
    if ($InstallBuildTools) {
        if (-not $cmakeExe) {
            Write-Host "Installing CMake via winget..." -ForegroundColor Yellow
            winget install --id Kitware.CMake -e --source winget --accept-package-agreements --accept-source-agreements
            $cmakeExe = Resolve-CMakePath
        }

        if (-not $hasVcTools) {
            Write-Host "Installing Visual Studio 2022 C++ Desktop Workload (Accept the UAC prompt)..." -ForegroundColor Yellow
            $vsSetup = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\setup.exe"
            if (Test-Path $vsSetup) {
                $vsArgs = 'modify --installPath "C:\Program Files\Microsoft Visual Studio\2022\Community" --add Microsoft.VisualStudio.Workload.NativeDesktop --includeRecommended --passive --norestart'
                $proc = Start-Process -FilePath $vsSetup -ArgumentList $vsArgs -Verb RunAs -PassThru -Wait
                if ($proc.ExitCode -ne 0 -and $proc.ExitCode -ne 3010) {
                    Write-Host "Visual Studio Installer exited with code $($proc.ExitCode)" -ForegroundColor Red
                    exit $proc.ExitCode
                }
            }
            $hasVcTools = Test-VcToolsInstalled
        }
    } else {
        Write-Host ""
        Write-Host "[!] Visual Studio C++ Build Tools (cl.exe) are not installed yet." -ForegroundColor Yellow
        Write-Host "    Run with -InstallBuildTools (and click 'Yes' on the Windows UAC prompt):" -ForegroundColor Cyan
        Write-Host "        .\build.ps1 -InstallBuildTools -Configuration Release -InstallVst3" -ForegroundColor Green
        exit 1
    }
}

if (-not $cmakeExe) {
    Write-Host "[!] CMake executable not found even after installation." -ForegroundColor Red
    exit 1
}

if (-not $hasVcTools) {
    Write-Host "[!] MSVC cl.exe still not found. Please verify the C++ workload finished installing in Visual Studio Installer." -ForegroundColor Red
    exit 1
}

Write-Host "Using CMake: $cmakeExe" -ForegroundColor Gray

# 3. Configure & Build via CMake
$BuildDir = Join-Path $ProjectRoot "build"
$CacheFile = Join-Path $BuildDir "CMakeCache.txt"
if (-not (Test-Path $CacheFile)) {
    Write-Host "Configuring CMake project in $BuildDir ..." -ForegroundColor Cyan
    & $cmakeExe -S "$ProjectRoot" -B "$BuildDir" -G "Visual Studio 17 2022" -A x64
}

Write-Host "Building CastingCouch (VST2 + VST3 + Standalone) in $Configuration mode..." -ForegroundColor Cyan
& $cmakeExe --build "$BuildDir" --config $Configuration --parallel

$Vst3Artifact = Join-Path $BuildDir "CastingCouch_artefacts\$Configuration\VST3\CastingCouch.vst3"
$Vst2Artifact = Join-Path $BuildDir "CastingCouch_artefacts\$Configuration\VST\CastingCouch.dll"
$StandaloneArtifact = Join-Path $BuildDir "CastingCouch_artefacts\$Configuration\Standalone\CastingCouch.exe"

Write-Host ""
Write-Host "Build Succeeded!" -ForegroundColor Green
Write-Host "  VST2 Plugin   : $Vst2Artifact"
Write-Host "  VST3 Plugin   : $Vst3Artifact"
Write-Host "  Standalone App: $StandaloneArtifact"

if ($InstallVst3) {
    $DeployScript = Join-Path $ProjectRoot "deploy.ps1"
    if (Test-Path $DeployScript) {
        & $DeployScript -Configuration $Configuration
    }
}
