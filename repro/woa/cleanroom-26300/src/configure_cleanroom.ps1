#Requires -RunAsAdministrator
param(
  [switch]$EnableRefresh,
  [ValidateRange(55,100)][int]$ChargeLimitEnd = 80,
  [ValidateRange(50,95)][int]$ChargeLimitStart = 75,
  [switch]$SkipChargeLimit,
  [switch]$SkipWifiMitigations,
  [switch]$SkipWiFiWatch,
  [switch]$SkipChargeUI,
  [switch]$SkipPowerKey,
  [string]$ChargeUIUser = 'mojito'
)

# Post-install configuration for the cleanroom 26300 Windows image.
# Assumes packages were staged under C:\Windows\Temp\deploy by build_all.sh
# and installed by install_all.ps1 -Phase Stage / reboot / -Phase Devices.
$ErrorActionPreference = 'Continue'
$log = 'C:\Windows\Temp\configure_cleanroom.log'
function Log([string]$s) {
  Write-Output $s
  try { Add-Content -Path $log -Value ((Get-Date -Format o) + ' ' + $s) -Encoding UTF8 } catch {}
}
if ($ChargeLimitStart -ge $ChargeLimitEnd) {
  throw "ChargeLimitStart ($ChargeLimitStart) must be lower than ChargeLimitEnd ($ChargeLimitEnd)"
}

# nxbt (WCN7861 Bluetooth UART) parameters
$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt') {
  New-Item -Path $p -Force | Out-Null
  Set-ItemProperty -Path $p -Name Mode -Value 3 -Type DWord
  Set-ItemProperty -Path $p -Name FwDir -Value '\??\C:\Windows\System32\drivers\wcn7861-bt\' -Type String
  Set-ItemProperty -Path $p -Name BtEnCycle -Value 1 -Type DWord
  Set-ItemProperty -Path $p -Name StartDelayMs -Value 3000 -Type DWord
  Set-ItemProperty -Path $p -Name Baud -Value 0 -Type DWord
  Log 'configured nxbt parameters'
}

# WLAN service + location consent (required for scan on Windows 11)
try { Set-Service -Name WlanSvc -StartupType Automatic -ErrorAction SilentlyContinue } catch {}
try { Start-Service -Name WlanSvc -ErrorAction SilentlyContinue } catch {}
$loc = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\location'
New-Item -Path $loc -Force | Out-Null
Set-ItemProperty -Path $loc -Name Value -Value 'Allow' -Type String
$lfs = 'HKLM:\SYSTEM\CurrentControlSet\Services\lfsvc\Service\Configuration'
New-Item -Path $lfs -Force | Out-Null
Set-ItemProperty -Path $lfs -Name Status -Value 1 -Type DWord
try { Start-Service -Name lfsvc -ErrorAction SilentlyContinue } catch {}
Log 'configured WlanSvc/location'

# Wi-Fi intermittent-drop mitigations (NCSI Bad L3 -> WLAN AutoConfig recovery
# -> qcom_wlan reassoc failure RSSI 255). See repro/woa/wcn/README.md.
if (-not $SkipWifiMitigations) {
  $wlan = 'HKLM:\SOFTWARE\Microsoft\Wlansvc'
  New-Item -Path $wlan -Force | Out-Null
  foreach ($n in @('NoDisconnectForLimitDetection','NoDisableEnableForLimitDetection',
                   'NoWdiRoamForLimitDetection','NoWdiRoamForGatewayUnreachable')) {
    New-ItemProperty -Path $wlan -Name $n -Value 1 -PropertyType DWord -Force | Out-Null
  }
  Log 'set Wlansvc No*LimitDetection / NoWdiRoam* flags'

  # Disable PCIe ASPM (Link State Power Management) and set Wireless Adapter
  # Settings to Maximum Performance for both AC and DC.
  $pcieSub = '501a4d13-42af-4429-9fd1-a8218c268e20'
  $pcieSet = 'ee12f906-d277-404b-b6da-e5fa1a576df5'
  $wifiSub = '19cbb8fa-5279-450e-9fac-8a3d5fedd0c1'
  $wifiSet = '12bbebe6-58d6-4636-95bb-3217ef867c1a'
  foreach ($cmd in @(
      "setacvalueindex SCHEME_CURRENT $pcieSub $pcieSet 0",
      "setdcvalueindex SCHEME_CURRENT $pcieSub $pcieSet 0",
      "setacvalueindex SCHEME_CURRENT $wifiSub $wifiSet 0",
      "setdcvalueindex SCHEME_CURRENT $wifiSub $wifiSet 0",
      'setactive SCHEME_CURRENT')) {
    $pcArgs = $cmd.Split(' ')
    $out = & powercfg.exe @pcArgs 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { Log ("WARN powercfg $cmd rc=$LASTEXITCODE $($out.Trim())") }
  }
  Log 'applied powercfg ASPM=Off / wireless power saving=Max Performance (AC+DC)'
}

# Wi-Fi drop capture task (writes to C:\ProgramData\MojitoDiag\wifi).
if (-not $SkipWiFiWatch) {
  $watchSrc = 'C:\Windows\Temp\deploy\wcn\wifi_watch.ps1'
  $watchDir = 'C:\ProgramData\MojitoDiag\wifi'
  if (Test-Path -LiteralPath $watchSrc) {
    New-Item -ItemType Directory -Force -Path $watchDir | Out-Null
    $watchDst = Join-Path $watchDir 'wifi_watch.ps1'
    Copy-Item -LiteralPath $watchSrc -Destination $watchDst -Force
    $act = New-ScheduledTaskAction -Execute 'powershell.exe' `
      -Argument ('-WindowStyle Hidden -NoProfile -ExecutionPolicy Bypass -File "' + $watchDst + '"')
    $trg = New-ScheduledTaskTrigger -AtStartup
    $prn = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    $set = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
      -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew `
      -RestartCount 99 -RestartInterval (New-TimeSpan -Minutes 1)
    Register-ScheduledTask -TaskName 'MojitoWiFiWatch' -Action $act -Trigger $trg `
      -Principal $prn -Settings $set -Description 'TB522FU Wi-Fi drop capture' -Force | Out-Null
    Start-ScheduledTask -TaskName 'MojitoWiFiWatch' -ErrorAction SilentlyContinue
    Log 'registered MojitoWiFiWatch task'
  } else {
    Log "WARN: $watchSrc absent; skipping MojitoWiFiWatch"
  }
}

# Charge limit defaults in mojito_batt Parameters (read every ~5 s; no reboot).
if (-not $SkipChargeLimit) {
  $batt = 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters'
  New-Item -Path $batt -Force | Out-Null
  New-ItemProperty -Path $batt -Name ChargeLimitEnable -Value 1 -PropertyType DWord -Force | Out-Null
  New-ItemProperty -Path $batt -Name ChargeLimitEnd -Value $ChargeLimitEnd -PropertyType DWord -Force | Out-Null
  New-ItemProperty -Path $batt -Name ChargeLimitStart -Value $ChargeLimitStart -PropertyType DWord -Force | Out-Null
  Log "set charge limit: enable=1 end=$ChargeLimitEnd start=$ChargeLimitStart"
}

# Charge-limit desktop UI (optional helper script from battery/charge-limit).
if (-not $SkipChargeUI) {
  $uiInstall = 'C:\Windows\Temp\deploy\charge-limit\install.ps1'
  if (Test-Path -LiteralPath $uiInstall) {
    $out = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $uiInstall -User $ChargeUIUser 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { Log ("WARN charge UI install rc=$LASTEXITCODE $($out.Trim())") }
    else { Log 'installed charge-limit UI' }
  } else {
    Log "WARN: $uiInstall absent; skipping charge-limit UI"
  }
}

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
  Log 'enabled refresh UI + driver task'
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

# Power key: enable mojito_keys reporting, 5 s long press = Win+X menu and
# short press = display off (PowerButtonAction=4). The driver defaults to
# PowerEnable=0, so this must be applied explicitly for a reproducible setup.
if (-not $SkipPowerKey) {
  $keysBase = 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_keys'
  if (Test-Path -LiteralPath $keysBase) {
    $keysStatus = Join-Path $keysBase 'Status'
    if (-not (Test-Path -LiteralPath $keysStatus)) { New-Item -Path $keysStatus -Force | Out-Null }
    New-ItemProperty -Path $keysStatus -Name PowerEnable -Value 1 -PropertyType DWord -Force | Out-Null
    New-ItemProperty -Path $keysStatus -Name LongPressMs -Value 5000 -PropertyType DWord -Force | Out-Null
    $btnGuid = '7648efa3-dd9c-4e3e-b566-50f929386280'
    & powercfg.exe -attributes SUB_BUTTONS $btnGuid -attrib_hide | Out-Null
    & powercfg.exe /setacvalueindex SCHEME_CURRENT SUB_BUTTONS $btnGuid 4 | Out-Null
    & powercfg.exe /setdcvalueindex SCHEME_CURRENT SUB_BUTTONS $btnGuid 4 | Out-Null
    & powercfg.exe /setactive SCHEME_CURRENT | Out-Null
    $keysDev = Get-PnpDevice -InstanceId 'ACPI\MJT4B59\0' -ErrorAction SilentlyContinue
    if ($keysDev) {
      $out = & pnputil.exe /restart-device 'ACPI\MJT4B59\0' 2>&1 | Out-String
      Log ('power key configured (PowerEnable=1 LongPressMs=5000 PBUTTONACTION=4; restart rc=' + $LASTEXITCODE + ') ' + $out.Trim())
    } else {
      Log 'power key registry written; ACPI\MJT4B59 not present yet (applies on next boot)'
    }
  } else {
    Log 'WARN: mojito_keys service key absent; skipping power-key settings'
  }
}

# MojitoLink manual reconnect shortcut + service recovery.
$manualSwitch = 'C:\Windows\Temp\deploy\scripts\install_manual_switch.ps1'
if (Test-Path -LiteralPath $manualSwitch) {
  $out = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $manualSwitch 2>&1 | Out-String
  if ($LASTEXITCODE -ne 0) { Log ("WARN manual switch install rc=$LASTEXITCODE $($out.Trim())") }
  else { Log 'installed MojitoLink manual reconnect shortcut' }
} else {
  Log "WARN: $manualSwitch absent; skipping MojitoLink manual switch"
}

Write-Output 'CONFIGURE_OK'
