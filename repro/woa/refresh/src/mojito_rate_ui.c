/* Mojito hardware refresh-rate control window.
 * Talks to mojito_refresh.sys (IOCTL 0x222080) and switches DSI/INTF/PLL
 * timing while Windows keeps its 144 Hz mode. */
typedef unsigned long DWORD;
typedef unsigned long long ULONG_PTR;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef long LONG;
typedef unsigned short wchar_t;
typedef const wchar_t *LPCWSTR;
typedef wchar_t *LPWSTR;
typedef void *HANDLE;
typedef void *HWND;
typedef void *HINSTANCE;
typedef void *HICON;
typedef void *HCURSOR;
typedef void *HBRUSH;
typedef void *HFONT;
typedef void *HMENU;
typedef void *HGDIOBJ;
typedef long long LRESULT;
#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(long long)-1)
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1UL
#define FILE_SHARE_WRITE 2UL
#define OPEN_EXISTING 3UL
#define FILE_ATTRIBUTE_NORMAL 0x80UL
#define WS_OVERLAPPED 0x00000000UL
#define WS_CAPTION 0x00C00000UL
#define WS_SYSMENU 0x00080000UL
#define WS_MINIMIZEBOX 0x00020000UL
#define WS_CHILD 0x40000000UL
#define WS_VISIBLE 0x10000000UL
#define WS_TABSTOP 0x00010000UL
#define WS_EX_TOPMOST 0x00000008UL
#define WM_CREATE 0x0001
#define WM_PAINT 0x000F
#define WM_ERASEBKGND 0x0014
#define BS_PUSHBUTTON 0x00000000UL
#define SS_CENTER 0x00000001UL
#define WM_DESTROY 0x0002
#define WM_COMMAND 0x0111
#define WM_SETFONT 0x0030
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define COLOR_WINDOW 5
#define DEFAULT_GUI_FONT 17
#define IDC_ARROW 32512

typedef struct { DWORD style; void *lpfnWndProc; int cbClsExtra, cbWndExtra; HINSTANCE hInstance;
  HICON hIcon; HCURSOR hCursor; HBRUSH hbrBackground; LPCWSTR lpszMenuName; LPCWSTR lpszClassName; } WNDCLASSW;
typedef struct { LONG x, y; } POINT;
typedef struct { HWND hwnd; DWORD message; DWORD pad; ULONG_PTR wParam; long long lParam;
  DWORD time; POINT pt; DWORD lPrivate; } MSG;

__declspec(dllimport) HANDLE GetModuleHandleW(LPCWSTR);
__declspec(dllimport) DWORD GetLastError(void);
__declspec(dllimport) void ExitProcess(DWORD);
__declspec(dllimport) HANDLE CreateFileW(LPCWSTR, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL DeviceIoControl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL CloseHandle(HANDLE);
__declspec(dllimport) BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) DWORD SetFilePointer(HANDLE, long, long *, DWORD);
__declspec(dllimport) WORD RegisterClassW(const WNDCLASSW *);
__declspec(dllimport) HWND CreateWindowExW(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, void *);
__declspec(dllimport) BOOL ShowWindow(HWND, int);
__declspec(dllimport) BOOL UpdateWindow(HWND);
__declspec(dllimport) BOOL GetMessageW(MSG *, HWND, DWORD, DWORD);
__declspec(dllimport) BOOL TranslateMessage(const MSG *);
__declspec(dllimport) LRESULT DispatchMessageW(const MSG *);
__declspec(dllimport) LRESULT DefWindowProcW(HWND, DWORD, ULONG_PTR, long long);
__declspec(dllimport) void PostQuitMessage(int);
__declspec(dllimport) BOOL SetWindowTextW(HWND, LPCWSTR);
__declspec(dllimport) HCURSOR LoadCursorW(HINSTANCE, LPCWSTR);
__declspec(dllimport) int GetSystemMetrics(int);
__declspec(dllimport) HGDIOBJ GetStockObject(int);
__declspec(dllimport) long SendMessageW(HWND, DWORD, ULONG_PTR, long long);
__declspec(dllimport) DWORD GetTickCount(void);
__declspec(dllimport) void Sleep(DWORD);
__declspec(dllimport) BOOL MessageBeep(DWORD);

#define IOCTL_MJTR 0x222080UL
#define CMD_APPLY 1
#define CMD_STATUS 2

typedef struct {
  DWORD Cmd, Rate, Status, HookInstalled, HookMode, HookCalls, LastHookRate;
  DWORD ApplyCalls, LastApplyRate, LastApplyResult, Busy, QcomEntryWord;
  DWORD Dsi0H, Dsi0V, Dsi0Tot, Dsi0Hs, Dsi0Vs;
  DWORD Intf1Ctl, Intf1Hsync, Intf1Period, Intf1Vpulse, Intf1Vstart, Intf1Vend, Intf1Hctl, Intf1Data, Intf1Frame, Intf2Ctl;
  DWORD PllLo, PllMid, PllHi, PllStatus;
  DWORD LastHookMatched, LastHookFrameBefore, LastHookFrameAfter;
  DWORD Reserved[4];
  unsigned long long QcomBase, HookAddr, HookCtx, HookDisp;
  DWORD HookCtxRefresh, HookD1004, HookD1008, HookD1244, HookD1248, HookD3E0;
} MJT_REFRESH_REQ;

typedef struct { DWORD rate, h, v, tot, vperiod, plllo, pllmid, pllhi; } TIMING_MATCH;
static const TIMING_MATCH g_rates[] = {
  {144, 0x02400040UL, 0x0a360036UL, 0x0a4f0267UL, 0x0018d080UL, 0xd5UL, 0xb8UL, 0x02UL},
  {120, 0x025a005aUL, 0x0b120112UL, 0x0b2b02a9UL, 0x001dc338UL, 0x48UL, 0xabUL, 0x02UL},
  {90,  0x02ea00eaUL, 0x0a360036UL, 0x0a4f03d9UL, 0x0027b820UL, 0xecUL, 0xc3UL, 0x02UL},
  {60,  0x025a005aUL, 0x0b120112UL, 0x165702a9UL, 0x003b8670UL, 0x48UL, 0xabUL, 0x02UL},
  {30,  0x025a005aUL, 0x0b120112UL, 0x2caf02a9UL, 0x00770ce0UL, 0x48UL, 0xabUL, 0x02UL},
};

static void *memset(void *d, int c, unsigned long n) { BYTE *p=(BYTE*)d; while(n--) *p++=(BYTE)c; return d; }
static unsigned int wlen(const wchar_t *s){ unsigned int n=0; while(s&&s[n]) n++; return n; }
static void wcopy(wchar_t *d, const wchar_t *s, unsigned int max){ unsigned int i=0; while(s&&s[i]&&i+1<max){d[i]=s[i];i++;} if(max) d[i]=0; }
static void append_w(wchar_t *d, const wchar_t *s, unsigned int max){ unsigned int n=wlen(d); unsigned int i=0; while(s&&s[i]&&n+1<max){d[n++]=s[i++];} d[n]=0; }
static void append_u(wchar_t *d, unsigned int v, unsigned int max){ wchar_t b[16]; int i=0; if(!v){ b[i++]=(wchar_t)'0'; } while(v&&i<15){ b[i++]=(wchar_t)('0'+(v%10)); v/=10; } while(i--){ unsigned int n=wlen(d); if(n+1<max){ d[n]=b[i]; d[n+1]=0; } } }
static void append_i(wchar_t *d, int v, unsigned int max){ if(v<0){ append_w(d,L"-",max); v=-v; } append_u(d,(unsigned int)v,max); }

static BOOL Ioctl(MJT_REFRESH_REQ *r) {
  HANDLE h = CreateFileW(L"\\\\.\\MjtRefresh", GENERIC_READ|GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  DWORD ret = 0;
  if (h == INVALID_HANDLE_VALUE) { r->Status = 0xFFFF0000UL | (GetLastError() & 0xFFFFUL); return FALSE; }
  BOOL ok = DeviceIoControl(h, IOCTL_MJTR, r, sizeof(*r), r, sizeof(*r), &ret, 0);
  if (!ok) r->Status = 0xFFFF0000UL | (GetLastError() & 0xFFFFUL);
  CloseHandle(h);
  return ok;
}

static DWORD DetectRate(const MJT_REFRESH_REQ *r) {
  unsigned int i;
  for (i = 0; i < sizeof(g_rates)/sizeof(g_rates[0]); i++) {
    const TIMING_MATCH *m = &g_rates[i];
    if (r->Dsi0H == m->h && r->Dsi0V == m->v && r->Dsi0Tot == m->tot &&
        r->Intf1Period == m->vperiod && r->PllLo == m->plllo &&
        r->PllMid == m->pllmid && r->PllHi == m->pllhi)
      return m->rate;
  }
  return 0;
}


static void LogA(const char *s) {
  HANDLE h = CreateFileW(L"C:\\Windows\\Temp\\mojito_rate_ui.log", GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE, 0, 4 /*OPEN_ALWAYS*/, FILE_ATTRIBUTE_NORMAL, 0);
  DWORD n = 0, len = 0;
  if (h == INVALID_HANDLE_VALUE) return;
  while (s[len]) len++;
  SetFilePointer(h, 0, 0, 2 /*FILE_END*/);
  WriteFile(h, s, len, &n, 0);
  CloseHandle(h);
}

static HWND g_main, g_label, g_status;
static void UpdateView(const wchar_t *extra, DWORD extra_code) {
  MJT_REFRESH_REQ r;
  wchar_t buf[256];
  DWORD rate;
  memset(&r, 0, sizeof(r));
  r.Cmd = CMD_STATUS;
  Ioctl(&r);
  rate = DetectRate(&r);
  buf[0]=0;
  append_w(buf, L"当前硬件刷新率: ", 256);
  if (rate) { append_u(buf, rate, 256); append_w(buf, L" Hz", 256); }
  else { append_w(buf, L"未知", 256); }
  SetWindowTextW(g_label, buf);
  if (extra) {
    buf[0]=0; append_w(buf, extra, 256);
    if (extra_code != 0) { append_w(buf, L" (status=", 256); append_u(buf, extra_code, 256); append_w(buf, L")", 256); }
    SetWindowTextW(g_status, buf);
  }
}

static void ApplyRate(DWORD rate) {
  MJT_REFRESH_REQ r;
  wchar_t buf[128];
  memset(&r, 0, sizeof(r));
  r.Cmd = CMD_APPLY;
  r.Rate = rate;
  if (Ioctl(&r) && r.Status == 0) {
    buf[0]=0;
    append_w(buf, L"已应用 ", 128);
    append_u(buf, rate, 128);
    append_w(buf, L" Hz 时序 (Windows 模式保持 144)", 128);
    UpdateView(buf, 0);
  } else {
    buf[0]=0;
    append_w(buf, L"切换失败", 128);
    UpdateView(buf, r.Status);
  }
}

static LRESULT __stdcall WndProc(HWND hwnd, DWORD msg, ULONG_PTR wp, long long lp) {
  if (msg == WM_PAINT) LogA("wm_paint\n");
  else if (msg == WM_ERASEBKGND) LogA("wm_erase\n");
  else if (msg == WM_CREATE) LogA("wm_create\n");
  if (msg == WM_COMMAND) {
    int id = (int)(wp & 0xFFFF);
    if (id == 100) { PostQuitMessage(0); return 0; }
    if (id >= 1 && id <= 5) {
      static const DWORD rates[5] = {144,120,90,60,30};
      ApplyRate(rates[id-1]);
      return 0;
    }
  } else if (msg == WM_DESTROY) {
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND MakeButton(HINSTANCE hi, HWND parent, const wchar_t *text, int id, int x, int y, int w, int h) {
  HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,
                           x, y, w, h, parent, (HMENU)(ULONG_PTR)id, hi, 0);
  return b;
}

void mainCRTStartup(void);
void *volatile g_anchor = (void *)&mainCRTStartup;

void mainCRTStartup(void) {
  HINSTANCE hi = GetModuleHandleW(0);
  LogA("entry\n");
  WNDCLASSW wc;
  MSG msg;
  int sx, sy, x, y;
  HWND b;
  HGDIOBJ font;
  memset(&wc, 0, sizeof(wc));
  wc.style = 0;
  wc.lpfnWndProc = (void *)WndProc;
  wc.hInstance = hi;
  wc.hCursor = LoadCursorW(0, (LPCWSTR)(ULONG_PTR)IDC_ARROW);
  wc.hbrBackground = (HBRUSH)(ULONG_PTR)(COLOR_WINDOW + 1);
  wc.lpszClassName = L"MojitoRefreshUI";
  { WORD a=RegisterClassW(&wc); LogA("register done\n"); (void)a; }
  sx = GetSystemMetrics(SM_CXSCREEN);
  sy = GetSystemMetrics(SM_CYSCREEN);
  x = (sx - 440) / 2; y = (sy - 330) / 2;
  if (x < 0) x = 0; if (y < 0) y = 0;
  g_main = CreateWindowExW(WS_EX_TOPMOST, L"MojitoRefreshUI", L"Mojito Refresh 硬件刷新率切换",
                           WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_VISIBLE,
                           x, y, 440, 330, 0, 0, hi, 0);
  if (!g_main) { LogA("create failed\n"); ExitProcess(1); }
  LogA("window created\n");
  font = GetStockObject(DEFAULT_GUI_FONT);
  g_label = CreateWindowExW(0, L"STATIC", L"当前硬件刷新率: 读取中...", WS_CHILD|WS_VISIBLE|SS_CENTER,
                            10, 14, 400, 32, g_main, 0, hi, 0);
  g_status = CreateWindowExW(0, L"STATIC", L"点击按钮切换 DSI/INTF/PLL 时序；Windows 保持 144Hz 模式", WS_CHILD|WS_VISIBLE|SS_CENTER,
                             10, 50, 400, 32, g_main, 0, hi, 0);
  b = MakeButton(hi, g_main, L"144 Hz", 1, 12, 95, 76, 64);
  b = MakeButton(hi, g_main, L"120 Hz", 2, 94, 95, 76, 64);
  b = MakeButton(hi, g_main, L"90 Hz",  3, 176, 95, 76, 64);
  b = MakeButton(hi, g_main, L"60 Hz",  4, 258, 95, 76, 64);
  b = MakeButton(hi, g_main, L"30 Hz",  5, 340, 95, 76, 64);
  (void)b;
  MakeButton(hi, g_main, L"退出", 100, 170, 185, 100, 42);
  SendMessageW(g_label, WM_SETFONT, (ULONG_PTR)font, TRUE);
  SendMessageW(g_status, WM_SETFONT, (ULONG_PTR)font, TRUE);
  if (g_main) {
    /* set font on buttons too */
    HWND ch = CreateWindowExW(0, L"STATIC", L"", WS_CHILD|WS_VISIBLE, 0,0,0,0, g_main, 0, hi, 0);
    (void)ch;
  }
  { BOOL sv = ShowWindow(g_main, 5 /*SW_SHOW*/); (void)sv; } LogA("show called\n");
  UpdateWindow(g_main);
  LogA("update done\n");
  UpdateView(0, 0);
  LogA("view updated\n");
  LogA("message loop\n");
  while (GetMessageW(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
  ExitProcess(0);
}
