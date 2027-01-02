param(
  [ValidateSet('H264','HEVC')][string]$Codec = 'H264',
  [ValidateSet('Cpu','Auto')][string]$Memory = 'Cpu',
  [int]$Seconds = 3
)
# MediaCapture video-recording regression test for TB522FU cleanroom.
# Run on device: powershell -NoProfile -ExecutionPolicy Bypass -File mcarec_video_test.ps1
# Output: C:\Windows\Temp\cam\mcarec_video_<codec>_<memory>.log and mp4 files.
New-Item -ItemType Directory -Force -Path 'C:\Windows\Temp\cam' | Out-Null
$tag = ($Codec + '_' + $Memory).ToLower()
$log = 'C:\Windows\Temp\cam\mcarec_video_' + $tag + '.log'
$lines = @()
function AddLine($s) { $script:lines += $s; Write-Output $s }
try {
  Add-Type -AssemblyName System.Runtime.WindowsRuntime
  $ext = [System.WindowsRuntimeSystemExtensions]
  $asTaskGeneric = $ext.GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
  $asTaskAction = $ext.GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncAction' } | Select-Object -First 1
  function AwaitOp($op, $type) {
    if ($op -eq $null) { AddLine 'op null'; return $null }
    $m = $asTaskGeneric.MakeGenericMethod($type)
    $t = $m.Invoke($null, @($op))
    if (-not $t.Wait(20000)) { throw 'timeout' }
    if ($t.IsFaulted) { throw $t.Exception.InnerException }
    if ($t.IsCanceled) { throw 'canceled' }
    return $t.Result
  }
  function AwaitAct($op) {
    if ($op -eq $null) { AddLine 'act null'; return }
    $t = $asTaskAction.Invoke($null, @($op))
    if (-not $t.Wait(20000)) { throw 'timeout' }
    if ($t.IsFaulted) { throw $t.Exception.InnerException }
    if ($t.IsCanceled) { throw 'canceled' }
  }
  [Windows.Devices.Enumeration.DeviceInformation, Windows.Devices.Enumeration, ContentType=WindowsRuntime] | Out-Null
  [Windows.Devices.Enumeration.DeviceClass, Windows.Devices.Enumeration, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.Capture.MediaCapture, Windows.Media.Capture, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.Capture.MediaCaptureInitializationSettings, Windows.Media.Capture, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.Capture.StreamingCaptureMode, Windows.Media.Capture, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.Capture.MediaCaptureMemoryPreference, Windows.Media.Capture, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.MediaProperties.MediaEncodingProfile, Windows.Media.MediaProperties, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.MediaProperties.VideoEncodingQuality, Windows.Media.MediaProperties, ContentType=WindowsRuntime] | Out-Null
  [Windows.Storage.StorageFile, Windows.Storage, ContentType=WindowsRuntime] | Out-Null
  [Windows.Storage.StorageFolder, Windows.Storage, ContentType=WindowsRuntime] | Out-Null

  $devs = AwaitOp ([Windows.Devices.Enumeration.DeviceInformation]::FindAllAsync([Windows.Devices.Enumeration.DeviceClass]::VideoCapture)) ([Windows.Devices.Enumeration.DeviceInformationCollection])
  $memPref = if ($Memory -eq 'Cpu') { [Windows.Media.Capture.MediaCaptureMemoryPreference]::Cpu } else { [Windows.Media.Capture.MediaCaptureMemoryPreference]::Auto }
  foreach ($d in $devs) {
    $short = if ($d.Name -match 'Front') { 'front' } elseif ($d.Name -match 'Camera') { 'rear' } else { 'other' }
    AddLine ('--- ' + $short + ' ' + $d.Name + ' ---')
    $mc = New-Object Windows.Media.Capture.MediaCapture
    $st = New-Object Windows.Media.Capture.MediaCaptureInitializationSettings
    $st.StreamingCaptureMode = [Windows.Media.Capture.StreamingCaptureMode]::Video
    $st.MemoryPreference = $memPref
    $st.VideoDeviceId = $d.Id
    try { AwaitAct ($mc.InitializeAsync($st)); AddLine 'init OK' } catch { AddLine ('init ERR ' + $_.Exception.Message); try { $mc.Dispose() } catch {}; continue }
    try {
      if ($Codec -eq 'HEVC') { $prof = [Windows.Media.MediaProperties.MediaEncodingProfile]::CreateHevc([Windows.Media.MediaProperties.VideoEncodingQuality]::Auto) }
      else { $prof = [Windows.Media.MediaProperties.MediaEncodingProfile]::CreateMp4([Windows.Media.MediaProperties.VideoEncodingQuality]::Auto) }
    } catch { AddLine ('profile ERR ' + $_.Exception.Message); try { $mc.Dispose() } catch {}; continue }
    $fname = 'mcarec_' + $tag + '_' + $short + '.mp4'
    $path = 'C:\Windows\Temp\cam\' + $fname
    Remove-Item $path -ErrorAction SilentlyContinue
    $folder = AwaitOp ([Windows.Storage.StorageFolder]::GetFolderFromPathAsync('C:\Windows\Temp\cam')) ([Windows.Storage.StorageFolder])
    $sf = AwaitOp ($folder.CreateFileAsync($fname, [Windows.Storage.CreationCollisionOption]::ReplaceExisting)) ([Windows.Storage.StorageFile])
    try {
      AwaitAct ($mc.StartRecordToStorageFileAsync($prof, $sf))
      AddLine 'record started'
      Start-Sleep -Seconds $Seconds
      AwaitAct ($mc.StopRecordAsync())
      AddLine 'record stopped'
    } catch { AddLine ('record ERR ' + $_.Exception.ToString()) }
    try { $mc.Dispose() } catch {}
    if (Test-Path $path) { AddLine ('size=' + (Get-Item $path).Length) } else { AddLine 'size=MISSING' }
  }
} catch { AddLine ('OUTER ' + $_.Exception.ToString()) }
try { [IO.File]::WriteAllLines($log, $lines) } catch { Write-Output ('LOGERR ' + $_.Exception.Message) }
