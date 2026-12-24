# Install the MojitoLink manual reconnect shortcut.
# The shortcut writes C:\ProgramData\MojitoLink\force_function.flag; the
# MojitoLink service consumes it, forces USB function mode and restarts URS,
# then resumes its normal dynamic host/function logic.
$ErrorActionPreference = 'Stop'
$dir = 'C:\ProgramData\MojitoLink'
New-Item -ItemType Directory -Force -Path $dir | Out-Null

$connect = @'
$ErrorActionPreference = 'SilentlyContinue'
$dir = 'C:\ProgramData\MojitoLink'
$flag = Join-Path $dir 'force_function.flag'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Set-Content -LiteralPath $flag -Value (Get-Date -Format o) -Encoding ASCII
try {
  $ws = New-Object -ComObject WScript.Shell
  $ws.Popup('MojitoLink: USB reconnect requested', 2, 'MojitoLink', 64) | Out-Null
} catch {}
'@
Set-Content -LiteralPath (Join-Path $dir 'connect_pc.ps1') -Value $connect -Encoding ASCII

# Let the normal desktop user drop the flag file; the payload script is
# inherited by the directory ACL.
& icacls.exe $dir /grant '*S-1-5-32-545:(OI)(CI)M' /Q | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Output ('WARN icacls rc=' + $LASTEXITCODE) }

$ws = New-Object -ComObject WScript.Shell
$target = 'C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe'
$psArgs = '-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "C:\ProgramData\MojitoLink\connect_pc.ps1"'
$name = 'MojitoLink ' + [char]0x8FDE + [char]0x63A5 + [char]0x7535 + [char]0x8111 + '.lnk'
$paths = @(
  ('C:\Users\Public\Desktop\' + $name),
  ('C:\ProgramData\Microsoft\Windows\Start Menu\Programs\' + $name)
)
if (Test-Path -LiteralPath 'C:\Users\mojito\Desktop') {
  $paths += ('C:\Users\mojito\Desktop\' + $name)
}
foreach ($p in $paths) {
  $parent = Split-Path -Parent $p
  if (-not (Test-Path -LiteralPath $parent)) { New-Item -ItemType Directory -Force -Path $parent | Out-Null }
  $lnk = $ws.CreateShortcut($p)
  $lnk.TargetPath = $target
  $lnk.Arguments = $psArgs
  $lnk.WorkingDirectory = $dir
  $lnk.IconLocation = 'imageres.dll,109'
  $lnk.Description = 'MojitoLink manual USB reconnect'
  $lnk.Save()
  Write-Output ('shortcut ' + $p)
}

# Keep the service alive across transient URS failures and start it at boot.
& sc.exe config MojitoLink start= auto | Out-Null
& sc.exe failure MojitoLink reset= 86400 actions= restart/3000/restart/5000/restart/10000 | Out-Null
Write-Output 'MANUAL_SWITCH_OK'
