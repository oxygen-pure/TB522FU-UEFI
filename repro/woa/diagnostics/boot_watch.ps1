# MojitoBootWatch - boot/handoff/link evidence collector for TB522FU.
# Runs once per boot from a SYSTEM AtStartup scheduled task (or manually with
# -CollectOnly). Writes a compact evidence folder under
# C:\ProgramData\MojitoDiag\boot\boots\<boot-time> and appends to history.log.
# Read-only: never changes drivers, services, BCD, USB role or power state.
param(
  [int]$MonitorSeconds = 240,
  [int]$SampleInterval = 5,
  [switch]$CollectOnly
)
$ErrorActionPreference = 'SilentlyContinue'

$root = 'C:\ProgramData\MojitoDiag\boot'
$bootsRoot = Join-Path $root 'boots'
New-Item -ItemType Directory -Force -Path $bootsRoot | Out-Null
$history = Join-Path $root 'history.log'

function Log-History([string]$s) {
  try {
    if ((Test-Path -LiteralPath $history) -and ((Get-Item -LiteralPath $history).Length -gt 1048576)) {
      Move-Item -LiteralPath $history -Destination ($history + '.1') -Force
    }
  } catch {}
  try {
    Add-Content -Path $history -Value ((Get-Date).ToString('yyyy-MM-dd HH:mm:ss.fff') + ' ' + $s) -Encoding UTF8
  } catch {}
}

function Get-BootTime {
  try {
    $os = Get-CimInstance Win32_OperatingSystem
    if ($os -and $os.LastBootUpTime) { return [datetime]$os.LastBootUpTime }
  } catch {}
  return (Get-Date).AddMilliseconds(-[Environment]::TickCount64)
}

function Get-RegValue([string]$Path, [string]$Name) {
  try {
    $p = Get-ItemProperty -LiteralPath $Path -Name $Name -ErrorAction Stop
    if ($null -ne $p.$Name) { return $p.$Name }
  } catch {}
  return ''
}

function Format-EventData($Evt) {
  try {
    $x = [xml]$Evt.ToXml()
    $parts = @()
    foreach ($n in $x.Event.EventData.Data) {
      $nm = [string]$n.Name
      if ([string]::IsNullOrEmpty($nm)) { continue }
      $v = [string]$n.'#text'
      if ($v.Length -gt 100) { $v = $v.Substring(0, 100) }
      $parts += ($nm + '=' + $v)
    }
    return ($parts -join ' ')
  } catch { return '' }
}

function Format-EventLine($Evt, [switch]$WithData) {
  $m = ''
  try { $m = ([string]$Evt.Message -replace "`r?`n", ' ') } catch {}
  if ($m.Length -gt 320) { $m = $m.Substring(0, 320) }
  $line = $Evt.TimeCreated.ToString('yyyy-MM-dd HH:mm:ss.fff') + ' | id=' + $Evt.Id +
    ' | ' + $Evt.ProviderName + ' | L' + $Evt.Level + ' | ' + $m
  if ($WithData) {
    $d = Format-EventData $Evt
    if ($d.Length -gt 0) { $line += ' | DATA: ' + $d }
  }
  return $line
}

function Get-RoleValue {
  $v = Get-RegValue 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\QCOM0C8B\0\Device Parameters' 'RoleSwitchMode'
  if ($v -eq '') { return '?' }
  return [string]$v
}

function Get-UsbPnpSummary {
  $urs = ''
  $fn = @()
  try {
    $all = @(Get-PnpDevice -ErrorAction SilentlyContinue)
    $u = $all | Where-Object { $_.InstanceId -eq 'ACPI\QCOM0C8B\0' } | Select-Object -First 1
    if ($u) { $urs = [string]$u.Status + '/' + [string]$u.Problem }
    else { $urs = 'MISSING' }
    $fn = @($all | Where-Object {
        $_.InstanceId -match 'GenericUsbFn|VID_1209&PID_8752|^UFN\\'
      } | Select-Object -First 8 | ForEach-Object {
        [string]$_.InstanceId + '=' + [string]$_.Status + '/' + [string]$_.Problem
      })
  } catch { $urs = 'ERR' }
  return 'urs=' + $urs + ' fn=[' + ($fn -join '; ') + ']'
}

function Get-LinkLogInfo {
  $path = 'C:\Windows\Temp\mojito_link.log'
  try {
    $f = Get-Item -LiteralPath $path -ErrorAction Stop
    $last = Get-Content -LiteralPath $path -Tail 1 -ErrorAction SilentlyContinue
    return 'size=' + $f.Length + ' mtime=' + $f.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss') + ' last=[' + $last + ']'
  } catch {
    return 'missing'
  }
}

function Get-ProcessSummary {
  $names = 'dwm','explorer','LogonUI','winlogon','mojito_link','MojitoControlCenter','MojitoRefreshApply','StartMenuExperienceHost'
  $parts = @()
  foreach ($n in $names) {
    $p = @(Get-Process -Name $n -ErrorAction SilentlyContinue)
    if ($p.Count -gt 0) {
      $sids = @($p | ForEach-Object { $_.SessionId } | Sort-Object -Unique) -join ','
      $parts += ($n + '=' + $p.Count + '@s' + $sids)
    } else { $parts += ($n + '=0') }
  }
  return ($parts -join ' ')
}

function Get-StateLine {
  $now = Get-Date
  $up = [int](($now - $script:bootTime).TotalSeconds)
  $svc = '?'
  try { $s = Get-Service -Name MojitoLink -ErrorAction Stop; $svc = [string]$s.Status } catch {}
  $role = Get-RoleValue
  $usb = Get-UsbPnpSummary
  $pl = Get-ProcessSummary
  $ll = Get-LinkLogInfo
  return ($now.ToString('yyyy-MM-dd HH:mm:ss.fff') + ' up=' + $up +
    ' role=' + $role + ' svc=' + $svc + ' ' + $usb + ' ' + $pl + ' linklog{' + $ll + '}')
}

function Capture-Snapshot([string]$Dir, [string]$Tag, [datetime]$BootTime) {
  $now = Get-Date
  $sys = New-Object System.Collections.Generic.List[string]
  $sys.Add('NOW=' + $now.ToString('o'))
  $sys.Add('BOOT=' + $BootTime.ToString('o'))
  $sys.Add('UPTIME_SEC=' + [int](($now - $BootTime).TotalSeconds))
  $sys.Add('---OS---')
  try {
    $os = Get-CimInstance Win32_OperatingSystem
    $sys.Add('caption=' + $os.Caption + ' version=' + $os.Version + ' build=' + $os.BuildNumber)
    $sys.Add('lastboot=' + ([datetime]$os.LastBootUpTime).ToString('o'))
  } catch {}
  try {
    Get-CimInstance Win32_Battery | ForEach-Object {
      $sys.Add('battery=' + $_.Name + ' status=' + $_.BatteryStatus + ' pct=' + $_.EstimatedChargeRemaining + ' voltage=' + $_.DesignVoltage)
    }
  } catch {}
  try {
    Get-CimInstance Win32_VideoController | ForEach-Object {
      $sys.Add('video=' + $_.Name + ' status=' + $_.Status + ' drv=' + $_.DriverVersion + ' mode=' + $_.VideoModeDescription + ' hz=' + $_.CurrentRefreshRate)
    }
  } catch {}
  $sys.Add('---POWER-BOOT-REGS---')
  $sys.Add('HiberbootEnabled=' + (Get-RegValue 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' 'HiberbootEnabled'))
  $cc = 'HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl'
  foreach ($n in 'CrashDumpEnabled','AutoReboot','LogEvent','DumpFile','MinidumpDir','AlwaysKeepMemoryDump','IgnorePagefileSize','DumpFilters') {
    $sys.Add('CrashControl.' + $n + '=' + (Get-RegValue $cc $n))
  }
  $pfro = Get-RegValue 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' 'PendingFileRenameOperations'
  if ($pfro -ne '') { $sys.Add('PendingFileRenameOperations=present') }
  $sys.Add('RebootPending_CBS=' + (Test-Path 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Component Based Servicing\RebootPending'))
  $sys.Add('RebootRequired_WU=' + (Test-Path 'HKLM:\SOFTWARE\Microsoft\Windows\WindowsUpdate\Auto Update\RebootRequired'))
  $sys.Add('---SERVICES---')
  foreach ($sn in 'MojitoLink','qcom_wlan','qcom_smmu','qcom_gpu','mojito_ucsi','mojito_keys','mojito_touch','mojito_bl','mojito_pen','mojito_batt','mojito_refresh','mojito_audio','mojito_pwr','mojito_sensors','nxbt','WlanSvc') {
    try {
      $s = Get-Service -Name $sn -ErrorAction Stop
      $sys.Add($sn + '=' + $s.Status + '/' + $s.StartType)
    } catch {
      $sys.Add($sn + '=MISSING')
    }
  }
  $sys.Add('---PROCESSES---')
  $sys.Add((Get-ProcessSummary))
  try {
    Get-Process -Name dwm,explorer,LogonUI,mojito_link,MojitoControlCenter -ErrorAction SilentlyContinue | ForEach-Object {
      $sys.Add('proc ' + $_.Name + ' pid=' + $_.Id + ' session=' + $_.SessionId + ' start=' + $_.StartTime.ToString('o') + ' ws=' + $_.WorkingSet64)
    }
  } catch {}
  $sys.Add('---ROLE-LINK---')
  $sys.Add('RoleSwitchMode=' + (Get-RoleValue))
  $mlp = 'HKLM:\SYSTEM\CurrentControlSet\Services\MojitoLink\Parameters'
  foreach ($n in 'CurrentRole','WantedRole','Role') {
    $sys.Add('MojitoLink.' + $n + '=' + (Get-RegValue $mlp $n))
  }
  $sys.Add('MojitoLink.ImagePath=' + (Get-RegValue 'HKLM:\SYSTEM\CurrentControlSet\Services\MojitoLink' 'ImagePath'))
  $sys.Add((Get-UsbPnpSummary))
  $sys.Add('linklog{' + (Get-LinkLogInfo) + '}')
  $sys.Add('---UCSI---')
  $ucsi = 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_ucsi\Parameters'
  foreach ($n in 'Phase','Valid','Polls','Fails','Sends','Gets','Notifies','StatusRaw','Connected','PowerMode','PowerDirection','PartnerType','Partner','Attached','LastCtrlLo','LastCci') {
    $v = Get-RegValue $ucsi $n
    if ($v -ne '') { $sys.Add('mojito_ucsi.' + $n + '=' + $v) }
  }
  $sys.Add('---SCHEDULED-TASKS---')
  try {
    Get-ScheduledTask -TaskName MojitoBootWatch,MojitoWiFiWatch,MojitoRefreshRestore,MojitoPen,MojitoSensorsLive -ErrorAction SilentlyContinue |
      ForEach-Object { $sys.Add($_.TaskName + '=' + $_.State) }
  } catch {}
  $sys.Add('---BCD---')
  try { & bcdedit.exe /enum '{current}' 2>&1 | ForEach-Object { $sys.Add([string]$_) } } catch {}
  $sys.Add('wpr_exe=' + (Test-Path -LiteralPath 'C:\Windows\System32\wpr.exe'))
  $sys.Add('---DUMPS---')
  foreach ($dd in 'C:\Windows\Minidump','C:\Windows\LiveKernelReports') {
    if (Test-Path -LiteralPath $dd) {
      Get-ChildItem -LiteralPath $dd -File -Recurse -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 10 | ForEach-Object {
          $sys.Add($_.FullName + ' | ' + $_.Length + ' | ' + $_.LastWriteTime.ToString('o'))
        }
    }
  }
  if (Test-Path -LiteralPath 'C:\Windows\MEMORY.DMP') {
    $md = Get-Item -LiteralPath 'C:\Windows\MEMORY.DMP'
    $sys.Add($md.FullName + ' | ' + $md.Length + ' | ' + $md.LastWriteTime.ToString('o'))
  }
  $sys.Add('---END---')
  $sys | Set-Content -LiteralPath (Join-Path $Dir ('system-' + $Tag + '.txt')) -Encoding UTF8

  # PnP snapshot (all present USB/URS/WLAN/touch/GPU/disk devices that matter).
  $pnp = New-Object System.Collections.Generic.List[string]
  $pnp.Add('NOW=' + $now.ToString('o'))
  try {
    Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object {
      $_.InstanceId -match 'QCOM0C8B|GenericUsbFn|VID_1209&PID_8752|^UFN\\|USBXHCI|USB\\ROOT_HUB|HMRW7861|ACPI\\HMRW|HMRG0830|MJT|Mojito|QCOM0C8B|USBSTOR|WPD|HID\\HID_DEVICE_SYSTEM_VHF' -or
      $_.Class -in 'USB','UCM','HIDClass','Net','Display','DiskDrive'
    } | Sort-Object Class,InstanceId | ForEach-Object {
      $pnp.Add([string]$_.Status + ' | ' + [string]$_.Present + ' | ' + [string]$_.Class + ' | ' + [string]$_.FriendlyName + ' | ' + [string]$_.InstanceId + ' | prob=' + [string]$_.Problem)
    }
  } catch {}
  $pnp | Set-Content -LiteralPath (Join-Path $Dir ('pnp-' + $Tag + '.txt')) -Encoding UTF8

  # Bad/unknown PnP devices (could stall boot or indicate a failed driver).
  $bad = New-Object System.Collections.Generic.List[string]
  $bad.Add('NOW=' + $now.ToString('o'))
  try {
    Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.Status -ne 'OK' } | ForEach-Object {
      $bad.Add([string]$_.Status + ' | prob=' + [string]$_.Problem + ' | ' + [string]$_.Class + ' | ' + [string]$_.FriendlyName + ' | ' + [string]$_.InstanceId)
    }
  } catch {}
  if ($bad.Count -le 1) { $bad.Add('(none)') }
  $bad | Set-Content -LiteralPath (Join-Path $Dir ('pnp-bad-' + $Tag + '.txt')) -Encoding UTF8

  # System events since just before boot (captures prior shutdown and this boot).
  $evLines = New-Object System.Collections.Generic.List[string]
  $since = $BootTime.AddMinutes(-30)
  $evLines.Add('WINDOW=' + $since.ToString('o') + ' .. ' + $now.ToString('o'))
  $sysEvents = @()
  try {
    $sysEvents = @(Get-WinEvent -FilterHashtable @{LogName='System'; StartTime=$since} -ErrorAction Stop | Sort-Object TimeCreated)
  } catch {}
  $evLines.Add('COUNT=' + $sysEvents.Count)
  foreach ($e in $sysEvents) {
    if ($e.Id -in @(41,42,107,109,1001,6008,6009,6005,6006,1074)) {
      $evLines.Add((Format-EventLine $e -WithData))
    } else {
      $evLines.Add((Format-EventLine $e))
    }
  }
  $evLines | Set-Content -LiteralPath (Join-Path $Dir ('events-' + $Tag + '.txt')) -Encoding UTF8

  # 72h crash/shutdown history with structured data for Event 41/109/1074/6008.
  $histLines = New-Object System.Collections.Generic.List[string]
  $histLines.Add('NOW=' + $now.ToString('o'))
  try {
    $hist = @(Get-WinEvent -FilterHashtable @{
        LogName='System'; Id=41,42,107,109,1001,1074,6005,6006,6008,6009
        StartTime=(Get-Date).AddHours(-72)
      } -ErrorAction Stop | Sort-Object TimeCreated)
    $histLines.Add('COUNT=' + $hist.Count)
    foreach ($e in $hist) {
      if ($e.Id -in @(41,42,107,109,1074,6008,1001)) {
        $histLines.Add((Format-EventLine $e -WithData))
      } else {
        $histLines.Add((Format-EventLine $e))
      }
    }
  } catch { $histLines.Add('query failed') }
  $histLines | Set-Content -LiteralPath (Join-Path $Dir ('history-events-' + $Tag + '.txt')) -Encoding UTF8

  # Boot performance / degradation events.
  $dpLines = New-Object System.Collections.Generic.List[string]
  $dpLines.Add('NOW=' + $now.ToString('o'))
  try {
    $dp = @(Get-WinEvent -FilterHashtable @{
        LogName='Microsoft-Windows-Diagnostics-Performance/Operational'; StartTime=(Get-Date).AddHours(-48)
      } -ErrorAction Stop | Sort-Object TimeCreated | Select-Object -Last 60)
    $dpLines.Add('COUNT=' + $dp.Count)
    foreach ($e in $dp) { $dpLines.Add((Format-EventLine $e -WithData)) }
  } catch { $dpLines.Add('query failed') }
  $dpLines | Set-Content -LiteralPath (Join-Path $Dir ('diagperf-' + $Tag + '.txt')) -Encoding UTF8

  # Recent application errors (WER may flush old queued reports at boot; keep timestamps).
  $appLines = New-Object System.Collections.Generic.List[string]
  $appLines.Add('NOW=' + $now.ToString('o'))
  try {
    $app = @(Get-WinEvent -FilterHashtable @{
        LogName='Application'; Id=1000,1001,1002; StartTime=(Get-Date).AddHours(-24)
      } -ErrorAction Stop | Sort-Object TimeCreated | Select-Object -Last 40)
    $appLines.Add('COUNT=' + $app.Count)
    foreach ($e in $app) { $appLines.Add((Format-EventLine $e -WithData)) }
  } catch { $appLines.Add('query failed') }
  $appLines | Set-Content -LiteralPath (Join-Path $Dir ('app-errors-' + $Tag + '.txt')) -Encoding UTF8

  # qcom_wlan bounded-stop diagnostics + adapter state.
  $wlanLines = New-Object System.Collections.Generic.List[string]
  $wlanLines.Add('NOW=' + $now.ToString('o'))
  $wd = 'HKLM:\SYSTEM\CurrentControlSet\Services\qcom_wlan\Diag'
  if (Test-Path -LiteralPath $wd) {
    $pk = Get-ItemProperty -LiteralPath $wd
    foreach ($p in $pk.PSObject.Properties) {
      if ($p.Name -notmatch '^PS') { $wlanLines.Add($p.Name + '=' + $p.Value) }
    }
  } else { $wlanLines.Add('qcom_wlan Diag key missing') }
  try {
    Get-NetAdapter -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^WLAN' -or $_.InterfaceDescription -match 'WCN|Qualcomm|WLAN' } | ForEach-Object {
      $wlanLines.Add('adapter=' + $_.Name + ' status=' + $_.Status + ' admin=' + $_.AdminStatus + ' media=' + $_.MediaConnectionState + ' speed=' + $_.LinkSpeed)
    }
  } catch {}
  $wlanLines | Set-Content -LiteralPath (Join-Path $Dir ('wlan-' + $Tag + '.txt')) -Encoding UTF8

  # MojitoLink log tail + optional usb_role_status + optional boot log.
  $linkLines = New-Object System.Collections.Generic.List[string]
  $linkLines.Add('NOW=' + $now.ToString('o'))
  $linkLines.Add('=== MojitoLink log tail 400 ===')
  try {
    Get-Content -LiteralPath 'C:\Windows\Temp\mojito_link.log' -Tail 400 -ErrorAction Stop | ForEach-Object { $linkLines.Add($_) }
  } catch { $linkLines.Add('(no link log)') }
  $linkLines.Add('=== usb_role_status.ps1 ===')
  $urole = @(
    (Join-Path $Dir 'usb_role_status.ps1'),
    (Join-Path $root 'usb_role_status.ps1'),
    'C:\Windows\Temp\usb_role_status.ps1',
    'C:\Windows\Temp\deploy\scripts\usb_role_status.ps1'
  ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
  if ($urole) {
    $uout = & $urole 2>&1
    foreach ($l in @($uout)) { $linkLines.Add([string]$l) }
  } else { $linkLines.Add('(usb_role_status.ps1 not found)') }
  $linkLines | Set-Content -LiteralPath (Join-Path $Dir ('link-' + $Tag + '.txt')) -Encoding UTF8

  # Windows boot log if enabled (bcdedit /set {current} bootlog Yes).
  try {
    if (Test-Path -LiteralPath 'C:\Windows\Ntbtlog.txt') {
      $bt = Get-Item -LiteralPath 'C:\Windows\Ntbtlog.txt'
      $lines = @('size=' + $bt.Length + ' mtime=' + $bt.LastWriteTime.ToString('o'))
      $lines += @(Get-Content -LiteralPath 'C:\Windows\Ntbtlog.txt' -Tail 500 -ErrorAction SilentlyContinue)
      $lines | Set-Content -LiteralPath (Join-Path $Dir ('ntbtlog-' + $Tag + '.txt')) -Encoding UTF8
    }
  } catch {}

  # EBS/UEFI diagnostic variables (optional helper), captured once per boot.
  $ebsOut = Join-Path $Dir 'ebs.txt'
  if (-not (Test-Path -LiteralPath $ebsOut)) {
    $ebs = @(
      (Join-Path $Dir 'read_ebsdiag.ps1'),
      (Join-Path $root 'read_ebsdiag.ps1'),
      'C:\Windows\Temp\read_ebsdiag.ps1',
      'C:\Windows\Temp\deploy\scripts\read_ebsdiag.ps1'
    ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if ($ebs) {
      $eout = & $ebs 2>&1
      @($eout) | Set-Content -LiteralPath $ebsOut -Encoding UTF8
    } else {
      @('read_ebsdiag.ps1 not found') | Set-Content -LiteralPath $ebsOut -Encoding UTF8
    }
  }
}

# ---- main ----
$bootTime = Get-BootTime
$bootDirName = if ($CollectOnly) { 'manual-' + (Get-Date).ToString('yyyyMMdd-HHmmss') } else { $bootTime.ToString('yyyyMMdd-HHmmss') }
$bootDir = Join-Path $bootsRoot $bootDirName
New-Item -ItemType Directory -Force -Path $bootDir | Out-Null

# Copy helper scripts next to the collector if configured there.
foreach ($h in 'read_ebsdiag.ps1','usb_role_status.ps1') {
  $hs = Join-Path $root $h
  if ((Test-Path -LiteralPath $hs) -and -not (Test-Path -LiteralPath (Join-Path $bootDir $h))) {
    Copy-Item -LiteralPath $hs -Destination (Join-Path $bootDir $h) -Force
  }
}

Log-History ('BOOT_WATCH_START boot=' + $bootTime.ToString('o') + ' dir=' + $bootDirName + ' collectOnly=' + $CollectOnly)
Capture-Snapshot -Dir $bootDir -Tag 'boot' -BootTime $bootTime

if (-not $CollectOnly) {
  $timeline = Join-Path $bootDir 'timeline.txt'
  $endAt = (Get-Date).AddSeconds($MonitorSeconds)
  while ((Get-Date) -lt $endAt) {
    $line = Get-StateLine
    try { Add-Content -Path $timeline -Value $line -Encoding UTF8 } catch {}
    Start-Sleep -Seconds $SampleInterval
  }
  Capture-Snapshot -Dir $bootDir -Tag 'end' -BootTime $bootTime
  Log-History ('BOOT_WATCH_END boot=' + $bootTime.ToString('o') + ' dir=' + $bootDirName + ' up=' + [int](((Get-Date) - $bootTime).TotalSeconds))
} else {
  Log-History ('BOOT_WATCH_MANUAL dir=' + $bootDirName)
}

# Keep the newest 12 boot folders.
try {
  Get-ChildItem -LiteralPath $bootsRoot -Directory -ErrorAction SilentlyContinue |
    Sort-Object Name -Descending | Select-Object -Skip 12 |
    ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
} catch {}
