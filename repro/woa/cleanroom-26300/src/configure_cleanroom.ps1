#Requires -RunAsAdministrator
param(
  [ValidateRange(55,100)][int]$ChargeLimitEnd = 80,
  [ValidateRange(50,95)][int]$ChargeLimitStart = 75,
  [switch]$SkipChargeLimit,
  [switch]$SkipWifiMitigations,
  [switch]$SkipWiFiWatch,
  [switch]$SkipBootWatch,
  [switch]$SkipChargeUI,
  [switch]$EnableLegacyChargeUI,
  [switch]$SkipPowerKey,
  [string]$ChargeUIUser = 'mojito',
  [switch]$SkipDwmPatch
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
  if (-not (Test-Path -LiteralPath $p)) { New-Item -Path $p -Force | Out-Null }
  Set-ItemProperty -Path $p -Name Mode -Value 3 -Type DWord
  Set-ItemProperty -Path $p -Name FwDir -Value '\??\C:\Windows\System32\drivers\wcn7861-bt\' -Type String
  Set-ItemProperty -Path $p -Name BtEnCycle -Value 1 -Type DWord
  Set-ItemProperty -Path $p -Name StartDelayMs -Value 500 -Type DWord
  Set-ItemProperty -Path $p -Name Baud -Value 0x15 -Type DWord
  Set-ItemProperty -Path $p -Name BaudPeri -Value 1 -Type DWord
  Set-ItemProperty -Path $p -Name PeriFull -Value 1 -Type DWord
  Set-ItemProperty -Path $p -Name SegGapUs -Value 0 -Type DWord
  foreach ($k in 'BaudVerify','BaudPreMs','NvmBaud','NvmDelayMs','DnldWaitMs','PeriActivate','PeriArb','PeriWake','MaxAttempts') {
    Remove-ItemProperty -Path $p -Name $k -ErrorAction SilentlyContinue
  }
  Log 'configured nxbt parameters (8 Mbaud peripheral path, 500 ms delay, no pacing)'
  if (-not (Get-ItemProperty -Path $p -Name 'PenShim' -ErrorAction SilentlyContinue)) {
    Log 'NOTE: nxbt PenShim/PenLo/PenHi not set; BLE stylus pairing needs manual private-MAC config (see wcn/README.md 4.6)'
  }
}

# WLAN service + location consent (required for scan on Windows 11)
try { Set-Service -Name WlanSvc -StartupType Automatic -ErrorAction SilentlyContinue } catch {}
try { Start-Service -Name WlanSvc -ErrorAction SilentlyContinue } catch {}
$loc = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\location'
if (-not (Test-Path -LiteralPath $loc)) { New-Item -Path $loc -Force | Out-Null }
Set-ItemProperty -Path $loc -Name Value -Value 'Allow' -Type String
$lfs = 'HKLM:\SYSTEM\CurrentControlSet\Services\lfsvc\Service\Configuration'
if (-not (Test-Path -LiteralPath $lfs)) { New-Item -Path $lfs -Force | Out-Null }
Set-ItemProperty -Path $lfs -Name Status -Value 1 -Type DWord
try { Start-Service -Name lfsvc -ErrorAction SilentlyContinue } catch {}
Log 'configured WlanSvc/location'

# USB selective suspend must be off for the USB-C dock: with it enabled, the
# dock's idle USB2.1 Hub (VID_35D6&PID_2510) was dropped by Kernel-PnP about
# 12 s after enumeration ("reported missing on bus"), breaking USB2 mice and
# later U-disk enumeration. Verified 2026-12-31 with AC/DC = 0.
$usbSub = '2a737441-1930-4402-8d77-b2bebba308a3'
$usbSet = '48e6b7a6-50f5-4782-a5d4-53bb8f07e226'
foreach ($cmd in @(
    "setacvalueindex SCHEME_CURRENT $usbSub $usbSet 0",
    "setdcvalueindex SCHEME_CURRENT $usbSub $usbSet 0",
    'setactive SCHEME_CURRENT')) {
  $pcArgs = $cmd.Split(' ')
  $out = & powercfg.exe @pcArgs 2>&1 | Out-String
  if ($LASTEXITCODE -ne 0) { Log ("WARN powercfg $cmd rc=$LASTEXITCODE $($out.Trim())") }
}
Log 'disabled USB selective suspend (AC/DC) for USB-C dock hub stability'

# Fast Startup (hybrid shutdown) fails on this platform: selecting Shutdown
# enters a failed hibernate/Modern-Standby path (no User32 1074/EventLog 6006/
# Kernel-General 13; 506/507 Modern Standby toggles; ~58% battery drain
# overnight; power key cannot wake; combo-key reset required). With
# HiberbootEnabled=0 Windows takes the clean S5 path (verified 2027-01-01:
# 1074 -> 6006 -> Kernel-Power 109 Shutdown Off -> Kernel-General 13; power
# button boots again). Disable Fast Startup explicitly.
$fastBootKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power'
if (Test-Path -LiteralPath $fastBootKey) {
  Set-ItemProperty -LiteralPath $fastBootKey -Name HiberbootEnabled -Value 0 -Type DWord
  Log 'disabled Fast Startup (HiberbootEnabled=0) for reliable S5 shutdown'
} else {
  Log ('WARN: ' + $fastBootKey + ' missing; could not disable Fast Startup')
}

# Wi-Fi intermittent-drop mitigations (NCSI Bad L3 -> WLAN AutoConfig recovery
# -> qcom_wlan reassoc failure RSSI 255). See repro/woa/wcn/README.md.
if (-not $SkipWifiMitigations) {
  $wlan = 'HKLM:\SOFTWARE\Microsoft\Wlansvc'
  if (-not (Test-Path -LiteralPath $wlan)) { New-Item -Path $wlan -Force | Out-Null }
  foreach ($n in @('NoDisconnectForLimitDetection','NoDisableEnableForLimitDetection',
                   'NoWdiRoamForLimitDetection','NoWdiRoamForGatewayUnreachable')) {
    New-ItemProperty -Path $wlan -Name $n -Value 1 -PropertyType DWord -Force | Out-Null
  }
  Log 'set Wlansvc No*LimitDetection / NoWdiRoam* flags'

  # AC keeps PCIe ASPM off + Wireless Adapter Max Performance for Wi-Fi
  # stability during driver bring-up. On battery use moderate PCIe ASPM,
  # medium wireless power saving, and the CPU efficiency overlay (2.4/3.07 GHz
  # cap + Eco) to reduce drain; controls remain user-changeable in Windows.
  $pcieSub = '501a4d13-42af-4429-9fd1-a8218c268e20'
  $pcieSet = 'ee12f906-d277-404b-b6da-e5fa1a576df5'
  $wifiSub = '19cbb8fa-5279-450e-9fac-8a3d5fedd0c1'
  $wifiSet = '12bbebe6-58d6-4636-95bb-3217ef867c1a'
  foreach ($cmd in @(
      "setacvalueindex SCHEME_CURRENT $pcieSub $pcieSet 0",
      "setdcvalueindex SCHEME_CURRENT $pcieSub $pcieSet 1",
      "setacvalueindex SCHEME_CURRENT $wifiSub $wifiSet 0",
      "setdcvalueindex SCHEME_CURRENT $wifiSub $wifiSet 2",
      'setactive SCHEME_CURRENT')) {
    $pcArgs = $cmd.Split(' ')
    $out = & powercfg.exe @pcArgs 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { Log ("WARN powercfg $cmd rc=$LASTEXITCODE $($out.Trim())") }
  }
  $psKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Power\User\PowerSchemes'
  if (-not (Test-Path -LiteralPath $psKey)) { New-Item -Path $psKey -Force | Out-Null }
  Set-ItemProperty -Path $psKey -Name 'ActiveOverlayDcPowerScheme' -Type String -Force `
    -Value '{961cc777-2547-4f9d-8174-7d86181b8a7a}' | Out-Null
  Log 'applied battery powercfg: AC ASPM off/wifi max; DC ASPM moderate/wifi medium + CPU efficiency overlay'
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

# Boot/restart/link evidence capture task (writes to C:\ProgramData\MojitoDiag\boot).
# Captures one full snapshot at startup, samples link/USB/desktop state for
# 240 s, then saves a final snapshot. Read-only. See repro/woa/diagnostics/README.md.
if (-not $SkipBootWatch) {
  $bootSrc = 'C:\Windows\Temp\deploy\scripts\boot_watch.ps1'
  $bootDir = 'C:\ProgramData\MojitoDiag\boot'
  if (Test-Path -LiteralPath $bootSrc) {
    New-Item -ItemType Directory -Force -Path $bootDir | Out-Null
    $bootDst = Join-Path $bootDir 'boot_watch.ps1'
    Copy-Item -LiteralPath $bootSrc -Destination $bootDst -Force
    foreach ($extra in 'read_ebsdiag.ps1','usb_role_status.ps1') {
      $extraSrc = Join-Path 'C:\Windows\Temp\deploy\scripts' $extra
      if (Test-Path -LiteralPath $extraSrc) {
        Copy-Item -LiteralPath $extraSrc -Destination (Join-Path $bootDir $extra) -Force
      } else {
        Log "WARN: $extraSrc absent; MojitoBootWatch will miss $extra"
      }
    }
    $act = New-ScheduledTaskAction -Execute 'powershell.exe' `
      -Argument ('-WindowStyle Hidden -NoProfile -ExecutionPolicy Bypass -File "' + $bootDst + '"')
    $trg = New-ScheduledTaskTrigger -AtStartup
    $prn = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    $set = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
      -StartWhenAvailable -ExecutionTimeLimit (New-TimeSpan -Minutes 10) -MultipleInstances IgnoreNew
    Register-ScheduledTask -TaskName 'MojitoBootWatch' -Action $act -Trigger $trg `
      -Principal $prn -Settings $set -Description 'TB522FU boot/restart/link evidence capture' -Force | Out-Null
    Log 'registered MojitoBootWatch task'
  } else {
    Log "WARN: $bootSrc absent; skipping MojitoBootWatch"
  }
}

# Charge limit defaults in mojito_batt Parameters (read every ~5 s; no reboot).
if (-not $SkipChargeLimit) {
  $batt = 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters'
  if (-not (Test-Path -LiteralPath $batt)) { New-Item -Path $batt -Force | Out-Null }
  New-ItemProperty -Path $batt -Name ChargeLimitEnable -Value 1 -PropertyType DWord -Force | Out-Null
  New-ItemProperty -Path $batt -Name ChargeLimitEnd -Value $ChargeLimitEnd -PropertyType DWord -Force | Out-Null
  New-ItemProperty -Path $batt -Name ChargeLimitStart -Value $ChargeLimitStart -PropertyType DWord -Force | Out-Null
  Log "set charge limit: enable=1 end=$ChargeLimitEnd start=$ChargeLimitStart"
}

# Charge limit is configured in WinUI 3 Mojito 控制中心. The old standalone
# charge-limit PowerShell UI is retired; keep it opt-in for legacy fallback
# only (-EnableLegacyChargeUI) and default to cleaning its shortcuts/task.
if ($EnableLegacyChargeUI -and -not $SkipChargeUI) {
  $uiInstall = 'C:\Windows\Temp\deploy\charge-limit\install.ps1'
  if (Test-Path -LiteralPath $uiInstall) {
    $out = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $uiInstall -User $ChargeUIUser 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { Log ("WARN charge UI install rc=$LASTEXITCODE $($out.Trim())") }
    else { Log 'installed legacy charge-limit UI' }
  } else {
    Log "WARN: $uiInstall absent; skipping legacy charge-limit UI"
  }
} else {
  Remove-Item -LiteralPath 'C:\ProgramData\MojitoChargeLimit' -Recurse -Force -ErrorAction SilentlyContinue
  try { Unregister-ScheduledTask -TaskName 'MojitoChargeLimitUI' -Confirm:$false -ErrorAction SilentlyContinue } catch {}
  Log 'skipping legacy charge-limit UI (use Mojito 控制中心)'
}

# The mojito_refresh service is required by Mojito 控制中心, Windows native
# refresh switching, and the MojitoRefreshRestore task. Cleanroom 137 uses the
# hook-only driver; the v3 GPU overlay replaces it with the status/pen diag
# variant. Enable the service automatically and remove the retired standalone
# Mojito Refresh.exe/task/startup remnants.
foreach ($f in @(
    'C:\Users\Public\Desktop\Mojito Refresh.exe',
    'C:\Users\mojito\Desktop\Mojito Refresh.exe',
    'C:\ProgramData\Microsoft\Windows\Start Menu\Programs\Mojito Refresh.exe',
    'C:\Users\mojito\AppData\Roaming\Microsoft\Windows\Start Menu\Programs\Startup\Mojito Refresh.exe',
    'C:\Windows\Temp\services\mojito_rate_ui.exe',
    'C:\Windows\Temp\mojito_rate_ui.log')) {
  if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force -ErrorAction SilentlyContinue }
}
try { Unregister-ScheduledTask -TaskName 'MojitoRefreshDriver' -Confirm:$false -ErrorAction SilentlyContinue } catch {}
# Select the refresh driver variant for the deployed GPU stack (137 hook-only vs v3 diag).
$deployRoot = 'C:\Windows\Temp\deploy'
$gpuStack = '137'
$stackFile = Join-Path $deployRoot 'GPU-STACK.txt'
if (Test-Path -LiteralPath $stackFile) {
  if ((Get-Content -LiteralPath $stackFile -Raw) -match 'stack=v3') { $gpuStack = 'v3' }
}
if ($gpuStack -ne 'v3') {
  $gpuInf = Join-Path (Join-Path $deployRoot 'pkg_gpu') 'qcom_gpu.inf'
  if (Test-Path -LiteralPath $gpuInf) {
    if ((Get-Content -LiteralPath $gpuInf -Raw) -match '26\.12\.31\.') { $gpuStack = 'v3' }
  }
}
Log ('GPU stack: ' + $gpuStack)
if ($gpuStack -eq 'v3') {
  $diag = Join-Path (Join-Path $deployRoot 'gpu_v3') 'mojito_refresh_v3_diag.sys'
  $svcDst = Join-Path $env:WINDIR 'System32\drivers\mojito_refresh.sys'
  if (Test-Path -LiteralPath $diag) {
    $curHash = ''
    if (Test-Path -LiteralPath $svcDst) { $curHash = (Get-FileHash -LiteralPath $svcDst -Algorithm SHA256).Hash.ToLower() }
    $wantHash = (Get-FileHash -LiteralPath $diag -Algorithm SHA256).Hash.ToLower()
    if ($curHash -ne $wantHash) {
      try { Stop-ScheduledTask -TaskName 'MojitoRefreshRestore' -ErrorAction SilentlyContinue } catch {}
      try { Stop-Process -Name 'MojitoRefreshApply' -Force -ErrorAction SilentlyContinue } catch {}
      try { Stop-Service -Name mojito_refresh -Force -ErrorAction SilentlyContinue } catch {}
      if (Test-Path -LiteralPath $svcDst) { Copy-Item -LiteralPath $svcDst -Destination ($svcDst + '.prev.sys') -Force -ErrorAction SilentlyContinue }
      Copy-Item -LiteralPath $diag -Destination $svcDst -Force
      Log 'v3 GPU: installed mojito_refresh_v3_diag.sys as mojito_refresh.sys (previous saved .prev.sys)'
    } else {
      Log 'v3 GPU: mojito_refresh_v3_diag.sys already installed'
    }
  } else {
    Log "WARN: $diag absent; keeping existing mojito_refresh.sys (install deploy/gpu_v3 or run install_refresh_diag.ps1)"
  }
}
if (Get-Service -Name mojito_refresh -ErrorAction SilentlyContinue) {
  try { Set-Service -Name mojito_refresh -StartupType Automatic -ErrorAction SilentlyContinue } catch {}
  try { Start-Service -Name mojito_refresh -ErrorAction SilentlyContinue } catch {}
  & sc.exe failure mojito_refresh reset= 86400 actions= restart/3000/restart/5000/restart/10000 | Out-Null
  Log ('enabled mojito_refresh service (' + $gpuStack + ' driver); legacy refresh UI/task removed')
} else {
  Log 'WARN: mojito_refresh service not present; skipping refresh service setup'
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

    # mojito_pwr creates these idempotently at boot; repeat here as a guard
    # (Power Mode row requires PowerGetOverlaySchemes >= 2).
    $ovBase = 'HKLM:\SYSTEM\CurrentControlSet\Control\Power\User\PowerSchemes'
    $procSub = '54533251-82be-4824-96c1-47b60b740d00'
    $eppSet = '36687f9e-e3a5-4dbf-b1dc-15eb381c6863'
    foreach ($ov in @(
        @('961cc777-2547-4f9d-8174-7d86181b8a7a', 100, 100),
        @('3af9b8d9-7c97-431d-ad78-34a8bfea439f', 0, 0),
        @('ded574b5-45a0-4f42-8737-46345c09c238', 0, 0))) {
      $p = Join-Path (Join-Path (Join-Path $ovBase $ov[0]) $procSub) $eppSet
      if (-not (Test-Path -LiteralPath $p)) { New-Item -Path $p -Force | Out-Null }
      $cur = Get-ItemProperty -Path $p -ErrorAction SilentlyContinue
      if ($null -eq $cur.ACSettingIndex) { New-ItemProperty -Path $p -Name ACSettingIndex -Value $ov[1] -PropertyType DWord -Force | Out-Null }
      if ($null -eq $cur.DCSettingIndex) { New-ItemProperty -Path $p -Name DCSettingIndex -Value $ov[2] -PropertyType DWord -Force | Out-Null }
    }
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

# DWM stack-overflow fix (dwmredir.dll LPC Port Thread stack 128 KiB -> 1 MiB).
# Run on-device byte patch, preserve ACL, schedule a two-step boot-time replace.
# The caller must reboot after configure_cleanroom.ps1 for the patch to apply.
if (-not $SkipDwmPatch) {
  $dwmScript = 'C:\Windows\Temp\deploy\scripts\install_dwm_patch.ps1'
  if (Test-Path -LiteralPath $dwmScript) {
    $out = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $dwmScript -Auto 2>&1 | Out-String
    $rc = $LASTEXITCODE
    if ($rc -ne 0) {
      Log ("WARN: DWM stack patch rc=$rc " + ($out -replace '\s+',' ').Trim())
    } else {
      Log ("DWM stack patch: " + ($out -replace '\s+',' ').Trim() + " (reboot required to apply)")
    }
  } else {
    Log "WARN: $dwmScript absent; skipping DWM stack patch"
  }
} else {
  Log 'skipping DWM stack patch (-SkipDwmPatch)'
}

Write-Output 'CONFIGURE_OK'
