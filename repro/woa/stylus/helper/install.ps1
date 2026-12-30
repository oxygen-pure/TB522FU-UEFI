# Install MojitoPen (user-session pen gesture + touchfilm helper) and register its logon task.
# Usage (elevated): powershell -ExecutionPolicy Bypass -File install.ps1 -SourceDir <publish folder>
param(
    [string]$SourceDir = (Join-Path $PSScriptRoot 'out'),
    [string]$User = 'mojito'
)
$ErrorActionPreference = 'Stop'
$exeName = 'MojitoPen.exe'
$src = Join-Path $SourceDir $exeName
if (-not (Test-Path -LiteralPath $src)) { throw "missing $src" }
$dstDir = 'C:\Program Files\MojitoPen'
Get-Process MojitoPen -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
New-Item -ItemType Directory -Force -Path $dstDir | Out-Null
Copy-Item -Path (Join-Path $SourceDir '*') -Destination $dstDir -Recurse -Force

foreach ($t in @('MojitoPenTest')) {
    try { Unregister-ScheduledTask -TaskName $t -Confirm:$false -ErrorAction SilentlyContinue } catch {}
}
$act = New-ScheduledTaskAction -Execute (Join-Path $dstDir $exeName) -WorkingDirectory $dstDir
$trg = New-ScheduledTaskTrigger -AtLogOn
$trg.Delay = 'PT10S'
$prin = New-ScheduledTaskPrincipal -UserId ('MOJITO\' + $User) -LogonType Interactive -RunLevel Highest
$set = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -RestartCount 99 -RestartInterval (New-TimeSpan -Minutes 1)
Register-ScheduledTask -TaskName 'MojitoPen' -Action $act -Trigger $trg -Principal $prin -Settings $set -Force | Out-Null
Start-ScheduledTask -TaskName 'MojitoPen'
Start-Sleep -Seconds 1
$p = Get-Process MojitoPen -ErrorAction SilentlyContinue | Select-Object -First 1
if ($p) { Write-Output ("MojitoPen running pid=" + $p.Id) } else { throw 'MojitoPen did not start' }
Write-Output 'MOJITO_PEN_INSTALL_OK'
