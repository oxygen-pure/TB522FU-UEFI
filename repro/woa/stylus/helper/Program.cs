using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Storage.Streams;

// MojitoPen.exe - user-session helper for the Lenovo Tab Pen Pro 2 on mojito:
//   * reads the touchfilm gesture reports (HID report ID 2, COL02)
//   * enables touchfilm on the pen over FE41 when the pen (re)connects
//   * writes last gesture / touchfilm status to Services\mojito_pen\Status
//   * optionally maps gestures to Windows shortcuts (Parameters values)
// The pen BLE address is read from nxbt's registry parameters (PenLo/PenHi),
// never compiled into the executable.
class Program
{
    const string StatusKey = @"SYSTEM\CurrentControlSet\Services\mojito_pen\Status";
    const string ParamsKey = @"SYSTEM\CurrentControlSet\Services\mojito_pen\Parameters";
    const string NxbtKey = @"SYSTEM\CurrentControlSet\Services\nxbt\Parameters";
    const string PenDevicePath = @"\\.\MojitoPen";
    const uint IoctlPenActivity = 0x222504;
    const string LogPath = @"C:\ProgramData\MojitoPen\MojitoPen.log";
    const string ControlCenterExe = @"C:\Program Files\MojitoControlCenter\MojitoControlCenter.exe";

    static readonly int[] Usages = {
        0x0600, 0x0601, 0x0602, 0x0603, 0x0604, 0x0605, 0x0606, 0x0607,
        0x0610, 0x0611, 0x0612, 0x0613, 0x0614, 0x0615, 0x0616, 0x0617,
        0x0618, 0x0619, 0x0620, 0x0623, 0x0624
    };

    static volatile bool _touchfilmWanted = true;
    static int _gestureCount;
    static int _hidActivity;

    // ---------- logging / registry ----------
    static readonly object LogLock = new();
    static void Log(string s)
    {
        try
        {
            lock (LogLock)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(LogPath)!);
                File.AppendAllText(LogPath, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} {s}\r\n", Encoding.UTF8);
            }
        }
        catch { }
    }
    static uint ReadDword(string subkey, string name, uint def)
    {
        try
        {
            using var k = Registry.LocalMachine.OpenSubKey(subkey, false);
            if (k?.GetValue(name) is int i) return unchecked((uint)i);
            if (k?.GetValue(name) is uint u) return u;
        }
        catch { }
        return def;
    }
    static bool WriteDword(string subkey, string name, uint value)
    {
        try
        {
            using var k = Registry.LocalMachine.CreateSubKey(subkey);
            if (k is null) return false;
            k.SetValue(name, unchecked((int)value), RegistryValueKind.DWord);
            return true;
        }
        catch (Exception ex) { Log("REG_DWORD_ERR " + name + " " + ex.Message); return false; }
    }
    static bool WriteString(string subkey, string name, string value)
    {
        try
        {
            using var k = Registry.LocalMachine.CreateSubKey(subkey);
            if (k is null) return false;
            k.SetValue(name, value, RegistryValueKind.String);
            return true;
        }
        catch (Exception ex) { Log("REG_SZ_ERR " + name + " " + ex.Message); return false; }
    }
    static uint UnixNow() => (uint)DateTimeOffset.UtcNow.ToUnixTimeSeconds();

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, IntPtr inBuf, uint inSize, out uint outBuf, uint outSize, out uint ret, IntPtr overlapped);
    static bool TryPenActivity(out uint value)
    {
        value = 0;
        using var h = CreateFile(PenDevicePath, 0x80000000u | 0x40000000u, 1u | 2u, IntPtr.Zero, 3u, 0x80u, IntPtr.Zero);
        if (h.IsInvalid) return false;
        return DeviceIoControl(h, IoctlPenActivity, IntPtr.Zero, 0, out value, 4, out uint ret, IntPtr.Zero) && ret == 4;
    }

    // ---------- mojito_pen driver service ----------
    [StructLayout(LayoutKind.Sequential)]
    struct SERVICE_STATUS { public uint dwServiceType, dwCurrentState, dwControlsAccepted, dwWin32ExitCode, dwServiceSpecificExitCode, dwCheckPoint, dwWaitHint; }
    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern IntPtr OpenSCManager(string? machineName, string? databaseName, uint desiredAccess);
    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern IntPtr OpenService(IntPtr scm, string serviceName, uint desiredAccess);
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool StartService(IntPtr service, int argc, IntPtr argv);
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool QueryServiceStatus(IntPtr service, out SERVICE_STATUS status);
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool CloseServiceHandle(IntPtr handle);

    static void EnsurePenDriverLoop()
    {
        while (true)
        {
            try
            {
                IntPtr scm = OpenSCManager(null, null, 1 /* SC_MANAGER_CONNECT */);
                if (scm != IntPtr.Zero)
                {
                    IntPtr svc = OpenService(scm, "mojito_pen", 0x4 | 0x10 /* QUERY_STATUS|START */);
                    if (svc != IntPtr.Zero)
                    {
                        bool ok = QueryServiceStatus(svc, out var st);
                        if (ok && st.dwCurrentState != 4 /* RUNNING */)
                        {
                            bool started = StartService(svc, 0, IntPtr.Zero);
                            Log($"PEN_DRIVER_START started={started} err={Marshal.GetLastWin32Error()}");
                        }
                        CloseServiceHandle(svc);
                    }
                    CloseServiceHandle(scm);
                }
            }
            catch (Exception ex) { Log("PEN_DRIVER_ERR " + ex.Message); }
            Thread.Sleep(30000);
        }
    }

    // ---------- HID enumeration / raw input ----------
    const uint DIGCF_PRESENT = 0x2, DIGCF_DEVICEINTERFACE = 0x10;
    const uint GENERIC_READ = 0x80000000;
    const uint FILE_SHARE_READ = 1, FILE_SHARE_WRITE = 2;
    const uint OPEN_EXISTING = 3;
    static readonly IntPtr INVALID_HANDLE_VALUE = new IntPtr(-1);

    [StructLayout(LayoutKind.Sequential)]
    struct SP_DEVICE_INTERFACE_DATA { public uint cbSize; public Guid InterfaceClassGuid; public uint Flags; public IntPtr Reserved; }
    [StructLayout(LayoutKind.Sequential)]
    struct HIDD_ATTRIBUTES { public uint Size; public ushort VendorID; public ushort ProductID; public ushort VersionNumber; }

    [DllImport("hid.dll")] static extern void HidD_GetHidGuid(out Guid guid);
    [DllImport("hid.dll", SetLastError = true)] static extern bool HidD_GetAttributes(SafeHandle h, ref HIDD_ATTRIBUTES attr);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr SetupDiGetClassDevs(ref Guid ClassGuid, IntPtr Enumerator, IntPtr hwndParent, uint Flags);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiEnumDeviceInterfaces(IntPtr DeviceInfoSet, IntPtr DeviceInfoData, ref Guid InterfaceClassGuid, uint MemberIndex, ref SP_DEVICE_INTERFACE_DATA DeviceInterfaceData);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDeviceInterfaceDetail(IntPtr DeviceInfoSet, ref SP_DEVICE_INTERFACE_DATA DeviceInterfaceData, IntPtr DeviceInterfaceDetailData, uint DeviceInterfaceDetailDataSize, out uint RequiredSize, IntPtr DeviceInfoData);
    [DllImport("setupapi.dll", SetLastError = true)] static extern bool SetupDiDestroyDeviceInfoList(IntPtr DeviceInfoSet);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool ReadFile(SafeFileHandle h, byte[] buf, uint n, out uint read, IntPtr ov);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool CloseHandle(IntPtr h);

    static string? FindPenCol02()
    {
        Guid g; HidD_GetHidGuid(out g);
        IntPtr set = SetupDiGetClassDevs(ref g, IntPtr.Zero, IntPtr.Zero, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == INVALID_HANDLE_VALUE) return null;
        string? fallback = null;
        try
        {
            uint i = 0;
            while (true)
            {
                var did = new SP_DEVICE_INTERFACE_DATA { cbSize = (uint)Marshal.SizeOf<SP_DEVICE_INTERFACE_DATA>() };
                if (!SetupDiEnumDeviceInterfaces(set, IntPtr.Zero, ref g, i++, ref did)) break;
                SetupDiGetDeviceInterfaceDetail(set, ref did, IntPtr.Zero, 0, out uint need, IntPtr.Zero);
                if (need == 0) continue;
                IntPtr buf = Marshal.AllocHGlobal((int)need);
                try
                {
                    Marshal.WriteInt32(buf, 8);
                    if (!SetupDiGetDeviceInterfaceDetail(set, ref did, buf, need, out _, IntPtr.Zero)) continue;
                    string path = Marshal.PtrToStringUni(IntPtr.Add(buf, 4)) ?? "";
                    string lp = path.ToLowerInvariant();
                    bool penPath = lp.Contains("vid&0117ef") || lp.Contains("pid&622e") || lp.Contains("00001812");
                    if (!penPath) continue;
                    using var h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, IntPtr.Zero, OPEN_EXISTING, 0, IntPtr.Zero);
                    ushort vid = 0, pid = 0;
                    if (!h.IsInvalid)
                    {
                        var a = new HIDD_ATTRIBUTES { Size = (uint)Marshal.SizeOf<HIDD_ATTRIBUTES>() };
                        if (HidD_GetAttributes(h, ref a)) { vid = a.VendorID; pid = a.ProductID; }
                    }
                    bool pen = (vid == 0x17EF && pid == 0x622E) || penPath;
                    if (!pen) continue;
                    if (lp.Contains("col02")) return path;
                    fallback ??= path;
                }
                finally { Marshal.FreeHGlobal(buf); }
            }
        }
        finally { SetupDiDestroyDeviceInfoList(set); }
        return fallback;
    }

    static void HidLoop()
    {
        while (true)
        {
            string? path = FindPenCol02();
            if (path is null) { Thread.Sleep(2000); continue; }
            using var h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, IntPtr.Zero, OPEN_EXISTING, 0, IntPtr.Zero);
            if (h.IsInvalid)
            {
                Log($"HID_OPEN_FAIL err={Marshal.GetLastWin32Error()}");
                Thread.Sleep(2000);
                continue;
            }
            Log("HID_OPEN " + path);
            WriteDword(StatusKey, "PenHidConnected", 1);
            _touchfilmWanted = true;
            byte[] buf = new byte[64];
            while (ReadFile(h, buf, (uint)buf.Length, out uint n, IntPtr.Zero))
            {
                if (n >= 4 && buf[0] == 0x02) HandleReport(buf, (int)n);
            }
            Log($"HID_READ_END err={Marshal.GetLastWin32Error()}");
            WriteDword(StatusKey, "PenHidConnected", 0);
            Thread.Sleep(1000);
        }
    }

    static void HandleReport(byte[] buf, int n)
    {
        uint bits = (uint)(buf[1] | (buf[2] << 8) | (buf[3] << 16));
        if (bits == 0) return;
        // Any touchfilm report (including the grip/wake usage 0x0605 that is
        // not mapped to an action) means the pen is being handled; signal the
        // refresh helper so it can arm 120 Hz before the tip touches the panel.
        int activity = Interlocked.Increment(ref _hidActivity);
        if (TryPenActivity(out uint driverActivity))
        {
            if (driverActivity > 0) { _hidActivity = (int)driverActivity; activity = (int)driverActivity; }
        }
        else
        {
            WriteDword(StatusKey, "HidActivity", (uint)activity);
            WriteDword(StatusKey, "HidActivityTime", UnixNow());
        }
        for (int i = 0; i < Usages.Length; i++)
        {
            if ((bits & (1u << i)) == 0) continue;
            OnGesture(Usages[i], bits);
        }
    }

    static string UsageName(int u) => u switch
    {
        0x0600 => "单击",
        0x0601 => "双击",
        0x0612 => "下滑",
        0x0613 => "上滑",
        0x0619 => "捏压按下",
        0x0620 => "捏压松开",
        0x0623 => "笔尾按下",
        0x0624 => "笔尾松开",
        _ => $"0x{u:X4}"
    };

    static bool IsActionGesture(int u) => u is 0x0601 or 0x0612 or 0x0613 or 0x0619 or 0x0623;

    static void OnGesture(int usage, uint bits)
    {
        var now = UnixNow();
        string name = UsageName(usage);
        Log($"GESTURE 0x{usage:X4} {name} bits=0x{bits:X6}");
        WriteDword(StatusKey, "GestureRawLast", (uint)usage);
        if (!IsActionGesture(usage)) return;
        int count = Interlocked.Increment(ref _gestureCount);
        WriteDword(StatusKey, "GestureLast", (uint)usage);
        WriteString(StatusKey, "GestureName", name);
        WriteDword(StatusKey, "GestureTime", now);
        WriteDword(StatusKey, "GestureCount", (uint)count);
        if (ReadDword(ParamsKey, "ActionEnable", 1) == 0) return;
        uint action = usage switch
        {
            0x0601 => ReadDword(ParamsKey, "DoubleTapAction", 7),
            0x0613 => ReadDword(ParamsKey, "SwipeUpAction", 3),
            0x0612 => ReadDword(ParamsKey, "SwipeDownAction", 4),
            0x0619 => ReadDword(ParamsKey, "SqueezeAction", 0),
            0x0623 => ReadDword(ParamsKey, "TailAction", 0),
            _ => 0
        };
        if (action != 0) RunAction(action, name);
    }

    // ---------- keyboard / app actions ----------
    [DllImport("user32.dll", SetLastError = true)]
    static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    const uint KEYEVENTF_EXTENDEDKEY = 0x1, KEYEVENTF_KEYUP = 0x2;

    static void KeyDown(byte vk, bool ext = false) => keybd_event(vk, 0, ext ? KEYEVENTF_EXTENDEDKEY : 0, UIntPtr.Zero);
    static void KeyUp(byte vk, bool ext = false) => keybd_event(vk, 0, (ext ? KEYEVENTF_EXTENDEDKEY : 0) | KEYEVENTF_KEYUP, UIntPtr.Zero);
    static void Combo(params byte[] keys)
    {
        foreach (var k in keys) KeyDown(k);
        Thread.Sleep(30);
        for (int i = keys.Length - 1; i >= 0; i--) KeyUp(keys[i]);
    }
    static void Tap(byte vk, bool ext = false)
    {
        KeyDown(vk, ext); Thread.Sleep(30); KeyUp(vk, ext);
    }

    static void RunAction(uint action, string gesture)
    {
        try
        {
            switch (action)
            {
                case 1: Combo(0x11, 0x43); break;              // Ctrl+C
                case 2: Combo(0x11, 0x56); break;              // Ctrl+V
                case 3: Tap(0x21, true); break;                // PageUp
                case 4: Tap(0x22, true); break;                // PageDown
                case 5: Tap(0xAF, true); break;                // VolumeUp
                case 6: Tap(0xAE, true); break;                // VolumeDown
                case 7: OpenControlCenter(); break;
                case 8: Combo(0x11, 0x5A); break;              // Ctrl+Z
                case 9: Combo(0x5B, 0x10, 0x53); break;        // Win+Shift+S
                case 10: Tap(0xB3, true); break;               // Play/Pause
                case 11: Tap(0xB0, true); break;               // Next track
                case 12: Tap(0xB1, true); break;               // Previous track
                case 13: Tap(0xAD, true); break;               // Mute
                case 14: Combo(0x5B, 0x44); break;             // Win+D show desktop
                case 15: Combo(0x5B, 0x09); break;             // Win+Tab task view
                default: Log($"ACTION_UNKNOWN {action}"); return;
            }
            Log($"ACTION {action} for {gesture}");
        }
        catch (Exception ex) { Log("ACTION_ERR " + ex.Message); }
    }

    static void OpenControlCenter()
    {
        if (!File.Exists(ControlCenterExe)) { Log("CC_MISSING " + ControlCenterExe); return; }
        var psi = new System.Diagnostics.ProcessStartInfo(ControlCenterExe) { UseShellExecute = true, WorkingDirectory = Path.GetDirectoryName(ControlCenterExe)! };
        System.Diagnostics.Process.Start(psi);
    }

    // ---------- touchfilm (FE41) enable ----------
    static string Hex(IBuffer buf)
    {
        var r = DataReader.FromBuffer(buf);
        var b = new byte[r.UnconsumedBufferLength];
        r.ReadBytes(b);
        return BitConverter.ToString(b).Replace("-", "");
    }

    static async Task<bool> WriteFe41(GattCharacteristic ch, byte[] bytes)
    {
        var w = new DataWriter();
        w.WriteBytes(bytes);
        var buf = w.DetachBuffer();
        var res = await ch.WriteValueAsync(buf, GattWriteOption.WriteWithResponse).AsTask().WaitAsync(TimeSpan.FromSeconds(4));
        Log($"FE41_WRITE {Convert.ToHexString(bytes)} status={res}");
        return res == GattCommunicationStatus.Success;
    }

    static async Task TryReadBattery(IReadOnlyList<GattDeviceService> services)
    {
        try
        {
            var svc = services.FirstOrDefault(s => s.Uuid.ToString().ToLowerInvariant().StartsWith("0000180f"));
            if (svc == null) return;
            var cr = await svc.GetCharacteristicsAsync(BluetoothCacheMode.Cached).AsTask().WaitAsync(TimeSpan.FromSeconds(4));
            if (cr.Status != GattCommunicationStatus.Success || cr.Characteristics == null) return;
            var ch = cr.Characteristics.FirstOrDefault(c => c.Uuid.ToString().ToLowerInvariant().StartsWith("00002a19"));
            if (ch == null) return;
            GattReadResult? rr = null;
            foreach (var mode in new[] { BluetoothCacheMode.Cached, BluetoothCacheMode.Uncached })
            {
                try
                {
                    rr = await ch.ReadValueAsync(mode).AsTask().WaitAsync(TimeSpan.FromSeconds(4));
                    if (rr.Status == GattCommunicationStatus.Success) break;
                }
                catch { }
            }
            if (rr == null || rr.Status != GattCommunicationStatus.Success || rr.Value == null) return;
            var rdr = DataReader.FromBuffer(rr.Value);
            if (rdr.UnconsumedBufferLength < 1) return;
            byte b = rdr.ReadByte();
            if (b <= 100)
            {
                WriteDword(StatusKey, "BleBattery", b);
                WriteDword(StatusKey, "BleBatteryTime", UnixNow());
                Log($"BLE_BATTERY {b}");
            }
        }
        catch (Exception ex) { Log("BLE_BATTERY_ERR " + ex.Message); }
    }

    static async Task<bool> TryEnableTouchfilm()
    {
        uint lo = ReadDword(NxbtKey, "PenLo", 0);
        uint hi = ReadDword(NxbtKey, "PenHi", 0);
        if (lo == 0 && hi == 0) { Log("TOUCHFILM_NO_ADDR"); return false; }
        ulong addr = ((ulong)hi << 32) | lo;
        BluetoothLEDevice? dev = null;
        try
        {
            dev = await BluetoothLEDevice.FromBluetoothAddressAsync(addr, BluetoothAddressType.Public).AsTask().WaitAsync(TimeSpan.FromSeconds(4));
            if (dev == null) { Log("TOUCHFILM_NO_DEV"); return false; }
            if (dev.ConnectionStatus != BluetoothConnectionStatus.Connected)
            {
                Log($"TOUCHFILM_DISCONNECTED {dev.ConnectionStatus}");
                return false;
            }
            var sr = await dev.GetGattServicesAsync(BluetoothCacheMode.Cached).AsTask().WaitAsync(TimeSpan.FromSeconds(5));
            if (sr.Status != GattCommunicationStatus.Success || sr.Services == null) { Log($"TOUCHFILM_SVC {sr.Status}"); return false; }
            await TryReadBattery(sr.Services);
            var fe40 = sr.Services.FirstOrDefault(s => s.Uuid.ToString().ToLowerInvariant().StartsWith("0000fe40"));
            if (fe40 == null) { Log("TOUCHFILM_NO_FE40"); return false; }
            var cr = await fe40.GetCharacteristicsAsync(BluetoothCacheMode.Cached).AsTask().WaitAsync(TimeSpan.FromSeconds(5));
            if (cr.Status != GattCommunicationStatus.Success || cr.Characteristics == null) { Log($"TOUCHFILM_CHAR {cr.Status}"); return false; }
            var fe41 = cr.Characteristics.FirstOrDefault(c => c.Uuid.ToString().ToLowerInvariant().StartsWith("0000fe41"));
            if (fe41 == null) { Log("TOUCHFILM_NO_FE41"); return false; }
            var ack = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
            var acks = new List<string>();
            fe41.ValueChanged += (_, e) =>
            {
                try
                {
                    string h = Hex(e.CharacteristicValue);
                    lock (acks) acks.Add(h);
                    if (h.StartsWith("08063F") && h.EndsWith("01")) ack.TrySetResult(h);
                }
                catch { }
            };
            try
            {
                var sub = await fe41.WriteClientCharacteristicConfigurationDescriptorAsync(GattClientCharacteristicConfigurationDescriptorValue.Notify).AsTask().WaitAsync(TimeSpan.FromSeconds(4));
                Log($"FE41_SUB {sub}");
            }
            catch (Exception ex) { Log("FE41_SUB_ERR " + ex.Message); }
            if (!await WriteFe41(fe41, new byte[] { 0x08, 0x05 })) return false;
            await Task.Delay(500);
            if (!await WriteFe41(fe41, new byte[] { 0x08, 0x06, 0x3F })) return false;
            string ackHex = "";
            var completed = await Task.WhenAny(ack.Task, Task.Delay(2500));
            if (completed == ack.Task) ackHex = ack.Task.Result;
            string allAcks;
            lock (acks) allAcks = string.Join(",", acks);
            Log("TOUCHFILM_ACK " + ackHex + " all=" + allAcks);
            bool ok = ackHex.StartsWith("08063F") && ackHex.EndsWith("01");
            if (ok)
            {
                WriteDword(StatusKey, "TouchfilmEnabled", 1);
                WriteDword(StatusKey, "TouchfilmTime", UnixNow());
                WriteString(StatusKey, "TouchfilmCmd", "08 05 / 08 06 3F");
            }
            return ok;
        }
        catch (Exception ex) { Log("TOUCHFILM_ERR " + ex.GetType().Name + ": " + ex.Message); return false; }
        finally { try { dev?.Dispose(); } catch { } }
    }

    static async Task TouchfilmLoop()
    {
        while (true)
        {
            if (!_touchfilmWanted) { await Task.Delay(500); continue; }
            bool ok = await TryEnableTouchfilm();
            if (ok) { _touchfilmWanted = false; Log("TOUCHFILM_ENABLED"); }
            else await Task.Delay(3000);
        }
    }

    [STAThread]
    static int Main(string[] args)
    {
        try
        {
            Log("START");
            // Initialize defaults only if absent, so user/Control Center changes persist.
            _gestureCount = (int)ReadDword(StatusKey, "GestureCount", 0);
            _hidActivity = (int)ReadDword(StatusKey, "HidActivity", 0);
            WriteDword(StatusKey, "HidActivity", (uint)_hidActivity);
            foreach (var kv in new (string, uint)[] {
                ("DoubleTapAction", 7), ("SwipeUpAction", 3), ("SwipeDownAction", 4),
                ("SqueezeAction", 0), ("TailAction", 0), ("ActionEnable", 1) })
            {
                try
                {
                    using var k = Registry.LocalMachine.OpenSubKey(ParamsKey, false);
                    if (k?.GetValue(kv.Item1) is null)
                    {
                        using var kw = Registry.LocalMachine.CreateSubKey(ParamsKey);
                        kw?.SetValue(kv.Item1, unchecked((int)kv.Item2), RegistryValueKind.DWord);
                    }
                }
                catch { }
            }
            var drv = new Thread(EnsurePenDriverLoop) { IsBackground = true, Name = "MojitoPenDriver" };
            drv.Start();
            var hid = new Thread(HidLoop) { IsBackground = true, Name = "MojitoPenHid" };
            hid.Start();
            TouchfilmLoop().GetAwaiter().GetResult();
            return 0;
        }
        catch (Exception ex)
        {
            Log("FATAL " + ex);
            return 1;
        }
    }
}
