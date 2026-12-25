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

# Remove the old transitional single-shortcut Win32 app.
Remove-Item -LiteralPath 'C:\Program Files\MojitoLink' -Recurse -Force -ErrorAction SilentlyContinue

$ws = New-Object -ComObject WScript.Shell
$desktopUser = "C:\Users\$User\Desktop"
$paths = @(
    'C:\Users\Public\Desktop',
    $desktopUser,
    'C:\ProgramData\Microsoft\Windows\Start Menu\Programs'
)
foreach ($p in $paths) {
    if (-not (Test-Path -LiteralPath $p)) { continue }
    Get-ChildItem -LiteralPath $p -Filter 'MojitoLink*.lnk' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem -LiteralPath $p -Filter '充电阈值.lnk' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem -LiteralPath $p -Filter 'Mojito Refresh.exe' -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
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
Write-Output 'CONTROL_CENTER_INSTALL_OK'
