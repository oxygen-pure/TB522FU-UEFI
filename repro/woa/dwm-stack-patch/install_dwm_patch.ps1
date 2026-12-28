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
$origHash = '77b03cf28f83b95d6a98771f074f76dbf30888ce8ce0e8a4a45829485be5792b'
$patchedHash = 'e1c06362dbb3ac0e9fc9d64ffed35bcf1bf86408ea5b33bcb2da478777e0f67a'
$k = 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager'

function Get-Sha256File([string]$p) {
  return (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower()
}

New-Item -ItemType Directory -Path $backupDir -Force | Out-Null
if (-not (Test-Path -LiteralPath $backup)) {
  if ((Test-Path -LiteralPath $dst) -and ((Get-Sha256File $dst) -eq $origHash)) {
    Copy-Item -LiteralPath $dst -Destination $backup -Force
  }
}

if ($Rollback) {
  if (-not (Test-Path -LiteralPath $backup)) { throw "missing original backup $backup" }
  if ((Get-Sha256File $backup) -ne $origHash) { throw 'backup hash mismatch' }
  Copy-Item -LiteralPath $backup -Destination $working -Force
} elseif ($Auto) {
  $dstHash = Get-Sha256File $dst
  if ($dstHash -eq $patchedHash) {
    Write-Output 'already patched; nothing to do'
    if ((Test-Path -LiteralPath $side) -and (Test-Path -LiteralPath $backup) -and
        ((Get-Sha256File $backup) -eq $origHash)) {
      Remove-Item -LiteralPath $side -Force -ErrorAction SilentlyContinue
      Write-Output 'removed stale .wrpbak (original kept in ProgramData backup)'
    }
    exit 0
  }
  if ($dstHash -ne $origHash) {
    throw "unknown dwmredir.dll sha256=$dstHash (expected stock $origHash); refusing to patch"
  }
  $bytes = [IO.File]::ReadAllBytes($dst)
  if ($bytes.Length -ne 218112) { throw ('unexpected dwmredir.dll size: ' + $bytes.Length) }
  $off = 0x27A48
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
  if ((Get-Sha256File $working) -ne $patchedHash) { throw 'patched working file hash mismatch' }
  Write-Output ('generated patched working file: ' + $working)
} else {
  if ((Get-Sha256File $dst) -eq $patchedHash) {
    Write-Output 'already patched; nothing to do'
    exit 0
  }
  if (-not (Test-Path -LiteralPath $Patched)) { throw "missing patched file $Patched" }
  if ((Get-Sha256File $Patched) -ne $patchedHash) { throw 'patched file hash mismatch' }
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
if ($workingHash -ne $origHash -and $workingHash -ne $patchedHash) {
  throw 'working file hash mismatch'
}
Remove-Item -LiteralPath $side -Force -ErrorAction SilentlyContinue

# Preserve unrelated pending rename pairs; replace only our dwmredir operations.
$keep = New-Object System.Collections.Generic.List[string]
try {
  $cur = @((Get-ItemProperty -Path $k -Name PendingFileRenameOperations -ErrorAction Stop).PendingFileRenameOperations)
  for ($i = 0; $i + 1 -lt $cur.Count; $i += 2) {
    $a = [string]$cur[$i]; $b = [string]$cur[$i + 1]
    if ($a -match '(?i)dwmredir\.dll' -or $b -match '(?i)dwmredir\.dll') { continue }
    $keep.Add($a); $keep.Add($b)
  }
} catch {}
$arr = @($keep.ToArray()) + @(
  '\??\' + $dst, '\??\' + $side,
  '\??\' + $working, '\??\' + $dst
)
Set-ItemProperty -Path $k -Name PendingFileRenameOperations -Value ([string[]]$arr) -Type MultiString
Write-Output ('scheduled boot-time replace: ' + $working + ' -> ' + $dst)
Write-Output 'reboot now to apply; verify C:\Windows\System32\dwmredir.dll SHA256 and DWM startup after boot.'
