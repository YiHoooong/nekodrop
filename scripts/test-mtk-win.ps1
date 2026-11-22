#Requires -RunAsAdministrator
param(
  [int]$Channel = 149,
  [switch]$SkipBind,
  [switch]$Restore
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$pkg = Join-Path $repo 'driver\regproxy\build\package'
$inf = Join-Path $pkg 'winawdl_regproxy.inf'
$cert = Join-Path $pkg 'winairdrop-signing.cer'
$exe = Join-Path $repo 'mtkradio\build\mtkradio.exe'
$log = Join-Path $repo 'mtkradio\build\boot-test.log'

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class NewDev {
    [DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool UpdateDriverForPlugAndPlayDevicesW(
        IntPtr hwndParent, string HardwareId, string FullInfPath, uint InstallFlags, out bool bRebootRequired);
}
"@

if ($Restore) {
  $dev = Get-PnpDevice | Where-Object { $_.InstanceId -like 'PCI\VEN_14C3&DEV_0616*' } | Select-Object -First 1
  if ($dev) {
    pnputil /remove-device $dev.InstanceId | Out-Host
    pnputil /scan-devices | Out-Host
  }
  Get-PnpDevice | Where-Object { $_.InstanceId -like 'PCI\VEN_14C3&DEV_0616*' } | Format-Table Status, FriendlyName, InstanceId -AutoSize
  exit 0
}

if (-not $SkipBind) {
  Import-Certificate -FilePath $cert -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
  Import-Certificate -FilePath $cert -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null
  pnputil /add-driver $inf | Out-Host

  $reboot = $false
  $ok = [NewDev]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, 'PCI\VEN_14C3&DEV_0616', $inf, 1, [ref]$reboot)
  $err = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
  Write-Host "Bind regproxy: OK=$ok RebootRequired=$reboot LastErr=$err"
  if (-not $ok) { throw "Failed to bind winawdl_regproxy (Win32 error $err)" }
}

if (Test-Path $log) { Remove-Item $log -Force }
$taskName = 'NekoDropMtkBootTest'
$cmd = "cmd.exe /c `"`"$exe`" --boot-test $Channel --verbose > `"$log`" 2>&1`""
schtasks /Create /F /RU SYSTEM /SC ONCE /ST 00:00 /TN $taskName /TR $cmd | Out-Null
schtasks /Run /TN $taskName | Out-Null

# Wait up to 25 seconds for the SYSTEM task to complete
for ($i = 0; $i -lt 50; $i++) {
  Start-Sleep -Milliseconds 500
  $info = schtasks /Query /TN $taskName /FO CSV /NH 2>$null
  if ($info -and $info -notmatch 'Running|正在运行') { break }
}
schtasks /Delete /F /TN $taskName | Out-Null

if (Test-Path $log) {
  Get-Content $log
} else {
  Write-Host "No log output generated." -ForegroundColor Yellow
}
