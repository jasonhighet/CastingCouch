param(
    [ValidateSet("Release", "Debug")]
    [string]$Configuration = "Release",
    [switch]$NoDesktopShortcut,
    [switch]$SkipSystemVst3
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path

Write-Host "=== CastingCouch Deployment Script ===" -ForegroundColor Cyan

$BuildArtDir = Join-Path $ProjectRoot "build\CastingCouch_artefacts\$Configuration"
$StandaloneSrc = Join-Path $BuildArtDir "Standalone\CastingCouch.exe"
$Vst3Src = Join-Path $BuildArtDir "VST3\CastingCouch.vst3"
$IconSrc = Join-Path $ProjectRoot "Resources\CastingCouch.ico"

if (-not (Test-Path $StandaloneSrc)) {
    Write-Host "[!] Standalone executable not found at: $StandaloneSrc" -ForegroundColor Red
    Write-Host "    Run .\build.ps1 first to compile the project." -ForegroundColor Yellow
    exit 1
}

if (-not (Test-Path $Vst3Src)) {
    Write-Host "[!] VST3 bundle not found at: $Vst3Src" -ForegroundColor Red
    Write-Host "    Run .\build.ps1 first to compile the project." -ForegroundColor Yellow
    exit 1
}

# 1. Stop any running Standalone instance so the binary isn't locked
$running = Get-Process -Name "CastingCouch" -ErrorAction SilentlyContinue
if ($running) {
    Write-Host "Closing running CastingCouch instance..." -ForegroundColor Yellow
    Stop-Process -Name "CastingCouch" -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 500
}

# 2. Deploy Standalone App to User Programs directory (%LOCALAPPDATA%\Programs\CastingCouch)
$UserAppDir = Join-Path $env:LOCALAPPDATA "Programs\CastingCouch"
New-Item -ItemType Directory -Path $UserAppDir -Force | Out-Null

$InstalledExe = Join-Path $UserAppDir "CastingCouch.exe"
$InstalledIcon = Join-Path $UserAppDir "CastingCouch.ico"

Copy-Item -Path $StandaloneSrc -Destination $InstalledExe -Force
if (Test-Path $IconSrc) {
    Copy-Item -Path $IconSrc -Destination $InstalledIcon -Force
}
Write-Host "[+] Installed Standalone App : $InstalledExe" -ForegroundColor Green

# 3. Create Start Menu & Desktop Shortcuts (.lnk) with custom icon
function New-AppShortcut {
    param(
        [string]$ShortcutPath,
        [string]$TargetPath,
        [string]$WorkingDir,
        [string]$IconPath
    )
    $wsh = New-Object -ComObject WScript.Shell
    $sc = $wsh.CreateShortcut($ShortcutPath)
    $sc.TargetPath = $TargetPath
    $sc.WorkingDirectory = $WorkingDir
    $sc.Description = "CastingCouch - Harmonic Sample Audition & Loop Stacking"
    if ($IconPath -and (Test-Path $IconPath)) {
        $sc.IconLocation = "$IconPath,0"
    } else {
        $sc.IconLocation = "$TargetPath,0"
    }
    $sc.Save()
}

$StartMenuDir = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
$StartMenuLnk = Join-Path $StartMenuDir "CastingCouch.lnk"
New-AppShortcut -ShortcutPath $StartMenuLnk -TargetPath $InstalledExe -WorkingDir $UserAppDir -IconPath $InstalledIcon
Write-Host "[+] Created Start Menu Icon  : $StartMenuLnk" -ForegroundColor Green

if (-not $NoDesktopShortcut) {
    $DesktopDir = [Environment]::GetFolderPath("Desktop")
    if ($DesktopDir -and (Test-Path $DesktopDir)) {
        $DesktopLnk = Join-Path $DesktopDir "CastingCouch.lnk"
        New-AppShortcut -ShortcutPath $DesktopLnk -TargetPath $InstalledExe -WorkingDir $UserAppDir -IconPath $InstalledIcon
        Write-Host "[+] Created Desktop Icon     : $DesktopLnk" -ForegroundColor Green
    }
}

function Copy-Vst3Bundle {
    param([string]$Source, [string]$Destination)
    New-Item -ItemType Directory -Path $Destination -Force | Out-Null
    Get-ChildItem -Path $Source -Recurse | ForEach-Object {
        $rel = $_.FullName.Substring($Source.Length).TrimStart('\', '/')
        $target = Join-Path $Destination $rel
        if ($_.PSIsContainer) {
            New-Item -ItemType Directory -Path $target -Force | Out-Null
        } else {
            try {
                Copy-Item -Path $_.FullName -Destination $target -Force
            } catch {
                # If currently loaded by DAW, rename to .old and replace in-place
                $old = "$target.old"
                if (Test-Path $old) { Remove-Item $old -Force -ErrorAction SilentlyContinue }
                Rename-Item -Path $target -NewName ([System.IO.Path]::GetFileName($old)) -Force -ErrorAction SilentlyContinue
                Copy-Item -Path $_.FullName -Destination $target -Force
            }
        }
    }
}

# 4. Deploy VST3 to User VST3 folder (%LOCALAPPDATA%\Programs\Common\VST3)
$UserVst3Dir = Join-Path $env:LOCALAPPDATA "Programs\Common\VST3"
$UserVst3Target = Join-Path $UserVst3Dir "CastingCouch.vst3"
Copy-Vst3Bundle -Source $Vst3Src -Destination $UserVst3Target
Write-Host "[+] Installed User VST3      : $UserVst3Target" -ForegroundColor Green

# 5. Deploy VST3 to System VST3 folder (C:\Program Files\Common Files\VST3) for Ableton Live
if (-not $SkipSystemVst3) {
    $SysVst3Dir = Join-Path $env:CommonProgramFiles "VST3"
    $SysVst3Target = Join-Path $SysVst3Dir "CastingCouch.vst3"

    try {
        Copy-Vst3Bundle -Source $Vst3Src -Destination $SysVst3Target
        Write-Host "[+] Installed System VST3    : $SysVst3Target" -ForegroundColor Green
    } catch {
        Write-Host "Elevating privileges (UAC) to copy VST3 to $SysVst3Target ..." -ForegroundColor Yellow
        try {
            $elevCmd = "Copy-Item -Path '$Vst3Src' -Destination '$SysVst3Target' -Recurse -Force"
            Start-Process powershell.exe -ArgumentList "-NoProfile -ExecutionPolicy Bypass -Command `"$elevCmd`"" -Verb RunAs -Wait -ErrorAction Stop
            if (Test-Path $SysVst3Target) {
                Write-Host "[+] Installed System VST3    : $SysVst3Target" -ForegroundColor Green
            }
        } catch {
            Write-Host "[!] Could not elevate to copy to $SysVst3Target." -ForegroundColor Yellow
        }
    }
}

Write-Host ""
Write-Host "Deployment Complete!" -ForegroundColor Cyan
Write-Host "  - Launch 'CastingCouch' from your Windows Start Menu or Desktop shortcut."
Write-Host "  - In Ableton Live: Plug-Ins -> VST3 -> CastingCouch Audio -> CastingCouch"
