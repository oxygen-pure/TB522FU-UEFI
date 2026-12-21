# Verification summary for the cleanroom 26300 Windows image.
# Does not play audio or otherwise change device state.
Write-Output '---DEVICES---'
Get-PnpDevice -PresentOnly | Where-Object {
  $_.InstanceId -match 'HMRI8750|HMRW7861|HMRG0830|HMRB7861|MJTB0001|MJTUC001|MJT4B59|MJT3653|Mojito|ROOT\\MEDIA|ROOT\\CAMERA'
} | ForEach-Object {
  $_.Status + ' | ' + $_.Class + ' | ' + $_.FriendlyName + ' | ' + $_.InstanceId + ' | ' + $_.Problem
}
Write-Output '---BAD---'
Get-PnpDevice -PresentOnly | Where-Object { $_.Status -ne 'OK' } | ForEach-Object {
  $_.Status + ' | ' + $_.Class + ' | ' + $_.InstanceId + ' | ' + $_.Problem
}
Write-Output '---SERVICES---'
Get-Service qcom_smmu,qcom_wlan,qcom_gpu,mojito_bl,mojito_pwr,mojito_refresh,mojito_batt,mojito_ucsi,mojito_audio,mojito_cam,nxbt,mojito_keys,mojito_touch,WlanSvc -ErrorAction SilentlyContinue |
  ForEach-Object { $_.Name + ' ' + $_.Status + ' ' + $_.StartType }
Write-Output '---VIDEO---'
Get-CimInstance Win32_VideoController | ForEach-Object {
  $_.Name + ' | ' + $_.Status + ' | ' + $_.DriverVersion + ' | ' + $_.VideoModeDescription + ' | ' + $_.CurrentRefreshRate
}
Write-Output '---DWM---'
Get-Process dwm,explorer -ErrorAction SilentlyContinue | ForEach-Object { $_.Name + ' ' + $_.Id + ' S' + $_.SessionId }
Write-Output '---BATTERY---'
Get-CimInstance Win32_Battery | ForEach-Object {
  $_.Name + ' | status=' + $_.BatteryStatus + ' | ' + $_.EstimatedChargeRemaining + '% | ' + $_.DesignVoltage + 'mV'
}
Write-Output '---BT---'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters' |
    Select-Object Phase,PatchSegs,NvmSegs,ChildD0,Writes,Reads,EvtDelivered,Dropped,Overruns,Stray |
    Format-List | Out-String | Write-Output
}
Write-Output '---BL---'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_bl\Status') {
  Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_bl\Status' |
    Select-Object Stage,PrimaryOk,SecondaryOk,PrimaryErrors,SecondaryErrors,Code,Raw |
    Format-List | Out-String | Write-Output
}
Write-Output '---POWER---'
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
