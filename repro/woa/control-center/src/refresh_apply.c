/* MojitoRefreshApply: headless helper for the WinUI 3 control center.
 * Reads HKLM\SYSTEM\CurrentControlSet\Services\MojitoControlCenter\Parameters
 * and applies 30/60/90/120/144 Hz timing through \\.\MjtRefresh (IOCTL 0x222080).
 * On AC it applies the saved RefreshRate; on battery with saved RefreshRate=144
 * and DynamicRefresh=1 it uses BatteryActiveRate while there is recent user
 * input and BatteryIdleRate after BatteryIdleMs of inactivity.
 *
 * Pen priority (PenPriority=1, default): the TDDI only emits pen frames at the
 * native 120 Hz timing.  When the pen leaves the magnetic charger
 * (mojito_pen Status HallNear=0), when a touchfilm HID report arrives
 * (HidActivity increments, fast pickup hint) or when a TDDI pen block is seen,
 * the helper applies 120 Hz, asks mojito_touch to re-arm the pen engine
 * (Status PenArm) and holds 120 Hz until the pen is back on the charger.
 * BaseRefreshRate stores the user's real choice; while pen mode is active the
 * helper exposes RefreshRate=120 so Control Center's startup restore does not
 * force the base rate over live pen timing, and it reconciles the hardware
 * rate every 200 ms.  A manual rate change in Control Center updates
 * BaseRefreshRate and overrides pen mode until the next dock cycle. */
typedef unsigned long DWORD;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef long LONG;
typedef unsigned short wchar_t;
typedef const wchar_t *LPCWSTR;
typedef void *HANDLE;
#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(long long)-1)
#define HKEY_LOCAL_MACHINE ((HANDLE)(unsigned long long)0x80000002ULL)
#define KEY_READ 0x20019UL
#define KEY_SET_VALUE 0x0002UL
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1UL
#define FILE_SHARE_WRITE 2UL
#define OPEN_EXISTING 3UL
#define CREATE_ALWAYS 2UL
#define FILE_ATTRIBUTE_NORMAL 0x80UL

#include "mojito_touch_api.h"
#include "mojito_pen_api.h"

typedef struct {
  DWORD Cmd, Rate, Status, HookInstalled, HookMode, HookCalls, LastHookRate;
  DWORD ApplyCalls, LastApplyRate, LastApplyResult, Busy, QcomEntryWord;
  DWORD Dsi0H, Dsi0V, Dsi0Tot, Dsi0Hs, Dsi0Vs;
  DWORD Intf1Ctl, Intf1Hsync, Intf1Period, Intf1Vpulse, Intf1Vstart, Intf1Vend, Intf1Hctl, Intf1Data, Intf1Frame, Intf2Ctl;
  DWORD PllLo, PllMid, PllHi, PllStatus;
  DWORD LastHookMatched, LastHookFrameBefore, LastHookFrameAfter;
  DWORD Reserved0, Reserved1, Reserved2, Reserved3;
  unsigned long long QcomBase, HookAddr, HookCtx, HookDisp;
  DWORD HookCtxRefresh, HookD1004, HookD1008, HookD1244, HookD1248, HookD3E0;
} MJT_REFRESH_REQ;

typedef struct {
  BYTE ACLineStatus;
  BYTE BatteryFlag;
  BYTE BatteryLifePercent;
  BYTE SystemStatusFlag;
  DWORD BatteryLifeTime;
  DWORD BatteryFullLifeTime;
} SYSTEM_POWER_STATUS;

typedef struct {
  DWORD cbSize;
  DWORD dwTime;
} LASTINPUTINFO;

typedef struct {
  wchar_t dmDeviceName[32];
  WORD dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
  DWORD dmFields;
  long dmPositionX, dmPositionY;
  DWORD dmDisplayOrientation, dmDisplayFixedOutput;
  short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
  wchar_t dmFormName[32];
  WORD dmLogPixels;
  DWORD dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
  DWORD dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight;
} DEVMODEW;

__declspec(dllimport) long RegOpenKeyExW(HANDLE, LPCWSTR, DWORD, DWORD, HANDLE *);
__declspec(dllimport) long RegQueryValueExW(HANDLE, LPCWSTR, DWORD *, DWORD *, BYTE *, DWORD *);
__declspec(dllimport) long RegSetValueExW(HANDLE, LPCWSTR, DWORD, DWORD, const BYTE *, DWORD);
__declspec(dllimport) long RegCloseKey(HANDLE);
__declspec(dllimport) HANDLE CreateFileW(LPCWSTR, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL DeviceIoControl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) DWORD GetLastError(void);
__declspec(dllimport) BOOL CloseHandle(HANDLE);
__declspec(dllimport) DWORD SetFilePointer(HANDLE, long, long *, DWORD);
__declspec(dllimport) DWORD GetTickCount(void);
__declspec(dllimport) BOOL GetSystemPowerStatus(SYSTEM_POWER_STATUS *);
__declspec(dllimport) BOOL GetLastInputInfo(LASTINPUTINFO *);
__declspec(dllimport) void Sleep(DWORD);
__declspec(dllimport) void ExitProcess(DWORD);
__declspec(dllimport) BOOL EnumDisplaySettingsW(LPCWSTR, DWORD, DEVMODEW *);
__declspec(dllimport) long ChangeDisplaySettingsExW(LPCWSTR, DEVMODEW *, void *, DWORD, void *);

static void *memset(void *d, int c, unsigned long n) { BYTE *p = (BYTE *)d; while (n--) *p++ = (BYTE)c; return d; }
static char *put_u(char *p, DWORD v, int hex) {
  char t[16]; int n = 0;
  if (!v) { *p++ = '0'; return p; }
  while (v) { DWORD d = v % (hex ? 16 : 10); t[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= (hex ? 16 : 10); }
  while (n--) *p++ = t[n];
  return p;
}
static void log_line(const char *tag, DWORD rate, DWORD extra, BOOL ok) {
  char line[192]; char *p = line;
  while (*tag) *p++ = *tag++;
  p = put_u(p, rate, 0); const char *a = " extra="; while (*a) *p++ = *a++;
  p = put_u(p, extra, 0); const char *b = " ok="; while (*b) *p++ = *b++;
  *p++ = ok ? '1' : '0'; *p++ = '\n';
  HANDLE h = CreateFileW(L"C:\\Windows\\Temp\\mojito_refresh_apply.log", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, 4 /*OPEN_ALWAYS*/, FILE_ATTRIBUTE_NORMAL, 0);
  if (h != INVALID_HANDLE_VALUE) { DWORD w = 0; SetFilePointer(h, 0, 0, 2); WriteFile(h, line, (DWORD)(p - line), &w, 0); CloseHandle(h); }
}
static BOOL reg_read_dword(HANDLE k, LPCWSTR name, DWORD *out) {
  DWORD v = 0, len = 4, type = 0;
  if (!k || RegQueryValueExW(k, name, 0, &type, (BYTE *)&v, &len) != 0 ||
      type != 4 || len != 4) return FALSE;
  *out = v;
  return TRUE;
}
static DWORD reg_dword(HANDLE k, LPCWSTR name, DWORD def) {
  DWORD v = 0;
  return reg_read_dword(k, name, &v) ? v : def;
}
static BOOL reg_write_dword(HANDLE k, LPCWSTR name, DWORD v) {
  if (!k) return FALSE;
  return RegSetValueExW(k, name, 0, 4, (const BYTE *)&v, sizeof(v)) == 0;
}
static BOOL valid_rate(DWORD r) { return r == 30 || r == 60 || r == 90 || r == 120 || r == 144; }
static HANDLE touch_open(void) {
  return CreateFileW(MOJITO_TOUCH_DEVICE_PATH, GENERIC_READ | GENERIC_WRITE,
                     FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING,
                     FILE_ATTRIBUTE_NORMAL, 0);
}
static BOOL touch_query(MOJITO_TOUCH_QUERY *q) {
  DWORD ret = 0;
  HANDLE h;
  memset(q, 0, sizeof(*q));
  q->Size = sizeof(*q);
  h = touch_open();
  if (h == INVALID_HANDLE_VALUE) return FALSE;
  BOOL ok = DeviceIoControl(h, MOJITO_TOUCH_IOCTL_QUERY, 0, 0,
                            q, sizeof(*q), &ret, 0) &&
            ret >= sizeof(*q) && q->Version == MOJITO_TOUCH_API_VERSION;
  CloseHandle(h);
  return ok;
}
static BOOL touch_bump_mode(DWORD *outSeq) {
  DWORD ret = 0, seq = 0;
  HANDLE h = touch_open();
  if (h == INVALID_HANDLE_VALUE) return FALSE;
  BOOL ok = DeviceIoControl(h, MOJITO_TOUCH_IOCTL_BUMP_MODE, 0, 0,
                            &seq, sizeof(seq), &ret, 0) &&
            ret == sizeof(seq);
  CloseHandle(h);
  if (ok && outSeq) *outSeq = seq;
  return ok;
}
static BOOL touch_set_pen(DWORD want, DWORD arm, DWORD *outArm, DWORD *outAck) {
  MOJITO_TOUCH_PEN_CTL in, out;
  DWORD ret = 0;
  HANDLE h;
  memset(&in, 0, sizeof(in));
  memset(&out, 0, sizeof(out));
  in.Want = want;
  in.Arm = arm;
  h = touch_open();
  if (h == INVALID_HANDLE_VALUE) return FALSE;
  BOOL ok = DeviceIoControl(h, MOJITO_TOUCH_IOCTL_SET_PEN,
                            &in, 2 * sizeof(DWORD),
                            &out, sizeof(out), &ret, 0) &&
            ret >= sizeof(out);
  CloseHandle(h);
  if (ok) {
    if (outArm) *outArm = out.PenArm;
    if (outAck) *outAck = out.PenArmAck;
  }
  return ok;
}
static BOOL pen_query(MOJITO_PEN_QUERY *q) {
  DWORD ret = 0;
  HANDLE h;
  memset(q, 0, sizeof(*q));
  q->Size = sizeof(*q);
  h = CreateFileW(MOJITO_PEN_DEVICE_PATH, GENERIC_READ | GENERIC_WRITE,
                  FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING,
                  FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) return FALSE;
  BOOL ok = DeviceIoControl(h, MOJITO_PEN_IOCTL_QUERY, 0, 0,
                            q, sizeof(*q), &ret, 0) &&
            ret >= sizeof(*q) && q->Version == MOJITO_PEN_API_VERSION;
  CloseHandle(h);
  return ok;
}
static void bump_mode_switch(HANDLE touchSt) {
  DWORD v = 0;
  if (touch_bump_mode(&v)) return;
  if (!touchSt) return;
  if (!reg_read_dword(touchSt, L"ModeSwitchSeq", &v)) v = 0;
  (void)reg_write_dword(touchSt, L"ModeSwitchSeq", v + 1);
}
static BOOL apply_rate(DWORD rate) {
  MJT_REFRESH_REQ r; DWORD ret = 0, status = 0;
  memset(&r, 0, sizeof(r)); r.Cmd = 1; r.Rate = rate;
  HANDLE h = CreateFileW(L"\\\\.\\MjtRefresh", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) { log_line("apply rate=", rate, GetLastError(), FALSE); return FALSE; }
  if (!DeviceIoControl(h, 0x222080UL, &r, sizeof(r), &r, sizeof(r), &ret, 0)) status = 0xFFFF0000UL | (GetLastError() & 0xFFFFUL);
  CloseHandle(h);
  log_line("apply rate=", rate, status, status == 0);
  return status == 0;
}

static DWORD read_hw_rate(void) {
  MJT_REFRESH_REQ r;
  DWORD ret = 0;
  HANDLE h;
  memset(&r, 0, sizeof(r));
  r.Cmd = 2;
  h = CreateFileW(L"\\\\.\\MjtRefresh", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) return 0;
  if (!DeviceIoControl(h, 0x222080UL, &r, sizeof(r), &r, sizeof(r), &ret, 0)) r.Status = 0xFFFF0000UL | (GetLastError() & 0xFFFFUL);
  CloseHandle(h);
  if (r.Status != 0) return 0;
  if (r.Dsi0H == 0x02400040u && r.Dsi0V == 0x0a360036u && r.Dsi0Tot == 0x0a4f0267u &&
      r.Intf1Period == 0x0018d080u && r.PllLo == 0xd5u && r.PllMid == 0xb8u) return 144;
  if (r.Dsi0H == 0x025a005au && r.Dsi0V == 0x0b120112u && r.Dsi0Tot == 0x0b2b02a9u &&
      r.Intf1Period == 0x001dc338u && r.PllLo == 0x48u && r.PllMid == 0xabu) return 120;
  if (r.Dsi0H == 0x02ea00eau && r.Dsi0V == 0x0a360036u && r.Dsi0Tot == 0x0a4f03d9u &&
      r.Intf1Period == 0x0027b820u && r.PllLo == 0xecu && r.PllMid == 0xc3u) return 90;
  if (r.Dsi0H == 0x025a005au && r.Dsi0V == 0x0b120112u && r.Dsi0Tot == 0x165702a9u &&
      r.Intf1Period == 0x003b8670u && r.PllLo == 0x48u && r.PllMid == 0xabu) return 60;
  if (r.Dsi0H == 0x025a005au && r.Dsi0V == 0x0b120112u && r.Dsi0Tot == 0x2caf02a9u &&
      r.Intf1Period == 0x00770ce0u && r.PllLo == 0x48u && r.PllMid == 0xabu) return 30;
  return 0;
}

static DWORD read_os_rate(void) {
  DEVMODEW dm;
  memset(&dm, 0, sizeof(dm));
  dm.dmSize = (WORD)sizeof(DEVMODEW);
  if (!EnumDisplaySettingsW(0, 0xFFFFFFFFUL /* ENUM_CURRENT_SETTINGS */, &dm)) return 0;
  if (dm.dmPelsWidth != 3840 || dm.dmPelsHeight != 2560) return 0;
  return valid_rate(dm.dmDisplayFrequency) ? dm.dmDisplayFrequency : 0;
}

static BOOL set_os_rate_flags(DWORD rate, BOOL persist) {
  DEVMODEW dm;
  if (!valid_rate(rate)) return FALSE;
  memset(&dm, 0, sizeof(dm));
  dm.dmSize = (WORD)sizeof(DEVMODEW);
  dm.dmDeviceName[0] = 0;
  if (!EnumDisplaySettingsW(0, 0xFFFFFFFFUL, &dm)) return FALSE;
  dm.dmPelsWidth = 3840;
  dm.dmPelsHeight = 2560;
  dm.dmDisplayFrequency = rate;
  dm.dmFields = 0x400000UL /* DM_DISPLAYFREQUENCY */ | 0x80000UL /* DM_PELSWIDTH */ | 0x100000UL /* DM_PELSHEIGHT */;
  /* Only 144 Hz is persisted as the Windows boot mode.  A cold boot directly
     at a non-144 mode (notably 120 Hz) initializes the panel black with
     backlight because the boot mode set runs before the qcom setter hook is
     installed; the helper switches to the user's saved rate natively after
     logon with the hook active. */
  return ChangeDisplaySettingsExW(0, &dm, 0, persist ? 0x00000001UL /* CDS_UPDATEREGISTRY */ : 0UL, 0) == 0;
}

static BOOL driver_native_hook(void) {
  MJT_REFRESH_REQ r;
  DWORD ret = 0;
  HANDLE h;
  memset(&r, 0, sizeof(r));
  r.Cmd = 2;
  h = CreateFileW(L"\\\\.\\MjtRefresh", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) return FALSE;
  if (!DeviceIoControl(h, 0x222080UL, &r, sizeof(r), &r, sizeof(r), &ret, 0)) { CloseHandle(h); return FALSE; }
  CloseHandle(h);
  return r.Status == 0 && ((r.Reserved0 & 1UL) != 0 ||
                            (r.HookInstalled == 1 && r.HookMode == 2));
}

static void log_pen_state(DWORD active, DWORD docked, DWORD saved, DWORD activity) {
  char line[128]; char *p = line;
  const char *a = "pen active="; while (*a) *p++ = *a++;
  p = put_u(p, active, 0);
  a = " docked="; while (*a) *p++ = *a++;
  p = put_u(p, docked, 0);
  a = " saved="; while (*a) *p++ = *a++;
  p = put_u(p, saved, 0);
  a = " activity="; while (*a) *p++ = *a++;
  p = put_u(p, activity, 0);
  *p++ = '\n';
  HANDLE h = CreateFileW(L"C:\\Windows\\Temp\\mojito_refresh_apply.log", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, 4 /*OPEN_ALWAYS*/, FILE_ATTRIBUTE_NORMAL, 0);
  if (h != INVALID_HANDLE_VALUE) { DWORD w = 0; SetFilePointer(h, 0, 0, 2); WriteFile(h, line, (DWORD)(p - line), &w, 0); CloseHandle(h); }
}

void mainCRTStartup(void) {
  HANDLE k = 0, touchSt = 0, penSt = 0;
  DWORD current = read_hw_rate();
  DWORD savedShadow = 0, baseRate = 0;
  DWORD docked = 1, dockRawPrev = 1, dockRawCount = 0;
  DWORD touchCounterPrev[5] = {0, 0, 0, 0, 0};
  DWORD hidPrev = 0;
  DWORD penMode = 0, manualOverride = 0, first = 1;
  DWORD penArm = 0, hidTick = 0, ignoreHidUntil = 0, hwPollTicks = 0;
  DWORD workerSeqPrev = 0, penWantLast = 0;
  BOOL hidPrevValid = 0, workerSeqValid = 0, penWantKnown = 0;
  DWORD osRatePrev = 0;
  BOOL osRateInit = 0;
  BOOL osRateSeenValid = 0;
  DWORD suppressOsUntil = 0;
  DWORD quiesceUntil = 0;
  BOOL armed120 = FALSE;
  BOOL startPenActive = FALSE;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\MojitoControlCenter\\Parameters", 0, KEY_READ | KEY_SET_VALUE, &k) != 0 || !k) ExitProcess(0);
  (void)RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\mojito_touch\\Status", 0, KEY_READ | KEY_SET_VALUE, &touchSt);
  (void)RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\mojito_pen\\Status", 0, KEY_READ, &penSt);
  for (;;) {
    static const wchar_t *counterNames[5] = { L"PenFrames", L"PenTailFrames", L"PenIdSeen", L"PenOtherCount", L"PenNonFF" };
    MOJITO_TOUCH_QUERY tq;
    BOOL haveTq = touch_query(&tq);
    MOJITO_PEN_QUERY pq;
    BOOL havePq = pen_query(&pq);
    DWORD savedReg = reg_dword(k, L"RefreshRate", 0);
    DWORD baseReg = 0;
    BOOL haveBase = reg_read_dword(k, L"BaseRefreshRate", &baseReg) && valid_rate(baseReg);
    DWORD dyn = reg_dword(k, L"DynamicRefresh", 1);
    DWORD idleRate = reg_dword(k, L"BatteryIdleRate", 60);
    DWORD activeRate = reg_dword(k, L"BatteryActiveRate", 120);
    DWORD idleMs = reg_dword(k, L"BatteryIdleMs", 8000);
    DWORD penPriority = reg_dword(k, L"PenPriority", 1);
    DWORD target = 0, normalTarget = 0;
    DWORD rawDocked = 1, activity = 0, hall = 1, hidActivity = 0;
    BOOL haveDock = FALSE, wasFirst = FALSE, needArm = FALSE, forceArm = FALSE;
    DWORD ci;
    DWORD nowTick = GetTickCount();

    if (first) {
      if (!valid_rate(savedReg)) {
        if (!haveBase) ExitProcess(0);
        savedReg = baseReg;
        (void)reg_write_dword(k, L"RefreshRate", savedReg);
      }
      if (haveBase) {
        baseRate = baseReg;
      } else {
        baseRate = savedReg;
        (void)reg_write_dword(k, L"BaseRefreshRate", baseRate);
      }
      savedShadow = savedReg;
      if (!osRateInit) {
        DWORD nowOs = read_os_rate();
        DWORD pw = 0, pe = 0;
        osRateInit = 1;
        osRatePrev = nowOs;
        if (nowOs) osRateSeenValid = 1;
        /* Helper restarted while a pen session is already live (OS at 120
           and touch pen engine armed): adopt that session instead of
           reverting to BaseRefreshRate and dropping the pen. */
        {
          BOOL wantSet = haveTq ? (tq.PenWant != 0)
                                : (reg_read_dword(touchSt, L"PenWant", &pw) && pw != 0);
          BOOL enableSet = haveTq ? (tq.PenEnableStatus != 0)
                                  : (reg_read_dword(touchSt, L"PenEnableStatus", &pe) && pe != 0);
          if (current == 120 && wantSet && enableSet) {
            startPenActive = TRUE;
          }
        }
        if (!startPenActive && nowOs && driver_native_hook()) {
          if (nowOs != 144) {
            /* Booted at a non-144 mode (legacy persisted mode, normally
               black screen): re-establish 144 with the hook active, persist
               it as the boot mode, then switch to the saved base rate without
               persisting it. */
            bump_mode_switch(touchSt);
            if (set_os_rate_flags(144, TRUE)) {
              suppressOsUntil = GetTickCount() + 3000;
              osRatePrev = read_os_rate();
              if (baseRate != 144) {
                bump_mode_switch(touchSt);
                if (set_os_rate_flags(baseRate, FALSE)) {
                  DWORD hw;
                  suppressOsUntil = GetTickCount() + 3000;
                  osRatePrev = read_os_rate();
                  hw = read_hw_rate();
                  if (hw) current = hw;
                }
              } else {
                DWORD hw = read_hw_rate();
                if (hw) current = hw;
              }
              log_pen_state(0, 1, baseRate, 6);
            }
          } else if (nowOs != baseRate) {
            bump_mode_switch(touchSt);
            if (set_os_rate_flags(baseRate, FALSE)) {
              DWORD hw;
              suppressOsUntil = GetTickCount() + 3000;
              osRatePrev = read_os_rate();
              hw = read_hw_rate();
              if (hw) current = hw;
              log_pen_state(0, 1, baseRate, 6);
            }
          }
        }
      }
    }
    if (!valid_rate(idleRate)) idleRate = 60;
    if (!valid_rate(activeRate)) activeRate = 120;
    if (idleMs < 2000) idleMs = 2000;

    if (!touchSt) (void)RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\mojito_touch\\Status", 0, KEY_READ | KEY_SET_VALUE, &touchSt);
    if (!penSt) (void)RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\mojito_pen\\Status", 0, KEY_READ, &penSt);
    if (first) {
      penArm = haveTq ? tq.PenArm : (touchSt ? reg_dword(touchSt, L"PenArm", 0) : 0);
      penWantKnown = 0;
      workerSeqValid = 0;
    }

    for (ci = 0; ci < 5; ci++) {
      DWORD cur = 0;
      BOOL got = FALSE;
      if (haveTq) {
        cur = ci == 0 ? tq.PenFrames :
              ci == 1 ? tq.PenTailFrames :
              ci == 2 ? tq.PenIdSeen :
              ci == 3 ? tq.PenOtherCount : tq.PenNonFF;
        got = TRUE;
      } else if (reg_read_dword(touchSt, counterNames[ci], &cur)) {
        got = TRUE;
      }
      if (got) {
        if (!first && cur > touchCounterPrev[ci]) activity = 1;
        touchCounterPrev[ci] = cur;
      }
    }
    {
      DWORD cur = 0;
      BOOL got = FALSE;
      if (havePq) {
        cur = pq.HidActivity;
        got = TRUE;
      } else if (reg_read_dword(penSt, L"HidActivity", &cur)) {
        got = TRUE;
      }
      if (got) {
        if (hidPrevValid && cur > hidPrev) hidActivity = 1;
        hidPrev = cur;
        hidPrevValid = 1;
      }
    }
    {
      DWORD cur = 0;
      BOOL got = FALSE;
      if (haveTq) {
        cur = tq.WorkerSeq;
        got = TRUE;
      } else if (reg_read_dword(touchSt, L"WorkerSeq", &cur)) {
        got = TRUE;
      }
      if (got) {
        if (workerSeqValid && cur != workerSeqPrev) needArm = TRUE;
        workerSeqPrev = cur;
        workerSeqValid = 1;
      }
    }
    if (havePq) {
      hall = pq.HallNear ? 1 : 0;
      haveDock = TRUE;
    } else if (reg_read_dword(penSt, L"HallNear", &hall)) {
      haveDock = TRUE;
    } else if (reg_read_dword(penSt, L"Docked", &hall)) {
      haveDock = TRUE;
    }
    if (haveDock) rawDocked = hall ? 1 : 0;

    wasFirst = (BOOL)first;
    if (first) {
      docked = rawDocked;
      dockRawPrev = rawDocked;
      dockRawCount = 0;
      /* Do not switch Windows to 120 during logon just because the pen was
         left off the charger at boot: that produced a long black screen while
         the desktop was still starting.  Wait for a real dock->undock
         transition, touchfilm HidActivity, or a TDDI pen frame instead. */
      if (penPriority && !docked && startPenActive) {
        penMode = 1;
        forceArm = TRUE;
      }
      log_pen_state(penMode, docked, baseRate, activity);
      first = 0;
    } else {
      /* Asymmetric Hall/dock debounce: undock (pen lifted) is trusted on the
         first poll for fast 120 Hz arming; dock (pen placed back) requires
         two consecutive reads to avoid bouncing the restore. */
      DWORD newDocked = docked;
      if (rawDocked == 0 && docked == 1) {
        newDocked = 0;
        dockRawPrev = 0;
        dockRawCount = 0;
      } else if (rawDocked == 1 && docked == 0) {
        if (dockRawPrev == 1) {
          if (dockRawCount < 100) dockRawCount++;
        } else {
          dockRawPrev = 1;
          dockRawCount = 1;
        }
        if (dockRawCount >= 2) {
          newDocked = 1;
          dockRawCount = 0;
          dockRawPrev = 1;
        }
      } else {
        dockRawPrev = rawDocked;
        dockRawCount = 0;
      }

      if (valid_rate(savedReg) && savedReg != savedShadow) {
        /* Control Center (the user) changed RefreshRate explicitly: update
           the persistent base rate and respect it for this pen session.
           With the native-mode hook active, also drive the Windows display
           mode to the same rate so Settings/apps and the hardware agree. */
        baseRate = savedReg;
        savedShadow = savedReg;
        (void)reg_write_dword(k, L"BaseRefreshRate", baseRate);
        manualOverride = 1;
        penMode = 0;
        if (baseRate == 120) forceArm = TRUE;
        if (driver_native_hook()) {
          DWORD nowOs = read_os_rate();
          if (nowOs && nowOs != baseRate) {
            bump_mode_switch(touchSt);
            if (set_os_rate_flags(baseRate, baseRate == 144)) {
              DWORD hw;
              suppressOsUntil = GetTickCount() + 3000;
              osRatePrev = read_os_rate();
              hw = read_hw_rate();
              if (hw) current = hw;
            }
          }
        }
        log_pen_state(penMode, docked, baseRate, 2);
      }
      {
        DWORD nowOs = read_os_rate();
        if (!osRateInit) {
          osRateInit = 1;
          osRatePrev = nowOs;
          if (nowOs) osRateSeenValid = 1;
        } else if (nowOs && nowOs != osRatePrev) {
          if (!osRateSeenValid) {
            /* Display came up only after the helper started (fresh GPU
               driver install can sit at 60 Hz). Adopt this as the initial
               mode without persisting it; restore the saved base rate once. */
            osRateSeenValid = 1;
            osRatePrev = nowOs;
            if (driver_native_hook() && nowOs != baseRate) {
              bump_mode_switch(touchSt);
              if (nowOs != 144) (void)set_os_rate_flags(144, TRUE);
              if (baseRate != 144) (void)set_os_rate_flags(baseRate, FALSE);
              suppressOsUntil = GetTickCount() + 3000;
              osRatePrev = read_os_rate();
              { DWORD hw = read_hw_rate(); if (hw) current = hw; }
              log_pen_state(0, docked, baseRate, 7);
            }
          } else if (GetTickCount() < suppressOsUntil) {
            /* Mode change issued by this helper is still settling. */
            osRatePrev = nowOs;
          } else {
            osRatePrev = nowOs;
            if (valid_rate(nowOs)) {
              DWORD hw;
              bump_mode_switch(touchSt);
              baseRate = nowOs;
              savedShadow = nowOs;
              (void)reg_write_dword(k, L"BaseRefreshRate", baseRate);
              (void)reg_write_dword(k, L"RefreshRate", baseRate);
              manualOverride = 1;
              penMode = 0;
              if (baseRate == 120) forceArm = TRUE;
              if (nowOs != 144 && driver_native_hook()) {
                /* External app / Settings switched to a non-144 mode and may
                   have persisted it; keep boot mode at 144 so next boot is not
                   black, then restore the active user rate without persisting. */
                (void)set_os_rate_flags(144, TRUE);
                bump_mode_switch(touchSt);
                (void)set_os_rate_flags(nowOs, FALSE);
                suppressOsUntil = GetTickCount() + 3000;
                osRatePrev = read_os_rate();
              }
              hw = read_hw_rate();
              if (hw) current = hw;
              log_pen_state(0, docked, baseRate, 5);
            }
          }
        }
      }
      if (!penPriority) {
        penMode = 0;
        manualOverride = 0;
      } else {
        if (!newDocked && docked) {
          /* Pen lifted off the magnetic charger: arm the 120 Hz pen mode. */
          manualOverride = 0;
          ignoreHidUntil = 0;
          forceArm = TRUE;
          penMode = 1;
          log_pen_state(penMode, newDocked, baseRate, 0);
        } else if (newDocked && !docked) {
          /* Back on the charger: restore the requested rate and ignore any
             touchfilm report generated while placing the pen down. */
          penMode = 0;
          ignoreHidUntil = nowTick + 1200;
          log_pen_state(penMode, newDocked, baseRate, 0);
        } else {
          /* Touchfilm activity (grip/wake 0x0605 or any gesture) is the fast
             "pen picked up" signal; it can arrive before Hall notices the
             pen left the charger, so allow it while docked with a short
             docked grace period that gets cancelled once Hall reports away. */
          if (hidActivity && !manualOverride && baseRate != 120 &&
              (int)(nowTick - ignoreHidUntil) >= 0) {
            hidTick = nowTick;
            if (!penMode) {
              penMode = 1;
              forceArm = TRUE;
              log_pen_state(penMode, newDocked, baseRate, 4);
            }
          }
          if (!newDocked && activity && !penMode && !manualOverride && baseRate != 120) {
            /* TDDI pen block seen off the charger (fallback if 120 Hz is
               running without a dock transition).  Residual pen blocks while
               docked are deliberately ignored. */
            penMode = 1;
            hidTick = nowTick;
            forceArm = TRUE;
            log_pen_state(penMode, newDocked, baseRate, activity);
          }
          if (newDocked && penMode && hidTick != 0 &&
              (nowTick - hidTick) > 1500) {
            /* Armed only from touchfilm while still on the charger: undo. */
            penMode = 0;
            log_pen_state(penMode, newDocked, baseRate, 0);
          }
        }
      }
      docked = newDocked;
    }

    normalTarget = baseRate;
    {
      SYSTEM_POWER_STATUS ps;
      BOOL onAc = TRUE;
      memset(&ps, 0, sizeof(ps));
      if (GetSystemPowerStatus(&ps)) onAc = (ps.ACLineStatus == 1);
      if (!onAc && dyn && baseRate == 144) {
        LASTINPUTINFO li; DWORD now = GetTickCount(); DWORD idle;
        li.cbSize = 8; li.dwTime = now;
        (void)GetLastInputInfo(&li);
        idle = now - li.dwTime;
        normalTarget = (idle < idleMs) ? activeRate : idleRate;
      }
    }
    target = (penMode && penPriority) ? 120 : normalTarget;
    {
      BOOL wantPen = (penMode && penPriority && target == 120) ? TRUE : FALSE;

    /* Pen engine is enabled only while the pen is actually in use (penMode),
       not merely because the display happens to be at 120 Hz.  Before leaving
       120 timing tell mojito_touch to quiesce the pen engine, then keep 120
       timing for at least 250 ms (two 128 ms arm-poll ticks) before switching
       MDSS away.  Switching to 144/60/30 while the TDDI still has pen scanning
       enabled triggers the FD/FE WDT and can leave the pen unresponsive. */
    if (!wantPen) {
      if (!penWantKnown || penWantLast != 0) {
        DWORD outArm = 0, outAck = 0;
        BOOL wrote = touch_set_pen(0, 0, &outArm, &outAck) ||
                     reg_write_dword(touchSt, L"PenWant", 0);
        if (wrote) {
          penWantLast = 0;
          penWantKnown = 1;
        }
        armed120 = FALSE;
        if (current == 120 && target != 120)
          quiesceUntil = nowTick + 250;
      }
      if (current != 120) {
        armed120 = FALSE;
        quiesceUntil = 0;
      }
    } else {
      quiesceUntil = 0;
    }

    /* Pen mode uses hardware-only MDSS timing switching (no Windows display
       mode change), so lifting/putting back the pen never flashes the screen
       or changes the user's desktop refresh rate.  Windows native mode
       switching is reserved for user/app refresh-rate changes (savedReg /
       OS-change paths above). */
    {
      BOOL hold120 = (current == 120 && target != 120 &&
                      quiesceUntil != 0 && (int)(nowTick - quiesceUntil) < 0);
      if (target != current && !hold120) {
        if (apply_rate(target)) {
          current = target;
          if (target != 120) quiesceUntil = 0;
        }
      }
    }
    if (current == target && ++hwPollTicks >= 2) {
      hwPollTicks = 0;
      {
        DWORD hw = read_hw_rate();
        if (hw != 0 && hw != target && apply_rate(target)) {
          /* Something else (e.g. Control Center) changed the hardware timing
             behind our back.  Re-assert the policy target. */
          current = target;
          if (wantPen) forceArm = TRUE;
        }
      }
    }

    if (wantPen && current == 120) {
      if (!penWantKnown || penWantLast != 1) {
        DWORD outArm = 0, outAck = 0;
        if (touch_set_pen(1, 0, &outArm, &outAck) ||
            reg_write_dword(touchSt, L"PenWant", 1)) {
          penWantLast = 1;
          penWantKnown = 1;
        }
      }
      if (wasFirst || needArm || forceArm || !armed120) {
        DWORD outArm = 0, outAck = 0;
        BOOL armed = FALSE;
        if (touch_set_pen(1, 1, &outArm, &outAck)) {
          penArm = outArm;
          penWantLast = 1;
          penWantKnown = 1;
          armed = TRUE;
        } else {
          penArm++;
          armed = reg_write_dword(touchSt, L"PenArm", penArm);
        }
        if (armed) {
          armed120 = TRUE;
          log_pen_state(penMode, docked, baseRate, 3);
        }
      }
    } else if (wasFirst) {
      DWORD outArm = 0, outAck = 0;
      if (touch_set_pen(0, 0, &outArm, &outAck) ||
          reg_write_dword(touchSt, L"PenWant", 0)) {
        penWantLast = 0;
        penWantKnown = 1;
      }
    }
    }

    /* While pen mode is active, expose RefreshRate=120 as well.  Control
       Center's startup ApplySavedRefreshIfNeeded() compares the saved rate
       against the hardware rate and would otherwise force the base rate
       (e.g. 144) over the live pen timing.  BaseRefreshRate keeps the user's
       real selection and is restored when the pen goes back on the charger. */
    {
      DWORD wantSaved = (penMode && penPriority) ? 120 : baseRate;
      if (valid_rate(wantSaved) && savedReg != wantSaved) {
        if (reg_write_dword(k, L"RefreshRate", wantSaved)) savedShadow = wantSaved;
      }
    }

    Sleep(100);
  }
}
