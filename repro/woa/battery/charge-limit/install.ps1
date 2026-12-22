#Requires -RunAsAdministrator
<#
Install the Mojito charge-limit UI (MojitoChargeLimit.ps1 / .vbs).
Run from an elevated PowerShell in this folder:
  powershell -NoProfile -ExecutionPolicy Bypass -File .\install.ps1
Optional: -User <name> to target another local user profile (default: current user).
Creates C:\ProgramData\MojitoChargeLimit, the hidden scheduled task
MojitoChargeLimitUI (Interactive, Highest) and the "充电阈值" desktop/Start-menu
shortcuts. The task avoids a UAC prompt and console window when launching the UI.
#>
param([string]$User = $env:USERNAME)
$ErrorActionPreference = 'Stop'
$src = $PSScriptRoot
$dst = Join-Path $env:ProgramData 'MojitoChargeLimit'
New-Item -ItemType Directory -Force -Path $dst | Out-Null
Copy-Item (Join-Path $src 'MojitoChargeLimit.ps1') (Join-Path $dst 'MojitoChargeLimit.ps1') -Force
Copy-Item (Join-Path $src 'MojitoChargeLimit.vbs') (Join-Path $dst 'MojitoChargeLimit.vbs') -Force
icacls $dst /grant '*S-1-5-32-545:(OI)(CI)(RX)' /T /C | Out-Null

$fullUser = if ($User -match '\\') { $User } else { "$env:COMPUTERNAME\$User" }
$shortUser = ($fullUser -split '\\')[-1]
$ps1 = Join-Path $dst 'MojitoChargeLimit.ps1'
$vbs = Join-Path $dst 'MojitoChargeLimit.vbs'
$taskName = 'MojitoChargeLimitUI'
$action = New-ScheduledTaskAction -Execute 'powershell.exe' `
  -Argument ('-WindowStyle Hidden -NoProfile -ExecutionPolicy Bypass -File "' + $ps1 + '"')
$principal = New-ScheduledTaskPrincipal -UserId $fullUser -LogonType Interactive -RunLevel Highest
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
  -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -Force | Out-Null

$desktop = "C:\Users\$shortUser\Desktop"
if (-not (Test-Path -LiteralPath $desktop)) { $desktop = [Environment]::GetFolderPath('Desktop') }
$commonPrograms = [Environment]::GetFolderPath('CommonPrograms')
$shell = New-Object -ComObject WScript.Shell
foreach ($dir in @($desktop, $commonPrograms)) {
    $lnk = Join-Path $dir '充电阈值.lnk'
    $s = $shell.CreateShortcut($lnk)
    $s.TargetPath = Join-Path $env:WINDIR 'System32\wscript.exe'
    $s.Arguments = '"' + $vbs + '"'
    $s.WorkingDirectory = $dst
    $s.Description = 'Mojito 充电阈值'
    $s.IconLocation = (Join-Path $env:WINDIR 'System32\powercpl.dll') + ',0'
    $s.Save()
    Write-Host "shortcut: $lnk"
}
Write-Host "installed: $dst (task $taskName, user $fullUser)"
