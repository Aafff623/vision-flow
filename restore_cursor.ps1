# Emergency fallback script: immediately restores default Windows system cursors
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class CursorRestorer {
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SystemParametersInfo(uint uiAction, uint uiParam, IntPtr pvParam, uint fWinIni);
}
"@
# SPI_SETCURSORS = 0x0057
[CursorRestorer]::SystemParametersInfo(0x0057, 0, [IntPtr]::Zero, 0) | Out-Null
Write-Host "Windows system cursors restored." -ForegroundColor Green
