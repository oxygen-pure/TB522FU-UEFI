// SPDX-License-Identifier: GPL-2.0
// WinPE init helper: add the mojito_touch test certificate to the local machine
// trust stores and start the demand-start mojito_touch kernel service.
// Runs from HKLM\SYSTEM\Setup\CmdLine instead of setup.exe; shows a diagnostic
// message box, then launches the real X:\sources\setup.exe and stays alive.
typedef unsigned long DWORD;
typedef unsigned long long ULONGLONG;
typedef unsigned short WORD;
typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short wchar_t;
typedef const wchar_t *LPCWSTR;
typedef const char *LPCSTR;
typedef void *HANDLE;
typedef void *HCERTSTORE;
typedef void *SC_HANDLE;
#define FALSE 0
#define TRUE 1

typedef struct {
  DWORD dwServiceType;
  DWORD dwCurrentState;
  DWORD dwControlsAccepted;
  DWORD dwWin32ExitCode;
  DWORD dwServiceSpecificExitCode;
  DWORD dwCheckPoint;
  DWORD dwWaitHint;
} SERVICE_STATUS;

typedef struct {
  DWORD cb;
  DWORD pad0;
  wchar_t *lpReserved;
  wchar_t *lpDesktop;
  wchar_t *lpTitle;
  DWORD dwX, dwY, dwXSize, dwYSize;
  DWORD dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
  WORD wShowWindow, cbReserved2;
  DWORD pad1;
  BYTE *lpReserved2;
  HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOW;

typedef struct {
  HANDLE hProcess;
  HANDLE hThread;
  DWORD dwProcessId;
  DWORD dwThreadId;
} PROCESS_INFORMATION;

typedef struct {
  DWORD Length;
  DWORD CodeIntegrityOptions;
} SYSTEM_CODEINTEGRITY_INFORMATION;

#pragma pack(push, 1)
typedef struct {
  BYTE Id;
  BYTE Reserved;
  WORD X;
  WORD Y;
  WORD W;
} MOJITO_TOUCH_SLOT;

typedef struct {
  DWORD Count;
  DWORD FrameCount;
  DWORD FrameOk;
  DWORD FrameBad;
  DWORD TouchFrames;
  MOJITO_TOUCH_SLOT Slots[10];
  DWORD FwFmtByte;
  DWORD FwByte13;
  DWORD Format16;
  DWORD LastRawValid;
  BYTE LastRaw[16];
  DWORD LastAnyValid;
  BYTE LastAny[16];
  DWORD FwDownloadStatus;
  DWORD FwDownloadAttempts;
  DWORD FwRecoveryCount;
  DWORD FwVer;
  DWORD FwResetState;
} MOJITO_TOUCH_STATE;
#pragma pack(pop)

typedef struct {
  DWORD type;
  DWORD pad0;
  DWORD dx;
  DWORD dy;
  DWORD mouseData;
  DWORD dwFlags;
  DWORD time;
  DWORD pad1;
  unsigned long long dwExtraInfo;
} INPUT_MOUSE;

typedef struct {
  int x;
  int y;
} POINT;

typedef struct {
  int left;
  int top;
  int right;
  int bottom;
} RECT;

__declspec(dllimport) HCERTSTORE CertOpenStore(LPCSTR, DWORD, unsigned long long, DWORD, const void *);
__declspec(dllimport) BOOL CertAddEncodedCertificateToStore(HCERTSTORE, DWORD, const BYTE *, DWORD, DWORD, void **);
__declspec(dllimport) BOOL CertCloseStore(HCERTSTORE, DWORD);
__declspec(dllimport) SC_HANDLE OpenSCManagerW(LPCWSTR, LPCWSTR, DWORD);
__declspec(dllimport) SC_HANDLE OpenServiceW(SC_HANDLE, LPCWSTR, DWORD);
__declspec(dllimport) BOOL StartServiceW(SC_HANDLE, DWORD, const LPCWSTR *);
__declspec(dllimport) BOOL QueryServiceStatus(SC_HANDLE, SERVICE_STATUS *);
__declspec(dllimport) BOOL CloseServiceHandle(SC_HANDLE);
__declspec(dllimport) long RegOpenKeyExW(HANDLE, LPCWSTR, DWORD, DWORD, HANDLE *);
__declspec(dllimport) long RegQueryValueExW(HANDLE, LPCWSTR, DWORD *, DWORD *, BYTE *, DWORD *);
__declspec(dllimport) long RegCloseKey(HANDLE);
__declspec(dllimport) DWORD GetLastError(void);
__declspec(dllimport) void Sleep(DWORD);
__declspec(dllimport) BOOL CreateProcessW(LPCWSTR, wchar_t *, void *, void *, BOOL, DWORD, void *, LPCWSTR, STARTUPINFOW *, PROCESS_INFORMATION *);
__declspec(dllimport) DWORD WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) int MessageBoxTimeoutA(void *, LPCSTR, LPCSTR, unsigned int, WORD, DWORD);
__declspec(dllimport) int MessageBoxA(void *, LPCSTR, LPCSTR, unsigned int);
__declspec(dllimport) long NtQuerySystemInformation(DWORD, void *, DWORD, DWORD *);
__declspec(dllimport) HANDLE CreateFileW(LPCWSTR, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL DeviceIoControl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL CloseHandle(HANDLE);
typedef unsigned long (*THREADPROC)(void *);
__declspec(dllimport) HANDLE CreateThread(void *, DWORD, THREADPROC, void *, DWORD, DWORD *);
__declspec(dllimport) unsigned int SendInput(unsigned int, void *, int);
__declspec(dllimport) BOOL SetCursorPos(int, int);
__declspec(dllimport) BOOL GetCursorPos(POINT *);
__declspec(dllimport) void *FindWindowA(const char *, const char *);
__declspec(dllimport) void *GetDlgItem(void *, int);
__declspec(dllimport) BOOL GetWindowRect(void *, RECT *);
__declspec(dllimport) BOOL SetWindowPos(void *, void *, int, int, int, int, unsigned int);
__declspec(dllimport) DWORD GetTickCount(void);
__declspec(dllimport) void SetLastError(DWORD);
__declspec(dllimport) int GetSystemMetrics(int);
__declspec(dllimport) void ExitProcess(DWORD);

#include "mjt_cert.h"

void *memset(void *d, int c, unsigned long n) {
  BYTE *p = (BYTE *)d;
  while (n--) *p++ = (BYTE)c;
  return d;
}
void *memcpy(void *d, const void *s, unsigned long n) {
  BYTE *p = (BYTE *)d;
  const BYTE *q = (const BYTE *)s;
  while (n--) *p++ = *q++;
  return d;
}

#define CERT_STORE_PROV_SYSTEM_W ((LPCSTR)10)
#define CERT_SYSTEM_STORE_LOCAL_MACHINE 0x00020000UL
#define CERT_STORE_ADD_REPLACE_EXISTING 3UL
#define X509_ASN_ENCODING 0x00000001UL
#define PKCS_7_ASN_ENCODING 0x00010000UL
#define SC_MANAGER_CONNECT 0x0001UL
#define SERVICE_START 0x0010UL
#define SERVICE_QUERY_STATUS 0x0004UL
#define HKEY_LOCAL_MACHINE ((HANDLE)(ULONGLONG)0x80000002ULL)
#define KEY_READ 0x00020019UL
#define IOCTL_MOJITO_GET_TOUCH 0x00222000UL
#define INVALID_HANDLE_VALUE ((HANDLE)(long long)-1)
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 0x00000001UL
#define FILE_SHARE_WRITE 0x00000002UL
#define OPEN_EXISTING 3UL
#define MOUSEEVENTF_MOVE 0x00000001UL
#define MOUSEEVENTF_LEFTDOWN 0x00000002UL
#define MOUSEEVENTF_LEFTUP 0x00000004UL
#define MOUSEEVENTF_ABSOLUTE 0x00008000UL

static char g_buf[4096];
static DWORD g_len;

static void App(const char *s) {
  while (*s && g_len + 1 < sizeof(g_buf)) g_buf[g_len++] = *s++;
  g_buf[g_len] = 0;
}
static void AppCh(char c) {
  if (g_len + 1 < sizeof(g_buf)) {
    g_buf[g_len++] = c;
    g_buf[g_len] = 0;
  }
}
static void AppDec(DWORD v) {
  char t[12];
  int n = 0;
  if (!v) { AppCh('0'); return; }
  while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
  while (n--) AppCh(t[n]);
}
static void AppHex(DWORD v) {
  static const char hx[] = "0123456789ABCDEF";
  int i;
  App("0x");
  for (i = 7; i >= 0; i--) AppCh(hx[(v >> (i * 4)) & 15]);
}
static void AppHex2(BYTE v) {
  static const char hx[] = "0123456789ABCDEF";
  AppCh(hx[(v >> 4) & 15]);
  AppCh(hx[v & 15]);
}
static void AppW(LPCWSTR s) {
  while (s && *s && g_len + 1 < sizeof(g_buf)) {
    wchar_t c = *s++;
    if (c < 128) AppCh((char)c); else AppCh('?');
  }
}

static void ShowDword(HANDLE key, LPCWSTR name, const char *label) {
  DWORD type = 0, val = 0, sz = 4;
  long rc = RegQueryValueExW(key, name, 0, &type, (BYTE *)&val, &sz);
  App(label); App("=");
  if (rc) { App("err"); AppDec((DWORD)rc); }
  else if (type != 4) { App("type"); AppDec(type); }
  else { AppDec(val); App(" "); AppHex(val); }
  App("\n");
}

static void ShowStr(HANDLE key, LPCWSTR name, const char *label) {
  wchar_t buf[128];
  DWORD type = 0, sz = sizeof(buf);
  long rc;
  memset(buf, 0, sizeof(buf));
  rc = RegQueryValueExW(key, name, 0, &type, (BYTE *)buf, &sz);
  App(label); App("=");
  if (rc) { App("err"); AppDec((DWORD)rc); }
  else if (type != 1) { App("type"); AppDec(type); }
  else { buf[127] = 0; AppW(buf); }
  App("\n");
}

static void AddCertDiag(const char *label, LPCWSTR storeName) {
  HCERTSTORE h;
  BOOL ok = 0;
  DWORD e1 = 0, e2 = 0;

  h = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
                    CERT_SYSTEM_STORE_LOCAL_MACHINE, (const void *)storeName);
  if (!h) e1 = GetLastError();
  if (h) {
    ok = CertAddEncodedCertificateToStore(h, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
                                          g_cert, sizeof(g_cert),
                                          CERT_STORE_ADD_REPLACE_EXISTING, 0);
    if (!ok) e2 = GetLastError();
    CertCloseStore(h, 0);
  }
  App("cert "); App(label); App(": open="); AppDec(h ? 1 : 0);
  if (!h) { App(" e1="); AppHex(e1); }
  App(" add="); AppDec(ok ? 1 : 0);
  if (h && !ok) { App(" e2="); AppHex(e2); }
  App("\n");
}

static void RunDiag(void) {
  SYSTEM_CODEINTEGRITY_INFORMATION cii;
  SC_HANDLE scm = 0, svc = 0;
  SERVICE_STATUS ss;
  DWORD scmErr = 0, svcErr = 0, startErr = 0, qssErr = 0;
  BOOL started = 0, qss = 0, serviceOk = 0;
  long qrc;
  HANDLE k = 0;
  long rc;

  g_len = 0;
  g_buf[0] = 0;
  memset(&cii, 0, sizeof(cii));
  cii.Length = sizeof(cii);
  qrc = NtQuerySystemInformation(103, &cii, sizeof(cii), 0);
  App("mjt_init diag v2\nCI rc="); AppHex((DWORD)qrc);
  App(" opt="); AppHex(cii.CodeIntegrityOptions);
  App(" TS="); AppDec((cii.CodeIntegrityOptions & 2) ? 1 : 0); App("\n");

  AddCertDiag("ROOT", L"ROOT");
  AddCertDiag("TrustedPublisher", L"TrustedPublisher");
  AddCertDiag("TestSignRoot", L"TestSignRoot");

  scm = OpenSCManagerW(0, 0, SC_MANAGER_CONNECT);
  if (!scm) scmErr = GetLastError();
  App("scm: ok="); AppDec(scm ? 1 : 0);
  if (!scm) { App(" err="); AppHex(scmErr); }
  App("\n");
  if (scm) {
    svc = OpenServiceW(scm, L"mojito_touch", SERVICE_START | SERVICE_QUERY_STATUS);
    if (!svc) svcErr = GetLastError();
    App("svc: ok="); AppDec(svc ? 1 : 0);
    if (!svc) { App(" err="); AppHex(svcErr); }
    App("\n");
  }
  if (svc) {
    started = StartServiceW(svc, 0, 0);
    if (!started) startErr = GetLastError();
    App("StartService: ok="); AppDec(started ? 1 : 0);
    App(" err="); AppHex(startErr); App("\n");
    memset(&ss, 0, sizeof(ss));
    qss = QueryServiceStatus(svc, &ss);
    if (!qss) qssErr = GetLastError();
    App("SvcStatus: ok="); AppDec(qss ? 1 : 0); App(" err="); AppHex(qssErr);
    App(" state="); AppDec(ss.dwCurrentState);
    App(" exit="); AppHex(ss.dwWin32ExitCode);
    App(" spec="); AppHex(ss.dwServiceSpecificExitCode); App("\n");
    if (qss && ss.dwCurrentState == 4) serviceOk = 1;
    CloseServiceHandle(svc);
  }
  if (scm) CloseServiceHandle(scm);

  if (!serviceOk) {
    Sleep(1500);
    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                       L"SYSTEM\\CurrentControlSet\\Services\\mojito_touch\\Status",
                       0, KEY_READ, &k);
    App("Status(CCS): rc="); AppDec((DWORD)rc);
    if (rc) {
      App(" -> ControlSet001\n");
      rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                         L"SYSTEM\\ControlSet001\\Services\\mojito_touch\\Status",
                         0, KEY_READ, &k);
      App("Status(CS001): rc="); AppDec((DWORD)rc); App("\n");
    } else {
      App(" opened\n");
    }
    if (rc == 0 && k) {
      ShowStr(k, L"Phase", "Phase");
      ShowDword(k, L"FwFmtByte", "FwFmtByte");
      ShowDword(k, L"Format16", "Format16");
      ShowDword(k, L"VhfCreateStatus", "VhfCreateStatus");
      ShowDword(k, L"FrameCount", "FrameCount");
      ShowDword(k, L"FrameOk", "FrameOk");
      ShowDword(k, L"FrameBad", "FrameBad");
      ShowDword(k, L"TouchFrames", "TouchFrames");
      ShowDword(k, L"VhfReports", "VhfReports");
      ShowDword(k, L"LastX", "LastX");
      ShowDword(k, L"LastY", "LastY");
      RegCloseKey(k);
    }
    MessageBoxTimeoutA(0, g_buf, "mojito touch diag (critical, 12s)",
                       0x10 | 0x1000 | 0x10000, 0, 12000);
  }
}

static HANDLE OpenTouch(void) {
  HANDLE h;
  for (;;) {
    h = CreateFileW(L"\\\\.\\MojitoTouch", GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (h != INVALID_HANDLE_VALUE && h != 0) {
      return h;
    }
    Sleep(50);
  }
}

static unsigned int SendMouse(DWORD flags, DWORD dx, DWORD dy) {
  INPUT_MOUSE in;
  memset(&in, 0, sizeof(in));
  in.type = 0; // INPUT_MOUSE
  in.dx = dx;
  in.dy = dy;
  in.dwFlags = flags;
  return SendInput(1, &in, (int)sizeof(in));
}

static void PreSetupTest(void) {
  POINT p1, p2, p3;
  BOOL r1, r2, r3;
  DWORD e1, e2, e3, e4, e5, e6;
  unsigned int sm, sd, su;

  memset(&p1, 0, sizeof(p1));
  memset(&p2, 0, sizeof(p2));
  memset(&p3, 0, sizeof(p3));
  SetLastError(0); r1 = GetCursorPos(&p1); e1 = GetLastError();
  SetLastError(0); r2 = SetCursorPos(200, 200); e2 = GetLastError();
  Sleep(50);
  SetLastError(0); r3 = GetCursorPos(&p2); e3 = GetLastError();
  SetLastError(0);
  sm = SendMouse(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE,
                 (1000UL * 65535UL) / 3839UL, (500UL * 65535UL) / 2559UL);
  e4 = GetLastError();
  Sleep(50);
  GetCursorPos(&p3);
  SetLastError(0); sd = SendMouse(MOUSEEVENTF_LEFTDOWN, 0, 0); e5 = GetLastError();
  Sleep(30);
  SetLastError(0); su = SendMouse(MOUSEEVENTF_LEFTUP, 0, 0); e6 = GetLastError();

  g_len = 0;
  g_buf[0] = 0;
  App("mjt pre-setup input test\n");
  App("screen="); AppDec((DWORD)GetSystemMetrics(0)); App("x");
  AppDec((DWORD)GetSystemMetrics(1)); App("\n");
  App("p1="); AppDec((DWORD)p1.x); App(","); AppDec((DWORD)p1.y);
  App(" gp="); AppDec(r1 ? 1 : 0); App(" e="); AppHex(e1); App("\n");
  App("SetCursorPos(200,200)="); AppDec(r2 ? 1 : 0);
  App(" e="); AppHex(e2); App("\n");
  App("p2="); AppDec((DWORD)p2.x); App(","); AppDec((DWORD)p2.y);
  App(" gp="); AppDec(r3 ? 1 : 0); App(" e="); AppHex(e3); App("\n");
  App("SendInput move="); AppDec(sm); App(" e="); AppHex(e4); App("\n");
  App("p3="); AppDec((DWORD)p3.x); App(","); AppDec((DWORD)p3.y); App("\n");
  App("down="); AppDec(sd); App(" e="); AppHex(e5); App("\n");
  App("up="); AppDec(su); App(" e="); AppHex(e6); App("\n");
  MessageBoxTimeoutA(0, g_buf, "mjt pre-setup input test (auto close 20s)",
                     0x40 | 0x40000 | 0x1000 | 0x10000, 0, 20000);
}

static volatile DWORD g_touchSeen;
static volatile DWORD g_lastX;
static volatile DWORD g_lastY;
static volatile DWORD g_sendOk;
static volatile DWORD g_downCount;
static volatile DWORD g_fwFmt;
static volatile DWORD g_fw13;
static volatile DWORD g_fmt16;
static volatile DWORD g_rawValid;
static volatile DWORD g_rawAnyValid;
static volatile DWORD g_frameCount;
static volatile DWORD g_frameOk;
static volatile DWORD g_frameBad;
static volatile DWORD g_touchFrames;
static volatile DWORD g_fwDlStatus;
static volatile DWORD g_fwDlAttempts;
static volatile DWORD g_fwRecovery;
static volatile DWORD g_fwVer;
static volatile DWORD g_fwResetState;
static volatile DWORD g_okX;
static volatile DWORD g_okY;
static volatile DWORD g_autoClick;
static volatile DWORD g_elapsed;
static BYTE g_raw[16];
static BYTE g_rawAny[16];

static unsigned long TestThread(void *arg) {
  int tries;
  (void)arg;
  for (tries = 0; tries < 200; tries++) {
    void *h = FindWindowA(0, "mjt touch self-test (auto close 20s)");
    if (h) {
      void *btn;
      RECT r;
      Sleep(5000);
      h = FindWindowA(0, "mjt touch self-test (auto close 20s)");
      if (!h) {
        break;
      }
      btn = GetDlgItem(h, 1);
      if (btn && GetWindowRect(btn, &r)) {
        DWORD cx = (DWORD)((r.left + r.right) / 2);
        DWORD cy = (DWORD)((r.top + r.bottom) / 2);
        g_okX = cx;
        g_okY = cy;
        SendMouse(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE,
                  (cx * 65535UL) / 3839UL, (cy * 65535UL) / 2559UL);
        Sleep(50);
        SendMouse(MOUSEEVENTF_LEFTDOWN, 0, 0);
        Sleep(50);
        SendMouse(MOUSEEVENTF_LEFTUP, 0, 0);
        g_autoClick = 1;
      }
      break;
    }
    Sleep(50);
  }
  return 0;
}

static unsigned long RunRelayThread(void *arg) {
  HANDLE dev;
  BOOL prevDown = FALSE;
  DWORD lastX = 0, lastY = 0;
  (void)arg;

  dev = OpenTouch();
  for (;;) {
    MOJITO_TOUCH_STATE st;
    DWORD bytes = 0;
    BOOL ok;
    memset(&st, 0, sizeof(st));
    ok = DeviceIoControl(dev, IOCTL_MOJITO_GET_TOUCH, 0, 0,
                         &st, sizeof(st), &bytes, 0);
    if (!ok) {
      CloseHandle(dev);
      Sleep(50);
      dev = OpenTouch();
      prevDown = FALSE;
      continue;
    }
    g_fwFmt = st.FwFmtByte;
    g_fw13 = st.FwByte13;
    g_fmt16 = st.Format16;
    g_rawValid = st.LastRawValid;
    g_rawAnyValid = st.LastAnyValid;
    g_frameCount = st.FrameCount;
    g_frameOk = st.FrameOk;
    g_frameBad = st.FrameBad;
    g_touchFrames = st.TouchFrames;
    g_fwDlStatus = st.FwDownloadStatus;
    g_fwDlAttempts = st.FwDownloadAttempts;
    g_fwRecovery = st.FwRecoveryCount;
    g_fwVer = st.FwVer;
    g_fwResetState = st.FwResetState;
    for (DWORD ri = 0; ri < 16; ri++) {
      g_raw[ri] = st.LastRaw[ri];
      g_rawAny[ri] = st.LastAny[ri];
    }
    if (st.Count > 0) {
      DWORD x = st.Slots[0].X;
      DWORD y = st.Slots[0].Y;
      if (x >= 3840UL) x = 3839UL;
      if (y >= 2560UL) y = 2559UL;
      g_touchSeen++;
      g_lastX = x;
      g_lastY = y;
      if (!prevDown) {
        DWORD nx = (x * 65535UL) / 3839UL;
        DWORD ny = (y * 65535UL) / 2559UL;
        if (SendMouse(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE, nx, ny)) {
          g_sendOk++;
        }
        Sleep(10);
        if (SendMouse(MOUSEEVENTF_LEFTDOWN, 0, 0)) {
          g_sendOk++;
          g_downCount++;
        }
        prevDown = TRUE;
        lastX = x;
        lastY = y;
      } else {
        DWORD ddx = x > lastX ? x - lastX : lastX - x;
        DWORD ddy = y > lastY ? y - lastY : lastY - y;
        if (ddx >= 8 || ddy >= 8) {
          DWORD nx = (x * 65535UL) / 3839UL;
          DWORD ny = (y * 65535UL) / 2559UL;
          if (SendMouse(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE, nx, ny)) {
            g_sendOk++;
          }
          lastX = x;
          lastY = y;
        }
      }
    } else if (prevDown) {
      if (SendMouse(MOUSEEVENTF_LEFTUP, 0, 0)) {
        g_sendOk++;
      }
      prevDown = FALSE;
    }
    Sleep(4);
  }
  return 0;
}

static void LaunchSetup(void) {
  STARTUPINFOW si;
  PROCESS_INFORMATION pi;
  static wchar_t cmd[] = L"X:\\sources\\setup.exe";
  BOOL ok;

  memset(&si, 0, sizeof(si));
  si.cb = (DWORD)sizeof(si);
  memset(&pi, 0, sizeof(pi));
  ok = CreateProcessW(L"X:\\sources\\setup.exe", cmd, 0, 0, FALSE, 0, 0, 0, &si, &pi);
  if (!ok) {
    DWORD err = GetLastError();
    g_len = 0;
    g_buf[0] = 0;
    App("CreateProcess setup.exe failed err="); AppHex(err);
    MessageBoxTimeoutA(0, g_buf, "mjt_init setup launch failed",
                       0x10 | 0x1000 | 0x10000, 0, 12000);
  }
}

void mainCRTStartup(void);
void *volatile g_anchor = (void *)&mainCRTStartup;

void mainCRTStartup(void) {
  DWORD tid = 0;
  HANDLE th;
  RunDiag();
  th = CreateThread(0, 0, RunRelayThread, 0, 0, &tid);
  (void)th;
  LaunchSetup();
  for (;;) Sleep(1000);
}
