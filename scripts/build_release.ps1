param(
    [string]$BuildDir = "build-release",
    [string]$QtDir = "E:\QT\6.9.3\msvc2022_64",
    [string]$CMakeExe = "C:\Program Files\CMake\bin\cmake.exe"
)

$ErrorActionPreference = "Stop"

$projectRoot = Split-Path -Parent $PSScriptRoot
$buildPath = Join-Path $projectRoot $BuildDir
$qtCmakeDir = Join-Path $QtDir "lib\cmake\Qt6"

Write-Host "[PulseIMWidgets] Configuring Release build..."
& $CMakeExe -S $projectRoot -B $buildPath -G "Visual Studio 17 2022" `
    -DCMAKE_BUILD_TYPE=Release `
    "-DQt6_DIR=$qtCmakeDir"

Write-Host "[PulseIMWidgets] Building Release executable..."
& $CMakeExe --build $buildPath --config Release

Write-Host "[PulseIMWidgets] Release build completed."
