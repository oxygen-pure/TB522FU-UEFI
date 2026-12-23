$ErrorActionPreference='Continue'
$log='C:\Windows\Temp\mjtsensors\install.log'
$out=@()
$out += ("== " + (Get-Date -Format o))
if (-not (Test-Path 'C:\Windows\Temp\devcon.exe')) {
  $out += 'devcon missing'
} else {
  $out += (cmd /c "C:\Windows\Temp\devcon.exe install C:\Windows\Temp\mjtsensors\mojito_sensors.inf Root\MojitoSensors" 2>&1 | Out-String)
}
Start-Sleep -Seconds 2
$out += '--- pnp ---'
Get-PnpDevice | Where-Object { $_.InstanceId -match 'MojitoSensors|HID_DEVICE_UP:0020' -or $_.FriendlyName -match 'HID .*Sensor' } | ForEach-Object {
  $out += "$($_.Status) | $($_.Class) | $($_.FriendlyName) | $($_.InstanceId) | prob=$($_.Problem)"
}
$out += '--- service ---'
$out += (cmd /c "sc qc mojito_sensors" 2>&1 | Out-String)
$out += (cmd /c "sc query mojito_sensors" 2>&1 | Out-String)
$out += '--- registry ---'
$p='HKLM:\SYSTEM\CurrentControlSet\Services\mojito_sensors\Parameters'
if (Test-Path $p) {
  Get-ItemProperty $p | ForEach-Object {
    foreach ($prop in $_.PSObject.Properties) {
      if ($prop.Name -notmatch '^PS') {
        if ($prop.Value -is [byte[]]) { $out += "$($prop.Name)=" + (($prop.Value | ForEach-Object { $_.ToString('x2') }) -join '') }
        else { $out += "$($prop.Name)=$($prop.Value)" }
      }
    }
  }
} else { $out += 'no parameters key' }
$out -join "`n" | Out-File $log -Encoding UTF8
$out -join "`n"
