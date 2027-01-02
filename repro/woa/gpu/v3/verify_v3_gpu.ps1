# Read-only verification for the mojito Erhai v3 GPU stack.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File verify_v3_gpu.ps1
param([string]$ExpectedVersion = '27.1.2.8')
$ErrorActionPreference = 'SilentlyContinue'
$fail = 0; $warn = 0
function Out-Line([string]$s) { Write-Output $s }
function Bad([string]$s) { $script:fail++; Write-Output ('FAIL ' + $s) }
function Warn([string]$s) { $script:warn++; Write-Output ('WARN ' + $s) }

$os = Get-CimInstance Win32_OperatingSystem
Out-Line ('NOW=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))
Out-Line ('BOOT=' + $os.LastBootUpTime.ToString('yyyy-MM-dd HH:mm:ss'))

# --- GPU PnP / driver ---
$dev = Get-PnpDevice -InstanceId 'ACPI\HMRG0830\0'
if (-not $dev) { Bad 'ACPI\HMRG0830\0 missing' } else {
  Out-Line ('PNP=' + $dev.Status + ' PROBLEM=' + $dev.Problem)
  if ($dev.Status -ne 'OK' -or $dev.Problem -ne 'CM_PROB_NONE') { Bad 'GPU PnP not OK' }
}
foreach ($key in 'DEVPKEY_Device_DriverInfPath','DEVPKEY_Device_DriverVersion','DEVPKEY_Device_ProblemStatus') {
  $v = (Get-PnpDeviceProperty -InstanceId 'ACPI\HMRG0830\0' -KeyName $key).Data
  Out-Line ($key + '=' + $v)
}
$drvVer = (Get-PnpDeviceProperty -InstanceId 'ACPI\HMRG0830\0' -KeyName 'DEVPKEY_Device_DriverVersion').Data
if ($ExpectedVersion -and ($drvVer -ne $ExpectedVersion)) { Bad ('qcom_gpu version ' + $drvVer + ' != expected ' + $ExpectedVersion) }
$svc = Get-Service qcom_gpu
if (-not $svc) { Bad 'qcom_gpu service missing' } else {
  Out-Line ('SVC qcom_gpu=' + $svc.Status + ' ' + $svc.StartType)
  if ($svc.Status -ne 'Running') { Bad 'qcom_gpu service not running' }
}
Get-CimInstance Win32_VideoController | ForEach-Object {
  Out-Line ('VC=' + $_.Name + ' ver=' + $_.DriverVersion + ' ' + $_.CurrentHorizontalResolution + 'x' + $_.CurrentVerticalResolution + '@' + $_.CurrentRefreshRate + ' status=' + $_.Status)
  if ($_.Status -ne 'OK') { Bad 'Win32_VideoController status not OK' }
}
$cls = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0000'
if ($cls) {
  Out-Line ('CLASS Inf=' + $cls.InfPath + ' Ver=' + $cls.DriverVersion + ' UMD=' + (($cls.UserModeDriverName -join ';')))
}

# --- DWM / desktop ---
$dwm = Get-Process dwm | Select-Object -First 1
if (-not $dwm) { Bad 'dwm not running' } else {
  Out-Line ('DWM pid=' + $dwm.Id + ' resp=' + $dwm.Responding + ' wsMB=' + [math]::Round($dwm.WorkingSet64/1MB) + ' privMB=' + [math]::Round($dwm.PrivateMemorySize64/1MB))
  if (-not $dwm.Responding) { Bad 'dwm not responding' }
}
$crash = @(Get-WinEvent -FilterHashtable @{LogName='Application'; Id=1000; StartTime=$os.LastBootUpTime} | Where-Object { $_.Message -match 'dwm\.exe' }).Count
Out-Line ('DWM_CRASHES_SINCE_BOOT=' + $crash)
if ($crash -gt 0) { Warn ('dwm crashed ' + $crash + ' time(s) since boot') }

# --- MjtRefresh status (hardware timing + native-ready flag) ---
Add-Type @"
using System; using System.Runtime.InteropServices;
public class MjtV3Stat {
 [StructLayout(LayoutKind.Sequential, Pack=8)] public struct R {
  public uint Cmd, Rate, Status, HookInstalled, HookMode, HookCalls, LastHookRate;
  public uint ApplyCalls, LastApplyRate, LastApplyResult, Busy, QcomEntryWord;
  public uint Dsi0H, Dsi0V, Dsi0Tot, Dsi0Hs, Dsi0Vs;
  public uint Intf1Ctl, Intf1Hsync, Intf1Period, Intf1Vpulse, Intf1Vstart, Intf1Vend, Intf1Hctl, Intf1Data, Intf1Frame, Intf2Ctl;
  public uint PllLo, PllMid, PllHi, PllStatus;
  public uint LastHookMatched, LastHookFrameBefore, LastHookFrameAfter;
  [MarshalAs(UnmanagedType.ByValArray, SizeConst=4)] public uint[] Reserved;
  public ulong QcomBase, HookAddr, HookCtx, HookDisp;
  public uint HookCtxRefresh, HookD1004, HookD1008, HookD1244, HookD1248, HookD3E0;
 }
 [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)] public static extern IntPtr CreateFile(string n,uint a,uint s,IntPtr sec,uint d,uint f,IntPtr t);
 [DllImport("kernel32.dll", SetLastError=true)] public static extern bool DeviceIoControl(IntPtr h,uint c,ref R i,int il,out R o,int ol,out uint ret,IntPtr ov);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
 public static R Get(){ IntPtr h=CreateFile(@"\\.\MjtRefresh",0xC0000000,3,IntPtr.Zero,3,0,IntPtr.Zero); if(h==new IntPtr(-1)) throw new Exception("open " + Marshal.GetLastWin32Error()); R r=new R(); r.Reserved=new uint[4]; r.Cmd=2; uint ret; bool ok=DeviceIoControl(h,0x222080,ref r,(int)Marshal.SizeOf(typeof(R)),out r,(int)Marshal.SizeOf(typeof(R)),out ret,IntPtr.Zero); CloseHandle(h); if(!ok) throw new Exception("ioctl " + Marshal.GetLastWin32Error()); return r; }
}
"@
try {
  $sw = [System.Diagnostics.Stopwatch]::StartNew(); $a = [MjtV3Stat]::Get(); Start-Sleep -Milliseconds 1000; $b = [MjtV3Stat]::Get(); $sw.Stop()
  $delta = ($b.Intf1Frame - $a.Intf1Frame) -band 0xffffffff
  $rate = 0
  if ($b.Dsi0H -eq 0x02400040 -and $b.Dsi0V -eq 0x0a360036 -and $b.Dsi0Tot -eq 0x0a4f0267 -and $b.Intf1Period -eq 0x0018d080 -and $b.PllLo -eq 0xd5 -and $b.PllMid -eq 0xb8) { $rate = 144 }
  elseif ($b.Dsi0H -eq 0x025a005a -and $b.Dsi0V -eq 0x0b120112 -and $b.Dsi0Tot -eq 0x0b2b02a9 -and $b.Intf1Period -eq 0x001dc338 -and $b.PllLo -eq 0x48 -and $b.PllMid -eq 0xab) { $rate = 120 }
  elseif ($b.Dsi0H -eq 0x02ea00ea -and $b.Dsi0V -eq 0x0a360036 -and $b.Dsi0Tot -eq 0x0a4f03d9 -and $b.Intf1Period -eq 0x0027b820 -and $b.PllLo -eq 0xec -and $b.PllMid -eq 0xc3) { $rate = 90 }
  elseif ($b.Dsi0H -eq 0x025a005a -and $b.Dsi0V -eq 0x0b120112 -and $b.Dsi0Tot -eq 0x165702a9 -and $b.Intf1Period -eq 0x003b8670 -and $b.PllLo -eq 0x48 -and $b.PllMid -eq 0xab) { $rate = 60 }
  elseif ($b.Dsi0H -eq 0x025a005a -and $b.Dsi0V -eq 0x0b120112 -and $b.Dsi0Tot -eq 0x2caf02a9 -and $b.Intf1Period -eq 0x00770ce0 -and $b.PllLo -eq 0x48 -and $b.PllMid -eq 0xab) { $rate = 30 }
  $cap = if ($b.Reserved -and $b.Reserved.Length -ge 1) { $b.Reserved[0] } else { 0 }
  Out-Line ('MJTR Status=' + $b.Status + ' HookInstalled=' + $b.HookInstalled + ' HookMode=' + $b.HookMode + ' Cap=0x' + $cap.ToString('x') + ' ApplyCalls=' + $b.ApplyCalls + ' HW_RATE=' + $rate)
  Out-Line ('MJTR dsi0={0:x8}/{1:x8}/{2:x8} intfPeriod={3:x8} pll={4:x}/{5:x}/{6:x} lock={7:x} frameDelta={8} hz={9:N2}' -f $b.Dsi0H,$b.Dsi0V,$b.Dsi0Tot,$b.Intf1Period,$b.PllLo,$b.PllMid,$b.PllHi,$b.PllStatus,$delta,($delta/$sw.Elapsed.TotalSeconds))
  if ($b.Status -ne 0) { Bad 'MjtRefresh status failed' }
  if ((($cap -band 1) -eq 0) -and ($b.HookInstalled -ne 1 -or $b.HookMode -ne 2)) { Warn 'MjtRefresh is not the v3 native-ready diag variant (helper may skip native OS switching)' }
  if ($rate -eq 0) { Bad 'unknown MDSS hardware timing' }
} catch { Bad ('MjtRefresh unavailable: ' + $_.Exception.Message) }

# --- Refresh helper / params ---
Get-Process MojitoRefreshApply | ForEach-Object { Out-Line ('HELPER pid=' + $_.Id + ' sess=' + $_.SessionId + ' resp=' + $_.Responding) }
Get-ScheduledTask -TaskName 'MojitoRefreshRestore' | ForEach-Object { Out-Line ('TASK MojitoRefreshRestore=' + $_.State) }
$cc = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\MojitoControlCenter\Parameters'
if ($cc) { Out-Line ('CC RefreshRate=' + $cc.RefreshRate + ' BaseRefreshRate=' + $cc.BaseRefreshRate + ' PenPriority=' + $cc.PenPriority + ' DynamicRefresh=' + $cc.DynamicRefresh) }

# --- Touch / pen / backlight / memory / GPU telemetry ---
$tt = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_touch\Status'
if ($tt) { Out-Line ('TOUCH Phase=' + $tt.Phase + ' FC=' + $tt.FrameCount + ' Ok=' + $tt.FrameOk + ' Bad=' + $tt.FrameBad + ' FwRec=' + $tt.FwRecoveryCount + ' TF=' + $tt.TouchFrames + ' Vhf=' + $tt.VhfReports + ' PenFrames=' + $tt.PenFrames + ' PenArm=' + $tt.PenArm + '/' + $tt.PenArmAck) }
$pp = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_pen\Status'
if ($pp) { Out-Line ('PEN Present=' + $pp.Present + ' Docked=' + $pp.Docked + ' HallNear=' + $pp.HallNear + ' Soc=' + $pp.Soc) }
$bl = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\mojito_bl\Status'
if ($bl) { Out-Line ('BL Raw=' + $bl.Raw + ' POk=' + $bl.PrimaryOk + ' SOk=' + $bl.SecondaryOk) }
$mem = Get-CimInstance Win32_PerfFormattedData_PerfOS_Memory
Out-Line ('MEM availMB=' + [math]::Round($mem.AvailableMBytes) + ' commitMB=' + [math]::Round($mem.CommittedBytes/1MB))
$b = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\qcom_gpu').ErhaiGpuPerfStats
if ($b -and $b.Length -ge 16) {
  $lo = [BitConverter]::ToUInt32($b,0); $hi = [BitConverter]::ToUInt32($b,4)
  $util = ($lo -shr 24) -band 0xff; $avg = ($lo -shr 16) -band 0xff; $pi = $hi -band 0xff; $tl = ($hi -shr 8) -band 0xff
  $freq = [BitConverter]::ToUInt32($b,8); $temp = [BitConverter]::ToUInt32($b,12)
  Out-Line ('GPU_STATS util=' + $util + '% avgBusy=' + $avg + '% PerfIndex=' + $pi + ' ThermalLimit=' + $tl + ' freqKHz=' + $freq + ' tempC=' + ($temp/10.0))
}
if ($fail -eq 0) { Out-Line ('V3_VERIFY_OK warnings=' + $warn); exit 0 } else { Out-Line ('V3_VERIFY_FAIL failures=' + $fail + ' warnings=' + $warn); exit 1 }
