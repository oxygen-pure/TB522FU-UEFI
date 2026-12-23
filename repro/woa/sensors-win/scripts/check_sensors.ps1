$ErrorActionPreference='Continue'
"=== live ==="
Get-Process mojito_sensors_live,QcomSensors -ErrorAction SilentlyContinue | ForEach-Object { "$($_.Name) pid=$($_.Id) session=$($_.SessionId) cpu=$($_.CPU)" }
"=== records ==="
cmd /c C:\Windows\Temp\readrec.exe | Out-Null
Get-Content C:\Windows\Temp\readrec.log
Start-Sleep -Seconds 2
cmd /c C:\Windows\Temp\readrec.exe | Out-Null
Get-Content C:\Windows\Temp\readrec.log
"=== log ==="
Get-Content C:\Windows\Temp\mojito_sensors.log -ErrorAction SilentlyContinue | Select-Object -First 40
"=== battery ==="
Get-CimInstance Win32_Battery -ErrorAction SilentlyContinue | ForEach-Object { "BatteryStatus=$($_.BatteryStatus) EstCharge=$($_.EstimatedChargeRemaining)" }
