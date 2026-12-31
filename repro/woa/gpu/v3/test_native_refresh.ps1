# Interactive user-session helper to enumerate/set native refresh modes.
# Run inside the logged-in desktop session (e.g. from PowerShell in Terminal),
# NOT from a SYSTEM service session. v3 KMD applies timing natively.
# Usage: test_native_refresh.ps1 [-List] [-Rate 30|60|90|120|144]
param([int]$Rate = 0, [switch]$List)
Add-Type @"
using System; using System.Runtime.InteropServices;
public class MjtNativeMode {
 [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] public struct DEVMODE {
  [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dmDeviceName;
  public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra; public int dmFields;
  public int dmPositionX, dmPositionY, dmDisplayOrientation, dmDisplayFixedOutput;
  public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
  [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dmFormName;
  public short dmLogPixels; public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
  public int dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight;
 }
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern bool EnumDisplaySettingsW(string d, int n, ref DEVMODE dm);
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int ChangeDisplaySettingsExW(string d, ref DEVMODE dm, IntPtr hw, uint fl, IntPtr lp);
 public static string Info() {
  var dm=new DEVMODE(); dm.dmSize=(short)Marshal.SizeOf(typeof(DEVMODE));
  if(!EnumDisplaySettingsW(null,-1,ref dm)) return "ENUM_FAIL="+Marshal.GetLastWin32Error();
  return dm.dmPelsWidth+"x"+dm.dmPelsHeight+"@"+dm.dmDisplayFrequency;
 }
 public static string ListModes() {
  var sb=new System.Text.StringBuilder(); var dm=new DEVMODE(); dm.dmSize=(short)Marshal.SizeOf(typeof(DEVMODE));
  var seen=new System.Collections.Generic.HashSet<string>(); int i=0;
  while(EnumDisplaySettingsW(null,i,ref dm)){ if(dm.dmPelsWidth==3840&&dm.dmPelsHeight==2560){ var k=dm.dmDisplayFrequency+"@"+dm.dmBitsPerPel; if(seen.Add(k)) sb.Append(k+" "); } i++; }
  return sb.ToString().Trim();
 }
 public static int Set(int rate, bool persist) {
  var dm=new DEVMODE(); dm.dmSize=(short)Marshal.SizeOf(typeof(DEVMODE));
  if(!EnumDisplaySettingsW(null,-1,ref dm)) return -1;
  if(dm.dmPelsWidth!=3840||dm.dmPelsHeight!=2560) return -2;
  dm.dmPelsWidth=3840; dm.dmPelsHeight=2560; dm.dmDisplayFrequency=rate;
  dm.dmFields=0x400000|0x80000|0x100000;
  return ChangeDisplaySettingsExW(null,ref dm,IntPtr.Zero,persist?(uint)1:0u,IntPtr.Zero);
 }
}
"@
$cur = [MjtNativeMode]::Info()
Write-Output ('CURRENT=' + $cur)
if ($cur -like '1024x768*') { Write-Output 'ERROR=this looks like a non-interactive/SYSTEM session; run from the logged-in desktop PowerShell'; exit 2 }
if ($List) { Write-Output ('MODES_3840x2560=' + [MjtNativeMode]::ListModes()); exit 0 }
if ($Rate -eq 0) { exit 0 }
if (@(30,60,90,120,144) -notcontains $Rate) { Write-Output 'ERROR=rate must be 30/60/90/120/144'; exit 2 }
# Touch WDT suppression: bump ModeSwitchSeq like Control Center does before a mode change.
try {
  $key='HKLM:\SYSTEM\CurrentControlSet\Services\mojito_touch\Status'
  $seq=(Get-ItemProperty -Path $key -Name ModeSwitchSeq -ErrorAction SilentlyContinue).ModeSwitchSeq
  if ($null -ne $seq) { Set-ItemProperty -Path $key -Name ModeSwitchSeq -Value ([int]$seq + 1) -Type DWord }
} catch {}
# Only 144 Hz is persisted as the Windows boot mode; other rates are session-only (flags=0).
$persist = ($Rate -eq 144)
$rc = [MjtNativeMode]::Set($Rate, $persist)
Write-Output ('SET ' + $Rate + ' rc=' + $rc + ' persist=' + $persist)
Write-Output ('AFTER=' + [MjtNativeMode]::Info())
if ($rc -ne 0) { exit 1 }
