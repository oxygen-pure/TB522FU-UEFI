# Install the v3 status/pen-timing mojito_refresh variant under the existing
# mojito_refresh service name. Do NOT use the old 137 hook driver with v3 KMD:
# it would try to patch qcom_gpu and collide with native timing.
param(
  [Parameter(Mandatory=$true)][string]$DiagSys
)
$ErrorActionPreference = 'Continue'
if (-not (Test-Path -LiteralPath $DiagSys)) { Write-Output ('MISSING ' + $DiagSys); exit 2 }
$sig = Get-AuthenticodeSignature -LiteralPath $DiagSys
Write-Output ('SIGN_DIAG=' + $sig.Status + ' signer=' + $sig.SignerCertificate.Subject)
if ($sig.Status -ne 'Valid') { Write-Output 'ERROR=bad signature on refresh diag driver'; exit 3 }
$dst = 'C:\Windows\System32\drivers\mojito_refresh.sys'
if (Test-Path -LiteralPath $dst) {
  $prev = 'C:\Windows\System32\drivers\mojito_refresh.prev.sys'
  Copy-Item -LiteralPath $dst -Destination $prev -Force -ErrorAction SilentlyContinue
  if (Test-Path -LiteralPath $prev) { Write-Output ('BACKUP=' + $prev) }
}
Stop-ScheduledTask -TaskName 'MojitoRefreshRestore' -ErrorAction SilentlyContinue
Get-Process MojitoRefreshApply -ErrorAction SilentlyContinue | ForEach-Object { Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }
Stop-Service mojito_refresh -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 500
$svcStatus = (Get-Service mojito_refresh -ErrorAction SilentlyContinue).Status
Write-Output ('SVC_BEFORE_COPY=' + $svcStatus)
try {
  Copy-Item -LiteralPath $DiagSys -Destination $dst -Force -ErrorAction Stop
  if ((Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $DiagSys -Algorithm SHA256).Hash) { throw 'hash mismatch after copy' }
  Write-Output ('COPIED=' + $dst + ' SHA256=' + (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash)
} catch {
  Write-Output ('COPY_ERROR=' + $_.Exception.Message)
  if (Test-Path -LiteralPath 'C:\Windows\System32\drivers\mojito_refresh.prev.sys') {
    Copy-Item -LiteralPath 'C:\Windows\System32\drivers\mojito_refresh.prev.sys' -Destination $dst -Force -ErrorAction SilentlyContinue
  }
  Start-Service mojito_refresh -ErrorAction SilentlyContinue
  exit 4
}
Start-Service mojito_refresh -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 500
$svc2 = Get-Service mojito_refresh -ErrorAction SilentlyContinue
Write-Output ('SVC_AFTER=' + $svc2.Status + ' START=' + $svc2.StartType)
if ($svc2.Status -eq 'Running') {
  Start-ScheduledTask -TaskName 'MojitoRefreshRestore' -ErrorAction SilentlyContinue
  Start-Sleep -Seconds 2
  $h = Get-Process MojitoRefreshApply -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($h) { Write-Output ('HELPER_RUNNING pid=' + $h.Id + ' session=' + $h.SessionId) } else { Write-Output 'HELPER_NOT_RUNNING (logon task MojitoRefreshRestore may not be registered yet)' }
  Write-Output 'REFRESH_DIAG_OK'
} else {
  Write-Output 'REFRESH_DIAG_FAILED: service not running (check pnputil/path/registry)'
  exit 5
}
