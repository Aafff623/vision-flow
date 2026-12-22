#Requires -Version 5.1
<#
.SYNOPSIS
    Cleanly uninstalls the optional UIAccess edition of FluidCursor from C:\Program Files\FluidCursor
    and removes the local self-signed certificate created by install_uiaccess.ps1.
#>

$ErrorActionPreference = "Stop"

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Host "Please run this script as Administrator." -ForegroundColor Red
    exit 1
}

Get-Process -Name FluidCursor -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

# Ensure system cursors are restored
Add-Type -TypeDefinition @"
using System.Runtime.InteropServices;
public class CurReset {
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SystemParametersInfo(uint uiAction, uint uiParam, System.IntPtr pvParam, uint fWinIni);
}
"@
[CurReset]::SystemParametersInfo(0x0057, 0, [IntPtr]::Zero, 0) | Out-Null

$InstallDir = Join-Path $env:ProgramFiles "FluidCursor"
if (Test-Path $InstallDir) {
    Remove-Item $InstallDir -Recurse -Force
    Write-Host "Removed $InstallDir" -ForegroundColor Green
}

$CertSubject = "CN=FluidCursor Local UIAccess"
foreach ($store in @("Cert:\LocalMachine\My", "Cert:\LocalMachine\Root", "Cert:\LocalMachine\TrustedPublisher")) {
    Get-ChildItem $store | Where-Object { $_.Subject -eq $CertSubject } | ForEach-Object {
        Remove-Item $_.PSPath -Force
        Write-Host "Removed certificate from $store" -ForegroundColor Green
    }
}

Write-Host "FluidCursor UIAccess installation cleanly removed." -ForegroundColor Green
