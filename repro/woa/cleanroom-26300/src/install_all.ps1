#Requires -RunAsAdministrator
<#
Two-phase deployment of the TB522FU Windows on ARM driver stack.

Run from an elevated PowerShell on the freshly installed cleanroom Windows:

  # Phase 1: import certs, copy firmware, generate/sign catalogs, stage driver
  # packages in DriverStore (NO live PnP /install, especially not for battery),
  # create kernel services and copy user-mode binaries.
  powershell -NoProfile -ExecutionPolicy Bypass -File .\install_all.ps1 -Phase Stage

  # Reboot Windows (SimpleInit -> Windows).  The battery/UCSI/GPU/touch/SMMU/
  # WLAN/BT/key drivers bind during this boot from DriverStore.

  # Phase 2: create root devices (audio/cameras/sensors), configure
  # QcomSensors service and MojitoSensorsLive task.
  powershell -NoProfile -ExecutionPolicy Bypass -File .\install_all.ps1 -Phase Devices

  # Then run configure_cleanroom.ps1 for nxbt/WLAN/location/Wi-Fi mitigations/
  # charge-limit/sensor settings.

External files not produced by repro/woa/build_all.sh (see EXTERNAL-INPUTS.txt):
  certs/erhai_*.cer, pkg_smmu/, pkg_gpu/, firmware/{qcom-gpu,wcn7861,wcn7861-bt}/
  (pkg_wlan is built by build_all.sh from repro/woa/wcn/qcom-wlan; legacy fallback only)
  sensors/qcom_sensors.exe (patched), tools/devcon.exe

Options:
  -Phase Stage|Devices       (default: Stage; no All: reboot is required between phases)
  -Deploy <dir>              (default: C:\Windows\Temp\deploy)
  -PfxPass <pass>            PFX passphrase for on-device catalog signing
                             (default: mojito; build_all.sh creates mjt.pfx)
  -SkipCatalogs              keep existing .cat files (if New-FileCatalog fails)
  -RegenerateCatalogs        regenerate+sign every package catalog (default:
                             regenerate missing catalogs and modified qcom_wlan.inf;
                             with mjt.pfx present, all custom packages are refreshed)
#>
param(
  [ValidateSet('Stage','Devices')]
  [string]$Phase = 'Stage',
  [string]$Deploy = 'C:\Windows\Temp\deploy',
  [string]$PfxPass = 'mojito',
  [switch]$SkipCatalogs,
  [switch]$RegenerateCatalogs
)

$ErrorActionPreference = 'Stop'
$script:Failed = @()
$Log = Join-Path $env:WINDIR 'Temp\install_all.log'

function Write-Log([string]$msg) {
  $line = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss') + ' ' + $msg
  Write-Host $line
  try { Add-Content -Path $Log -Value $line -Encoding UTF8 } catch {}
}
function Fail([string]$msg) {
  Write-Log ('FAIL: ' + $msg)
  $script:Failed += $msg
}
function Run-Native([string]$what, [string]$exe, [string[]]$argv) {
  Write-Log ("RUN $what : $exe " + ($argv -join ' '))
  $out = & $exe @argv 2>&1 | Out-String
  $code = $LASTEXITCODE
  if ($out.Trim()) { Write-Log $out.Trim() }
  if ($code -ne 0) { Fail "$what rc=$code" }
  return $code
}
function Check-Admin() {
  $id = [Security.Principal.WindowsIdentity]::GetCurrent()
  $pr = New-Object Security.Principal.WindowsPrincipal($id)
  if (-not $pr.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'install_all.ps1 must be run as Administrator'
  }
}
function Need-Dir([string]$p) {
  if (-not (Test-Path -LiteralPath $p)) { Fail "missing directory: $p"; return $false }
  return $true
}
function Ensure-Dir([string]$p) {
  if (-not (Test-Path -LiteralPath $p)) { New-Item -ItemType Directory -Path $p -Force | Out-Null }
}
function Get-GpuStack {
  $f = Join-Path $Deploy 'GPU-STACK.txt'
  if (Test-Path -LiteralPath $f) {
    if ((Get-Content -LiteralPath $f -Raw) -match 'stack=v3') { return 'v3' }
  }
  $inf = Join-Path (Join-Path $Deploy 'pkg_gpu') 'qcom_gpu.inf'
  if (Test-Path -LiteralPath $inf) {
    if ((Get-Content -LiteralPath $inf -Raw) -match '26\.12\.31\.') { return 'v3' }
  }
  return '137'
}

function Import-TrustedCerts() {
  $certs = Join-Path $Deploy 'certs'
  if (-not (Test-Path $certs)) { Fail "missing certs dir: $certs"; return }
  foreach ($f in Get-ChildItem -LiteralPath $certs -File) {
    if ($f.Extension -notin '.crt','.cer') { continue }
    foreach ($store in @('Root','TrustedPublisher')) {
      $out = & certutil.exe -addstore -f $store $f.FullName 2>&1 | Out-String
      if ($LASTEXITCODE -ne 0) { Fail ("certutil $store " + $f.Name + ' rc=' + $LASTEXITCODE + ' ' + $out.Trim()) }
      else { Write-Log ("trusted " + $f.Name + " -> " + $store) }
    }
  }
  $script:SignCert = $null
  $pfx = Join-Path $certs 'mjt.pfx'
  if (Test-Path $pfx) {
    try {
      $pw = ConvertTo-SecureString $PfxPass -AsPlainText -Force
      $script:SignCert = Import-PfxCertificate -FilePath $pfx -CertStoreLocation 'Cert:\LocalMachine\My' -Password $pw -ErrorAction Stop
      Write-Log ("imported catalog signing PFX: thumbprint=" + $script:SignCert.Thumbprint)
    } catch {
      Fail ("Import-PfxCertificate mjt.pfx: " + $_.Exception.Message)
    }
  } else {
    Write-Log 'WARN: deploy\certs\mjt.pfx absent; catalogs cannot be regenerated on-device'
  }
}
function Remove-SigningCert() {
  if ($script:SignCert) {
    try {
      Remove-Item -LiteralPath ('Cert:\LocalMachine\My\' + $script:SignCert.Thumbprint) -Force -ErrorAction SilentlyContinue
      Write-Log 'removed temporary catalog signing cert from LocalMachine\My'
    } catch {}
    $script:SignCert = $null
  }
}

function Ensure-Catalog([string]$pkgDir, [string]$infName, [string]$catName, [bool]$force) {
  $inf = Join-Path $pkgDir $infName
  $cat = Join-Path $pkgDir $catName
  if (-not (Test-Path -LiteralPath $inf)) { Fail "missing INF: $inf"; return }
  $must = $force -or (-not (Test-Path -LiteralPath $cat)) -or $RegenerateCatalogs
  if ($script:SignCert -and (-not $SkipCatalogs)) { $must = $true }
  # qcom_wlan.inf historically lacks the CatalogFile line; add it.
  $text = [System.IO.File]::ReadAllText($inf)
  if ($text -notmatch '(?im)^\s*CatalogFile\s*=') {
    if ($text -match '(?im)^\s*\[Version\]\s*$') {
      $text = [regex]::Replace($text, '(?im)^(\s*\[Version\]\s*)$', ('${1}' + "`r`n" + 'CatalogFile=' + $catName), 1)
      [System.IO.File]::WriteAllText($inf, $text, [System.Text.Encoding]::ASCII)
      Write-Log ("added CatalogFile=$catName to " + $infName)
      $must = $true
    }
  }
  if (-not $must) { return }
  if ($SkipCatalogs) {
    if (-not (Test-Path -LiteralPath $cat)) { Fail "catalog missing and -SkipCatalogs: $cat" }
    else { Write-Log "keeping existing catalog (SkipCatalogs): $catName" }
    return
  }
  if (-not $script:SignCert) { Fail "cannot create catalog ${catName}: no signing PFX/cert loaded"; return }
  $backup = $null
  if (Test-Path -LiteralPath $cat) {
    $backup = Join-Path $env:TEMP ('mjt_cat_bak_' + [guid]::NewGuid().ToString('N') + '.cat')
    Move-Item -LiteralPath $cat -Destination $backup -Force
  }
  $tmp = Join-Path $env:TEMP ('mjt_cat_' + [guid]::NewGuid().ToString('N') + '.cat')
  try {
    New-FileCatalog -Path $pkgDir -CatalogFilePath $tmp -CatalogVersion 2.0 -ErrorAction Stop | Out-Null
    $sig = Set-AuthenticodeSignature -FilePath $tmp -Certificate $script:SignCert -HashAlgorithm SHA256 -ErrorAction Stop
    if (-not $sig.SignerCertificate) { throw 'Set-AuthenticodeSignature returned no signer certificate' }
    Copy-Item -LiteralPath $tmp -Destination $cat -Force
    Write-Log ("catalog created+signed: " + $catName + " (" + $sig.Status + ")")
  } catch {
    Fail ("catalog " + $catName + ": " + $_.Exception.Message)
    if ($backup -and (Test-Path -LiteralPath $backup)) {
      Move-Item -LiteralPath $backup -Destination $cat -Force -ErrorAction SilentlyContinue
    }
  } finally {
    Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue
    if ($backup -and (Test-Path -LiteralPath $backup)) { Remove-Item -LiteralPath $backup -Force -ErrorAction SilentlyContinue }
  }
}

function Copy-Firmware() {
  $map = @{
    'qcom-gpu'   = 'qcom-gpu'
    'mojito_adsp'= 'mojito_adsp'
    'wcn7861'    = 'wcn7861'
    'wcn7861-bt' = 'wcn7861-bt'
  }
  foreach ($k in $map.Keys) {
    $src = Join-Path (Join-Path $Deploy 'firmware') $k
    $dst = Join-Path (Join-Path $env:WINDIR 'System32\drivers') $map[$k]
    if (-not (Test-Path -LiteralPath $src)) { Fail "missing firmware dir: $src"; continue }
    Ensure-Dir $dst
    $files = @(Get-ChildItem -LiteralPath $src -File)
    if ($files.Count -eq 0) { Fail "firmware dir empty: $src"; continue }
    foreach ($f in $files) {
      Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $dst $f.Name) -Force
      $h = (Get-FileHash -LiteralPath (Join-Path $dst $f.Name) -Algorithm SHA256).Hash.ToLower()
      Write-Log ("firmware " + $k + "/" + $f.Name + " " + $f.Length + " sha256=" + $h)
    }
  }
}

$script:PnpPackages = @(
  @{ Dir='pkg_smmu';    Inf='qcom_smmu.inf';    Cat='qcom_smmu.cat';    Force=$false },
  # Stage by default: cleanroom/offline binding preferred; 19.34+ supports bounded online /install (see docs/WOA-qcom_wlan-更新说明.md)
  @{ Dir='pkg_wlan';    Inf='qcom_wlan.inf';    Cat='qcom_wlan.cat';    Force=$false },
  @{ Dir='pkg_gpu';     Inf='qcom_gpu.inf';     Cat='qcom_gpu.cat';     Force=$false },
  @{ Dir='nxbt';        Inf='nxbt.inf';         Cat='nxbt.cat';         Force=$false },
  @{ Dir='mojito_keys'; Inf='mojito_keys.inf';  Cat='mojito_keys.cat';  Force=$false },
  @{ Dir='mojito_batt'; Inf='mojito_batt.inf';  Cat='mojito_batt.cat';  Force=$false },
  @{ Dir='mojito_ucsi'; Inf='mojito_ucsi.inf';  Cat='mojito_ucsi.cat';  Force=$false },
  @{ Dir='mojito_touch';Inf='mojito_touch.inf'; Cat='mojito_touch.cat'; Force=$false }
)
$script:RootPackages = @(
  @{ Dir='mojito_audio';    Inf='mojito_audio.inf';    Cat='mojito_audio.cat';    Hwid='ROOT\MojitoAudio' },
  @{ Dir='mojito_cam';      Inf='mojito_cam.inf';      Cat='mojito_cam.cat';      Hwid='Root\MojitoCam' },
  @{ Dir='mojito_cam_front';Inf='mojito_cam_front.inf';Cat='mojito_cam_front.cat';Hwid='Root\MojitoCamFront' },
  @{ Dir='mojito_sensors';  Inf='mojito_sensors.inf';  Cat='mojito_sensors.cat';  Hwid='Root\MojitoSensors' }
)

function Ensure-KernelService([string]$name, [string]$file, [string]$start, [string]$srcPath = '') {
  $src = $srcPath
  if (-not $src) { $src = Join-Path (Join-Path $Deploy 'services') $file }
  if (-not (Test-Path -LiteralPath $src)) { Fail "missing service binary: $src"; return }
  $dst = Join-Path $env:WINDIR ('System32\drivers\' + $file)
  Copy-Item -LiteralPath $src -Destination $dst -Force
  & sc.exe query $name *> $null
  if ($LASTEXITCODE -ne 0) {
    $out = & sc.exe create $name type= kernel start= $start binPath= $dst 2>&1 | Out-String
    $rc = $LASTEXITCODE
    if ($rc -ne 0) { Fail ("sc create $name rc=" + $rc + ' ' + $out.Trim()); return }
  } else {
    $out = & sc.exe config $name start= $start binPath= $dst 2>&1 | Out-String
    $rc = $LASTEXITCODE
    if ($rc -ne 0) { Fail ("sc config $name rc=" + $rc + ' ' + $out.Trim()); return }
  }
  & sc.exe query $name *> $null
  if ($LASTEXITCODE -ne 0) { Fail "kernel service $name missing after create/config"; return }
  Write-Log ("kernel service " + $name + " start=" + $start + " -> " + $dst)
}

function Ensure-UserProvisioning() {
  $u = Get-LocalUser -Name 'mojito' -ErrorAction SilentlyContinue
  if (-not $u) { Write-Log 'WARN: local user mojito not found; skipping user provisioning'; return }
  try {
    $pw = ConvertTo-SecureString 'mojito' -AsPlainText -Force
    Set-LocalUser -Name 'mojito' -Password $pw -PasswordNeverExpires $true -ErrorAction Stop
    $w = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon'
    Set-ItemProperty -Path $w -Name AutoAdminLogon -Value '1' -Type String
    Set-ItemProperty -Path $w -Name DefaultUserName -Value 'mojito' -Type String
    Set-ItemProperty -Path $w -Name DefaultPassword -Value 'mojito' -Type String
    try { Add-LocalGroupMember -Group 'Administrators' -Member 'MOJITO\mojito' -ErrorAction Stop } catch {
      $member = Get-LocalGroupMember -Group 'Administrators' -ErrorAction SilentlyContinue | Where-Object { $_.Name -eq 'MOJITO\mojito' }
      if (-not $member) { Fail ('add mojito to Administrators: ' + $_.Exception.Message) }
    }
    Write-Log 'provisioned mojito: password set, never expires, Administrators, autologon'
  } catch { Fail ('user provisioning: ' + $_.Exception.Message) }
}

function Do-Stage() {
  Write-Log '=== Phase: Stage ==='
  if (-not (Need-Dir $Deploy)) { return }
  Ensure-UserProvisioning
  Import-TrustedCerts
  Copy-Firmware
  # Catalog generation for every package that may need it.
  foreach ($p in $script:PnpPackages) {
    $dir = Join-Path $Deploy $p.Dir
    if (-not (Test-Path -LiteralPath $dir)) { Fail "missing package dir: $dir"; continue }
    Ensure-Catalog $dir $p.Inf $p.Cat ([bool]$p.Force)
  }
  foreach ($p in $script:RootPackages) {
    $dir = Join-Path $Deploy $p.Dir
    if (-not (Test-Path -LiteralPath $dir)) { Write-Log ("WARN: optional root package absent: " + $p.Dir); continue }
    Ensure-Catalog $dir $p.Inf $p.Cat $false
  }
  # Stage PnP driver packages into DriverStore without live /install.
  foreach ($p in $script:PnpPackages) {
    $inf = Join-Path (Join-Path $Deploy $p.Dir) $p.Inf
    if (-not (Test-Path -LiteralPath $inf)) { continue }
    $null = Run-Native ("pnputil add-driver " + $p.Dir) 'pnputil.exe' @('/add-driver', $inf)
    if ($p.Dir -eq 'mojito_batt') { Write-Log 'NOTE: battery package staged only (no /install); reboot to bind safely' }
  }
  # Kernel services without INF.
  Ensure-KernelService 'mojito_bl' 'mojito_bl.sys' 'system'
  Ensure-KernelService 'mojito_pen' 'mojito_pen.sys' 'demand'
  Ensure-KernelService 'mojito_pwr' 'mojito_pwr.sys' 'auto'
  $gpuStack = Get-GpuStack
  Write-Log ('GPU stack: ' + $gpuStack)
  $refreshSrc = ''
  if ($gpuStack -eq 'v3') {
    $diag = Join-Path (Join-Path $Deploy 'gpu_v3') 'mojito_refresh_v3_diag.sys'
    if (Test-Path -LiteralPath $diag) {
      $refreshSrc = $diag
      Write-Log 'v3 GPU stack: using mojito_refresh_v3_diag.sys'
    } else {
      Fail 'v3 GPU stack selected but deploy\gpu_v3\mojito_refresh_v3_diag.sys is missing'
    }
  }
  Ensure-KernelService 'mojito_refresh' 'mojito_refresh.sys' 'demand' $refreshSrc
  # Copy user-mode binaries for Phase Devices.
  $sensExe = Join-Path $Deploy 'sensors\mojito_sensors_live.exe'
  if (Test-Path -LiteralPath $sensExe) {
    Copy-Item -LiteralPath $sensExe -Destination (Join-Path $env:WINDIR 'System32\mojito_sensors_live.exe') -Force
    Write-Log 'staged mojito_sensors_live.exe'
  } else { Write-Log 'WARN: deploy\sensors\mojito_sensors_live.exe absent' }
  $qexe = Join-Path $Deploy 'sensors\qcom_sensors.exe'
  if (Test-Path -LiteralPath $qexe) {
    Copy-Item -LiteralPath $qexe -Destination (Join-Path $env:WINDIR 'System32\qcom_sensors.exe') -Force
    Write-Log 'staged qcom_sensors.exe'
    # A previous full-config qcom_sensors install leaves its unpacked config
    # under ProgramData\Qualcomm\Sensors; the minimal-config binary would keep
    # reading the stale json.lst (with absent sensors) and crash the ADSP
    # sensor PD.  Rename it at the Stage reboot before QcomSensors starts.
    $sensCfg = Join-Path $env:ProgramData 'Qualcomm\Sensors'
    if (Test-Path -LiteralPath $sensCfg) {
      try {
        Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class MjtSensorCfgPendingRename {
  [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  public static extern bool MoveFileExW(string lpExistingFileName, string lpNewFileName, uint dwFlags);
}
"@
      } catch {}
      $sensBak = $sensCfg + '.bak_' + (Get-Date -Format 'yyyyMMdd_HHmmss')
      if ([MjtSensorCfgPendingRename]::MoveFileExW($sensCfg, $sensBak, 0x4)) {
        Write-Log ('scheduled stale sensor config rename at boot: ' + $sensCfg + ' -> ' + $sensBak)
      } else {
        try {
          Rename-Item -LiteralPath $sensCfg -NewName (Split-Path -Leaf $sensBak) -ErrorAction Stop
          Write-Log ('renamed stale sensor config: ' + $sensBak)
        } catch { Write-Log ('WARN: could not clear stale sensor config: ' + $_.Exception.Message) }
      }
    }
  } else { Write-Log 'WARN: deploy\sensors\qcom_sensors.exe absent (sensors will not start)' }
  Remove-SigningCert
  Write-Log 'STAGE_DONE: reboot Windows now, then run install_all.ps1 -Phase Devices'
}

function Ensure-RootDevice([string]$pkgDir, [string]$infName, [string]$hwid, [string]$devcon) {
  $inf = Join-Path $pkgDir $infName
  if (-not (Test-Path -LiteralPath $inf)) { Fail "missing INF: $inf"; return }
  $esc = [regex]::Escape($hwid)
  $existing = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match ('^' + $esc + '\\') })
  if ($existing.Count -gt 0) {
    foreach ($d in $existing) { Write-Log ("root device already present: " + $d.InstanceId + " status=" + $d.Status) }
    return
  }
  if (-not $devcon) { Fail "devcon.exe missing; cannot create $hwid"; return }
  $null = Run-Native ("devcon install " + $hwid) $devcon @('install', $inf, $hwid)
}

function Ensure-QcomSensorsService() {
  $exe = Join-Path $env:WINDIR 'System32\qcom_sensors.exe'
  if (-not (Test-Path -LiteralPath $exe)) { Write-Log 'WARN: qcom_sensors.exe absent; skipping QcomSensors service'; return }
  $svc = Get-Service -Name 'QcomSensors' -ErrorAction SilentlyContinue
  if (-not $svc) {
    New-Service -Name 'QcomSensors' -BinaryPathName $exe -DisplayName 'Qualcomm Sensors' -StartupType Automatic | Out-Null
    Write-Log 'created QcomSensors service'
  } else {
    Set-Service -Name 'QcomSensors' -StartupType Automatic
    $null = Run-Native 'sc config QcomSensors' 'sc.exe' @('config', 'QcomSensors', 'binPath=', $exe, 'start=', 'auto', 'depend=', 'mojito_batt')
  }
  $key = 'HKLM:\SYSTEM\CurrentControlSet\Services\QcomSensors'
  if (Test-Path $key) {
    Set-ItemProperty -Path $key -Name DependOnService -Value @('mojito_batt') -Type MultiString
    Write-Log 'QcomSensors depends on mojito_batt'
  }
  try { Start-Service -Name 'QcomSensors' -ErrorAction Stop; Write-Log 'QcomSensors started' }
  catch { Write-Log ('WARN: QcomSensors start: ' + $_.Exception.Message) }
}

function Ensure-LiveTask() {
  $exe = Join-Path $env:WINDIR 'System32\mojito_sensors_live.exe'
  if (-not (Test-Path -LiteralPath $exe)) { Write-Log 'WARN: mojito_sensors_live.exe absent; skipping task'; return }
  Get-Process -Name 'mojito_sensors_live' -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
  $action = New-ScheduledTaskAction -Execute $exe
  $trigger = New-ScheduledTaskTrigger -AtStartup
  $trigger.Delay = 'PT15S'
  $principal = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
  $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew -RestartCount 99 -RestartInterval (New-TimeSpan -Minutes 1)
  Register-ScheduledTask -TaskName 'MojitoSensorsLive' -Action $action -Trigger $trigger -Principal $principal -Settings $settings -Description 'TB522FU SSC sensor client' -Force | Out-Null
  Start-ScheduledTask -TaskName 'MojitoSensorsLive'
  Write-Log 'registered+started scheduled task MojitoSensorsLive'
}

function Do-Devices() {
  Write-Log '=== Phase: Devices ==='
  Ensure-UserProvisioning
  # The WinPE helper injects a minimal touch driver; update the bound touch
  # driver to the current package (1.3.30.1) now that it is in DriverStore.
  # Stop MojitoRefreshApply first: it opens \\.\MojitoTouch every 100 ms and
  # an open control-device handle makes the PnP driver update require a
  # reboot instead of restarting in place. pnputil may return 259
  # (ERROR_NO_MORE_ITEMS) when the package is already current while still
  # reporting the device update; do not treat it as fatal.
  $touchInf = Join-Path $Deploy 'mojito_touch\mojito_touch.inf'
  if (Test-Path -LiteralPath $touchInf) {
    $helperWasRunning = $false
    try {
      $t = Get-ScheduledTask -TaskName 'MojitoRefreshRestore' -ErrorAction SilentlyContinue
      if ($t -and $t.State -eq 'Running') {
        Stop-ScheduledTask -TaskName 'MojitoRefreshRestore' -ErrorAction SilentlyContinue
        $helperWasRunning = $true
      }
    } catch {}
    Get-Process -Name 'MojitoRefreshApply' -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 800
    $out = & pnputil.exe /add-driver $touchInf /install 2>&1 | Out-String
    $rc = $LASTEXITCODE
    Write-Log ("RUN pnputil update mojito_touch rc=" + $rc + ' ' + $out.Trim())
    if ($helperWasRunning) {
      try { Start-ScheduledTask -TaskName 'MojitoRefreshRestore' -ErrorAction SilentlyContinue } catch {}
    }
    if ($rc -ne 0 -and $rc -ne 259) { Fail ("pnputil update mojito_touch rc=" + $rc) }
  }
  # UCSI (ACPI\MJTUC001) can fail its first PnP bind at boot if the ADSP/UCSI
  # bridge is not ready yet; installing/updating now after boot is reliable.
  $ucsiInf = Join-Path $Deploy 'mojito_ucsi\mojito_ucsi.inf'
  if (Test-Path -LiteralPath $ucsiInf) {
    $out = & pnputil.exe /add-driver $ucsiInf /install 2>&1 | Out-String
    $rc = $LASTEXITCODE
    Write-Log ("RUN pnputil install mojito_ucsi rc=" + $rc + ' ' + $out.Trim())
    if ($rc -ne 0 -and $rc -ne 259) { Fail ("pnputil install mojito_ucsi rc=" + $rc) }
  }
  $devcon = Join-Path $Deploy 'tools\devcon.exe'
  if (-not (Test-Path -LiteralPath $devcon)) {
    $cmd = Get-Command 'devcon.exe' -ErrorAction SilentlyContinue
    if ($cmd) { $devcon = $cmd.Source } else { $devcon = $null }
  } else { Write-Log ("using devcon: " + $devcon) }
  foreach ($p in $script:RootPackages) {
    $dir = Join-Path $Deploy $p.Dir
    if (-not (Test-Path -LiteralPath $dir)) { Write-Log ("skip absent root package: " + $p.Dir); continue }
    Ensure-RootDevice $dir $p.Inf $p.Hwid $devcon
  }
  Ensure-QcomSensorsService
  Ensure-LiveTask
  Write-Log 'DEVICES_DONE: run configure_cleanroom.ps1, then reboot Windows'
}

Check-Admin
Write-Log "install_all.ps1 Phase=$Phase Deploy=$Deploy"
switch ($Phase) {
  'Stage'   { Do-Stage }
  'Devices' { Do-Devices }
}
Remove-SigningCert
if ($script:Failed.Count -gt 0) {
  Write-Log ('FAILED_ITEMS: ' + ($script:Failed -join ' | '))
  exit 1
}
Write-Log 'INSTALL_ALL_OK'
