<#
Install or roll back the dwmredir.dll DWM LPC Port Thread stack patch.
Run from an elevated PowerShell (Administrator/SYSTEM) on device.

  # Apply directly on device (cleanroom automation): patch the stock DLL in place
  # to C:\Windows\Temp\dwmredir_new.dll, then schedule the boot-time replace.
  powershell -NoProfile -ExecutionPolicy Bypass -File install_dwm_patch.ps1 -Auto

  # Install a patched DLL generated on host by patch_dwmredir.py:
  powershell -NoProfile -ExecutionPolicy Bypass -File install_dwm_patch.ps1 -Patched C:\Windows\Temp\dwmredir_patched.dll

  # Roll back to the saved original backup:
  powershell -NoProfile -ExecutionPolicy Bypass -File install_dwm_patch.ps1 -Rollback

All operations schedule a boot-time two-step replace via PendingFileRenameOperations
and then require a reboot.  -Auto verifies the stock DLL SHA-256 first and refuses
unknown Windows Update versions.  The script never changes display brightness or
any other setting.
#>
param(
  [string]$Patched = 'C:\Windows\Temp\dwmredir_patched.dll',
  [switch]$Rollback,
  [switch]$Auto
)
$ErrorActionPreference = 'Stop'
$dst = 'C:\Windows\System32\dwmredir.dll'
$aclRef = 'C:\Windows\System32\dwmcore.dll'
$backupDir = 'C:\ProgramData\MojitoDiag\backup'
$backup = Join-Path $backupDir 'dwmredir.dll.orig'
$working = 'C:\Windows\Temp\dwmredir_new.dll'
$side = 'C:\Windows\System32\dwmredir.dll.wrpbak'
$variants = @(
  @{ Orig='77b03cf28f83b95d6a98771f074f76dbf30888ce8ce0e8a4a45829485be5792b';
     Patched='e1c06362dbb3ac0e9fc9d64ffed35bcf1bf86408ea5b33bcb2da478777e0f67a';
     Size=218112; Off=0x27A48 },
  @{ Orig='848977eaf5ead068a47a99a89adbbeeca7249422c99cb2e7b39ab95c6dac90d2';
     Patched='d651e697dc028aaa3bcce0c552483f3a9fa5c38771b624325edb323d9eacf9e6';
     Size=216576; Off=0x275F8 }
)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager'

function Get-Sha256File([string]$p) {
  return (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower()
}

New-Item -ItemType Directory -Path $backupDir -Force | Out-Null
if (-not (Test-Path -LiteralPath $backup)) {
  if (Test-Path -LiteralPath $dst) {
    $curHash = Get-Sha256File $dst
    foreach ($v in $variants) {
      if ($curHash -eq $v.Orig) { Copy-Item -LiteralPath $dst -Destination $backup -Force; break }
    }
  }
}

if ($Rollback) {
  if (-not (Test-Path -LiteralPath $backup)) { throw "missing original backup $backup" }
  $bakHash = Get-Sha256File $backup
  $ok = $false
  foreach ($v in $variants) { if ($bakHash -eq $v.Orig) { $ok = $true; break } }
  if (-not $ok) { throw 'backup hash mismatch' }
  Copy-Item -LiteralPath $backup -Destination $working -Force
} elseif ($Auto) {
  $dstHash = Get-Sha256File $dst
  $patchedVar = $null
  foreach ($v in $variants) { if ($dstHash -eq $v.Patched) { $patchedVar = $v; break } }
  if ($patchedVar) {
    Write-Output 'already patched; nothing to do'
    if ((Test-Path -LiteralPath $side) -and (Test-Path -LiteralPath $backup) -and
        ((Get-Sha256File $backup) -eq $patchedVar.Orig)) {
      Remove-Item -LiteralPath $side -Force -ErrorAction SilentlyContinue
      Write-Output 'removed stale .wrpbak (original kept in ProgramData backup)'
    }
    exit 0
  }
  $origVar = $null
  foreach ($v in $variants) { if ($dstHash -eq $v.Orig) { $origVar = $v; break } }
  if (-not $origVar) {
    throw "unknown dwmredir.dll sha256=$dstHash; refusing to patch"
  }
  $bytes = [IO.File]::ReadAllBytes($dst)
  if ($bytes.Length -ne $origVar.Size) { throw ('unexpected dwmredir.dll size: ' + $bytes.Length) }
  $off = [int]$origVar.Off
  $old = @(0x41, 0x00, 0xA0, 0xD2)   # mov x1, #0x20000
  $new = @(0x01, 0x02, 0xA0, 0xD2)   # mov x1, #0x100000
  for ($i = 0; $i -lt 4; $i++) {
    if ($bytes[$off + $i] -ne [byte]$old[$i]) {
      throw ('unexpected instruction bytes at 0x' + $off.ToString('x') + '+' + $i)
    }
  }
  for ($i = 0; $i -lt 4; $i++) { $bytes[$off + $i] = [byte]$new[$i] }
  if (Test-Path -LiteralPath $working) { Remove-Item -LiteralPath $working -Force }
  [IO.File]::WriteAllBytes($working, $bytes)
  if ((Get-Sha256File $working) -ne $origVar.Patched) { throw 'patched working file hash mismatch' }
  Write-Output ('generated patched working file: ' + $working)
} else {
  $dstHash = Get-Sha256File $dst
  foreach ($v in $variants) {
    if ($dstHash -eq $v.Patched) { Write-Output 'already patched; nothing to do'; exit 0 }
  }
  if (-not (Test-Path -LiteralPath $Patched)) { throw "missing patched file $Patched" }
  $pH = Get-Sha256File $Patched
  $ok = $false
  foreach ($v in $variants) { if ($pH -eq $v.Patched) { $ok = $true; break } }
  if (-not $ok) { throw 'patched file hash mismatch' }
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

$workingHash = Get-Sha256File $working
$knownHash = $false
foreach ($v in $variants) {
  if ($workingHash -eq $v.Orig -or $workingHash -eq $v.Patched) { $knownHash = $true; break }
}
if (-not $knownHash) { throw 'working file hash mismatch' }
Remove-Item -LiteralPath $side -Force -ErrorAction SilentlyContinue

# Queue the two-step replace via MoveFileEx(MOVEFILE_DELAY_UNTIL_REBOOT).
# Windows 11 26300 expects the *1-prefixed PendingFileRenameOperations format
# that MoveFileEx writes; a hand-built REG_MULTI_SZ value was consumed at boot
# without applying either rename. MoveFileEx also preserves unrelated pending ops.
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class MjtPendingRename {
  [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  public static extern bool MoveFileExW(string lpExistingFileName, string lpNewFileName, uint dwFlags);
}
"@
foreach ($pair in @(@($dst, $side), @($working, $dst))) {
  $srcPath = [string]$pair[0]
  $dstPath = [string]$pair[1]
  if (-not [MjtPendingRename]::MoveFileExW($srcPath, $dstPath, 0x4)) {
    throw ('MoveFileEx pending rename failed: ' + $srcPath + ' -> ' + $dstPath +
           ' err=' + [Runtime.InteropServices.Marshal]::GetLastWin32Error())
  }
}
Write-Output ('scheduled boot-time replace: ' + $working + ' -> ' + $dst)
Write-Output 'reboot now to apply; verify C:\Windows\System32\dwmredir.dll SHA256 and DWM startup after boot.'
