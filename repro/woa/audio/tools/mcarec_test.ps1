New-Item -ItemType Directory -Force -Path 'C:\Windows\Temp\cam' | Out-Null
$log='C:\Windows\Temp\cam\mcarec.log'
$lines=@()
function AddLine($s){ $script:lines += $s }
try {
  Add-Type -AssemblyName System.Runtime.WindowsRuntime
  $ext=[System.WindowsRuntimeSystemExtensions]
  $asTaskGeneric=$ext.GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
  $asTaskAction=$ext.GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncAction' } | Select-Object -First 1
  function AwaitOp($op,$type){
    if($op -eq $null){ AddLine 'op null'; return $null }
    $m=$asTaskGeneric.MakeGenericMethod($type)
    $t=$m.Invoke($null,@($op))
    if(-not $t.Wait(15000)){ throw 'timeout' }
    if($t.IsFaulted){ throw $t.Exception.InnerException }
    if($t.IsCanceled){ throw 'canceled' }
    return $t.Result
  }
  function AwaitAct($op){
    if($op -eq $null){ AddLine 'act null'; return }
    $t=$asTaskAction.Invoke($null,@($op))
    if(-not $t.Wait(15000)){ throw 'timeout' }
    if($t.IsFaulted){ throw $t.Exception.InnerException }
    if($t.IsCanceled){ throw 'canceled' }
  }
  [Windows.Media.Capture.MediaCapture, Windows.Media.Capture, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.Capture.MediaCaptureInitializationSettings, Windows.Media.Capture, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.Capture.StreamingCaptureMode, Windows.Media.Capture, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.Capture.MediaCaptureMemoryPreference, Windows.Media.Capture, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.MediaProperties.MediaEncodingProfile, Windows.Media.MediaProperties, ContentType=WindowsRuntime] | Out-Null
  [Windows.Media.MediaProperties.VideoEncodingQuality, Windows.Media.MediaProperties, ContentType=WindowsRuntime] | Out-Null
  [Windows.Storage.StorageFile, Windows.Storage, ContentType=WindowsRuntime] | Out-Null
  [Windows.Storage.StorageFolder, Windows.Storage, ContentType=WindowsRuntime] | Out-Null
  AddLine "--- init ---"
  $mc=New-Object Windows.Media.Capture.MediaCapture
  $st=New-Object Windows.Media.Capture.MediaCaptureInitializationSettings
  $st.StreamingCaptureMode=[Windows.Media.Capture.StreamingCaptureMode]::Audio
  $st.MemoryPreference=[Windows.Media.Capture.MediaCaptureMemoryPreference]::Cpu
  AwaitAct ($mc.InitializeAsync($st))
  AddLine 'init OK'
  $prof=[Windows.Media.MediaProperties.MediaEncodingProfile]::CreateM4a([Windows.Media.MediaProperties.AudioEncodingQuality]::Auto)
  [Windows.Media.MediaProperties.AudioEncodingQuality, Windows.Media.MediaProperties, ContentType=WindowsRuntime] | Out-Null
  AddLine ("profile audio=" + $prof.Audio.Subtype + " " + $prof.Audio.SampleRate + " " + $prof.Audio.ChannelCount + " " + $prof.Audio.BitsPerSample)
  $path='C:\Windows\Temp\cam\mcarec_test.m4a'
  Remove-Item $path -ErrorAction SilentlyContinue
  $folder=AwaitOp ([Windows.Storage.StorageFolder]::GetFolderFromPathAsync('C:\Windows\Temp\cam')) ([Windows.Storage.StorageFolder])
  $sf=AwaitOp ($folder.CreateFileAsync('mcarec_test.m4a',[Windows.Storage.CreationCollisionOption]::ReplaceExisting)) ([Windows.Storage.StorageFile])
  AddLine ("file " + $sf.Name)
  try {
    AwaitAct ($mc.StartRecordToStorageFileAsync($prof,$sf))
    AddLine 'record started'
    Start-Sleep -Seconds 3
    AwaitAct ($mc.StopRecordAsync())
    AddLine 'record stopped'
  } catch { AddLine ("record ERR " + $_.Exception.ToString()) }
  $mc.Dispose()
  if(Test-Path $path){ AddLine ("size=" + (Get-Item $path).Length) }
} catch { AddLine ("OUTER " + $_.Exception.ToString()) }
$lines -join "`n" | Out-File $log -Encoding ascii
