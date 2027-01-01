$ErrorActionPreference='Continue'
$src='C:\Windows\Temp\mojito_sensors_live.exe'
if (-not (Test-Path -LiteralPath $src)) { $src='C:\Windows\Temp\deploy\sensors\mojito_sensors_live.exe' }
if (-not (Test-Path -LiteralPath $src)) { Write-Output ('ERROR: missing ' + $src); exit 1 }
$dst='C:\Windows\System32\mojito_sensors_live.exe'
cmd /c "taskkill /f /im mojito_sensors_live.exe >nul 2>&1"
Copy-Item $src $dst -Force
$action=New-ScheduledTaskAction -Execute $dst
$trigger=New-ScheduledTaskTrigger -AtStartup
$trigger.Delay='PT15S'
$principal=New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
$settings=New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -RestartCount 99 -RestartInterval (New-TimeSpan -Minutes 1)
Register-ScheduledTask -TaskName 'MojitoSensorsLive' -Action $action -Trigger $trigger -Principal $principal -Settings $settings -Description 'TB522FU SSC sensor client' -Force | Out-Null
Start-ScheduledTask -TaskName 'MojitoSensorsLive'
Start-Sleep -Seconds 3
Get-ScheduledTask -TaskName 'MojitoSensorsLive' | ForEach-Object { "STATE=$($_.State)" }
Get-Process mojito_sensors_live -ErrorAction SilentlyContinue | ForEach-Object { "PID=$($_.Id) START=$($_.StartTime)" }
