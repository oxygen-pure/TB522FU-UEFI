# Install the WinUI 3 Mojito Control Center app and replace the old MojitoLink icon.
# Usage (elevated): powershell -ExecutionPolicy Bypass -File install.ps1 -SourceDir <publish folder>
param(
    [string]$SourceDir = (Join-Path $PSScriptRoot 'out'),
    [string]$User = 'mojito'
)
$ErrorActionPreference = 'Stop'
$exeName = 'MojitoControlCenter.exe'
$src = Join-Path $SourceDir $exeName
if (-not (Test-Path -LiteralPath $src)) { throw "missing $src" }
$dstDir = 'C:\Program Files\MojitoControlCenter'
Get-Process MojitoControlCenter,MojitoRefreshApply -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
New-Item -ItemType Directory -Force -Path $dstDir | Out-Null
Copy-Item -Path (Join-Path $SourceDir '*') -Destination $dstDir -Recurse -Force

# Remove the old transitional Win32 apps and per-feature shortcuts/tasks.
Remove-Item -LiteralPath 'C:\Program Files\MojitoLink' -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath 'C:\Program Files\Mojito Refresh' -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath 'C:\ProgramData\MojitoChargeLimit' -Recurse -Force -ErrorAction SilentlyContinue
foreach ($t in @('MojitoRefreshDriver', 'MojitoChargeLimitUI')) {
    try { Unregister-ScheduledTask -TaskName $t -Confirm:$false -ErrorAction SilentlyContinue } catch {}
}
foreach ($f in @('C:\Windows\Temp\mojito_rate_ui.log')) {
    Remove-Item -LiteralPath $f -Force -ErrorAction SilentlyContinue
}
try { Get-Process -Name 'Mojito Refresh' -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } catch {}

$ws = New-Object -ComObject WScript.Shell
$desktopUser = "C:\Users\$User\Desktop"
$shortcutPaths = @(
    'C:\Users\Public\Desktop',
    'C:\ProgramData\Microsoft\Windows\Start Menu\Programs'
)
$cleanupPaths = @(
    'C:\Users\Public\Desktop',
    'C:\ProgramData\Microsoft\Windows\Start Menu\Programs',
    'C:\ProgramData\Microsoft\Windows\Start Menu\Programs\Startup',
    $desktopUser,
    "C:\Users\$User\AppData\Roaming\Microsoft\Windows\Start Menu\Programs\Startup"
)
foreach ($p in $cleanupPaths) {
    if (-not (Test-Path -LiteralPath $p)) { continue }
    Get-ChildItem -LiteralPath $p -Filter 'Mojito*.lnk' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem -LiteralPath $p -Filter '充电阈值.lnk' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem -LiteralPath $p -Filter 'Mojito Refresh.exe' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
}
foreach ($p in $shortcutPaths) {
    if (-not (Test-Path -LiteralPath $p)) { continue }
    $lnkPath = Join-Path $p 'Mojito 控制中心.lnk'
    $lnk = $ws.CreateShortcut($lnkPath)
    $lnk.TargetPath = Join-Path $dstDir $exeName
    $lnk.WorkingDirectory = $dstDir
    $lnk.IconLocation = (Join-Path $dstDir $exeName) + ',0'
    $lnk.Description = 'Mojito 控制中心'
    $lnk.Save()
    Write-Output ('shortcut ' + $lnkPath)
}
& sc.exe config MojitoLink start= auto | Out-Null
& sc.exe failure MojitoLink reset= 86400 actions= restart/3000/restart/5000/restart/10000 | Out-Null
& sc.exe config mojito_refresh start= auto | Out-Null
try { Start-Service -Name mojito_refresh -ErrorAction SilentlyContinue } catch {}
$refreshSvc = Get-Service -Name mojito_refresh -ErrorAction SilentlyContinue
if ($refreshSvc) { Write-Output ('mojito_refresh ' + $refreshSvc.Status + ' ' + $refreshSvc.StartType) }

# Apply the remembered hardware refresh rate shortly after logon and keep
# battery dynamic refresh running in the user session (GetLastInputInfo).
$helper = Join-Path $dstDir 'MojitoRefreshApply.exe'
$ccKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\MojitoControlCenter\Parameters'
if (-not (Test-Path -LiteralPath $ccKey)) { New-Item -Path $ccKey -Force | Out-Null }
if (-not (Get-ItemProperty -Path $ccKey -Name 'RefreshRate' -ErrorAction SilentlyContinue)) {
    New-ItemProperty -Path $ccKey -Name 'RefreshRate' -Value 144 -PropertyType DWord -Force | Out-Null
}
foreach ($kv in @(@('DynamicRefresh',1), @('BatteryIdleRate',60), @('BatteryActiveRate',120), @('BatteryIdleMs',8000), @('PenPriority',1))) {
    if (-not (Get-ItemProperty -Path $ccKey -Name $kv[0] -ErrorAction SilentlyContinue)) {
        New-ItemProperty -Path $ccKey -Name $kv[0] -Value $kv[1] -PropertyType DWord -Force | Out-Null
    }
}
if (-not (Get-ItemProperty -Path $ccKey -Name 'BaseRefreshRate' -ErrorAction SilentlyContinue)) {
    $rr = (Get-ItemProperty -Path $ccKey -Name 'RefreshRate' -ErrorAction SilentlyContinue).RefreshRate
    if ($rr -notin @(30,60,90,120,144)) { $rr = 144 }
    New-ItemProperty -Path $ccKey -Name 'BaseRefreshRate' -Value $rr -PropertyType DWord -Force | Out-Null
}
if (Test-Path -LiteralPath $helper) {
    $act = New-ScheduledTaskAction -Execute $helper -WorkingDirectory $dstDir
    $trg = New-ScheduledTaskTrigger -AtLogOn
    $trg.Delay = 'PT20S'
    $prin = New-ScheduledTaskPrincipal -UserId ('MOJITO\' + $User) -LogonType Interactive -RunLevel Highest
    $set = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -RestartCount 99 -RestartInterval (New-TimeSpan -Minutes 1)
    Register-ScheduledTask -TaskName 'MojitoRefreshRestore' -Action $act -Trigger $trg -Principal $prin -Settings $set -Force | Out-Null
    try { Start-ScheduledTask -TaskName 'MojitoRefreshRestore' -ErrorAction Stop } catch { Write-Output ('WARN start MojitoRefreshRestore: ' + $_.Exception.Message) }
    Write-Output 'task MojitoRefreshRestore (logon +20s, dynamic refresh + pen priority)'
} else {
    Write-Output ('WARN: missing ' + $helper + '; skipping MojitoRefreshRestore task')
}

# Optional MojitoPen helper: publish it into <SourceDir>\MojitoPen (or alongside
# this script) and it will be registered as the logon task that reads touchfilm
# gestures, enables FE41 and starts the mojito_pen kernel service.
$penDir = Join-Path $SourceDir 'MojitoPen'
if (-not (Test-Path -LiteralPath (Join-Path $penDir 'MojitoPen.exe'))) { $penDir = $SourceDir }
$penExe = Join-Path $penDir 'MojitoPen.exe'
if (Test-Path -LiteralPath $penExe) {
    $penDst = 'C:\Program Files\MojitoPen'
    Get-Process MojitoPen -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 500
    New-Item -ItemType Directory -Force -Path $penDst | Out-Null
    Copy-Item -Path (Join-Path $penDir '*') -Destination $penDst -Recurse -Force
    try { Unregister-ScheduledTask -TaskName 'MojitoPenTest' -Confirm:$false -ErrorAction SilentlyContinue } catch {}
    $penAct = New-ScheduledTaskAction -Execute (Join-Path $penDst 'MojitoPen.exe') -WorkingDirectory $penDst
    $penTrg = New-ScheduledTaskTrigger -AtLogOn
    $penTrg.Delay = 'PT10S'
    $penPrin = New-ScheduledTaskPrincipal -UserId ('MOJITO\' + $User) -LogonType Interactive -RunLevel Highest
    $penSet = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -RestartCount 99 -RestartInterval (New-TimeSpan -Minutes 1)
    Register-ScheduledTask -TaskName 'MojitoPen' -Action $penAct -Trigger $penTrg -Principal $penPrin -Settings $penSet -Force | Out-Null
    Start-ScheduledTask -TaskName 'MojitoPen'
    Write-Output 'task MojitoPen (logon +10s, stylus helper)'
} else {
    Write-Output 'WARN: MojitoPen.exe not present; skipping stylus helper install'
}

Write-Output 'CONTROL_CENTER_INSTALL_OK'
