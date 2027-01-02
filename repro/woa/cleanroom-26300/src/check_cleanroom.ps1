# Verification summary for the cleanroom 26300 Windows image.
# Read-only: does not play audio, start sensors or change device state.
Write-Output '---DEVICES---'
Get-PnpDevice -PresentOnly | Where-Object {
  $_.InstanceId -match 'HMRI8750|HMRW7861|HMRG0830|HMRB7861|MJTB0001|MJTUC001|MJT4B59|MJT3653|Mojito|ROOT\\MEDIA|ROOT\\CAMERA' -or
  $_.FriendlyName -match 'HID .*Sensor|Simple Device Orientation|Mojito.*(Camera|Audio|Sensors)'
} | ForEach-Object {
  $_.Status + ' | ' + $_.Class + ' | ' + $_.FriendlyName + ' | ' + $_.InstanceId + ' | ' + $_.Problem
}
Write-Output '---BAD---'
Get-PnpDevice -PresentOnly | Where-Object { $_.Status -ne 'OK' } | ForEach-Object {
  $_.Status + ' | ' + $_.Class + ' | ' + $_.InstanceId + ' | ' + $_.Problem
}
Write-Output '---SERVICES---'
Get-Service qcom_smmu,qcom_wlan,qcom_gpu,mojito_bl,mojito_pen,mojito_pwr,mojito_refresh,mojito_batt,mojito_ucsi,mojito_audio,mojito_cam,mojito_cam_front,nxbt,mojito_keys,mojito_touch,mojito_sensors,QcomSensors,WlanSvc,MojitoLink -ErrorAction SilentlyContinue |
  ForEach-Object { $_.Name + ' ' + $_.Status + ' ' + $_.StartType }
Write-Output '---TASKS---'
Get-ScheduledTask -TaskName MojitoSensorsLive,MojitoWiFiWatch,MojitoBootWatch,MojitoRefreshRestore,MojitoPen -ErrorAction SilentlyContinue |
  ForEach-Object { $_.TaskName + ' ' + $_.State }
Write-Output '---BOOT-DIAG---'
$bootDiagRoot = 'C:\ProgramData\MojitoDiag\boot'
if (Test-Path -LiteralPath (Join-Path $bootDiagRoot 'history.log')) {
  Get-Content -LiteralPath (Join-Path $bootDiagRoot 'history.log') -Tail 3 -ErrorAction SilentlyContinue
} else { 'no boot_watch history yet' }
$latestBoot = Get-ChildItem -LiteralPath (Join-Path $bootDiagRoot 'boots') -Directory -ErrorAction SilentlyContinue |
  Sort-Object Name -Descending | Select-Object -First 1
if ($latestBoot) { 'latest=' + $latestBoot.Name + ' files=' + @(Get-ChildItem -LiteralPath $latestBoot.FullName -File -ErrorAction SilentlyContinue).Count }
Write-Output '---GPU-STACK---'
if (Test-Path -LiteralPath 'C:\Windows\Temp\deploy\GPU-STACK.txt') {
  Get-Content -LiteralPath 'C:\Windows\Temp\deploy\GPU-STACK.txt' -ErrorAction SilentlyContinue
} else { 'GPU-STACK.txt absent (legacy cleanroom/overlay)' }
$gpuVer = (Get-PnpDeviceProperty -InstanceId 'ACPI\HMRG0830\0' -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction SilentlyContinue).Data
$gpuInf = (Get-PnpDeviceProperty -InstanceId 'ACPI\HMRG0830\0' -KeyName 'DEVPKEY_Device_DriverInfPath' -ErrorAction SilentlyContinue).Data
'qcom_gpu version=' + $gpuVer + ' inf=' + $gpuInf
$refDll = Join-Path $env:WINDIR 'System32\drivers\mojito_refresh.sys'
if (Test-Path -LiteralPath $refDll) {
  'mojito_refresh.sys sha256=' + (Get-FileHash -LiteralPath $refDll -Algorithm SHA256).Hash.ToLower()
}
Write-Output '---BOOTLOG---'
$bcdOut = (& 'C:\Windows\System32\bcdedit.exe' /enum '{current}' 2>&1) -join "`n"
@(($bcdOut -split "`n") | Where-Object { $_ -match 'bootlog' } | Select-Object -First 1) | ForEach-Object { $_.Trim() }
Write-Output '---SENSORS---'
Get-PnpDevice -PresentOnly -Class Sensor -ErrorAction SilentlyContinue | ForEach-Object {
  $_.Status + ' | ' + $_.FriendlyName + ' | ' + $_.InstanceId
}
Get-Process mojito_sensors_live -ErrorAction SilentlyContinue | ForEach-Object {
  'live pid=' + $_.Id + ' start=' + $_.StartTime
}
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_sensors\Parameters') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_sensors\Parameters' |
    Select-Object DriverBuild,ReportsSubmitted,ReportsFailed,AlsSubmits,GyroSubmits,AccelSubmits |
    Format-List | Out-String | Write-Output
}
Write-Output '---SENSORS-CONFIG---'
$qs = Join-Path $env:WINDIR 'System32\qcom_sensors.exe'
if (Test-Path -LiteralPath $qs) {
  'qcom_sensors.exe sha256=' + (Get-FileHash -LiteralPath $qs -Algorithm SHA256).Hash.ToLower()
  $qsText = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($qs))
  if ($qsText -match 'och1909') { 'qcom_sensors config=FULL (BAD: contains pakala_och1909; crashes ADSP sensor PD)' }
  else { 'qcom_sensors config=MINIMAL-OK' }
} else { 'qcom_sensors.exe MISSING' }
$jsonLst = 'C:\ProgramData\Qualcomm\Sensors\vendor\etc\sensors\config\json.lst'
if (Test-Path -LiteralPath $jsonLst) {
  $jsonN = @(Get-Content -LiteralPath $jsonLst -ErrorAction SilentlyContinue | Where-Object { $_.Trim() }).Count
  'sensor json.lst entries=' + $jsonN + ' (minimal expected 7)'
} else { 'sensor json.lst absent (will be unpacked on first QcomSensors start)' }
Get-Service QcomSensors -ErrorAction SilentlyContinue | ForEach-Object { 'QcomSensors ' + $_.Status + ' ' + $_.StartType }
Get-ScheduledTask -TaskName MojitoSensorsLive -ErrorAction SilentlyContinue | ForEach-Object { 'MojitoSensorsLive ' + $_.State }
Write-Output '---VIDEO---'
Get-CimInstance Win32_VideoController | ForEach-Object {
  $_.Name + ' | ' + $_.Status + ' | ' + $_.DriverVersion + ' | ' + $_.VideoModeDescription + ' | ' + $_.CurrentRefreshRate
}
Write-Output '---DWM---'
Get-Process dwm,explorer -ErrorAction SilentlyContinue | ForEach-Object { $_.Name + ' ' + $_.Id + ' S' + $_.SessionId }
$dwmDll = Join-Path $env:WINDIR 'System32\dwmredir.dll'
if (Test-Path -LiteralPath $dwmDll) {
  $dwmHash = (Get-FileHash -LiteralPath $dwmDll -Algorithm SHA256).Hash.ToLower()
  $dwmPatchedHashes = @(
    'e1c06362dbb3ac0e9fc9d64ffed35bcf1bf86408ea5b33bcb2da478777e0f67a',
    'd651e697dc028aaa3bcce0c552483f3a9fa5c38771b624325edb323d9eacf9e6'
  )
  $dwmOrigHashes = @(
    '77b03cf28f83b95d6a98771f074f76dbf30888ce8ce0e8a4a45829485be5792b',
    '848977eaf5ead068a47a99a89adbbeeca7249422c99cb2e7b39ab95c6dac90d2'
  )
  $dwmState = if ($dwmPatchedHashes -contains $dwmHash) { 'PATCHED' }
              elseif ($dwmOrigHashes -contains $dwmHash) { 'UNPATCHED' }
              else { 'UNKNOWN' }
  'dwmredir.dll sha256=' + $dwmHash + ' state=' + $dwmState
  $dwmBak = 'C:\ProgramData\MojitoDiag\backup\dwmredir.dll.orig'
  if (Test-Path -LiteralPath $dwmBak) {
    'dwmredir backup sha256=' + (Get-FileHash -LiteralPath $dwmBak -Algorithm SHA256).Hash.ToLower()
  } else { 'dwmredir backup MISSING' }
  if (Test-Path -LiteralPath 'C:\Windows\System32\dwmredir.dll.wrpbak') { 'dwmredir .wrpbak still present' }
}
Write-Output '---BATTERY---'
Get-CimInstance Win32_Battery | ForEach-Object {
  $_.Name + ' | status=' + $_.BatteryStatus + ' | ' + $_.EstimatedChargeRemaining + '% | ' + $_.DesignVoltage + 'mV'
}
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters') {
  $bp = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters'
  'DriverBuild=' + $bp.DriverBuild + ' ChargeLimitEnable=' + $bp.ChargeLimitEnable +
    ' ChargeLimitEnd=' + $bp.ChargeLimitEnd + ' ChargeLimitStart=' + $bp.ChargeLimitStart +
    ' ChargeLimitActive=' + $bp.ChargeLimitActive + ' EffStart=' + $bp.ChargeLimitEffStart +
    ' EffEnd=' + $bp.ChargeLimitEffEnd + ' DesignUah=' + $bp.DesignUah +
    ' ReportFullUah=' + $bp.ReportFullUah + ' AdspFullUah=' + $bp.AdspFullUah +
    ' LearnedFullUah=' + $bp.LearnedFullUah +
    ' BattUpdateCnt=' + $bp.BattUpdateCnt + ' UcsiOps=' + $bp.UcsiOps + ' UcsiFails=' + $bp.UcsiFails +
    ' BattAskFails=' + $bp.BattAskFails + ' DiagRxAvail=' + $bp.DiagRxAvail
}
Write-Output '---WIFI---'
if (Test-Path 'HKLM:\SOFTWARE\Microsoft\Wlansvc') {
  Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Wlansvc' |
    Select-Object NoDisconnectForLimitDetection,NoDisableEnableForLimitDetection,NoWdiRoamForLimitDetection,NoWdiRoamForGatewayUnreachable |
    Format-List | Out-String | Write-Output
}
$wdrv = Get-CimInstance Win32_PnPSignedDriver -ErrorAction SilentlyContinue | Where-Object {
  $_.DeviceID -eq 'ACPI\HMRW7861\0' -or $_.DeviceName -match 'WCN7861 Wi-Fi'
} | Select-Object -First 1
if ($wdrv) { 'qcom_wlan driver=' + $wdrv.DriverVersion + ' inf=' + $wdrv.InfName }
Get-NetAdapter -ErrorAction SilentlyContinue | Where-Object { $_.InterfaceDescription -match 'WCN|Qualcomm|WLAN' -or $_.Name -match '^WLAN' } |
  ForEach-Object { $_.Name + ' | ' + $_.InterfaceDescription + ' | ' + $_.Status + ' | admin=' + $_.AdminStatus + ' | ' + $_.LinkSpeed }
Get-Process pnputil -ErrorAction SilentlyContinue | ForEach-Object { 'WARN pnputil still running pid=' + $_.Id }
'update-rule: cleanroom Stage preferred; 19.34+ supports bounded online update; older versions never live-install; see docs/WOA-qcom_wlan-更新说明.md'
Write-Output '---FIRMWARE---'
foreach ($d in 'qcom-gpu','wcn7861','wcn7861-bt') {
  $p = Join-Path $env:WINDIR ('System32\drivers\' + $d)
  $n = @(Get-ChildItem -LiteralPath $p -File -ErrorAction SilentlyContinue).Count
  $d + ' files=' + $n
}
Write-Output '---BT---'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters' |
    Select-Object Phase,PhaseMs,Baud,BaudActive,PatchSegs,NvmSegs,ChildD0,Writes,Reads,EvtDelivered,Dropped,Overruns,Stray |
    Format-List | Out-String | Write-Output
}
Write-Output '---USB-SELECTIVE-SUSPEND---'
$act = (& powercfg.exe /getactivescheme 2>&1 | Out-String)
$scheme = '381b4222-f694-41f0-9685-ff5bb260df2e'
if ($act -match '([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})') { $scheme = $matches[1] }
$usp = 'HKLM:\SYSTEM\CurrentControlSet\Control\Power\User\PowerSchemes\' + $scheme + '\2a737441-1930-4402-8d77-b2bebba308a3\48e6b7a6-50f5-4782-a5d4-53bb8f07e226'
if (Test-Path -LiteralPath $usp) {
  $usv = Get-ItemProperty -LiteralPath $usp
  'USB_SelectiveSuspend AC=' + $usv.ACSettingIndex + ' DC=' + $usv.DCSettingIndex + ' (expected 0/0 with USB-C dock; see repro/woa/link/README.md)'
} else { 'USB_SelectiveSuspend registry key missing: ' + $usp }
Write-Output '---APP-HASH---'
foreach ($f in 'C:\Program Files\MojitoControlCenter\MojitoControlCenter.dll',
               'C:\Program Files\MojitoControlCenter\MojitoRefreshApply.exe',
               'C:\Program Files\MojitoPen\MojitoPen.dll') {
  if (Test-Path -LiteralPath $f) {
    $i = Get-Item -LiteralPath $f
    $f + ' ' + $i.Length + ' ' + (Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLower()
  } else { $f + ' MISSING' }
}
Write-Output '---DRIVER-HASH---'
foreach ($f in 'C:\Windows\System32\drivers\mojito_touch.sys',
               'C:\Windows\System32\drivers\mojito_pen.sys',
               'C:\Windows\System32\drivers\mojito_pwr.sys',
               'C:\Windows\System32\drivers\mojito_refresh.sys',
               'C:\Windows\System32\drivers\mojito_bl.sys',
               'C:\Windows\System32\mojito_link.exe') {
  if (Test-Path -LiteralPath $f) {
    $i = Get-Item -LiteralPath $f
    $f + ' ' + $i.Length + ' ' + (Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLower()
  } else { $f + ' MISSING' }
}
$battImg = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_batt' -ErrorAction SilentlyContinue).ImagePath
$battPath = $null
if ($battImg -like '\SystemRoot\*') { $battPath = Join-Path $env:SystemRoot $battImg.Substring(12) }
elseif ($battImg -like '\??\*') { $battPath = $battImg.Substring(4) }
elseif ($battImg) { $battPath = $battImg }
if ($battPath -and (Test-Path -LiteralPath $battPath)) {
  $i = Get-Item -LiteralPath $battPath
  $i.FullName + ' ' + $i.Length + ' ' + (Get-FileHash -LiteralPath $i.FullName -Algorithm SHA256).Hash.ToLower()
} else {
  Get-ChildItem 'C:\Windows\System32\drivers\mojito_batt*.sys' -ErrorAction SilentlyContinue | ForEach-Object {
    $_.FullName + ' ' + $_.Length + ' ' + (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower()
  }
}
foreach ($id in 'ACPI\MJT3653\0','ACPI\MJTB0001\0','ACPI\MJTUC001\0','ACPI\HMRG0830\0') {
  $v = (Get-PnpDeviceProperty -InstanceId $id -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction SilentlyContinue).Data
  $inf = (Get-PnpDeviceProperty -InstanceId $id -KeyName 'DEVPKEY_Device_DriverInfPath' -ErrorAction SilentlyContinue).Data
  $id + ' ' + $v + ' ' + $inf
}
Write-Output '---BL---'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_bl\Status') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_bl\Status' |
    Select-Object Stage,PrimaryOk,SecondaryOk,PrimaryErrors,SecondaryErrors,Code,Raw,SemValid,SemAttempts,SemTimeouts |
    Format-List | Out-String | Write-Output
}
Write-Output '---PEN-I2C---'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_pen\Status') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_pen\Status' |
    Select-Object PenDriverVersion,SemValid,SemTimeouts,Polls,I2cErrors,HallNear,Docked,Present |
    Format-List | Out-String | Write-Output
}
Write-Output '---TOUCH-PEN---'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_touch\Status') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_touch\Status' |
    Select-Object Phase,ControlDeviceStatus,ControlApiVersion,CrsMode,CrsCount,FrameCount,FrameOk,FrameBad,FwRecoveryCount,WorkerSeq,PenWant,PenEnableStatus,PenScanStatus,PenArm,PenArmAck,PenFrames |
    Format-List | Out-String | Write-Output
}
Write-Output '---KEYS---'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_keys\Status') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_keys\Status' |
    Select-Object CrsMode,CrsCount,Phase,Polls,ReadFails,VhfCreateStatus,VhfStartStatus |
    Format-List | Out-String | Write-Output
}
Write-Output '---POWER---'
$fbKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power'
if (Test-Path -LiteralPath $fbKey) {
  'FastStartup HiberbootEnabled=' + (Get-ItemProperty -LiteralPath $fbKey -Name HiberbootEnabled -ErrorAction SilentlyContinue).HiberbootEnabled + ' (expected 0; see docs/WOA-进展.md 2027-01-01)'
} else { 'FastStartup key missing: ' + $fbKey }
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_pwr') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_pwr' |
    Select-Object PowerMode,AcDc,OverlayClass,Cur0,MHz0,Cur1,MHz1,Sets,SetErrors,LastStatus |
    Format-List | Out-String | Write-Output
}
Write-Output '---AUDIO-STATE-NO-TEST---'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_audio') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_audio' |
    Select-Object AudStage,AudErr,AudAmpMask |
    Format-List | Out-String | Write-Output
}
