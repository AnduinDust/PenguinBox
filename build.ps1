<#
.SYNOPSIS
    PenguinBox x64 native C++20 Win32 one-click build script (static /MT single EXE).
.DESCRIPTION
    1. Auto-discovers Visual Studio / Build Tools MSVC x64 via vswhere.exe.
    2. Configures and builds PenguinBox.SetupWizard.exe and PenguinBox.exe with CMake + Ninja (x64 Release, /MT).
    3. Outputs the standalone zero-dependency executable to release\PenguinBox\PenguinBox.exe.
#>
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Please install Visual Studio or Build Tools with Desktop C++ x64."
}

$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw "No Visual Studio installation with MSVC x64 tools found."
}

$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
$cmakeDir = Join-Path $vsPath "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
$ninjaDir = Join-Path $vsPath "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
$buildDir = Join-Path $root "build\x64-release"
$releaseDir = Join-Path $root "release\PenguinBox"

Write-Host "=== Using Visual Studio: $vsPath ===" -ForegroundColor Cyan

$bat = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
set "PATH=$cmakeDir;$ninjaDir;%PATH%"
cmake -S "$root" -B "$buildDir" -G Ninja -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 exit /b 1
if exist "$buildDir\CMakeFiles\PenguinBox.dir" rmdir /s /q "$buildDir\CMakeFiles\PenguinBox.dir"
if exist "$buildDir\CMakeFiles\PenguinBox.SetupWizard.dir" rmdir /s /q "$buildDir\CMakeFiles\PenguinBox.SetupWizard.dir"
cmake --build "$buildDir" --target PenguinBox.SetupWizard --parallel
if errorlevel 1 exit /b 1
cmake --build "$buildDir" --target PenguinBox --parallel
if errorlevel 1 exit /b 1
"@

$tmpBat = Join-Path $env:TEMP "pbox_cmake_build.bat"
[System.IO.File]::WriteAllText($tmpBat, $bat, [System.Text.Encoding]::ASCII)
try {
    cmd /c "`"$tmpBat`""
    if ($LASTEXITCODE -ne 0) { throw "CMake/Ninja build failed (exit code $LASTEXITCODE)." }
} finally {
    Remove-Item $tmpBat -Force -ErrorAction SilentlyContinue
}

if (Test-Path $releaseDir) { Remove-Item $releaseDir -Recurse -Force }
New-Item -ItemType Directory -Path $releaseDir -Force | Out-Null

$builtExe = Join-Path $buildDir "PenguinBox.exe"
$finalExe = Join-Path $releaseDir "PenguinBox.exe"
Copy-Item $builtExe $finalExe -Force

# Notify Windows Explorer to invalidate stale path-keyed Shell icon cache for PenguinBox.exe
try {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class ShellIconRefresh {
    [DllImport("shell32.dll", CharSet=CharSet.Unicode)]
    public static extern void SHChangeNotify(int wEventId, uint uFlags, string dwItem1, IntPtr dwItem2);
    [DllImport("shell32.dll")]
    public static extern void SHChangeNotify(int wEventId, uint uFlags, IntPtr dwItem1, IntPtr dwItem2);
}
"@ -ErrorAction SilentlyContinue
    [ShellIconRefresh]::SHChangeNotify(0x00002000, 0x1005, $finalExe, [IntPtr]::Zero)          # SHCNE_UPDATEITEM | SHCNF_PATHW | SHCNF_FLUSH
    [ShellIconRefresh]::SHChangeNotify(0x08000000, 0x1000, [IntPtr]::Zero, [IntPtr]::Zero)    # SHCNE_ASSOCCHANGED | SHCNF_IDLIST | SHCNF_FLUSH
    Start-Process -FilePath "ie4uinit.exe" -ArgumentList "-show" -WindowStyle Hidden -ErrorAction SilentlyContinue
} catch {}

$finalInfo = Get-Item $finalExe
$wizInfo = Get-Item (Join-Path $buildDir "PenguinBox.SetupWizard.exe")
Write-Host "`n=== Build Complete (Native C++20 x64 /MT Single EXE) ===" -ForegroundColor Green
Write-Host ("Embedded SetupWizard: {0:N2} KB ({1:N0} bytes)" -f ($wizInfo.Length / 1KB), $wizInfo.Length)
Write-Host ("Final PenguinBox.exe: {0:N2} MB ({1:N0} bytes)" -f ($finalInfo.Length / 1MB), $finalInfo.Length)
Write-Host "Output path:          $($finalInfo.FullName)"
