$ErrorActionPreference='SilentlyContinue'
$root='C:\ProgramData\MojitoDiag\wifi'
New-Item -ItemType Directory -Force -Path $root | Out-Null
$log=Join-Path $root 'watch.log'
function Write-Log([string]$s){
  $line=(Get-Date).ToString('yyyy-MM-dd HH:mm:ss')+' '+$s
  Add-Content -Path $log -Value $line -Encoding UTF8
}
function Capture-Wifi([string]$reason){
  $ts=Get-Date -Format 'yyyyMMdd-HHmmss'
  $dir=Join-Path $root $ts
  New-Item -ItemType Directory -Force -Path $dir | Out-Null
  "time=$((Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))`r`nreason=$reason`r`nboot=$((Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToString('yyyy-MM-dd HH:mm:ss'))" | Set-Content -Path (Join-Path $dir 'reason.txt') -Encoding UTF8
  & wevtutil epl 'Microsoft-Windows-WLAN-AutoConfig/Operational' (Join-Path $dir 'wlan_autoconfig.evtx') 2>$null
  & wevtutil epl 'Microsoft-Windows-NDIS/Operational' (Join-Path $dir 'ndis.evtx') 2>$null
  $since=(Get-Date).AddMinutes(-30)
  Get-WinEvent -FilterHashtable @{LogName='System'; StartTime=$since} -ErrorAction SilentlyContinue | ForEach-Object {
    $m=($_.Message -replace "`r?`n",' '); if($m.Length -gt 300){$m=$m.Substring(0,300)}
    "$($_.TimeCreated.ToString('HH:mm:ss')) $($_.ProviderName) id=$($_.Id) [$($_.LevelDisplayName)] $m"
  } | Set-Content -Path (Join-Path $dir 'system_recent.txt') -Encoding UTF8
  & netsh wlan show interfaces 2>&1 | Set-Content -Path (Join-Path $dir 'wlan_interfaces.txt') -Encoding UTF8
  & netsh wlan show networks mode=bssid 2>&1 | Set-Content -Path (Join-Path $dir 'wlan_networks.txt') -Encoding UTF8
  & netsh wlan show drivers 2>&1 | Set-Content -Path (Join-Path $dir 'wlan_drivers.txt') -Encoding UTF8
  & netsh wlan show wlanreport 2>&1 | Out-Null
  $rp='C:\ProgramData\Microsoft\Windows\WlanReport\wlan-report-latest.html'
  if(Test-Path -LiteralPath $rp){ Copy-Item -LiteralPath $rp -Destination (Join-Path $dir 'wlan-report.html') -Force }
  Get-NetAdapter -IncludeHidden -ErrorAction SilentlyContinue | ForEach-Object { "$($_.ifIndex)|$($_.Name)|$($_.InterfaceDescription)|Status=$($_.Status)|Admin=$($_.AdminStatus)|Media=$($_.MediaConnectionState)|MAC=$($_.MacAddress)|Speed=$($_.LinkSpeed)" } | Set-Content -Path (Join-Path $dir 'adapters.txt') -Encoding UTF8
  Get-NetAdapterStatistics -Name 'WLAN','WLAN 4' -ErrorAction SilentlyContinue | ForEach-Object { "$($_.Name) rx=$($_.ReceivedBytes) tx=$($_.SentBytes) rxErr=$($_.ReceivedPacketErrors) outErr=$($_.OutboundPacketErrors)" } | Set-Content -Path (Join-Path $dir 'stats.txt') -Encoding UTF8
  Get-PnpDevice -Class Net -ErrorAction SilentlyContinue | ForEach-Object { "$($_.Status) $($_.ProblemCode) $($_.Name) [$($_.InstanceId)]" } | Set-Content -Path (Join-Path $dir 'pnp_net.txt') -Encoding UTF8
  foreach($k in 'DEVPKEY_Device_DriverVersion','DEVPKEY_Device_DriverInfPath','DEVPKEY_Device_DriverDate'){
    $p=Get-PnpDeviceProperty -InstanceId 'ACPI\HMRW7861\0' -KeyName $k -ErrorAction SilentlyContinue
    "$k=$($p.Data)" | Add-Content -Path (Join-Path $dir 'pnp_net.txt') -Encoding UTF8
  }
  $ck='HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0001'
  $kv=Get-ItemProperty $ck -ErrorAction SilentlyContinue
  if($kv){ "ResetRecoveryHistory=$($kv.ResetRecoveryHistory -join ' ')" | Set-Content -Path (Join-Path $dir 'class_key.txt') -Encoding UTF8 }
  Get-ChildItem -LiteralPath $root -Directory | Where-Object { $_.Name -match '^\d{8}-\d{6}$' } | Sort-Object Name -Descending | Select-Object -Skip 5 | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
  Write-Log "CAPTURE $ts $reason"
}
Write-Log 'WATCH_START'
$prev='Unknown'
while($true){
  $a=Get-NetAdapter -Name 'WLAN' -ErrorAction SilentlyContinue
  $st=if($a){$a.Status}else{'Missing'}
  if($prev -eq 'Unknown'){ $prev=$st; Write-Log "INIT state=$st" }
  elseif($st -ne $prev){
    $old=$prev; $prev=$st
    Write-Log "TRANSITION $old -> $st"
    if($old -eq 'Up' -and $st -ne 'Up'){
      Start-Sleep -Seconds 35
      Capture-Wifi "WLAN transition $old -> $st"
    }
  }
  Start-Sleep -Seconds 5
}
