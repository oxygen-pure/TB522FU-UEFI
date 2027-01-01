# Install the MojitoLink manual USB mode switcher app.
# The app writes force_function.flag / force_host.flag under
# C:\ProgramData\MojitoLink; the LocalSystem MojitoLink service switches
# RoleSwitchMode and reboots Windows so URS starts in the chosen role.
$ErrorActionPreference = 'Stop'
$dir = 'C:\ProgramData\MojitoLink'
$appDir = 'C:\Program Files\MojitoLink'
$appSrc = 'C:\Windows\Temp\deploy\mojito_link_ui.exe'
$appDst = Join-Path $appDir 'MojitoLink.exe'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
# Let the desktop user drop the flag files; the service consumes them.
& icacls.exe $dir /grant '*S-1-5-32-545:(OI)(CI)M' /Q | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Output ('WARN icacls rc=' + $LASTEXITCODE) }

# Prefer the WinUI 3 control center when its published folder was staged into
# deploy/control-center (built on Windows; see repro/woa/control-center/README.md).
$ccDir = 'C:\Windows\Temp\deploy\control-center'
if ((Test-Path -LiteralPath (Join-Path $ccDir 'MojitoControlCenter.exe')) -and
    (Test-Path -LiteralPath (Join-Path $ccDir 'install.ps1'))) {
  & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $ccDir 'install.ps1') -SourceDir $ccDir
  if ($LASTEXITCODE -eq 0) {
    Write-Output 'MANUAL_SWITCH_OK (control-center)'
    exit 0
  }
  Write-Output ('WARN control-center install rc=' + $LASTEXITCODE + '; falling back to legacy MojitoLink')
}

New-Item -ItemType Directory -Force -Path $appDir | Out-Null
if (-not (Test-Path -LiteralPath $appSrc)) {
  Write-Output ('ERROR: missing ' + $appSrc)
  exit 1
}
Copy-Item -LiteralPath $appSrc -Destination $appDst -Force

# Remove legacy per-role shortcuts / helper scripts, then install one app icon.
Remove-Item -LiteralPath (Join-Path $dir 'connect_pc.ps1') -Force -ErrorAction SilentlyContinue
$ws = New-Object -ComObject WScript.Shell
$name = 'MojitoLink.lnk'
$paths = @(
  'C:\Users\Public\Desktop',
  'C:\Users\mojito\Desktop',
  'C:\ProgramData\Microsoft\Windows\Start Menu\Programs'
)
foreach ($p in $paths) {
  if (-not (Test-Path -LiteralPath $p)) { continue }
  Get-ChildItem -LiteralPath $p -Filter 'MojitoLink*.lnk' -ErrorAction SilentlyContinue |
    Remove-Item -Force -ErrorAction SilentlyContinue
  $lnkPath = Join-Path $p $name
  $lnk = $ws.CreateShortcut($lnkPath)
  $lnk.TargetPath = $appDst
  $lnk.WorkingDirectory = $appDir
  $lnk.IconLocation = $appDst + ',0'
  $lnk.Description = 'MojitoLink USB mode switch'
  $lnk.Save()
  Write-Output ('shortcut ' + $lnkPath)
}

# Keep the service alive across transient failures and start it at boot.
& sc.exe config MojitoLink start= auto | Out-Null
& sc.exe failure MojitoLink reset= 86400 actions= restart/3000/restart/5000/restart/10000 | Out-Null
& sc.exe config mojito_refresh start= auto | Out-Null
try { Start-Service -Name mojito_refresh -ErrorAction SilentlyContinue } catch {}

# Legacy UI fallback must still install the refresh-rate helper and its logon
# task; otherwise configure_cleanroom enables mojito_refresh without a helper.
$ccDst = 'C:\Program Files\MojitoControlCenter'
$helperSrc = 'C:\Windows\Temp\deploy\control-center\MojitoRefreshApply.exe'
$helper = Join-Path $ccDst 'MojitoRefreshApply.exe'
if (Test-Path -LiteralPath $helperSrc) {
  New-Item -ItemType Directory -Force -Path $ccDst | Out-Null
  Copy-Item -LiteralPath $helperSrc -Destination $helper -Force
  $ccKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\MojitoControlCenter\Parameters'
  if (-not (Test-Path -LiteralPath $ccKey)) { New-Item -Path $ccKey -Force | Out-Null }
  if (-not (Get-ItemProperty -Path $ccKey -Name 'RefreshRate' -ErrorAction SilentlyContinue)) {
    New-ItemProperty -Path $ccKey -Name 'RefreshRate' -Value 144 -PropertyType DWord -Force | Out-Null
  }
  foreach ($kv in @(@('DynamicRefresh',1), @('BatteryIdleRate',60), @('BatteryActiveRate',120), @('BatteryIdleMs',8000), @('PenPriority',1))) {
    if (-not (Get-ItemProperty -Path $ccKey -Name $kv[0] -ErrorAction SilentlyContinue)) {
      New-ItemProperty -Path $ccKey -Name $kv[0] -Value $kv[1] -PropertyType DWord -Force | Out-Null
    }
  }
  if (-not (Get-ItemProperty -Path $ccKey -Name 'BaseRefreshRate' -ErrorAction SilentlyContinue)) {
    $rr = (Get-ItemProperty -Path $ccKey -Name 'RefreshRate' -ErrorAction SilentlyContinue).RefreshRate
    if ($rr -notin @(30,60,90,120,144)) { $rr = 144 }
    New-ItemProperty -Path $ccKey -Name 'BaseRefreshRate' -Value $rr -PropertyType DWord -Force | Out-Null
  }
  $act = New-ScheduledTaskAction -Execute $helper -WorkingDirectory $ccDst
  $trg = New-ScheduledTaskTrigger -AtLogOn
  $trg.Delay = 'PT20S'
  $prn = New-ScheduledTaskPrincipal -UserId 'MOJITO\mojito' -LogonType Interactive -RunLevel Highest
  $set = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -RestartCount 99 -RestartInterval (New-TimeSpan -Minutes 1)
  Register-ScheduledTask -TaskName 'MojitoRefreshRestore' -Action $act -Trigger $trg -Principal $prn -Settings $set -Force | Out-Null
  try { Start-ScheduledTask -TaskName 'MojitoRefreshRestore' -ErrorAction Stop } catch { Write-Output ('WARN start MojitoRefreshRestore: ' + $_.Exception.Message) }
  Write-Output 'installed MojitoRefreshApply + MojitoRefreshRestore (legacy UI fallback)'
} else {
  Write-Output ('WARN: missing ' + $helperSrc + '; skipping MojitoRefreshRestore task')
}
Write-Output 'MANUAL_SWITCH_OK'
