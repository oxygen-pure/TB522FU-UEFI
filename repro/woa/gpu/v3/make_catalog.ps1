# Generate an unsigned catalog for a staged v3 qcom_gpu package.
# Sign it on the host with repro/woa/wcn/src/sign_windows_cat.py (or your cert
# tooling), upload it back as <PkgDir>\qcom_gpu.cat, then run install_v3_gpu.ps1.
param(
  [Parameter(Mandatory=$true)][string]$PkgDir,
  [string]$OutCat = ''
)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath (Join-Path $PkgDir 'qcom_gpu.inf'))) { throw "missing $PkgDir\qcom_gpu.inf" }
if (-not (Test-Path -LiteralPath (Join-Path $PkgDir 'qcom_gpu.sys'))) { throw "missing $PkgDir\qcom_gpu.sys" }
if (-not $OutCat) { $OutCat = Join-Path $PkgDir 'qcom_gpu_unsigned.cat' }
# Never include a stale catalog in the package or in the new catalog.
$old = Join-Path $PkgDir 'qcom_gpu.cat'
if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Force }
if (Test-Path -LiteralPath $OutCat) { Remove-Item -LiteralPath $OutCat -Force }
New-FileCatalog -Path $PkgDir -CatalogFilePath $OutCat -CatalogVersion 2.0 | Out-Null
$f = Get-Item -LiteralPath $OutCat
Write-Output ('CATALOG_UNSIGNED=' + $f.FullName)
Write-Output ('SIZE=' + $f.Length)
Write-Output ('SHA256=' + (Get-FileHash -LiteralPath $OutCat -Algorithm SHA256).Hash)
