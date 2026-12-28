/* MojitoRefreshApply: headless helper for the WinUI 3 control center.
 * Reads HKLM\SYSTEM\CurrentControlSet\Services\MojitoControlCenter\Parameters
 * and applies 30/60/90/120/144 Hz timing through \\.\MjtRefresh (IOCTL 0x222080).
 * On AC it applies the saved RefreshRate; on battery with saved RefreshRate=144
 * and DynamicRefresh=1 it uses BatteryActiveRate while there is recent user
 * input and BatteryIdleRate after BatteryIdleMs of inactivity. */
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
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1UL
#define FILE_SHARE_WRITE 2UL
#define OPEN_EXISTING 3UL
#define CREATE_ALWAYS 2UL
#define FILE_ATTRIBUTE_NORMAL 0x80UL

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

__declspec(dllimport) long RegOpenKeyExW(HANDLE, LPCWSTR, DWORD, DWORD, HANDLE *);
__declspec(dllimport) long RegQueryValueExW(HANDLE, LPCWSTR, DWORD *, DWORD *, BYTE *, DWORD *);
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
static DWORD reg_dword(HANDLE k, LPCWSTR name, DWORD def) {
  DWORD v = 0, len = 4, type = 0;
  if (RegQueryValueExW(k, name, 0, &type, (BYTE *)&v, &len) != 0 || type != 4) return def;
  return v;
}
static BOOL valid_rate(DWORD r) { return r == 30 || r == 60 || r == 90 || r == 120 || r == 144; }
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

void mainCRTStartup(void) {
  HANDLE k = 0;
  DWORD current = 0;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\MojitoControlCenter\\Parameters", 0, KEY_READ, &k) != 0 || !k) ExitProcess(0);
  for (;;) {
    DWORD saved = reg_dword(k, L"RefreshRate", 0);
    DWORD dyn = reg_dword(k, L"DynamicRefresh", 1);
    DWORD idleRate = reg_dword(k, L"BatteryIdleRate", 60);
    DWORD activeRate = reg_dword(k, L"BatteryActiveRate", 120);
    DWORD idleMs = reg_dword(k, L"BatteryIdleMs", 8000);
    DWORD target = 0;
    if (!valid_rate(saved)) ExitProcess(0);
    if (!valid_rate(idleRate)) idleRate = 60;
    if (!valid_rate(activeRate)) activeRate = 120;
    if (idleMs < 2000) idleMs = 2000;
    target = saved;
    {
      SYSTEM_POWER_STATUS ps;
      BOOL onAc = TRUE;
      memset(&ps, 0, sizeof(ps));
      if (GetSystemPowerStatus(&ps)) onAc = (ps.ACLineStatus == 1);
      if (!onAc && dyn && saved == 144) {
        LASTINPUTINFO li; DWORD now = GetTickCount(); DWORD idle;
        li.cbSize = 8; li.dwTime = now;
        (void)GetLastInputInfo(&li);
        idle = now - li.dwTime;
        target = (idle < idleMs) ? activeRate : idleRate;
      }
    }
    if (target != current) {
      if (apply_rate(target)) current = target;
    }
    Sleep(1000);
  }
}
