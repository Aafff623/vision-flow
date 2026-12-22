#Requires -Version 5.1
<#
.SYNOPSIS
    Optional power-user installer that grants FluidCursor legitimate Windows UIAccess
    (ZBID_UIACCESS) using a local self-signed certificate so FluidCursor renders ABOVE
    the Windows 10/11 Taskbar, Start Menu, Quick Settings Control Center, IME, and OpenWith.exe.

.NOTES
    - Must be run in an elevated (Administrator) PowerShell prompt.
    - Only trusts the generated self-signed certificate on THIS local machine.
    - Installs FluidCursor to "C:\Program Files\FluidCursor" (required by Windows for uiAccess="true").
    - Run .\uninstall_uiaccess.ps1 at any time to cleanly remove the installation and certificate.
#>

param(
    [string]$SourceExe = ""
)

$ErrorActionPreference = "Stop"

# Verify Administrator privileges
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Host "Please run this script as Administrator (Right-click PowerShell -> Run as Administrator)." -ForegroundColor Red
    exit 1
}

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $SourceExe) {
    $candidates = @(
        (Join-Path $ScriptDir "build\FluidCursor.exe"),
        (Join-Path $ScriptDir "FluidCursor.exe")
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) { $SourceExe = $c; break }
    }
}
if (-not $SourceExe -or -not (Test-Path $SourceExe)) {
    throw "FluidCursor.exe not found. Build it first or pass -SourceExe <path>."
}

# Locate Windows SDK mt.exe to embed uiAccess="true" manifest
$mtExe = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\mt.exe" -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
if (-not $mtExe) {
    throw "Windows 10/11 SDK mt.exe not found. Please install Windows SDK (or Visual Studio C++ Desktop workload)."
}

$InstallDir = Join-Path $env:ProgramFiles "FluidCursor"
New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

# Gracefully stop any running FluidCursor instance
Get-Process -Name FluidCursor -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

$TargetExe = Join-Path $InstallDir "FluidCursor.exe"
Copy-Item $SourceExe $TargetExe -Force

# Preserve user config.json if already present; otherwise copy default
$TargetCfg = Join-Path $InstallDir "config.json"
if (-not (Test-Path $TargetCfg)) {
    $srcCfg = Join-Path (Split-Path -Parent $SourceExe) "config.json"
    if (-not (Test-Path $srcCfg)) { $srcCfg = Join-Path $ScriptDir "config.json" }
    if (Test-Path $srcCfg) { Copy-Item $srcCfg $TargetCfg -Force }
}
$srcRestore = Join-Path $ScriptDir "restore_cursor.ps1"
if (Test-Path $srcRestore) { Copy-Item $srcRestore (Join-Path $InstallDir "restore_cursor.ps1") -Force }

# 1. Embed uiAccess="true" manifest
$ManifestPath = Join-Path $env:TEMP "FluidCursor_uiaccess.manifest"
@"
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <dependency>
    <dependentAssembly>
      <assemblyIdentity type="win32" name="Microsoft.Windows.Common-Controls" version="6.0.0.0" processorArchitecture="amd64" publicKeyToken="6595b64144ccf1df" language="*"/>
    </dependentAssembly>
  </dependency>
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security>
      <requestedPrivileges>
        <requestedExecutionLevel level="asInvoker" uiAccess="true"/>
      </requestedPrivileges>
    </security>
  </trustInfo>
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness>
      <dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true</dpiAware>
    </windowsSettings>
  </application>
</assembly>
"@ | Set-Content -Path $ManifestPath -Encoding UTF8

Write-Host "[1/3] Embedding uiAccess='true' manifest..." -ForegroundColor Cyan
& $mtExe -nologo -manifest $ManifestPath "-outputresource:$TargetExe;#1"
if ($LASTEXITCODE -ne 0) { throw "mt.exe failed to embed manifest." }
Remove-Item $ManifestPath -Force -ErrorAction SilentlyContinue

# 2. Reuse or create local self-signed Code Signing certificate
$CertSubject = "CN=FluidCursor Local UIAccess"
Write-Host "[2/3] Configuring local self-signed Code Signing certificate..." -ForegroundColor Cyan
$cert = Get-ChildItem Cert:\LocalMachine\My | Where-Object { $_.Subject -eq $CertSubject } | Select-Object -First 1
if (-not $cert) {
    $cert = New-SelfSignedCertificate `
        -Type CodeSigningCert `
        -Subject $CertSubject `
        -CertStoreLocation "Cert:\LocalMachine\My" `
        -KeyAlgorithm RSA `
        -KeyLength 2048 `
        -HashAlgorithm SHA256 `
        -NotAfter (Get-Date).AddYears(5)
}

# Export public cert (no private key) and trust it locally in Root + TrustedPublisher
$cerFile = Join-Path $env:TEMP "FluidCursor_LocalUIAccess.cer"
Export-Certificate -Cert $cert -FilePath $cerFile -Force | Out-Null
Import-Certificate -FilePath $cerFile -CertStoreLocation "Cert:\LocalMachine\Root" | Out-Null
Import-Certificate -FilePath $cerFile -CertStoreLocation "Cert:\LocalMachine\TrustedPublisher" | Out-Null
Remove-Item $cerFile -Force -ErrorAction SilentlyContinue

# 3. Sign C:\Program Files\FluidCursor\FluidCursor.exe
Write-Host "[3/3] Signing $TargetExe..." -ForegroundColor Cyan
$sig = Set-AuthenticodeSignature -FilePath $TargetExe -Certificate $cert -HashAlgorithm SHA256
if ($sig.Status -ne "Valid") {
    throw "Authenticode signing failed: $($sig.Status) - $($sig.StatusMessage)"
}

Write-Host "`nInstalled successfully with UIAccess (ZBID_UIACCESS)!" -ForegroundColor Green
Write-Host "  Location : $TargetExe"
Write-Host "  Status   : Valid local signature (renders above Taskbar, Start Menu, Control Center & OpenWith)"
Write-Host "  Launching FluidCursor..." -ForegroundColor Cyan
Start-Process $TargetExe
