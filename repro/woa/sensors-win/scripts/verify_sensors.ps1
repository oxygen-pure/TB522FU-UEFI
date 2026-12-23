$ErrorActionPreference='Continue'
$Acc=[Windows.Devices.Sensors.Accelerometer,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$Gyro=[Windows.Devices.Sensors.Gyrometer,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$Light=[Windows.Devices.Sensors.LightSensor,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$SOS=[Windows.Devices.Sensors.SimpleOrientationSensor,Windows.Devices.Sensors,ContentType=WindowsRuntime]
$a=$Acc::GetDefault(); $g=$Gyro::GetDefault(); $l=$Light::GetDefault(); $s=$SOS::GetDefault()
"ACC_DEFAULT=$([bool]$a) GYRO_DEFAULT=$([bool]$g) LIGHT_DEFAULT=$([bool]$l) SOS_DEFAULT=$([bool]$s)"
if($a){ $r=$a.GetCurrentReading(); "ACC X=$([math]::Round($r.AccelerationX,3)) Y=$([math]::Round($r.AccelerationY,3)) Z=$([math]::Round($r.AccelerationZ,3))" }
if($g){ $r=$g.GetCurrentReading(); "GYRO X=$([math]::Round($r.AngularVelocityX,3)) Y=$([math]::Round($r.AngularVelocityY,3)) Z=$([math]::Round($r.AngularVelocityZ,3))" }
if($l){ $r=$l.GetCurrentReading(); "LIGHT Lux=$([math]::Round($r.IlluminanceInLux,2))" }
if($s){ try { "ORIENT=$($s.GetCurrentOrientation())" } catch { "ORIENT_ERR=$($_.Exception.Message)" } }
"=== devices ==="
Get-PnpDevice -Class Sensor -ErrorAction SilentlyContinue | ForEach-Object { "$($_.Status) $($_.FriendlyName) $($_.InstanceId) prob=$($_.Problem)" }
"=== diag ==="
$v=Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_sensors\Parameters'
"Reports=$($v.ReportsSubmitted) FeatureSets=$($v.FeatureSets) Als=$($v.AlsSubmits) Gyro=$($v.GyroSubmits) Accel=$($v.AccelSubmits)"
"=== battery ==="
Get-CimInstance Win32_Battery | ForEach-Object { "BatteryStatus=$($_.BatteryStatus) Est=$($_.EstimatedChargeRemaining)" }
"=== recent MAJOR events ==="
Get-WinEvent -FilterHashtable @{LogName='System'; Level=1,2; StartTime=(Get-Date).AddMinutes(-15)} -ErrorAction SilentlyContinue | Select-Object -First 5 | ForEach-Object { "$($_.TimeCreated.ToString('HH:mm:ss')) $($_.ProviderName) $($_.Id) $($_.Message.Substring(0,[Math]::Min(120,$_.Message.Length)))" }
