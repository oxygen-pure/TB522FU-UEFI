/* MojitoRefreshApply: headless helper for the WinUI 3 control center.
 * Reads HKLM\SYSTEM\CurrentControlSet\Services\MojitoControlCenter\Parameters\RefreshRate
 * and applies 30/60/90/120/144 Hz timing through \\.\MjtRefresh (IOCTL 0x222080).
 * Scheduled at startup after login/desktop is ready so the selected rate is
 * restored without opening the control center. */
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
__declspec(dllimport) void ExitProcess(DWORD);

static void *memset(void *d, int c, unsigned long n) { BYTE *p = (BYTE *)d; while (n--) *p++ = (BYTE)c; return d; }
static char *put_u(char *p, DWORD v, int hex) {
  char t[16]; int n = 0;
  if (!v) { *p++ = '0'; return p; }
  while (v) { DWORD d = v % (hex ? 16 : 10); t[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= (hex ? 16 : 10); }
  while (n--) *p++ = t[n];
  return p;
}
static void log_result(DWORD rate, DWORD status, BOOL ok) {
  char line[160]; char *p = line;
  const char *a = "apply rate="; while (*a) *p++ = *a++;
  p = put_u(p, rate, 0); const char *b = " status=0x"; while (*b) *p++ = *b++;
  p = put_u(p, status, 1); const char *c = ok ? " ok=1\n" : " ok=0\n"; while (*c) *p++ = *c++;
  HANDLE h = CreateFileW(L"C:\\Windows\\Temp\\mojito_refresh_apply.log", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, 4 /*OPEN_ALWAYS*/, FILE_ATTRIBUTE_NORMAL, 0);
  if (h != INVALID_HANDLE_VALUE) { DWORD w = 0; SetFilePointer(h, 0, 0, 2); WriteFile(h, line, (DWORD)(p - line), &w, 0); CloseHandle(h); }
}

void mainCRTStartup(void) {
  DWORD rate = 0, len = 4, type = 0, status = 0, ret = 0;
  HANDLE k = 0, h;
  MJT_REFRESH_REQ r;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\MojitoControlCenter\\Parameters", 0, KEY_READ, &k) != 0 || !k) ExitProcess(0);
  if (RegQueryValueExW(k, L"RefreshRate", 0, &type, (BYTE *)&rate, &len) != 0 || type != 4) rate = 0;
  RegCloseKey(k);
  if (rate != 30 && rate != 60 && rate != 90 && rate != 120 && rate != 144) ExitProcess(0);
  memset(&r, 0, sizeof(r)); r.Cmd = 1; r.Rate = rate;
  h = CreateFileW(L"\\\\.\\MjtRefresh", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) { log_result(rate, GetLastError(), FALSE); ExitProcess(0); }
  if (!DeviceIoControl(h, 0x222080UL, &r, sizeof(r), &r, sizeof(r), &ret, 0)) status = 0xFFFF0000UL | (GetLastError() & 0xFFFFUL);
  CloseHandle(h);
  log_result(rate, status, status == 0);
  ExitProcess(status == 0 ? 0 : 1);
}
