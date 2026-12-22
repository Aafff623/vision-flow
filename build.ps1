#Requires -Version 5.1
param(
    [switch]$DebugBuild
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $ProjectRoot "build"
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

# Locate Visual Studio vcvars64.bat via vswhere
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Please install Visual Studio 2022 with C++ Desktop Development workload."
}
$vsInstall = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsInstall) {
    $vsInstall = & $vswhere -latest -products * -property installationPath
}
$vcvars = Join-Path $vsInstall "VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found at $vcvars"
}

$sources = @(
    "src\main.cpp",
    "src\config.cpp",
    "src\cursor_guard.cpp",
    "src\motion_engine.cpp",
    "src\d3d_renderer.cpp",
    "src\settings_ui.cpp",
    "src\tray_ui.cpp"
)

$outExe = Join-Path $BuildDir "FluidCursor.exe"
$optFlags = if ($DebugBuild) { "/Od /Zi /D_DEBUG /MDd" } else { "/O2 /GL /DNDEBUG /MT" }
$linkFlags = if ($DebugBuild) { "/DEBUG /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:src\\FluidCursor.manifest" } else { "/LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:src\\FluidCursor.manifest" }

$libs = @(
    "user32.lib",
    "gdi32.lib",
    "shell32.lib",
    "ole32.lib",
    "advapi32.lib",
    "dwmapi.lib",
    "d3d11.lib",
    "dxgi.lib",
    "dcomp.lib",
    "d3dcompiler.lib",
    "winmm.lib",
    "windowscodecs.lib",
    "shcore.lib",
    "comctl32.lib",
    "comdlg32.lib"
) -join " "

$clCmd = "cl.exe /nologo /std:c++20 /EHsc /W4 /WX- /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN $optFlags /Fo`"build\\`" /Fe`"build\FluidCursor.exe`" $($sources -join ' ') build\FluidCursor.res /link $linkFlags $libs"

$batFile = Join-Path $BuildDir "run_build.bat"
@"
@echo off
call "$vcvars" >nul 2>&1
if errorlevel 1 exit /b 1
rc.exe /nologo /fo"build\FluidCursor.res" "src\FluidCursor.rc"
if errorlevel 1 exit /b 1
$clCmd
"@ | Set-Content -Path $batFile -Encoding ASCII

Write-Host "Building FluidCursor (C++20 / D3D11 / DirectComposition)..." -ForegroundColor Cyan
Push-Location $ProjectRoot
try {
    & cmd.exe /c "build\run_build.bat"
    if ($LASTEXITCODE -ne 0) {
        throw "Build failed with exit code $LASTEXITCODE"
    }
} finally {
    Pop-Location
}

# Copy default config.json alongside exe if missing
$srcCfg = Join-Path $ProjectRoot "config.json"
$dstCfg = Join-Path $BuildDir "config.json"
if ((Test-Path $srcCfg) -and (-not (Test-Path $dstCfg))) {
    Copy-Item $srcCfg $dstCfg
}

# Copy bundled cursor assets beside the executable
$srcCursors = Join-Path $ProjectRoot "cursors"
$dstCursors = Join-Path $BuildDir "cursors"
if (Test-Path $srcCursors) {
    New-Item -ItemType Directory -Force -Path $dstCursors | Out-Null
    Copy-Item -Path (Join-Path $srcCursors "*.cur") -Destination $dstCursors -Force
}

$srcLogo = Join-Path $ProjectRoot "assets\vision-flow-logo.ico"
$dstLogo = Join-Path $BuildDir "VisionFlow.ico"
if (Test-Path $srcLogo) {
    Copy-Item -LiteralPath $srcLogo -Destination $dstLogo -Force
}

Write-Host "Build succeeded: $outExe" -ForegroundColor Green
Get-Item $outExe | Select-Object Name, Length, LastWriteTime
