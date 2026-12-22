param(
  [switch]$EnableRefresh
)

# Post-install configuration for the cleanroom 26300 Windows image.
# Assumes packages were staged under C:\Windows\Temp\deploy (see README).
$ErrorActionPreference = 'Continue'

# nxbt (WCN7861 Bluetooth UART) parameters
$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt') {
  New-Item -Path $p -Force | Out-Null
  Set-ItemProperty -Path $p -Name Mode -Value 3 -Type DWord
  Set-ItemProperty -Path $p -Name FwDir -Value '\??\C:\Windows\System32\drivers\wcn7861-bt\' -Type String
  Set-ItemProperty -Path $p -Name BtEnCycle -Value 1 -Type DWord
  Set-ItemProperty -Path $p -Name StartDelayMs -Value 3000 -Type DWord
  Set-ItemProperty -Path $p -Name Baud -Value 0 -Type DWord
}

# WLAN service + location consent (required for scan on Windows 11)
try { Set-Service -Name WlanSvc -StartupType Automatic -ErrorAction SilentlyContinue } catch {}
try { Start-Service WlanSvc -ErrorAction SilentlyContinue } catch {}
$loc = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\location'
New-Item -Path $loc -Force | Out-Null
Set-ItemProperty -Path $loc -Name Value -Value 'Allow' -Type String
$lfs = 'HKLM:\SYSTEM\CurrentControlSet\Services\lfsvc\Service\Configuration'
New-Item -Path $lfs -Force | Out-Null
Set-ItemProperty -Path $lfs -Name Status -Value 1 -Type DWord
try { Start-Service lfsvc -ErrorAction SilentlyContinue } catch {}

# Refresh-rate tool: optional; with the hookless mojito_refresh build the
# standalone UI works on Windows 11 26300 (native Settings switching is still
# broken). Pass -EnableRefresh to install the UI/task and enable the service.
if ($EnableRefresh) {
  $ui = 'C:\Windows\Temp\deploy\services\mojito_rate_ui.exe'
  $desk = 'C:\Users\mojito\Desktop'
  $startup = 'C:\Users\mojito\AppData\Roaming\Microsoft\Windows\Start Menu\Programs\Startup'
  New-Item -ItemType Directory -Path $desk -Force | Out-Null
  New-Item -ItemType Directory -Path $startup -Force | Out-Null
  Copy-Item -LiteralPath $ui -Destination (Join-Path $desk 'Mojito Refresh.exe') -Force
  Copy-Item -LiteralPath $ui -Destination (Join-Path $startup 'Mojito Refresh.exe') -Force
  $act = New-ScheduledTaskAction -Execute 'sc.exe' -Argument 'start mojito_refresh'
  $trg = New-ScheduledTaskTrigger -AtStartup
  Register-ScheduledTask -TaskName 'MojitoRefreshDriver' -Action $act -Trigger $trg -RunLevel Highest -User 'SYSTEM' -Force | Out-Null
  try { Set-Service -Name mojito_refresh -StartupType Automatic -ErrorAction SilentlyContinue } catch {}
} else {
  if (Get-Service -Name mojito_refresh -ErrorAction SilentlyContinue) {
    try { Stop-Service -Name mojito_refresh -Force -ErrorAction SilentlyContinue } catch {}
    try { Set-Service -Name mojito_refresh -StartupType Manual -ErrorAction SilentlyContinue } catch {}
  }
  try { Disable-ScheduledTask -TaskName 'MojitoRefreshDriver' -ErrorAction SilentlyContinue | Out-Null } catch {}
  $startupUi = 'C:\Users\mojito\AppData\Roaming\Microsoft\Windows\Start Menu\Programs\Startup\Mojito Refresh.exe'
  if (Test-Path -LiteralPath $startupUi) {
    Move-Item -LiteralPath $startupUi -Destination ($startupUi + '.disabled') -Force
  }
}

Write-Output 'CONFIGURE_OK'
