# Read-only USB Type-C role / UCSI / xHCI diagnostics for TB522FU on Windows.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File usb_role_status.ps1
$ErrorActionPreference = 'SilentlyContinue'

function Show-Key([string]$title, [string]$path, [string[]]$names) {
  Write-Output ('---' + $title + '---')
  if (-not (Test-Path $path)) { Write-Output ('missing ' + $path); return }
  $p = Get-ItemProperty $path
  foreach ($n in $names) {
    if ($null -ne $p.$n) {
      $v = $p.$n
      if ($v -is [byte[]]) { $v = (($v | ForEach-Object { $_.ToString('x2') }) -join '') }
      Write-Output ($n + '=' + $v)
    }
  }
}

Show-Key 'UCSI (mojito_ucsi 0.3.1.0+)' 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_ucsi\Parameters' @(
  'Phase','Valid','Polls','Fails','Sends','Gets','Notifies',
  'StatusRaw','Connected','PowerMode','PowerDirection','PartnerType','Partner','Attached',
  'LastCtrlLo','LastCci')
Show-Key 'MojitoLink' 'HKLM:\SYSTEM\CurrentControlSet\Services\MojitoLink\Parameters' @(
  'CurrentRole','WantedRole','Role')
Show-Key 'URS0' 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\QCOM0C8B\0\Device Parameters' @('RoleSwitchMode')
Show-Key 'mojito_batt' 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters' @(
  'DriverBuild','UcsiOps','UcsiFails','ChargeAck','ChargeLimitStopped')

Write-Output '---SERVICES---'
Get-Service mojito_ucsi,mojito_batt,MojitoLink,UcmCx0101 -ErrorAction SilentlyContinue |
  ForEach-Object { $_.Name + ' ' + $_.Status + ' ' + $_.StartType }

Write-Output '---USB PNP---'
Get-PnpDevice -PresentOnly | Where-Object {
  $_.InstanceId -match 'QCOM0C8B|MJTUC001|USBXHCI|USB\\ROOT_HUB|GenericUsbFn|VID_|HID_DEVICE' -or
  $_.Class -in 'USB','UCM','HIDClass'
} | Sort-Object Class,InstanceId | ForEach-Object {
  $_.Status + ' | ' + $_.Class + ' | ' + $_.FriendlyName + ' | ' + $_.InstanceId + ' | prob=' + $_.Problem
}

Write-Output '---USB CONTROLLERS---'
Get-CimInstance Win32_USBController -ErrorAction SilentlyContinue |
  ForEach-Object { $_.Name + ' | ' + $_.Status + ' | ' + $_.PNPDeviceID }

Write-Output '---LINK LOG (tail)---'
if (Test-Path 'C:\Windows\Temp\mojito_link.log') {
  Get-Content 'C:\Windows\Temp\mojito_link.log' -Tail 25
}
