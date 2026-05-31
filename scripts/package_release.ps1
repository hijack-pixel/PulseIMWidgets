param(
    [string]$BuildDir = "build-release",
    [string]$DeployDir = "dist\PulseIMWidgets",
    [string]$QtDir = "E:\QT\6.9.3\msvc2022_64",
    [string]$CMakeExe = "C:\Program Files\CMake\bin\cmake.exe",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

$projectRoot = Split-Path -Parent $PSScriptRoot
$buildPath = Join-Path $projectRoot $BuildDir
$deployPath = Join-Path $projectRoot $DeployDir
$releaseExe = Join-Path $buildPath "Release\PulseIMWidgets.exe"
$serverProjectDir = Join-Path $projectRoot "server"
$serverScript = Join-Path $serverProjectDir "server.js"
$serverExe = Join-Path $deployPath "PulseIMServer.exe"
$windeployqt = Join-Path $QtDir "bin\windeployqt.exe"

if (-not $SkipBuild) {
    Write-Host "[PulseIMWidgets] Building Release before packaging..."
    & (Join-Path $PSScriptRoot "build_release.ps1") -BuildDir $BuildDir -QtDir $QtDir -CMakeExe $CMakeExe
} elseif (-not (Test-Path $releaseExe)) {
    throw "[PulseIMWidgets] Release executable not found. Run without -SkipBuild first."
}

if (Test-Path $deployPath) {
    Remove-Item -Recurse -Force $deployPath
}

New-Item -ItemType Directory -Path $deployPath | Out-Null
Copy-Item $releaseExe $deployPath

Write-Host "[PulseIMWidgets] Packaging WebSocket server executable..."
Push-Location $serverProjectDir
try {
    & npx.cmd pkg server.js --targets node18-win-x64 --output $serverExe
} finally {
    Pop-Location
}

Write-Host "[PulseIMWidgets] Running windeployqt..."
& $windeployqt --release --no-translations (Join-Path $deployPath "PulseIMWidgets.exe")

$serverSource = Join-Path $projectRoot "server"
$dataSource = Join-Path $projectRoot "data"
$serverTarget = Join-Path $deployPath "server"
$dataTarget = Join-Path $deployPath "data"

Copy-Item -Recurse $serverSource $serverTarget
if (Test-Path $dataSource) {
    Copy-Item -Recurse $dataSource $dataTarget
}

Copy-Item (Join-Path $projectRoot "README.md") $deployPath

$runServerScript = @'
$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$serverExe = Join-Path $scriptDir "PulseIMServer.exe"
if (Test-Path $serverExe) {
    & $serverExe
    exit $LASTEXITCODE
}

Set-Location (Join-Path $scriptDir "server")
node server.js
'@

$runClientScript = @'
$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
Start-Process (Join-Path $scriptDir "PulseIMWidgets.exe")
'@

Set-Content -Path (Join-Path $deployPath "run_server.ps1") -Value $runServerScript -Encoding UTF8
Set-Content -Path (Join-Path $deployPath "run_client.ps1") -Value $runClientScript -Encoding UTF8

Write-Host "[PulseIMWidgets] Packaged release created at $deployPath"
