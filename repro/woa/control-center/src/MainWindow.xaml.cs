using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Windowing;
using Microsoft.Win32;
using System;
using System.Diagnostics;
using System.Collections.Generic;
using System.IO;
using Line = Microsoft.UI.Xaml.Shapes.Line;
using System.Runtime.InteropServices;
using Windows.Graphics;

namespace MojitoControlCenter;

public sealed partial class MainWindow : Window
{
    private const string BattKey = @"SYSTEM\CurrentControlSet\Services\mojito_batt\Parameters";
    private const string UrsKey = @"SYSTEM\CurrentControlSet\Enum\ACPI\QCOM0C8B\0\Device Parameters";
    private const string LinkDir = @"C:\ProgramData\MojitoLink";
    private const string CcKey = @"SYSTEM\CurrentControlSet\Services\MojitoControlCenter\Parameters";
    private const string TouchStatusKey = @"SYSTEM\CurrentControlSet\Services\mojito_touch\Status";
    private const string PenStatusKey = @"SYSTEM\CurrentControlSet\Services\mojito_pen\Status";
    private const string PenParamsKey = @"SYSTEM\CurrentControlSet\Services\mojito_pen\Parameters";
    private const uint IOCTL_MJTR = 0x222080;
    private const uint IOCTL_TOUCH_BUMP_MODE = 0x222404;
    private const uint CMD_APPLY = 1;
    private const uint CMD_STATUS = 2;
    private const int MB_OK = 0x0, MB_YESNO = 0x4, MB_ICONERROR = 0x10, MB_ICONQUESTION = 0x20, MB_ICONINFORMATION = 0x40, IDYES = 6;
    private static readonly uint[] PenActionCodes = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    private static readonly string[] PenActionLabels = {
        "无操作", "复制 Ctrl+C", "粘贴 Ctrl+V", "PageUp", "PageDown",
        "音量+", "音量-", "打开控制中心", "撤销 Ctrl+Z", "截图 Win+Shift+S",
        "播放/暂停", "下一曲", "上一曲", "静音", "显示桌面 Win+D", "任务视图 Win+Tab"
    };

    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromSeconds(2) };
    private DispatcherTimer? _chargeDebounce;
    private bool _loading = true;
    private bool _updatingSliders;
    private bool _updatingRate;
    private bool _loadingPenActions;
    private readonly Dictionary<uint, Windows.Foundation.Point> _penTestLast = new();
    private int _penTestSegments;
    private IntPtr _hwnd;

    public MainWindow()
    {
        InitializeComponent();
        InitPenActions();
        LoadPenActions();
        Title = "Mojito 控制中心";
        try { SystemBackdrop = new MicaBackdrop(); } catch { }
        try { _hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this); } catch { _hwnd = IntPtr.Zero; }
        try
        {
            uint dpi = _hwnd != IntPtr.Zero ? GetDpiForWindow(_hwnd) : 96;
            if (dpi == 0) dpi = 96;
            int w = 1200 * (int)dpi / 96;
            int h = 820 * (int)dpi / 96;
            AppWindow.Resize(new SizeInt32(w, h));
            var area = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary);
            if (area is not null)
            {
                var wa = area.WorkArea;
                AppWindow.Move(new PointInt32(
                    wa.X + Math.Max(0, (wa.Width - w) / 2),
                    wa.Y + Math.Max(0, (wa.Height - h) / 2)));
            }
        }
        catch { }

        _loading = true;
        LoadChargeControls();
        LoadDynamicRefresh();
        try
        {
            var keep = ReadKeepAwake();
            KeepAwakeToggle.IsOn = keep;
            KeepAwakeStatusText.Text = keep ? "已启用：插电与电池都不自动关闭屏幕" : "未启用：由 Windows 电源设置管理";
        }
        catch { }
        _loading = false;

        UpdateChargeControlsEnabled();
        UpdateChargeValueLabels();
        UpdateRefreshView(true);
        ApplySavedRefreshIfNeeded();
        RefreshLive();
        ShowPage("overview");

        _timer.Tick += (_, _) => RefreshLive();
        _timer.Start();
    }

    // ---------- navigation ----------
    private void Nav_SelectionChanged(NavigationView sender, NavigationViewSelectionChangedEventArgs args)
    {
        if (Nav is null) return;
        var tag = (args.SelectedItemContainer?.Tag as string) ?? "overview";
        ShowPage(tag);
    }

    private void ShowPage(string tag)
    {
        if (PageOverview is null) return;
        PageOverview.Visibility = tag == "overview" ? Visibility.Visible : Visibility.Collapsed;
        PageBattery.Visibility = tag == "battery" ? Visibility.Visible : Visibility.Collapsed;
        PageDisplay.Visibility = tag == "display" ? Visibility.Visible : Visibility.Collapsed;
        PageStylus.Visibility = tag == "stylus" ? Visibility.Visible : Visibility.Collapsed;
        PageUsb.Visibility = tag == "usb" ? Visibility.Visible : Visibility.Collapsed;
        try { ContentScroller.ChangeView(null, 0, null, true); } catch { }
    }

    // ---------- registry helpers ----------
    private static bool TryReadDword(string subkey, string name, out uint value)
    {
        value = 0;
        try
        {
            using var k = Registry.LocalMachine.OpenSubKey(subkey, false);
            if (k?.GetValue(name) is int i) { value = unchecked((uint)i); return true; }
            if (k?.GetValue(name) is uint u) { value = u; return true; }
        }
        catch { }
        return false;
    }

    private static uint ReadDword(string subkey, string name, uint def)
        => TryReadDword(subkey, name, out var v) ? v : def;

    private static string ReadString(string subkey, string name, string def)
    {
        try
        {
            using var k = Registry.LocalMachine.OpenSubKey(subkey, false);
            if (k?.GetValue(name) is string s) return s;
        }
        catch { }
        return def;
    }

    private static string PenActionName(uint action) => action switch
    {
        0 => "无操作",
        1 => "复制 Ctrl+C",
        2 => "粘贴 Ctrl+V",
        3 => "PageUp",
        4 => "PageDown",
        5 => "音量+",
        6 => "音量-",
        7 => "打开控制中心",
        8 => "撤销 Ctrl+Z",
        9 => "截图 Win+Shift+S",
        10 => "播放/暂停",
        11 => "下一曲",
        12 => "上一曲",
        13 => "静音",
        14 => "显示桌面 Win+D",
        15 => "任务视图 Win+Tab",
        _ => $"动作 {action}"
    };

    private void InitPenActions()
    {
        foreach (var cb in new[] { PenActionDouble, PenActionSwipeUp, PenActionSwipeDown, PenActionSqueeze, PenActionTail })
            cb.ItemsSource = PenActionLabels;
    }

    private static void SetPenActionCombo(ComboBox cb, uint action)
    {
        int idx = Array.IndexOf(PenActionCodes, action);
        cb.SelectedIndex = idx >= 0 ? idx : 0;
    }

    private void LoadPenActions()
    {
        _loadingPenActions = true;
        try
        {
            PenActionEnableToggle.IsOn = ReadDword(PenParamsKey, "ActionEnable", 1) != 0;
            SetPenActionCombo(PenActionDouble, ReadDword(PenParamsKey, "DoubleTapAction", 7));
            SetPenActionCombo(PenActionSwipeUp, ReadDword(PenParamsKey, "SwipeUpAction", 3));
            SetPenActionCombo(PenActionSwipeDown, ReadDword(PenParamsKey, "SwipeDownAction", 4));
            SetPenActionCombo(PenActionSqueeze, ReadDword(PenParamsKey, "SqueezeAction", 0));
            SetPenActionCombo(PenActionTail, ReadDword(PenParamsKey, "TailAction", 0));
        }
        finally { _loadingPenActions = false; }
    }

    private void PenAction_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_loadingPenActions || sender is not ComboBox cb || cb.SelectedIndex < 0) return;
        if (cb.Tag is not string key) return;
        uint code = PenActionCodes[Math.Min(cb.SelectedIndex, PenActionCodes.Length - 1)];
        WriteDwordCreate(PenParamsKey, key, code);
        UpdatePenView();
    }

    private void PenActionEnable_Toggled(object sender, RoutedEventArgs e)
    {
        if (_loadingPenActions) return;
        WriteDwordCreate(PenParamsKey, "ActionEnable", PenActionEnableToggle.IsOn ? 1u : 0u);
    }

    private void PenActionReset_Click(object sender, RoutedEventArgs e)
    {
        _loadingPenActions = true;
        try
        {
            WriteDwordCreate(PenParamsKey, "ActionEnable", 1);
            WriteDwordCreate(PenParamsKey, "DoubleTapAction", 7);
            WriteDwordCreate(PenParamsKey, "SwipeUpAction", 3);
            WriteDwordCreate(PenParamsKey, "SwipeDownAction", 4);
            WriteDwordCreate(PenParamsKey, "SqueezeAction", 0);
            WriteDwordCreate(PenParamsKey, "TailAction", 0);
            LoadPenActions();
        }
        finally { _loadingPenActions = false; }
        UpdatePenView();
    }

    private static bool WriteDword(string subkey, string name, uint value)
    {
        try
        {
            using var k = Registry.LocalMachine.OpenSubKey(subkey, true);
            if (k is null) return false;
            k.SetValue(name, unchecked((int)value), RegistryValueKind.DWord);
            return true;
        }
        catch { return false; }
    }

    private static bool WriteDwordCreate(string subkey, string name, uint value)
    {
        try
        {
            using var k = Registry.LocalMachine.CreateSubKey(subkey);
            if (k is null) return false;
            k.SetValue(name, unchecked((int)value), RegistryValueKind.DWord);
            return true;
        }
        catch { return false; }
    }

    // ---------- battery & charge limit ----------
    private void LoadChargeControls()
    {
        _loading = true;
        int enable = (int)ReadDword(BattKey, "ChargeLimitEnable", 0);
        int start = (int)ReadDword(BattKey, "ChargeLimitStart", 75);
        int end = (int)ReadDword(BattKey, "ChargeLimitEnd", 80);
        start = Math.Clamp(start, 50, 95);
        end = Math.Clamp(end, 55, 100);
        if (start >= end) start = Math.Max(50, end - 5);
        ChargeToggle.IsOn = enable != 0;
        StartSlider.Value = start;
        EndSlider.Value = end;
        _loading = false;
    }

    private void UpdateChargeControlsEnabled()
    {
        StartSlider.IsEnabled = ChargeToggle.IsOn;
        EndSlider.IsEnabled = ChargeToggle.IsOn;
    }

    private void UpdateChargeValueLabels()
    {
        if (StartValueText is null) return;
        StartValueText.Text = $"{(int)StartSlider.Value}%";
        EndValueText.Text = $"{(int)EndSlider.Value}%";
    }

    private void ChargeToggle_Toggled(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        UpdateChargeControlsEnabled();
        ScheduleChargeSave();
    }

    private void ChargeSlider_ValueChanged(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (_loading || _updatingSliders) return;
        _updatingSliders = true;
        int s = RoundTo5(StartSlider.Value);
        int end = RoundTo5(EndSlider.Value);
        if (s >= end)
        {
            if (ReferenceEquals(sender, StartSlider))
            {
                end = Math.Min(100, s + 5);
                EndSlider.Value = end;
            }
            else
            {
                s = Math.Max(50, end - 5);
                StartSlider.Value = s;
            }
        }
        StartSlider.Value = s;
        EndSlider.Value = end;
        _updatingSliders = false;
        UpdateChargeValueLabels();
        ScheduleChargeSave();
    }

    private static int RoundTo5(double v) => (int)(Math.Round(v / 5.0) * 5);

    private void ScheduleChargeSave()
    {
        if (_chargeDebounce is null)
        {
            _chargeDebounce = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(350) };
            _chargeDebounce.Tick += (_, _) =>
            {
                _chargeDebounce?.Stop();
                ApplyChargeSettings();
            };
        }
        ChargeSaveText.Text = "正在保存...";
        _chargeDebounce.Stop();
        _chargeDebounce.Start();
    }

    private void ApplyChargeSettings()
    {
        int enable = ChargeToggle.IsOn ? 1 : 0;
        int start = RoundTo5(StartSlider.Value);
        int end = RoundTo5(EndSlider.Value);
        if (start >= end)
        {
            ChargeSaveText.Text = "恢复充电电量必须低于停止充电电量";
            return;
        }
        bool ok = WriteDword(BattKey, "ChargeLimitEnable", (uint)enable)
               && WriteDword(BattKey, "ChargeLimitEnd", (uint)end)
               && WriteDword(BattKey, "ChargeLimitStart", (uint)start);
        ChargeSaveText.Text = ok
            ? $"已保存 {DateTime.Now:HH:mm:ss}，等待驱动应用"
            : "保存失败：无法写入 mojito_batt 参数（需要管理员权限）";
        UpdateChargeView();
    }

    private static string Hex(uint v) => "0x" + v.ToString("X");

    private void UpdateChargeView()
    {
        uint en = ReadDword(BattKey, "ChargeLimitEnable", 0);
        uint limEnd = ReadDword(BattKey, "ChargeLimitEnd", 80);
        uint limStart = ReadDword(BattKey, "ChargeLimitStart", 75);
        uint seen = ReadDword(BattKey, "ChargeCtrlSeen", 0);
        uint lastOk = ReadDword(BattKey, "ChargeLastOk", 0);
        uint ack = ReadDword(BattKey, "ChargeAck", 0);
        uint fails = ReadDword(BattKey, "ChargeFails", 0);
        uint res = ReadDword(BattKey, "ChargeResult", 0);
        uint cmdEnd = ReadDword(BattKey, "ChargeCmdTarget", unchecked((uint)-1));
        uint cmdStart = ReadDword(BattKey, "ChargeCmdStart", unchecked((uint)-1));
        uint ctrlEnd = ReadDword(BattKey, "ChargeCtrlEnd", 0);
        uint ctrlStart = ReadDword(BattKey, "ChargeCtrlStart", 0);

        var lines = new System.Text.StringBuilder();
        lines.Append(en != 0 ? $"设置：停止 {limEnd}% / 恢复 {limStart}%\n" : "设置：不限制（充满 100%）\n");
        if ((seen & 0x06000000) == 0x06000000)
        {
            if (en == 0 && ctrlEnd == 100 && ctrlStart >= 95)
                lines.Append("ADSP 回报：不限制（阈值目标 100% / 95%，允许充满；ADSP Enable=1 为固件常态）\n");
            else
                lines.Append($"ADSP 回报：停止 {ctrlEnd}% / 恢复 {ctrlStart}%\n");
        }
        else if (cmdEnd != unchecked((uint)-1))
            lines.Append($"已下发目标：停止 {cmdEnd}% / 恢复 {cmdStart}%（等待 ADSP 回报）\n");
        else
            lines.Append("ADSP 回报：等待驱动读取\n");
        if (lastOk == 1) lines.Append(en != 0 ? $"驱动状态：已应用（Ack={ack}）" : $"驱动状态：已应用，不限制充电（Ack={ack}）");
        else if (fails > 0) lines.Append($"驱动状态：下发失败 ×{fails}（Result={Hex(res)}）");
        else lines.Append($"驱动状态：等待下发（Ack={ack}）");
        if (ChargeDiagText is not null) ChargeDiagText.Text = lines.ToString();
        if (OvChargeLimit is not null)
            OvChargeLimit.Text = en != 0 ? $"上限 {limEnd}% · 恢复 {limStart}%" : "不限制（充满 100%）";
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct SystemPowerStatus
    {
        public byte ACLineStatus;
        public byte BatteryFlag;
        public byte BatteryLifePercent;
        public byte SystemStatusFlag;
        public uint BatteryLifeTime;
        public uint BatteryFullLifeTime;
    }

    [DllImport("kernel32.dll")]
    private static extern bool GetSystemPowerStatus(out SystemPowerStatus status);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int MessageBoxW(IntPtr hWnd, string text, string caption, uint type);

    [DllImport("user32.dll")]
    private static extern uint GetDpiForWindow(IntPtr hWnd);

    private void UpdateBatteryView()
    {
        if (!GetSystemPowerStatus(out var s))
        {
            BatBigPct.Text = "--%";
            BatState.Text = "读取电池失败";
            return;
        }
        int pct = s.BatteryLifePercent <= 100 ? s.BatteryLifePercent : -1;
        bool charging = (s.BatteryFlag & 8) != 0;
        string state = charging ? "充电中" : (s.ACLineStatus == 1 ? "已接通电源" : "使用电池");
        if (s.BatteryFlag == 255) state = s.ACLineStatus == 1 ? "已接通电源" : "使用电池";
        string pctText = pct >= 0 ? $"{pct}%" : "--%";
        if (BatBigPct is not null)
        {
            BatBigPct.Text = pctText;
            BatState.Text = state;
            BatBar.Value = pct >= 0 ? pct : 0;
            BatDetail.Text = $"{(s.ACLineStatus == 1 ? "已接通电源" : "电池供电")} · 充电上限参考右侧设置";
            OvBatteryPct.Text = pctText;
            OvBatteryStatus.Text = state;
        }
    }

    // ---------- display / refresh rate ----------
    [StructLayout(LayoutKind.Sequential)]
    private struct MjtRefreshReq
    {
        public uint Cmd, Rate, Status, HookInstalled, HookMode, HookCalls, LastHookRate;
        public uint ApplyCalls, LastApplyRate, LastApplyResult, Busy, QcomEntryWord;
        public uint Dsi0H, Dsi0V, Dsi0Tot, Dsi0Hs, Dsi0Vs;
        public uint Intf1Ctl, Intf1Hsync, Intf1Period, Intf1Vpulse, Intf1Vstart, Intf1Vend, Intf1Hctl, Intf1Data, Intf1Frame, Intf2Ctl;
        public uint PllLo, PllMid, PllHi, PllStatus;
        public uint LastHookMatched, LastHookFrameBefore, LastHookFrameAfter;
        public uint Reserved0, Reserved1, Reserved2, Reserved3;
        public ulong QcomBase, HookAddr, HookCtx, HookDisp;
        public uint HookCtxRefresh, HookD1004, HookD1008, HookD1244, HookD1248, HookD3E0;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DEVMODEW
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 32)] public char[] dmDeviceName;
        public ushort dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
        public uint dmFields;
        public int dmPositionX, dmPositionY;
        public uint dmDisplayOrientation, dmDisplayFixedOutput;
        public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 32)] public char[] dmFormName;
        public ushort dmLogPixels;
        public uint dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
        public uint dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight;
    }

    private readonly record struct TimingMatch(uint Rate, uint H, uint V, uint Tot, uint VPeriod, uint PllLo, uint PllMid, uint PllHi);

    private static readonly TimingMatch[] RateTable =
    {
        new(144, 0x02400040u, 0x0a360036u, 0x0a4f0267u, 0x0018d080u, 0xd5u, 0xb8u, 0x02u),
        new(120, 0x025a005au, 0x0b120112u, 0x0b2b02a9u, 0x001dc338u, 0x48u, 0xabu, 0x02u),
        new(90,  0x02ea00eau, 0x0a360036u, 0x0a4f03d9u, 0x0027b820u, 0xecu, 0xc3u, 0x02u),
        new(60,  0x025a005au, 0x0b120112u, 0x165702a9u, 0x003b8670u, 0x48u, 0xabu, 0x02u),
        new(30,  0x025a005au, 0x0b120112u, 0x2caf02a9u, 0x00770ce0u, 0x48u, 0xabu, 0x02u),
    };

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr template);

    [DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern bool EnumDisplaySettingsW(string? deviceName, uint modeNum, ref DEVMODEW devMode);

    [DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern int ChangeDisplaySettingsExW(string? deviceName, ref DEVMODEW devMode, IntPtr hwnd, uint flags, IntPtr lParam);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool DeviceIoControl(IntPtr h, uint ioctl, ref MjtRefreshReq inBuf, int inSize,
                                               ref MjtRefreshReq outBuf, int outSize, out int ret, IntPtr overlapped);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool DeviceIoControl(IntPtr h, uint ioctl, IntPtr inBuf, int inSize,
                                               out uint outBuf, int outSize, out int ret, IntPtr overlapped);

    [DllImport("kernel32.dll")]
    private static extern bool CloseHandle(IntPtr h);

    private static bool RefreshIoctl(ref MjtRefreshReq r)
    {
        IntPtr h = CreateFileW(@"\\.\MjtRefresh", 0x80000000u | 0x40000000u, 3u, IntPtr.Zero, 3u, 0x80u, IntPtr.Zero);
        if (h == new IntPtr(-1))
        {
            r.Status = 0xFFFF0000u | ((uint)Marshal.GetLastWin32Error() & 0xFFFFu);
            return false;
        }
        bool ok = DeviceIoControl(h, IOCTL_MJTR, ref r, Marshal.SizeOf<MjtRefreshReq>(), ref r, Marshal.SizeOf<MjtRefreshReq>(), out _, IntPtr.Zero);
        if (!ok) r.Status = 0xFFFF0000u | ((uint)Marshal.GetLastWin32Error() & 0xFFFFu);
        CloseHandle(h);
        return ok;
    }

    private static uint DetectRate(in MjtRefreshReq r)
    {
        foreach (var m in RateTable)
        {
            if (r.Dsi0H == m.H && r.Dsi0V == m.V && r.Dsi0Tot == m.Tot &&
                r.Intf1Period == m.VPeriod && r.PllLo == m.PllLo && r.PllMid == m.PllMid && r.PllHi == m.PllHi)
                return m.Rate;
        }
        return 0;
    }

    private static uint ReadHardwareRate(out uint status)
    {
        var r = new MjtRefreshReq { Cmd = CMD_STATUS };
        status = 0;
        if (!RefreshIoctl(ref r)) { status = r.Status; return 0; }
        status = r.Status;
        return DetectRate(r);
    }

    private static bool TryTouchBumpMode()
    {
        IntPtr h = CreateFileW(@"\\.\MojitoTouch", 0x80000000u | 0x40000000u, 3u, IntPtr.Zero, 3u, 0x80u, IntPtr.Zero);
        if (h == new IntPtr(-1)) return false;
        bool ok = DeviceIoControl(h, IOCTL_TOUCH_BUMP_MODE, IntPtr.Zero, 0, out _, 4, out _, IntPtr.Zero);
        CloseHandle(h);
        return ok;
    }

    private static void BumpModeSwitch()
    {
        if (TryTouchBumpMode()) return;
        uint seq = ReadDword(TouchStatusKey, "ModeSwitchSeq", 0);
        WriteDword(TouchStatusKey, "ModeSwitchSeq", seq + 1);
    }

    private static bool TryApplyNativeRate(uint rate, out int result)
    {
        result = 0;
        if (rate != 30 && rate != 60 && rate != 90 && rate != 120 && rate != 144) return false;
        var dm = new DEVMODEW
        {
            dmDeviceName = new char[32],
            dmFormName = new char[32],
            dmSize = (ushort)Marshal.SizeOf<DEVMODEW>()
        };
        if (!EnumDisplaySettingsW(null, 0xFFFFFFFFu /* ENUM_CURRENT_SETTINGS */, ref dm))
        {
            result = Marshal.GetLastWin32Error();
            return false;
        }
        bool changing = dm.dmPelsWidth != 3840 || dm.dmPelsHeight != 2560 || dm.dmDisplayFrequency != rate;
        dm.dmPelsWidth = 3840;
        dm.dmPelsHeight = 2560;
        dm.dmDisplayFrequency = rate;
        dm.dmFields = 0x400000u /* DM_DISPLAYFREQUENCY */ | 0x80000u /* DM_PELSWIDTH */ | 0x100000u /* DM_PELSHEIGHT */;
        if (changing) BumpModeSwitch();
        // Persist only 144 Hz as the Windows boot mode.  Cold-booting directly
        // at a non-144 mode (notably 120 Hz) leaves the panel black with
        // backlight because the boot mode set runs before the qcom hook is
        // installed; the helper applies the saved rate natively after logon.
        uint flags = rate == 144 ? 0x00000001u /* CDS_UPDATEREGISTRY */ : 0u;
        result = ChangeDisplaySettingsExW(null, ref dm, IntPtr.Zero, flags, IntPtr.Zero);
        return result == 0;
    }

    private void ApplyRefreshRate(uint rate)
    {
        if (TryApplyNativeRate(rate, out int rc))
        {
            bool saved = WriteDwordCreate(CcKey, "RefreshRate", rate);
            saved &= WriteDwordCreate(CcKey, "BaseRefreshRate", rate);
            RefreshStatusText.Text = $"已切换到 {rate} Hz（Windows 原生显示模式）" + (saved ? " · 已记住，下次启动自动应用" : " · 保存失败");
            RefreshCurrentText.Text = $"{rate} Hz";
            OvRefreshRate.Text = $"{rate} Hz";
        }
        else
        {
            RefreshStatusText.Text = $"切换失败（rc=0x{rc:X8}）；请确认 mojito_refresh 原生钩子在运行";
            UpdateRefreshView(false);
        }
    }

    private static int ReadSavedRefreshRate()
    {
        uint v = ReadDword(CcKey, "RefreshRate", 0);
        return (v == 30 || v == 60 || v == 90 || v == 120 || v == 144) ? (int)v : 0;
    }

    private void ApplySavedRefreshIfNeeded()
    {
        int saved = ReadSavedRefreshRate();
        if (saved == 0) return;
        uint cur = ReadHardwareRate(out _);
        if (cur != 0 && cur != (uint)saved)
        {
            ApplyRefreshRate((uint)saved);
            UpdateRefreshView(false);
        }
    }

    private void Rate_Checked(object sender, RoutedEventArgs e)
    {
        if (_loading || _updatingRate || sender is not RadioButton rb) return;
        if (uint.TryParse(rb.Tag as string, out var rate)) ApplyRefreshRate(rate);
    }

    private void UpdateRefreshView(bool initial)
    {
        uint rate = ReadHardwareRate(out uint status);
        if (rate == 0)
        {
            if (initial) RefreshStatusText.Text = $"读取硬件刷新率失败（status=0x{status:X8}）";
            return;
        }
        if (RefreshCurrentText is not null)
        {
            RefreshCurrentText.Text = $"{rate} Hz";
            OvRefreshRate.Text = $"{rate} Hz";
        }
        _updatingRate = true;
        Rate30.IsChecked = rate == 30;
        Rate60.IsChecked = rate == 60;
        Rate90.IsChecked = rate == 90;
        Rate120.IsChecked = rate == 120;
        Rate144.IsChecked = rate == 144;
        _updatingRate = false;
        if (initial && string.IsNullOrEmpty(RefreshStatusText.Text))
            RefreshStatusText.Text = "已读取当前硬件时序";
    }

    private void LoadDynamicRefresh()
    {
        bool on = ReadDword(CcKey, "DynamicRefresh", 1) != 0;
        DynamicRefreshToggle.IsOn = on;
        UpdateDynamicRefreshStatus(on);
    }

    private void UpdateDynamicRefreshStatus(bool on)
    {
        DynamicRefreshStatusText.Text = on
            ? "已开启：用电池且刷新率选 144 Hz 时，8 秒无操作降到 60 Hz，操作时升到 120 Hz"
            : "已关闭：始终使用上方选择的刷新率";
    }

    private void DynamicRefresh_Toggled(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        bool on = DynamicRefreshToggle.IsOn;
        if (WriteDwordCreate(CcKey, "DynamicRefresh", on ? 1u : 0u))
            UpdateDynamicRefreshStatus(on);
        else
            DynamicRefreshStatusText.Text = "保存动态刷新设置失败";
    }

    // ---------- keep display awake ----------
    [DllImport("powrprof.dll")]
    private static extern uint PowerGetActiveScheme(IntPtr root, out IntPtr schemeGuid);
    [DllImport("powrprof.dll")]
    private static extern uint PowerReadACValueIndex(IntPtr root, ref Guid scheme, ref Guid subGroup, ref Guid setting, out uint value);
    [DllImport("powrprof.dll")]
    private static extern uint PowerReadDCValueIndex(IntPtr root, ref Guid scheme, ref Guid subGroup, ref Guid setting, out uint value);
    [DllImport("powrprof.dll")]
    private static extern uint PowerWriteACValueIndex(IntPtr root, ref Guid scheme, ref Guid subGroup, ref Guid setting, uint value);
    [DllImport("powrprof.dll")]
    private static extern uint PowerWriteDCValueIndex(IntPtr root, ref Guid scheme, ref Guid subGroup, ref Guid setting, uint value);
    [DllImport("powrprof.dll")]
    private static extern uint PowerSetActiveScheme(IntPtr root, ref Guid scheme);
    [DllImport("kernel32.dll")]
    private static extern IntPtr LocalFree(IntPtr h);
    [DllImport("user32.dll")]
    private static extern IntPtr SendMessageTimeoutW(IntPtr hwnd, uint msg, UIntPtr wParam, IntPtr lParam, uint flags, uint timeout, out UIntPtr result);

    private static readonly Guid SubVideo = new("7516b95f-f776-4464-8c53-06167f40cc99");
    private static readonly Guid VideoIdle = new("3c0bc021-c8a8-4e07-a973-6b14cbcb2b7e");

    private static bool TryGetScheme(out Guid scheme)
    {
        scheme = Guid.Empty;
        if (PowerGetActiveScheme(IntPtr.Zero, out var p) != 0 || p == IntPtr.Zero) return false;
        try { scheme = Marshal.PtrToStructure<Guid>(p); return true; }
        finally { LocalFree(p); }
    }

    private static bool ReadKeepAwake()
    {
        if (!TryGetScheme(out var scheme)) return false;
        var sub = SubVideo; var idle = VideoIdle;
        if (PowerReadACValueIndex(IntPtr.Zero, ref scheme, ref sub, ref idle, out var ac) != 0) return false;
        if (PowerReadDCValueIndex(IntPtr.Zero, ref scheme, ref sub, ref idle, out var dc) != 0) return false;
        return ac == 0 && dc == 0;
    }

    private static bool SetKeepAwake(bool enabled)
    {
        if (!TryGetScheme(out var scheme)) return false;
        var sub = SubVideo; var idle = VideoIdle;
        uint v = enabled ? 0u : 300u;
        if (PowerWriteACValueIndex(IntPtr.Zero, ref scheme, ref sub, ref idle, v) != 0) return false;
        if (PowerWriteDCValueIndex(IntPtr.Zero, ref scheme, ref sub, ref idle, v) != 0) return false;
        return PowerSetActiveScheme(IntPtr.Zero, ref scheme) == 0;
    }

    private void KeepAwake_Toggled(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        bool ok = SetKeepAwake(KeepAwakeToggle.IsOn);
        KeepAwakeStatusText.Text = ok
            ? (KeepAwakeToggle.IsOn ? "已启用：插电与电池都不自动关闭屏幕" : "已关闭常亮：屏幕 5 分钟后自动关闭")
            : "设置电源超时失败";
        if (!ok)
        {
            _loading = true;
            KeepAwakeToggle.IsOn = !KeepAwakeToggle.IsOn;
            _loading = false;
        }
    }

    // ---------- USB mode ----------
    private static uint ReadUsbRole()
    {
        // DesiredRole is written by the manual-role service and survives the
        // URS driver/Windows rewriting the volatile RoleSwitchMode value.
        uint desired = ReadDword(@"SYSTEM\CurrentControlSet\Services\MojitoLink\Parameters", "DesiredRole", 0);
        if (desired == 1 || desired == 2) return desired;
        return ReadDword(UrsKey, "RoleSwitchMode", 2) == 1 ? 1u : 2u;
    }

    private static bool ServiceRunning()
    {
        try { return Process.GetProcessesByName("mojito_link").Length > 0; }
        catch { return false; }
    }

    private void UpdateUsbView()
    {
        uint role = ReadUsbRole();
        bool svc = ServiceRunning();
        string mode = role == 1 ? "外设模式（USB Host）" : "连接电脑（USB 设备）";
        if (UsbCurrentRoleText is not null)
        {
            UsbCurrentRoleText.Text = mode;
            UsbServiceStatus.Text = svc ? "服务：运行中" : "服务：未运行";
            OvUsbMode.Text = role == 1 ? "外设模式" : "连接电脑";
            OvUsbSub.Text = role == 1 ? "鼠标 / 手机可用；PC link 关闭" : "PC link 可用（1209:8752）";
        }
    }

    private void SwitchUsbMode(bool wantHost)
    {
        uint current = ReadUsbRole();
        uint target = wantHost ? 1u : 2u;
        string targetName = wantHost ? "外设模式（USB Host）" : "连接电脑（USB 设备）";
        if (!ServiceRunning())
        {
            MessageBoxW(_hwnd, "MojitoLink 服务未运行，无法切换 USB 模式。", "Mojito 控制中心", MB_OK | MB_ICONERROR);
            return;
        }
        string msg = current == target
            ? $"当前已经是{targetName}。\n\n将重启设备以重新初始化 USB 连接，是否继续？"
            : (wantHost
                ? "将切换到外设模式（USB Host）：鼠标、手机可用，PC link 关闭。\n\n切换需要重启设备，是否继续？"
                : "将切换到连接电脑（USB 设备）：PC link 可用，鼠标/手机不可用。\n\n切换需要重启设备，是否继续？");
        if (MessageBoxW(_hwnd, msg, "Mojito 控制中心", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
        try
        {
            Directory.CreateDirectory(LinkDir);
            string flag = wantHost ? "force_host.flag" : "force_function.flag";
            string other = wantHost ? "force_function.flag" : "force_host.flag";
            try { File.Delete(Path.Combine(LinkDir, other)); } catch { }
            File.WriteAllText(Path.Combine(LinkDir, flag), "control-center");
            MessageBoxW(_hwnd, $"已请求切换到{targetName}，设备将在几秒内重启。", "Mojito 控制中心", MB_OK | MB_ICONINFORMATION);
            Close();
        }
        catch (Exception ex)
        {
            MessageBoxW(_hwnd, "写入切换请求失败：" + ex.Message, "Mojito 控制中心", MB_OK | MB_ICONERROR);
        }
    }

    private void RebootNow()
    {
        try
        {
            Process.Start(new ProcessStartInfo("shutdown.exe", "/r /t 2 /f")
            {
                CreateNoWindow = true,
                UseShellExecute = false,
                WindowStyle = ProcessWindowStyle.Hidden
            });
            MessageBoxW(_hwnd, "设备将在几秒内重启。", "Mojito 控制中心", MB_OK | MB_ICONINFORMATION);
            Close();
        }
        catch (Exception ex)
        {
            MessageBoxW(_hwnd, "请求重启失败：" + ex.Message, "Mojito 控制中心", MB_OK | MB_ICONERROR);
        }
    }

    private void ConnectPc_Click(object sender, RoutedEventArgs e) => SwitchUsbMode(false);
    private void HostMode_Click(object sender, RoutedEventArgs e) => SwitchUsbMode(true);
    private void RebootDevice_Click(object sender, RoutedEventArgs e)
    {
        if (MessageBoxW(_hwnd, "将重启设备以重新初始化 USB 与硬件状态。\n请先保存工作，是否继续？", "Mojito 控制中心", MB_YESNO | MB_ICONQUESTION) == IDYES)
            RebootNow();
    }

    // ---------- stylus ----------
    private void UpdatePenView()
    {
        uint frames = ReadDword(TouchStatusKey, "PenFrames", 0);
        uint tailFrames = ReadDword(TouchStatusKey, "PenTailFrames", 0);
        uint tailReports = ReadDword(TouchStatusKey, "PenTailReports", 0);
        uint reports = ReadDword(TouchStatusKey, "PenReports", 0);
        uint fmt = ReadDword(TouchStatusKey, "PenFormatByte", 0xFF);
        uint touchBattery = ReadDword(TouchStatusKey, "PenBattery", 0);
        uint byte77 = ReadDword(TouchStatusKey, "PenByte77", 0);
        uint touchInfo = ReadDword(TouchStatusKey, "PenTouchInfo", 0);
        uint pressure = ReadDword(TouchStatusKey, "PenPressure", 0);
        uint dist = ReadDword(TouchStatusKey, "PenDistance", 0);
        uint rawX = ReadDword(TouchStatusKey, "PenRawX", 0);
        uint rawY = ReadDword(TouchStatusKey, "PenRawY", 0);
        int tiltX = unchecked((int)ReadDword(TouchStatusKey, "PenTiltX", 0));
        int tiltY = unchecked((int)ReadDword(TouchStatusKey, "PenTiltY", 0));
        uint idValid = ReadDword(TouchStatusKey, "PenIdValid", 0);
        uint idType = ReadDword(TouchStatusKey, "PenIdType", 0);
        uint idVid = ReadDword(TouchStatusKey, "PenIdVid", 0);
        uint idPid = ReadDword(TouchStatusKey, "PenIdPid", 0);
        uint idSn = ReadDword(TouchStatusKey, "PenIdSn", 0);

        uint cpsPresent = ReadDword(PenStatusKey, "Present", 0);
        uint cpsDocked = ReadDword(PenStatusKey, "Docked", 0);
        uint cpsCharging = ReadDword(PenStatusKey, "Charging", 0);
        uint cpsSoc = ReadDword(PenStatusKey, "Soc", 0xFF);
        uint cpsState = ReadDword(PenStatusKey, "ChargeState", 0xFF);
        uint bleBattery = ReadDword(PenStatusKey, "BleBattery", 0xFF);
        uint hallRaw = ReadDword(PenStatusKey, "HallRaw", 0);
        uint hallNear = ReadDword(PenStatusKey, "HallNear", 0);
        uint power = ReadDword(PenStatusKey, "Power", 0);
        uint tf = ReadDword(PenStatusKey, "TouchfilmEnabled", 0);
        uint gLast = ReadDword(PenStatusKey, "GestureLast", 0);
        uint gRaw = ReadDword(PenStatusKey, "GestureRawLast", 0);
        string gName = ReadString(PenStatusKey, "GestureName", "");
        uint gTime = ReadDword(PenStatusKey, "GestureTime", 0);
        uint gCount = ReadDword(PenStatusKey, "GestureCount", 0);
        uint rate = ReadHardwareRate(out _);

        bool docked = cpsPresent != 0 || cpsDocked != 0;
        bool hasCpsBattery = docked && cpsSoc <= 100;
        bool hasBleBattery = bleBattery <= 100;
        bool touchHasBattery = (frames > 0 || tailFrames > 0) && touchBattery <= 100;
        uint battery = 0;
        bool hasBattery = false;
        bool batteryFromCps = false;
        bool batteryFromBle = false;
        if (hasCpsBattery) { battery = cpsSoc; hasBattery = true; batteryFromCps = true; }
        else if (hasBleBattery) { battery = bleBattery; hasBattery = true; batteryFromBle = true; }
        else if (touchHasBattery) { battery = touchBattery; hasBattery = true; }
        string pctText = hasBattery ? $"{battery}%" : "--%";

        string chargeStateName = cpsState switch
        {
            0 => "未充电",
            1 => "充电中",
            2 => "已充满",
            3 => "高温停充",
            4 => "低温停充",
            5 => "电量过低",
            _ => cpsCharging != 0 ? "充电中" : "未知"
        };
        string state;
        if (docked) state = cpsCharging != 0 ? "磁吸充电中" : (cpsState == 2 ? "磁吸已充满" : "磁吸在位");
        else if (hasBattery) state = "手写笔已连接";
        else if (frames > 0 || tailFrames > 0) state = "已收到手写笔报告";
        else state = "未检测到手写笔";

        string srcDesc = batteryFromCps ? "磁吸充电" : (batteryFromBle ? "蓝牙" : "触摸报告");
        string detail = hasBattery ? $"电量 {battery}%（{srcDesc}）" : "将笔放在磁吸位或用笔书写以更新电量";
        if (tf != 0) detail += " · 触膜手势已启用";
        if (gLast != 0)
            detail += $" · 上次手势 {(string.IsNullOrEmpty(gName) ? $"0x{gLast:X4}" : gName)}（累计 {gCount} 次）";

        string idText = (idValid != 0 && (idVid != 0xFFFF || idPid != 0xFFFF))
            ? $"笔 ID：type={idType} VID=0x{idVid:X4} PID=0x{idPid:X4} SN=0x{idSn:X6}"
            : "笔 ID：未识别（当前固件返回占位/空数据）";
        string diag =
            $"硬件时序 {rate} Hz · 触摸报告 {reports} 帧 · 最近格式 0x{fmt:X2} · 原始坐标 ({rawX},{rawY}) · 距离 {dist}\n" +
            $"笔尖 {frames} 帧 · 笔尾 {tailFrames} 帧（{tailReports} 报告）· 压力 {pressure} · 倾斜 {tiltX}°/{tiltY}° · 笔身传感 0x{byte77:X2} / touch_info={touchInfo}\n" +
            $"电量：BLE {(bleBattery <= 100 ? $"{bleBattery}%" : "--")} · CPS {(cpsSoc <= 100 ? $"{cpsSoc}%" : "--")} · 触摸 {(touchBattery <= 100 ? $"{touchBattery}%" : "--")}（当前显示 {pctText}）\n" +
            $"磁吸：Present={cpsPresent} Docked={cpsDocked} Charging={cpsCharging} ChargeState=0x{cpsState:X2} HallRaw={hallRaw} HallNear={hallNear} Power={power}\n" +
            $"触膜/手势：TouchfilmEnabled={tf} GestureRawLast=0x{gRaw:X4}\n{idText}";

        if (PenBatteryBig is not null)
        {
            PenBatteryBig.Text = pctText;
            PenBar.Value = hasBattery ? battery : 0;
            PenState.Text = state;
            PenDetail.Text = detail;
            OvPenStatus.Text = hasBattery ? $"手写笔 {pctText}" : "手写笔未连接";
            OvPenDetail.Text = docked ? (cpsCharging != 0 ? "磁吸充电中" : "磁吸在位") :
                (hasBattery ? "蓝牙已连接 · 120 Hz 时序" : "120 Hz 时序下使用手写笔");
        }
        if (PenDiagText is not null) PenDiagText.Text = diag;
        if (PenRefreshStatus is not null)
            PenRefreshStatus.Text = rate == 120 ? "当前已是 120 Hz 手写笔模式" :
                $"当前硬件时序 {rate} Hz；切换到 120 Hz 后手写笔才可用";
        if (PenGestureText is not null)
        {
            uint now = (uint)DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            string ago = gTime == 0 ? "" : (now <= gTime ? "刚刚" :
                (now - gTime < 60 ? $"{now - gTime} 秒前" :
                (now - gTime < 3600 ? $"{(now - gTime) / 60} 分钟前" : $"{(now - gTime) / 3600} 小时前")));
            string last = gLast == 0 ? "尚未收到手势" :
                $"上次手势：{(string.IsNullOrEmpty(gName) ? $"0x{gLast:X4}" : gName)}（0x{gLast:X4}）· {ago} · 累计 {gCount} 次";
            string map = $"动作映射：双击 {PenActionName(ReadDword(PenParamsKey, "DoubleTapAction", 7))} · " +
                $"上滑 {PenActionName(ReadDword(PenParamsKey, "SwipeUpAction", 3))} · " +
                $"下滑 {PenActionName(ReadDword(PenParamsKey, "SwipeDownAction", 4))} · " +
                $"捏压 {PenActionName(ReadDword(PenParamsKey, "SqueezeAction", 0))} · " +
                $"笔尾 {PenActionName(ReadDword(PenParamsKey, "TailAction", 0))}";
            PenGestureText.Text = (tf != 0 ? "触膜手势：已启用（MojitoPen 助手已连接）" : "触膜手势：未启用（等待 MojitoPen 助手连接手写笔）") +
                "\n" + last + "\n" + map;
        }
        if (PenChargeText is not null)
        {
            if (docked)
            {
                PenChargeText.Text = $"磁吸就位：是 · {chargeStateName}" + (hasBattery ? $" · 笔身电量 {battery}%" : "");
            }
            else
            {
                PenChargeText.Text = "笔未在磁吸位（或 mojito_pen 驱动尚未运行）；笔不在磁吸位时充电线圈断电，当前电量仍来自手写笔自身报告。";
            }
        }
    }

    private void PenTest_Pressed(object sender, PointerRoutedEventArgs e)
    {
        var pt = e.GetCurrentPoint(PenTestCanvas);
        _penTestLast[e.Pointer.PointerId] = pt.Position;
        PenTestSurface.CapturePointer(e.Pointer);
        PenTestStatus.Text = $"{e.Pointer.PointerDeviceType} · 压力 {pt.Properties.Pressure:0.00} · 坐标 ({pt.Position.X:0}, {pt.Position.Y:0})";
        e.Handled = true;
    }

    private void PenTest_Moved(object sender, PointerRoutedEventArgs e)
    {
        var pt = e.GetCurrentPoint(PenTestCanvas);
        if (_penTestLast.TryGetValue(e.Pointer.PointerId, out var last))
        {
            var pos = pt.Position;
            if (Math.Abs(pos.X - last.X) + Math.Abs(pos.Y - last.Y) > 0.5)
            {
                float press = Math.Clamp(pt.Properties.Pressure, 0f, 1f);
                var line = new Line
                {
                    X1 = last.X, Y1 = last.Y, X2 = pos.X, Y2 = pos.Y,
                    Stroke = new SolidColorBrush(Microsoft.UI.Colors.DodgerBlue),
                    StrokeThickness = 1.0 + press * 8.0
                };
                PenTestCanvas.Children.Add(line);
                _penTestLast[e.Pointer.PointerId] = pos;
                _penTestSegments++;
                if (_penTestSegments > 5000)
                {
                    PenTestCanvas.Children.Clear();
                    _penTestSegments = 0;
                }
            }
        }
        PenTestStatus.Text = $"{e.Pointer.PointerDeviceType} · 压力 {pt.Properties.Pressure:0.00} · 坐标 ({pt.Position.X:0}, {pt.Position.Y:0})";
        e.Handled = true;
    }

    private void PenTest_Released(object sender, PointerRoutedEventArgs e)
    {
        _penTestLast.Remove(e.Pointer.PointerId);
        PenTestSurface.ReleasePointerCapture(e.Pointer);
        var pt = e.GetCurrentPoint(PenTestCanvas);
        PenTestStatus.Text = $"{e.Pointer.PointerDeviceType} · 已抬起 · 坐标 ({pt.Position.X:0}, {pt.Position.Y:0})";
        e.Handled = true;
    }

    private void PenTestClear_Click(object sender, RoutedEventArgs e)
    {
        PenTestCanvas.Children.Clear();
        _penTestLast.Clear();
        _penTestSegments = 0;
        PenTestStatus.Text = "已清空，等待输入…";
    }

    private void SetPenRate(uint rate)
    {
        ApplyRefreshRate(rate);
        uint cur = ReadHardwareRate(out _);
        PenRefreshStatus.Text = cur == rate
            ? (rate == 120 ? "已切换到 120 Hz 手写笔模式" : "已切换到 144 Hz（手写笔不可用）")
            : "切换失败，请确认 mojito_refresh 原生钩子在运行";
        UpdatePenView();
    }

    private void PenMode120_Click(object sender, RoutedEventArgs e) => SetPenRate(120);
    private void PenMode144_Click(object sender, RoutedEventArgs e) => SetPenRate(144);

    // ---------- quick actions & timers ----------
    private void SleepDisplay_Click(object sender, RoutedEventArgs e)
    {
        SendMessageTimeoutW(new IntPtr(0xFFFF), 0x0112, new UIntPtr(0xF170), new IntPtr(2), 2, 1000, out _);
    }

    private void OpenDisplaySettings_Click(object sender, RoutedEventArgs e)
    {
        try { Process.Start(new ProcessStartInfo("ms-settings:display") { UseShellExecute = true }); }
        catch { }
    }

    private void RefreshAll_Click(object sender, RoutedEventArgs e) => RefreshLive(true);

    private void RefreshLive(bool readChargeControls = false)
    {
        UpdateBatteryView();
        UpdateChargeView();
        UpdateRefreshView(false);
        UpdatePenView();
        UpdateUsbView();
    }
}
