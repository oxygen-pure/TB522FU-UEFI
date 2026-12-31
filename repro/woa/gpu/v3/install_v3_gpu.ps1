# Import and install a signed v3 qcom_gpu package on the running device.
# Usage (Windows PowerShell as admin / over MojitoLink):
#   powershell -NoProfile -ExecutionPolicy Bypass -File install_v3_gpu.ps1 -PkgDir C:\Windows\Temp\gpu_v3\pkg_gpu
# Never reboots automatically. A 3010 result means: restart normally, then run
# verify_v3_gpu.ps1. Keep the previous driver package for rollback.
param(
  [Parameter(Mandatory=$true)][string]$PkgDir
)
$ErrorActionPreference = 'Continue'
$inf = Join-Path $PkgDir 'qcom_gpu.inf'
$sys = Join-Path $PkgDir 'qcom_gpu.sys'
$cat = Join-Path $PkgDir 'qcom_gpu.cat'
foreach ($p in @($inf,$sys,$cat)) {
  if (-not (Test-Path -LiteralPath $p)) { Write-Output ('MISSING ' + $p); exit 2 }
}
$sigSys = Get-AuthenticodeSignature -LiteralPath $sys
$sigCat = Get-AuthenticodeSignature -LiteralPath $cat
Write-Output ('SIGN_SYS=' + $sigSys.Status)
Write-Output ('SIGN_CAT=' + $sigCat.Status + ' signer=' + $sigCat.SignerCertificate.Subject)
if ($sigSys.Status -ne 'Valid' -or $sigCat.Status -ne 'Valid') {
  Write-Output 'ERROR=invalid Authenticode status; fix catalog/signature before installing'
  exit 3
}
Write-Output ('INF_SHA256=' + (Get-FileHash -LiteralPath $inf -Algorithm SHA256).Hash)
Write-Output ('SYS_SHA256=' + (Get-FileHash -LiteralPath $sys -Algorithm SHA256).Hash)
$os = Get-CimInstance Win32_OperatingSystem
$sinceMinutes = ((Get-Date) - $os.LastBootUpTime).TotalMinutes
if ($sinceMinutes -lt 10) {
  Write-Output 'WARN=freshly booted (<10 min); wait for PnP to settle before swapping the GPU driver'
}
$out = & pnputil.exe /add-driver $inf /install 2>&1
$out | ForEach-Object { Write-Output ('PNPUTIL ' + ($_ -replace '[^\x20-\x7E]','?')) }
$rc = $LASTEXITCODE
Write-Output ('PNPUTIL_RC=' + $rc)
Start-Sleep -Seconds 2
$dev = Get-PnpDevice -InstanceId 'ACPI\HMRG0830\0' -ErrorAction SilentlyContinue
if ($dev) { Write-Output ('PNP=' + $dev.Status + ' PROBLEM=' + $dev.Problem) }
$infPath = (Get-PnpDeviceProperty -InstanceId 'ACPI\HMRG0830\0' -KeyName 'DEVPKEY_Device_DriverInfPath' -ErrorAction SilentlyContinue).Data
Write-Output ('ACTIVE_INF=' + $infPath)
$svc = Get-Service qcom_gpu -ErrorAction SilentlyContinue
if ($svc) { Write-Output ('SVC=' + $svc.Status) }
if ($rc -eq 3010) {
  Write-Output 'REBOOT_REQUIRED=1 (restart normally, then run verify_v3_gpu.ps1)'
} elseif ($rc -eq 0) {
  Write-Output 'INSTALL_RC=0 (check PNP/SVC above; if CREATED/IMPORTED a new oemNN package and it is not active yet, restart normally)'
} else {
  Write-Output ('INSTALL_FAILED_RC=' + $rc)
}
Write-Output 'NOTE=If the new package fails PnP (Code 31 CM_PROB_FAILED_ADD) after reboot, boot is on basic display; remove the new oemNN package with: pnputil /delete-driver oemNN.inf /uninstall /force , then reinstall/restore the previous package.'
