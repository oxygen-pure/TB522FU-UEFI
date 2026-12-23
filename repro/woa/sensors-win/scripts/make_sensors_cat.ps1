$ErrorActionPreference='Continue'
$d='C:\Windows\Temp\mjtsensors'
$out='C:\Windows\Temp\sensors_unsigned.cat'
New-Item -ItemType Directory -Path $d -Force | Out-Null
if (Test-Path $out) { Remove-Item $out -Force -ErrorAction SilentlyContinue }
try { New-FileCatalog -Path $d -CatalogFilePath $out -CatalogVersion 2.0 -ErrorAction Stop; "CAT_OK" } catch { "ERR " + $_.Exception.Message }
if (Test-Path $out) { "SIZE " + (Get-Item $out).Length } else { "MISSING" }
