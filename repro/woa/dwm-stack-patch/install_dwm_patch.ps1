<#
Install or roll back the dwmredir.dll DWM LPC Port Thread stack patch.
Run from an elevated PowerShell (Administrator/SYSTEM) on device.

  # Install (patched file generated on host by patch_dwmredir.py):
  powershell -NoProfile -ExecutionPolicy Bypass -File install_dwm_patch.ps1 -Patched C:\Windows\Temp\dwmredir_patched.dll

  # Roll back to the saved original backup:
  powershell -NoProfile -ExecutionPolicy Bypass -File install_dwm_patch.ps1 -Rollback

Both operations schedule a boot-time two-step replace via PendingFileRenameOperations
and then require a reboot.  The script never changes display brightness or any other setting.
#>
param(
  [string]$Patched = 'C:\Windows\Temp\dwmredir_patched.dll',
  [switch]$Rollback
)
$ErrorActionPreference = 'Stop'
$dst = 'C:\Windows\System32\dwmredir.dll'
$aclRef = 'C:\Windows\System32\dwmcore.dll'
$backupDir = 'C:\ProgramData\MojitoDiag\backup'
$backup = Join-Path $backupDir 'dwmredir.dll.orig'
$working = 'C:\Windows\Temp\dwmredir_new.dll'
$side = 'C:\Windows\System32\dwmredir.dll.wrpbak'
$origHash = '77b03cf28f83b95d6a98771f074f76dbf30888ce8ce0e8a4a45829485be5792b'
$patchedHash = 'e1c06362dbb3ac0e9fc9d64ffed35bcf1bf86408ea5b33bcb2da478777e0f67a'
$k = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager'

New-Item -ItemType Directory -Path $backupDir -Force | Out-Null
if (-not (Test-Path -LiteralPath $backup)) {
  if ((Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash.ToLower() -eq $origHash) {
    Copy-Item -LiteralPath $dst -Destination $backup -Force
  }
}

if ($Rollback) {
  if (-not (Test-Path -LiteralPath $backup)) { throw "missing original backup $backup" }
  if ((Get-FileHash -LiteralPath $backup -Algorithm SHA256).Hash.ToLower() -ne $origHash) { throw 'backup hash mismatch' }
  Copy-Item -LiteralPath $backup -Destination $working -Force
} else {
  if ((Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash.ToLower() -eq $patchedHash) {
    Write-Output 'already patched; nothing to do'
    exit 0
  }
  if (-not (Test-Path -LiteralPath $Patched)) { throw "missing patched file $Patched" }
  if ((Get-FileHash -LiteralPath $Patched -Algorithm SHA256).Hash.ToLower() -ne $patchedHash) { throw 'patched file hash mismatch' }
  Copy-Item -LiteralPath $Patched -Destination $working -Force
}

# The boot-time Session Manager runs as SYSTEM.  Copy the protected system-file ACL
# (so DWM/Users/All Application Packages can read it) and grant SYSTEM full control
# so SMSS can perform the pending rename.  Missing read ACEs previously caused
# dwm.exe STATUS_ACCESS_DENIED (0xc0000022) and a black screen.
$acl = Get-Acl -LiteralPath $aclRef
Set-Acl -LiteralPath $working -AclObject $acl
& takeown.exe /f $working /a | Out-Null
& takeown.exe /f $dst /a | Out-Null
foreach ($f in @($working, $dst)) {
  & icacls.exe $f /grant '*S-1-5-18:(F)' /C | Out-Null
  if ($LASTEXITCODE -ne 0) { throw "icacls grant failed for $f" }
}
# Verify final working file is readable by normal logon users (inherited/ACL check)
& icacls.exe $working | Out-Host

if ((Get-FileHash -LiteralPath $working -Algorithm SHA256).Hash.ToLower() -ne $origHash -and
    (Get-FileHash -LiteralPath $working -Algorithm SHA256).Hash.ToLower() -ne $patchedHash) {
  throw 'working file hash mismatch'
}
Remove-Item -LiteralPath $side -Force -ErrorAction SilentlyContinue
$arr = @(
  '\??\' + $dst, '\??\' + $side,
  '\??\' + $working, '\??\' + $dst
)
Set-ItemProperty -Path $k -Name PendingFileRenameOperations -Value ([string[]]$arr) -Type MultiString
Write-Output ('scheduled boot-time replace: ' + $working + ' -> ' + $dst)
Write-Output 'reboot now to apply; verify C:\Windows\System32\dwmredir.dll SHA256 and DWM startup after boot.'
