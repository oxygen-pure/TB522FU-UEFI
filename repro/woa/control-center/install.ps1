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
Get-Process MojitoControlCenter -ErrorAction SilentlyContinue | Stop-Process -Force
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

# Restore the remembered hardware refresh rate shortly after every boot.
$helper = Join-Path $dstDir 'MojitoRefreshApply.exe'
if (Test-Path -LiteralPath $helper) {
    $act = New-ScheduledTaskAction -Execute $helper
    $trg = New-ScheduledTaskTrigger -AtStartup
    $trg.Delay = 'PT20S'
    $prin = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    $set = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit (New-TimeSpan -Minutes 1) -MultipleInstances IgnoreNew
    Register-ScheduledTask -TaskName 'MojitoRefreshRestore' -Action $act -Trigger $trg -Principal $prin -Settings $set -Force | Out-Null
    Write-Output 'task MojitoRefreshRestore (startup +20s)'
} else {
    Write-Output ('WARN: missing ' + $helper + '; skipping MojitoRefreshRestore task')
}

Write-Output 'CONTROL_CENTER_INSTALL_OK'
