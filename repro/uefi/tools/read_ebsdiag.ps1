# Read persistent EBS diagnostics written by EbsMarkerDxe (acpi222+ (current-boot diagnostics; cross-boot Prev only where writable storage exists)).
# Must run as Administrator or SYSTEM (SeSystemEnvironmentPrivilege).
param(
  [string]$Name = '',
  [string]$Guid = '{6D1F8C42-3B7A-4E55-9C0D-2A8E5F71B3D9}'
)
Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;

public static class MojitoFwVar {
  [StructLayout(LayoutKind.Sequential)]
  private struct LUID { public uint LowPart; public int HighPart; }
  [StructLayout(LayoutKind.Sequential)]
  private struct LUID_AND_ATTRIBUTES { public LUID Luid; public uint Attributes; }
  [StructLayout(LayoutKind.Sequential)]
  private struct TOKEN_PRIVILEGES { public uint PrivilegeCount; public LUID_AND_ATTRIBUTES Privilege; }

  [DllImport("kernel32.dll")] private static extern IntPtr GetCurrentProcess();
  [DllImport("advapi32.dll", SetLastError = true)]
  private static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
  [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  private static extern bool LookupPrivilegeValue(string system, string name, out LUID luid);
  [DllImport("advapi32.dll", SetLastError = true)]
  private static extern bool AdjustTokenPrivileges(IntPtr token, bool disableAll,
    ref TOKEN_PRIVILEGES newState, int bufferLength, IntPtr previousState, IntPtr returnLength);
  [DllImport("kernel32.dll", SetLastError = true)]
  private static extern bool CloseHandle(IntPtr handle);
  [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  private static extern uint GetFirmwareEnvironmentVariableEx(string name, string guid,
    byte[] buffer, uint size, out uint attributes);

  private static void EnablePrivilege() {
    IntPtr token;
    if (!OpenProcessToken(GetCurrentProcess(), 0x28, out token))
      throw new Win32Exception(Marshal.GetLastWin32Error());
    try {
      LUID luid;
      if (!LookupPrivilegeValue(null, "SeSystemEnvironmentPrivilege", out luid))
        throw new Win32Exception(Marshal.GetLastWin32Error());
      TOKEN_PRIVILEGES tp = new TOKEN_PRIVILEGES();
      tp.PrivilegeCount = 1;
      tp.Privilege.Luid = luid;
      tp.Privilege.Attributes = 2;
      if (!AdjustTokenPrivileges(token, false, ref tp, 0, IntPtr.Zero, IntPtr.Zero))
        throw new Win32Exception(Marshal.GetLastWin32Error());
      int err = Marshal.GetLastWin32Error();
      if (err != 0) throw new Win32Exception(err);
    } finally {
      CloseHandle(token);
    }
  }

  public static byte[] Read(string name, string guid) {
    EnablePrivilege();
    byte[] buf = new byte[4096];
    uint attrs;
    uint n = GetFirmwareEnvironmentVariableEx(name, guid, buf, (uint)buf.Length, out attrs);
    if (n == 0) {
      int err = Marshal.GetLastWin32Error();
      if (err == 203) return null; // ERROR_ENVVAR_NOT_FOUND
      throw new Win32Exception(err);
    }
    byte[] outBuf = new byte[n];
    Array.Copy(buf, outBuf, (int)n);
    return outBuf;
  }
}
'@

function Show-Var([string]$n) {
  try {
    $b = [MojitoFwVar]::Read($n, $Guid)
    if ($null -eq $b) { Write-Output ("{0}: <not found>" -f $n); return }
    if ($n -eq 'MojitoEbsBoot' -and $b.Length -ge 4) {
      Write-Output ("{0}: {1} (0x{2:x8})" -f $n, [BitConverter]::ToUInt32($b, 0), [BitConverter]::ToUInt32($b, 0))
      return
    }
    # ASCII records stored with a trailing NUL.
    $s = [Text.Encoding]::ASCII.GetString($b).TrimEnd([char]0, "`r", "`n")
    Write-Output ("{0}: {1}" -f $n, $s)
  } catch {
    Write-Output ("{0}: ERROR {1}" -f $n, $_.Exception.Message)
  }
}

if ($Name -ne '') { Show-Var $Name }
else {
  Show-Var 'MojitoEbsBoot'
  Show-Var 'MojitoEbsDiag'
  Show-Var 'MojitoEbsPrev'
  Show-Var 'MojitoEbsRaw'
}
