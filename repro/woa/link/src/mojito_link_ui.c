/* MojitoLink UI: one small Win32 control panel for the manual USB role switch.
 * The buttons write force_function.flag / force_host.flag under
 * C:\ProgramData\MojitoLink; the LocalSystem MojitoLink service applies the
 * registry RoleSwitchMode and reboots Windows so URS starts in the chosen
 * role. No CRT, no resource file, ARM64 freestanding build. */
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
typedef void *HMENU;
typedef void *HICON;
typedef void *HCURSOR;
typedef void *HBRUSH;
typedef void *HFONT;
typedef void *HGDIOBJ;
typedef long long LRESULT;
typedef ULONG_PTR WPARAM;
typedef long long LPARAM;
typedef LRESULT (*WNDPROC)(HWND, DWORD, WPARAM, LPARAM);

#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(long long)-1)
#define HKEY_LOCAL_MACHINE ((HANDLE)(ULONG_PTR)0x80000002ULL)
#define GENERIC_WRITE 0x40000000UL
#define CREATE_ALWAYS 2UL
#define FILE_ATTRIBUTE_NORMAL 0x80UL
#define WS_VISIBLE 0x10000000UL
#define WS_CHILD 0x40000000UL
#define WS_TABSTOP 0x00010000UL
#define WS_CAPTION 0x00C00000UL
#define WS_SYSMENU 0x00080000UL
#define WS_MINIMIZEBOX 0x00020000UL
#define WS_OVERLAPPED 0x00000000UL
#define SS_LEFT 0x00000000UL
#define SS_CENTER 0x00000001UL
#define BS_PUSHBUTTON 0x00000000UL
#define BS_DEFPUSHBUTTON 0x00000001UL
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_CLOSE 0x0010
#define WM_SETFONT 0x0030
#define WM_COMMAND 0x0111
#define MB_OK 0x00000000
#define MB_YESNO 0x00000004
#define MB_ICONERROR 0x00000010
#define MB_ICONQUESTION 0x00000020
#define MB_ICONINFORMATION 0x00000040
#define IDYES 6
#define COLOR_WINDOW_PLUS1 6

typedef struct { DWORD Data1; WORD Data2, Data3; BYTE Data4[8]; } GUID;
typedef struct {
  DWORD dwServiceType, dwCurrentState, dwControlsAccepted, dwWin32ExitCode,
        dwServiceSpecificExitCode, dwCheckPoint, dwWaitHint;
} SERVICE_STATUS;
typedef struct {
  DWORD cbSize;
  DWORD style;
  WNDPROC lpfnWndProc;
  int cbClsExtra;
  int cbWndExtra;
  HINSTANCE hInstance;
  HICON hIcon;
  HCURSOR hCursor;
  HBRUSH hbrBackground;
  LPCWSTR lpszMenuName;
  LPCWSTR lpszClassName;
  HICON hIconSm;
} WNDCLASSEXW;
typedef struct {
  HWND hwnd;
  DWORD message;
  WPARAM wParam;
  LPARAM lParam;
  DWORD time;
  LONG pt_x;
  LONG pt_y;
} MSG;

__declspec(dllimport) HINSTANCE GetModuleHandleW(LPCWSTR);
__declspec(dllimport) void ExitProcess(DWORD);
__declspec(dllimport) HANDLE CreateFileW(LPCWSTR, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL CloseHandle(HANDLE);
__declspec(dllimport) BOOL CreateDirectoryW(LPCWSTR, void *);
__declspec(dllimport) BOOL DeleteFileW(LPCWSTR);
__declspec(dllimport) long RegOpenKeyExW(HANDLE, LPCWSTR, DWORD, DWORD, HANDLE *);
__declspec(dllimport) long RegQueryValueExW(HANDLE, LPCWSTR, DWORD *, DWORD *, BYTE *, DWORD *);
__declspec(dllimport) long RegCloseKey(HANDLE);
__declspec(dllimport) HANDLE OpenSCManagerW(LPCWSTR, LPCWSTR, DWORD);
__declspec(dllimport) HANDLE OpenServiceW(HANDLE, LPCWSTR, DWORD);
__declspec(dllimport) BOOL QueryServiceStatus(HANDLE, SERVICE_STATUS *);
__declspec(dllimport) BOOL CloseServiceHandle(HANDLE);
__declspec(dllimport) HANDLE LoadCursorW(HINSTANCE, LPCWSTR);
__declspec(dllimport) HANDLE LoadIconW(HINSTANCE, LPCWSTR);
__declspec(dllimport) WORD RegisterClassExW(const WNDCLASSEXW *);
__declspec(dllimport) HWND CreateWindowExW(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int,
                                           HWND, HMENU, HINSTANCE, void *);
__declspec(dllimport) BOOL ShowWindow(HWND, int);
__declspec(dllimport) BOOL UpdateWindow(HWND);
__declspec(dllimport) BOOL GetMessageW(MSG *, HWND, DWORD, DWORD);
__declspec(dllimport) BOOL TranslateMessage(const MSG *);
__declspec(dllimport) LRESULT DispatchMessageW(const MSG *);
__declspec(dllimport) LRESULT DefWindowProcW(HWND, DWORD, WPARAM, LPARAM);
__declspec(dllimport) void PostQuitMessage(int);
__declspec(dllimport) LRESULT SendMessageW(HWND, DWORD, WPARAM, LPARAM);
__declspec(dllimport) BOOL SetWindowTextW(HWND, LPCWSTR);
__declspec(dllimport) int MessageBoxW(HWND, LPCWSTR, LPCWSTR, DWORD);
__declspec(dllimport) HGDIOBJ GetStockObject(int);

static void *memset(void *d, int c, unsigned long n) {
  BYTE *p = (BYTE *)d; while (n--) *p++ = (BYTE)c; return d;
}
static const wchar_t *kUrsKey = L"SYSTEM\\CurrentControlSet\\Enum\\ACPI\\QCOM0C8B\\0\\Device Parameters";
static const wchar_t *kForceFunctionFlag = L"C:\\ProgramData\\MojitoLink\\force_function.flag";
static const wchar_t *kForceHostFlag = L"C:\\ProgramData\\MojitoLink\\force_host.flag";

static HWND g_hwnd;
static HWND g_status;

static DWORD ReadRole(void) {
  HANDLE k = 0; DWORD v = 2, len = sizeof(v), type = 0;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kUrsKey, 0, 0x20019, &k) != 0 || !k) return 2;
  if (RegQueryValueExW(k, L"RoleSwitchMode", 0, &type, (BYTE *)&v, &len) != 0 || type != 4)
    v = 2;
  RegCloseKey(k);
  return v;
}

static int ServiceRunning(void) {
  SERVICE_STATUS ss;
  HANDLE scm = OpenSCManagerW(0, 0, 0x0001);
  int ok = 0;
  if (!scm) return 0;
  {
    HANDLE svc = OpenServiceW(scm, L"MojitoLink", 0x0004);
    if (svc) {
      memset(&ss, 0, sizeof(ss));
      if (QueryServiceStatus(svc, &ss) && ss.dwCurrentState == 4) ok = 1;
      CloseServiceHandle(svc);
    }
  }
  CloseServiceHandle(scm);
  return ok;
}

static void RefreshStatus(void) {
  DWORD role = ReadRole();
  int svc = ServiceRunning();
  if (role == 1)
    SetWindowTextW(g_status, svc ? L"当前模式：外设模式（USB Host）\r\nMojitoLink 服务：运行中"
                                 : L"当前模式：外设模式（USB Host）\r\nMojitoLink 服务：未运行");
  else
    SetWindowTextW(g_status, svc ? L"当前模式：连接电脑（USB 设备）\r\nMojitoLink 服务：运行中"
                                 : L"当前模式：连接电脑（USB 设备）\r\nMojitoLink 服务：未运行");
}

static int WriteFlag(LPCWSTR path) {
  HANDLE h;
  DWORD wr = 0;
  CreateDirectoryW(L"C:\\ProgramData\\MojitoLink", 0);
  h = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) return 0;
  WriteFile(h, "manual", 6, &wr, 0);
  CloseHandle(h);
  return 1;
}

static void ApplyMode(int wantHost) {
  DWORD role = ReadRole();
  LPCWSTR msg;
  LPCWSTR flag;
  if (!ServiceRunning()) {
    MessageBoxW(g_hwnd, L"MojitoLink 服务未运行，无法切换 USB 模式。", L"MojitoLink", MB_OK | MB_ICONERROR);
    return;
  }
  if ((role == 1) == (wantHost != 0)) {
    MessageBoxW(g_hwnd, wantHost ? L"当前已经是外设模式（USB Host）。" : L"当前已经是连接电脑模式（USB 设备）。",
                L"MojitoLink", MB_OK | MB_ICONINFORMATION);
    return;
  }
  msg = wantHost ? L"将切换到外设模式（USB Host）：鼠标、手机可用，PC link 关闭。\r\n切换需要重启设备，是否继续？"
                 : L"将切换到连接电脑模式（USB 设备）：PC link 可用，鼠标/手机不可用。\r\n切换需要重启设备，是否继续？";
  if (MessageBoxW(g_hwnd, msg, L"MojitoLink", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
  if (wantHost) DeleteFileW(kForceFunctionFlag); else DeleteFileW(kForceHostFlag);
  flag = wantHost ? kForceHostFlag : kForceFunctionFlag;
  if (!WriteFlag(flag)) {
    MessageBoxW(g_hwnd, L"写入切换请求失败：无法写入 C:\\ProgramData\\MojitoLink。", L"MojitoLink", MB_OK | MB_ICONERROR);
    return;
  }
  MessageBoxW(g_hwnd, L"已请求切换，设备将在几秒内重启。", L"MojitoLink", MB_OK | MB_ICONINFORMATION);
  PostQuitMessage(0);
}

static HWND MakeChild(LPCWSTR cls, LPCWSTR text, DWORD style, int x, int y, int w, int h,
                      HMENU id, HINSTANCE inst) {
  HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                           g_hwnd, id, inst, 0);
  if (c) SendMessageW(c, WM_SETFONT, (WPARAM)GetStockObject(17 /*DEFAULT_GUI_FONT*/), 1);
  return c;
}

static LRESULT WndProc(HWND hwnd, DWORD msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
  case WM_CREATE: {
    HINSTANCE inst = (HINSTANCE)GetModuleHandleW(0);
    g_hwnd = hwnd;
    g_status = MakeChild(L"STATIC", L"", SS_LEFT, 32, 22, 456, 52, 0, inst);
    MakeChild(L"BUTTON", L"连接电脑（USB 设备模式）", BS_DEFPUSHBUTTON | WS_TABSTOP,
              38, 88, 444, 46, (HMENU)(ULONG_PTR)101, inst);
    MakeChild(L"BUTTON", L"外设模式（USB 鼠标 / 手机）", BS_PUSHBUTTON | WS_TABSTOP,
              38, 144, 444, 46, (HMENU)(ULONG_PTR)102, inst);
    MakeChild(L"STATIC", L"切换模式会写入请求并重启设备；当前模式无需重启。", SS_LEFT,
              32, 204, 456, 28, 0, inst);
    MakeChild(L"BUTTON", L"退出", BS_PUSHBUTTON | WS_TABSTOP,
              398, 250, 84, 32, (HMENU)(ULONG_PTR)103, inst);
    RefreshStatus();
    return 0;
  }
  case WM_COMMAND: {
    DWORD id = (DWORD)(wp & 0xFFFF);
    if (id == 101) ApplyMode(0);
    else if (id == 102) ApplyMode(1);
    else if (id == 103) PostQuitMessage(0);
    return 0;
  }
  case WM_CLOSE:
    PostQuitMessage(0);
    return 0;
  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  default:
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

void mainCRTStartup(void);
void *volatile g_anchor = (void *)&mainCRTStartup;

void mainCRTStartup(void) {
  HINSTANCE inst = GetModuleHandleW(0);
  WNDCLASSEXW wc;
  MSG msg;
  memset(&wc, 0, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hIcon = LoadIconW(0, (LPCWSTR)(ULONG_PTR)32512 /*IDI_APPLICATION*/);
  wc.hCursor = LoadCursorW(0, (LPCWSTR)(ULONG_PTR)32512 /*IDC_ARROW*/);
  wc.hbrBackground = (HBRUSH)(ULONG_PTR)COLOR_WINDOW_PLUS1;
  wc.lpszClassName = L"MojitoLinkUI";
  if (!RegisterClassExW(&wc)) {
    MessageBoxW(0, L"RegisterClassExW 失败", L"MojitoLink", MB_OK | MB_ICONERROR);
    ExitProcess(1);
  }
  g_hwnd = CreateWindowExW(0, L"MojitoLinkUI", L"MojitoLink",
                           WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE,
                           200, 120, 520, 360, 0, 0, inst, 0);
  if (!g_hwnd) {
    MessageBoxW(0, L"创建窗口失败", L"MojitoLink", MB_OK | MB_ICONERROR);
    ExitProcess(2);
  }
  ShowWindow(g_hwnd, 1 /*SW_SHOWNORMAL*/);
  UpdateWindow(g_hwnd);
  while (GetMessageW(&msg, 0, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  ExitProcess(0);
}
