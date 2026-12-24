/* mojitolink: Windows service exposing a utility channel over USB device mode
 * (Synopsys URS/Ufx + GenericUsbFn) and a dynamic USB role agent. Runs as
 * LocalSystem. When mojito_ucsi reports a host/charger (DFP) attached, the
 * port switches to function mode (RoleSwitchMode=2); otherwise to host mode
 * (RoleSwitchMode=1) so a mouse/phone on the USB-C port can enumerate.
 * Host sends [u32 len][op u8 + data]; service replies [u32 len][u32 status + data].
 * Ops: 1 ping, 2 exec (cmd.exe /c), 3 readfile, 4 writefile. */
typedef unsigned long DWORD;
typedef unsigned long long ULONG_PTR;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef long LONG;
typedef unsigned short wchar_t;
typedef const wchar_t *LPCWSTR;
typedef const char *LPCSTR;
typedef void *HANDLE;
#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(long long)-1)
#define HKEY_LOCAL_MACHINE ((HANDLE)(ULONG_PTR)0x80000002ULL)
#define KEY_ALL_ACCESS 0xF003FUL
#define REG_SZ 1UL
#define REG_BINARY 3UL
#define REG_DWORD 4UL
#define REG_MULTI_SZ 7UL
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1UL
#define FILE_SHARE_WRITE 2UL
#define OPEN_EXISTING 3UL
#define CREATE_ALWAYS 2UL
#define FILE_FLAG_OVERLAPPED 0x40000000UL
#define FILE_ATTRIBUTE_NORMAL 0x80UL
#define CREATE_NO_WINDOW 0x08000000UL
#define STARTF_USESTDHANDLES 0x00000100UL
#define WAIT_OBJECT_0 0UL
#define ERROR_IO_PENDING 997UL
#define MAX_FRAME 60000UL

typedef struct { DWORD Data1; WORD Data2, Data3; BYTE Data4[8]; } GUID;
typedef struct {
  ULONG_PTR Internal, InternalHigh;
  DWORD Offset, OffsetHigh;
  void *hEvent;
} OVERLAPPED;
typedef struct { DWORD nLength; void *lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES;
typedef struct {
  DWORD dwServiceType, dwCurrentState, dwControlsAccepted, dwWin32ExitCode,
        dwServiceSpecificExitCode, dwCheckPoint, dwWaitHint;
} SERVICE_STATUS;
typedef struct { LPCWSTR lpServiceName; void *lpServiceProc; } SERVICE_TABLE_ENTRYW;
typedef struct {
  DWORD cb; DWORD pad0; wchar_t *lpReserved; wchar_t *lpDesktop; wchar_t *lpTitle;
  DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
  WORD wShowWindow, cbReserved2; DWORD pad1; BYTE *lpReserved2;
  HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOW;
typedef struct { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; } PROCESS_INFORMATION;

__declspec(dllimport) HANDLE CreateFileW(LPCWSTR, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL DeviceIoControl(HANDLE, DWORD, void *, DWORD, void *, DWORD, DWORD *, void *);
__declspec(dllimport) HANDLE CreateEventW(void *, BOOL, BOOL, LPCWSTR);
__declspec(dllimport) DWORD WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) BOOL ResetEvent(HANDLE);
__declspec(dllimport) BOOL CancelIoEx(HANDLE, void *);
__declspec(dllimport) BOOL GetOverlappedResult(HANDLE, void *, DWORD *, BOOL);
__declspec(dllimport) DWORD GetLastError(void);
__declspec(dllimport) void Sleep(DWORD);
__declspec(dllimport) BOOL CloseHandle(HANDLE);
__declspec(dllimport) BOOL DeleteFileW(LPCWSTR);
__declspec(dllimport) DWORD GetTickCount(void);
__declspec(dllimport) BOOL CreateProcessW(LPCWSTR, wchar_t *, void *, void *, BOOL, DWORD, void *, LPCWSTR,
                                          STARTUPINFOW *, PROCESS_INFORMATION *);
__declspec(dllimport) DWORD GetExitCodeProcess(HANDLE, DWORD *);
__declspec(dllimport) BOOL TerminateProcess(HANDLE, DWORD);
__declspec(dllimport) BOOL CreatePipe(HANDLE *, HANDLE *, SECURITY_ATTRIBUTES *, DWORD);
__declspec(dllimport) BOOL SetHandleInformation(HANDLE, DWORD, DWORD);
__declspec(dllimport) BOOL PeekNamedPipe(HANDLE, void *, DWORD, DWORD *, DWORD *, DWORD *);
__declspec(dllimport) BOOL ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) DWORD SetFilePointer(HANDLE, long, long *, DWORD);
__declspec(dllimport) long RegCreateKeyExW(HANDLE, LPCWSTR, DWORD, wchar_t *, DWORD, DWORD, void *, HANDLE *, DWORD *);
__declspec(dllimport) long RegOpenKeyExW(HANDLE, LPCWSTR, DWORD, DWORD, HANDLE *);
__declspec(dllimport) long RegQueryValueExW(HANDLE, LPCWSTR, DWORD *, DWORD *, BYTE *, DWORD *);
__declspec(dllimport) long RegSetValueExW(HANDLE, LPCWSTR, DWORD, DWORD, const BYTE *, DWORD);
__declspec(dllimport) long RegDeleteValueW(HANDLE, LPCWSTR);
__declspec(dllimport) long RegFlushKey(HANDLE);
__declspec(dllimport) long RegCloseKey(HANDLE);
__declspec(dllimport) void *RegisterServiceCtrlHandlerExW(LPCWSTR, void *, void *);
__declspec(dllimport) BOOL SetServiceStatus(void *, SERVICE_STATUS *);
__declspec(dllimport) BOOL StartServiceCtrlDispatcherW(SERVICE_TABLE_ENTRYW *);
__declspec(dllimport) void ExitProcess(DWORD);
__declspec(dllimport) DWORD CM_Get_Device_Interface_List_SizeW(DWORD *, GUID *, LPCWSTR, DWORD);
__declspec(dllimport) DWORD CM_Get_Device_Interface_ListW(GUID *, LPCWSTR, wchar_t *, DWORD, DWORD);

static void *memcpy(void *d, const void *s, unsigned long n) {
  BYTE *p = (BYTE *)d; const BYTE *q = (const BYTE *)s; while (n--) *p++ = *q++; return d;
}
static void *memset(void *d, int c, unsigned long n) {
  BYTE *p = (BYTE *)d; while (n--) *p++ = (BYTE)c; return d;
}
static int memcmp(const void *a, const void *b, unsigned long n) {
  const BYTE *p = (const BYTE *)a; const BYTE *q = (const BYTE *)b;
  while (n--) { if (*p != *q) return (int)*p - (int)*q; p++; q++; }
  return 0;
}
static unsigned int wlen(const wchar_t *s) { unsigned int n = 0; while (s && s[n]) n++; return n; }
static void wcopy(wchar_t *d, const wchar_t *s, unsigned int max) {
  unsigned int i = 0; while (s && s[i] && i + 1 < max) { d[i] = s[i]; i++; } if (max) d[i] = 0;
}
static void atow(wchar_t *d, const char *s, unsigned int max) {
  unsigned int i = 0; while (s && s[i] && i + 1 < max) { d[i] = (wchar_t)(BYTE)s[i]; i++; } if (max) d[i] = 0;
}
static void wtoa(char *d, const wchar_t *s, unsigned int max) {
  unsigned int i = 0; while (s && s[i] && i + 1 < max) { wchar_t c = s[i]; d[i] = (c > 0 && c < 128) ? (char)c : '?'; i++; } if (max) d[i] = 0;
}
static void put32(BYTE *b, DWORD v) { b[0] = (BYTE)v; b[1] = (BYTE)(v >> 8); b[2] = (BYTE)(v >> 16); b[3] = (BYTE)(v >> 24); }
static DWORD get32(const BYTE *b) { return (DWORD)b[0] | ((DWORD)b[1] << 8) | ((DWORD)b[2] << 16) | ((DWORD)b[3] << 24); }

static volatile int g_stop;
static volatile int g_pc_seen;
static void *g_status_handle;
static HANDLE g_io_event;

static const GUID m_iface_guid = { 0x6D1E0B9AUL, 0x4C2F, 0x4B8E, { 0x9A, 0x8A, 0x5E, 0x2F, 0x1C, 0x3D, 0x7A, 0x01 } };
#define IOCTL_CLASS_INFO_EX   0x22C03AUL
#define IOCTL_ACTIVATE        0x22C02CUL
#define IOCTL_TRANSFER_OUT    0x22C016UL
#define IOCTL_TRANSFER_IN_ZLP 0x22C011UL

static HANDLE RegCreate(const wchar_t *path) {
  HANDLE k = 0; DWORD disp = 0;
  LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, path, 0, 0, 0, KEY_ALL_ACCESS, 0, &k, &disp);
  return rc == 0 ? k : 0;
}
static void RegSetSz(const wchar_t *path, const wchar_t *name, const wchar_t *val) {
  HANDLE k = RegCreate(path); if (!k) return;
  DWORD bytes = (wlen(val) + 1) * 2;
  RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)val, bytes);
  RegCloseKey(k);
}
static void RegSetDword(const wchar_t *path, const wchar_t *name, DWORD val) {
  HANDLE k = RegCreate(path); if (!k) return;
  RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&val, 4);
  RegCloseKey(k);
}
static void RegSetBin(const wchar_t *path, const wchar_t *name, const BYTE *data, DWORD len) {
  HANDLE k = RegCreate(path); if (!k) return;
  RegSetValueExW(k, name, 0, REG_BINARY, data, len);
  RegCloseKey(k);
}
static void RegSetMulti(const wchar_t *path, const wchar_t *name, const wchar_t *val) {
  HANDLE k = RegCreate(path); if (!k) return;
  BYTE buf[64]; DWORD n = (wlen(val) + 2) * 2;
  if (n > sizeof(buf)) n = sizeof(buf);
  memset(buf, 0, sizeof(buf));
  memcpy(buf, val, wlen(val) * 2);
  RegSetValueExW(k, name, 0, REG_MULTI_SZ, buf, n);
  RegCloseKey(k);
}

static char *PutNum(char *p, DWORD v) {
  char t[12]; int m = 0;
  if (!v) { *p++ = '0'; return p; }
  while (v) { t[m++] = (char)('0' + (v % 10)); v /= 10; }
  while (m--) *p++ = t[m];
  return p;
}
static void LogLine(const char *s) {
  static wchar_t wpath[] = L"C:\\Windows\\Temp\\mojito_link.log";
  HANDLE h = CreateFileW(wpath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, 4, FILE_ATTRIBUTE_NORMAL, 0);
  char out[512]; DWORD n = 0, wr = 0;
  char *p = out;
  if (h == INVALID_HANDLE_VALUE) return;
  SetFilePointer(h, 0, 0, 2);
  *p++ = '['; p = PutNum(p, GetTickCount()); *p++ = ']'; *p++ = ' ';
  while (s && *s && p < out + sizeof(out)) *p++ = *s++;
  n = (DWORD)(p - out);
  if (n) WriteFile(h, out, n, &wr, 0);
  CloseHandle(h);
}

static void LogNum(const char *label, DWORD v) {
  char buf[128]; char *p = buf, *end = buf + sizeof(buf) - 4;
  while (label && *label && p < end) *p++ = *label++;
  p = PutNum(p, v); *p++ = '\n'; *p = 0;
  LogLine(buf);
}
static void LogState(const char *tag, DWORD role, DWORD want, DWORD conn, DWORD pdir, DWORD ptype, DWORD raw) {
  char buf[256]; char *p = buf, *end = buf + sizeof(buf) - 4;
  while (tag && *tag && p < end) *p++ = *tag++;
  *p++ = ' '; *p++ = 'r'; *p++ = '='; p = PutNum(p, role);
  *p++ = ' '; *p++ = 'w'; *p++ = '='; p = PutNum(p, want);
  *p++ = ' '; *p++ = 'c'; *p++ = '='; p = PutNum(p, conn);
  *p++ = ' '; *p++ = 'd'; *p++ = '='; p = PutNum(p, pdir);
  *p++ = ' '; *p++ = 't'; *p++ = '='; p = PutNum(p, ptype);
  *p++ = ' '; *p++ = 'x'; *p++ = '='; p = PutNum(p, raw);
  *p++ = '\n'; *p = 0;
  LogLine(buf);
}

static void ConfigureUsbfn(void) {
  static const BYTE desc[] = {
    9, 4, 0, 0, 2, 0xFF, 0, 0, 0,
    7, 5, 0x81, 2, 0, 2, 0,
    7, 5, 0x01, 2, 0, 2, 0
  };
  const wchar_t *base = L"SYSTEM\\CurrentControlSet\\Control\\USBFN";
  HANDLE k;
  { HANDLE d = RegCreate(L"SYSTEM\\CurrentControlSet\\Control\\USBFN\\Default"); if (d) RegCloseKey(d); }
  k = RegCreate(base);
  if (k) {
    DWORD v = 0x1209, p = 0x8752, bcd = 0x0101;
    const wchar_t *name = L"mojito";
    const wchar_t *prod = L"mojito Windows link";
    const wchar_t *ser = L"MOJITO0001";
    const wchar_t *cur = L"MojitoLink";
    RegSetValueExW(k, L"idVendor", 0, REG_DWORD, (const BYTE *)&v, 4);
    RegSetValueExW(k, L"idProduct", 0, REG_DWORD, (const BYTE *)&p, 4);
    RegSetValueExW(k, L"bcdDevice", 0, REG_DWORD, (const BYTE *)&bcd, 4);
    RegSetValueExW(k, L"ManufacturerString", 0, REG_SZ, (const BYTE *)name, (wlen(name) + 1) * 2);
    RegSetValueExW(k, L"ProductString", 0, REG_SZ, (const BYTE *)prod, (wlen(prod) + 1) * 2);
    RegSetValueExW(k, L"SerialNumberString", 0, REG_SZ, (const BYTE *)ser, (wlen(ser) + 1) * 2);
    RegSetValueExW(k, L"CurrentConfiguration", 0, REG_SZ, (const BYTE *)cur, (wlen(cur) + 1) * 2);
    RegCloseKey(k);
  }
  RegSetMulti(L"SYSTEM\\CurrentControlSet\\Control\\USBFN\\Configurations\\Default", L"InterfaceList", L"GenericUsbFn");
  RegSetMulti(L"SYSTEM\\CurrentControlSet\\Control\\USBFN\\Configurations\\MojitoLink", L"InterfaceList", L"GenericUsbFn");
  RegSetSz(L"SYSTEM\\CurrentControlSet\\Control\\USBFN\\Interfaces\\GenericUsbFn", L"InterfaceGuid",
           L"{6D1E0B9A-4C2F-4B8E-9A8A-5E2F1C3D7A01}");
  RegSetBin(L"SYSTEM\\CurrentControlSet\\Control\\USBFN\\Interfaces\\GenericUsbFn", L"InterfaceDescriptor", desc, sizeof(desc));
  k = RegCreate(L"SYSTEM\\CurrentControlSet\\Control\\USBFN\\Interfaces\\GenericUsbFn");
  if (k) { RegDeleteValueW(k, L"InterfaceNumber"); RegCloseKey(k); }
}

static const wchar_t *kUrsKey = L"SYSTEM\\CurrentControlSet\\Enum\\ACPI\\QCOM0C8B\\0\\Device Parameters";
static const wchar_t *kUcsiKey = L"SYSTEM\\CurrentControlSet\\Services\\mojito_ucsi\\Parameters";
static const wchar_t *kLinkKey = L"SYSTEM\\CurrentControlSet\\Services\\MojitoLink\\Parameters";

static DWORD RegGetDword(const wchar_t *path, const wchar_t *name, DWORD def, int *found) {
  HANDLE k = 0; DWORD v = def, len = sizeof(v), type = 0;
  if (found) *found = 0;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, 0x20019, &k) != 0 || !k) return def;
  if (RegQueryValueExW(k, name, 0, &type, (BYTE *)&v, &len) == 0 && type == REG_DWORD && len == 4) {
    if (found) *found = 1;
  } else v = def;
  RegCloseKey(k);
  return v;
}

static const wchar_t *kForceFlag = L"C:\\ProgramData\\MojitoLink\\force_function.flag";

static int ForceFlagPresent(void) {
  HANDLE h = CreateFileW(kForceFlag, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) return 0;
  CloseHandle(h);
  return 1;
}

static int ConsumeForceFlag(void) {
  if (!ForceFlagPresent()) return 0;
  DeleteFileW(kForceFlag);
  return 1;
}

/* 2 = function mode (PC host/charger on the other end; keeps MojitoLink),
 * 1 = host mode (mouse/phone/accessory or nothing attached). Falls back to
 * function mode until mojito_ucsi has completed its first GET_CONNECTOR_STATUS
 * (Valid=1), so a boot-time stale/zeroed state never forces host role. */
static DWORD DesiredRole(DWORD *outConn, DWORD *outDir, DWORD *outType, DWORD *outRaw) {
  int haveValid = 0, haveDir = 0, havePartner = 0;
  DWORD valid = RegGetDword(kUcsiKey, L"Valid", 0, &haveValid);
  DWORD connected = RegGetDword(kUcsiKey, L"Connected", 0, 0);
  DWORD pdir = RegGetDword(kUcsiKey, L"PowerDirection", 0, &haveDir);
  DWORD ptype = RegGetDword(kUcsiKey, L"PartnerType", 0, &havePartner);
  DWORD raw = RegGetDword(kUcsiKey, L"StatusRaw", 0, 0);
  if (outConn) *outConn = connected;
  if (outDir) *outDir = pdir;
  if (outType) *outType = ptype;
  if (outRaw) *outRaw = raw;
  if (!haveValid || !valid) return 2;
  if (!connected) return 1; /* unattached: ready to act as host */
  /* PowerDirection 0 = consumer/sink (PC or charger is the source/host -> keep
     MojitoLink function mode); 1 = provider/source (OTG mouse/phone attached
     -> host mode). Some ADSP builds report PartnerType inconsistently for PD
     PC connections (observed PartnerType=2/UFP with Local consumer), so use
     PowerDirection as the primary signal and PartnerType only as fallback. */
  if (haveDir) return pdir ? 1 : 2;
  if (havePartner) return (ptype == 1) ? 2 : 1;
  return 2;
}

static BOOL SetRoleSwitchMode(DWORD mode) {
  HANDLE k = RegCreate(kUrsKey);
  DWORD v = mode; LONG rc;
  if (!k) return FALSE;
  rc = RegSetValueExW(k, L"RoleSwitchMode", 0, REG_DWORD, (const BYTE *)&v, 4);
  if (rc == 0) RegFlushKey(k);
  RegCloseKey(k);
  return rc == 0;
}

static void RestartUrs(void) {
  wchar_t cmd[256];
  STARTUPINFOW si; PROCESS_INFORMATION pi;
  const wchar_t *c = L"pnputil.exe /restart-device \"ACPI\\QCOM0C8B\\0\"";
  DWORD start = GetTickCount();
  wcopy(cmd, c, 256);
  memset(&si, 0, sizeof(si)); si.cb = sizeof(si);
  memset(&pi, 0, sizeof(pi));
  if (CreateProcessW(L"C:\\Windows\\System32\\pnputil.exe", cmd, 0, 0, FALSE, CREATE_NO_WINDOW, 0, 0, &si, &pi)) {
    DWORD w = WaitForSingleObject(pi.hProcess, 60000);
    if (w != WAIT_OBJECT_0) {
      LogLine("restart URS timeout\n");
      TerminateProcess(pi.hProcess, 1);
    }
    LogNum("restart URS ms=", GetTickCount() - start);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
  } else {
    LogLine("restart URS spawn failed\n");
  }
}

static int IoCall(HANDLE h, DWORD code, void *in, DWORD inLen, void *out, DWORD outLen, DWORD timeoutMs, DWORD *gotOut) {
  OVERLAPPED ov; DWORD got = 0; BOOL ok; DWORD err = 0;
  memset(&ov, 0, sizeof(ov));
  ov.hEvent = g_io_event;
  ResetEvent(g_io_event);
  ok = DeviceIoControl(h, code, in, inLen, out, outLen, &got, &ov);
  err = ok ? 0 : GetLastError();
  if (!ok && err == ERROR_IO_PENDING) {
    DWORD w = WaitForSingleObject(g_io_event, timeoutMs);
    if (w == WAIT_OBJECT_0) {
      if (!GetOverlappedResult(h, &ov, &got, TRUE)) { err = GetLastError(); ok = FALSE; }
      else ok = TRUE;
    } else {
      CancelIoEx(h, &ov);
      WaitForSingleObject(g_io_event, 2000);
      if (gotOut) *gotOut = 0;
      return -1; /* timeout */
    }
  }
  if (gotOut) *gotOut = got;
  return ok ? 0 : -(int)(err ? err : 1);
}

static int FindIface(wchar_t *out, DWORD maxW) {
  DWORD len = 0; DWORD cr;
  cr = CM_Get_Device_Interface_List_SizeW(&len, (GUID *)&m_iface_guid, 0, 0);
  if (cr != 0 || len <= 1 || len > maxW) return 0;
  cr = CM_Get_Device_Interface_ListW((GUID *)&m_iface_guid, 0, out, len, 0);
  if (cr != 0) return 0;
  out[maxW - 1] = 0;
  return out[0] != 0;
}

static int GetPipes(HANDLE h, DWORD *pipeIn, DWORD *pipeOut) {
  static BYTE buf[4096];
  DWORD got = 0; int i, sp;
  memset(buf, 0, sizeof(buf));
  if (IoCall(h, IOCTL_CLASS_INFO_EX, 0, 0, buf, sizeof(buf), 3000, &got) != 0) return 0;
  *pipeIn = *pipeOut = 0xFFFFFFFFUL;
  for (sp = 2; sp >= 0; sp--) {
    DWORD base = (DWORD)sp * 196, cnt = buf[base + 2];
    for (i = 0; i < (int)cnt && i < 16; i++) {
      DWORD p = base + 4 + (DWORD)i * 12;
      BYTE addr = buf[p + 2], attr = buf[p + 3];
      DWORD id = get32(buf + p + 8);
      if ((attr & 3) != 2) continue;
      if (addr & 0x80) *pipeIn = id; else *pipeOut = id;
    }
    if (*pipeIn != 0xFFFFFFFFUL || *pipeOut != 0xFFFFFFFFUL) break;
  }
  return *pipeIn != 0xFFFFFFFFUL && *pipeOut != 0xFFFFFFFFUL;
}

static DWORD RunCommand(const char *cmd, BYTE *out, DWORD cap, DWORD *outLen) {
  static wchar_t wcmd[4096];
  HANDLE hRead = 0, hWrite = 0;
  SECURITY_ATTRIBUTES sa; STARTUPINFOW si; PROCESS_INFORMATION pi;
  DWORD start, ec = 0xEE000000UL, total = 0;
  *outLen = 0;
  wcopy(wcmd, L"cmd.exe /c ", 4096);
  {
    unsigned int n = wlen(wcmd);
    atow(wcmd + n, cmd, 4096 - n);
  }
  sa.nLength = sizeof(sa); sa.lpSecurityDescriptor = 0; sa.bInheritHandle = TRUE;
  if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return 0xEE000001UL;
  SetHandleInformation(hRead, 1, 0);
  memset(&si, 0, sizeof(si)); si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = hWrite; si.hStdError = hWrite; si.hStdInput = 0;
  memset(&pi, 0, sizeof(pi));
  if (!CreateProcessW(L"C:\\Windows\\System32\\cmd.exe", wcmd, 0, 0, TRUE, CREATE_NO_WINDOW, 0, 0, &si, &pi)) {
    ec = 0xEE000002UL;
    CloseHandle(hWrite); CloseHandle(hRead); return ec;
  }
  CloseHandle(hWrite);
  start = GetTickCount();
  for (;;) {
    DWORD avail = 0, got = 0;
    if (PeekNamedPipe(hRead, 0, 0, 0, &avail, 0)) {
      if (avail > 0) {
        BYTE tmp[4096];
        DWORD want = avail > sizeof(tmp) ? sizeof(tmp) : avail;
        if (ReadFile(hRead, tmp, want, &got, 0) && got > 0) {
          if (total < cap) {
            DWORD n = cap - total; if (n > got) n = got;
            memcpy(out + total, tmp, n); total += n;
          }
          continue;
        }
      }
    }
    if (WaitForSingleObject(pi.hProcess, 10) == WAIT_OBJECT_0) {
      DWORD avail2 = 0;
      if (PeekNamedPipe(hRead, 0, 0, 0, &avail2, 0) && avail2 > 0) continue;
      break;
    }
    if (g_stop) { TerminateProcess(pi.hProcess, 1); break; }
    if (GetTickCount() - start > 120000UL) { TerminateProcess(pi.hProcess, 1); ec = 0xEE000003UL; break; }
  }
  GetExitCodeProcess(pi.hProcess, &ec);
  CloseHandle(pi.hThread); CloseHandle(pi.hProcess); CloseHandle(hRead);
  *outLen = total;
  return ec;
}

static int ReadFileCmd(const BYTE *data, DWORD len, BYTE *resp, DWORD *respLen) {
  DWORD off, maxlen, i, plen; wchar_t wpath[512]; HANDLE h; DWORD got = 0, total = 0;
  if (len < 8) return -1;
  off = get32(data); maxlen = get32(data + 4);
  plen = len - 8; if (plen > 511) plen = 511;
  memset(wpath, 0, sizeof(wpath));
  for (i = 0; i < plen; i++) wpath[i] = (wchar_t)(BYTE)data[8 + i];
  if (wpath[0] == 0) return -1;
  if (maxlen > MAX_FRAME - 8) maxlen = MAX_FRAME - 8;
  h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) { put32(resp, GetLastError()); *respLen = 4; return 0; }
  if (off) SetFilePointer(h, (long)off, 0, 0);
  if (maxlen > 0) ReadFile(h, resp + 8, maxlen, &got, 0);
  total = got;
  CloseHandle(h);
  put32(resp, 0); put32(resp + 4, total);
  *respLen = 8 + total;
  return 0;
}

static int WriteFileCmd(const BYTE *data, DWORD len, BYTE *resp, DWORD *respLen) {
  DWORD off, i, plen, n, written = 0; wchar_t wpath[512]; HANDLE h; const BYTE *p;
  if (len < 5) { put32(resp, 0xFFFFFFFFUL); *respLen = 4; return 0; }
  off = get32(data);
  p = data + 4; n = len - 4;
  for (i = 0; i < n && p[i]; i++) {}
  if (i == 0 || i >= n || i > 511) { put32(resp, 0xFFFFFFFEUL); *respLen = 4; return 0; }
  plen = i;
  memset(wpath, 0, sizeof(wpath));
  for (i = 0; i < plen; i++) wpath[i] = (wchar_t)(BYTE)p[i];
  h = CreateFileW(wpath, GENERIC_WRITE, 0, 0, off ? OPEN_EXISTING : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (h == INVALID_HANDLE_VALUE) { put32(resp, GetLastError()); *respLen = 4; return 0; }
  if (off) SetFilePointer(h, (long)off, 0, 0);
  n = len - 4 - plen - 1;
  if (n && !WriteFile(h, p + plen + 1, n, &written, 0)) put32(resp, GetLastError());
  else put32(resp, 0);
  put32(resp + 4, written);
  CloseHandle(h);
  *respLen = 8;
  return 0;
}

static int SendReply(HANDLE h, DWORD pipeIn, const BYTE *payload, DWORD len) {
  static BYTE frame[65536];
  DWORD total = 4 + len, got = 0;
  if (total > sizeof(frame) || total > 65000) return -1;
  put32(frame, len);
  memcpy(frame + 4, payload, len);
  return IoCall(h, IOCTL_TRANSFER_IN_ZLP, &pipeIn, 4, frame, total, 5000, &got);
}

static int HandleRequest(HANDLE h, DWORD pipeIn, const BYTE *payload, DWORD len) {
  static BYTE resp[MAX_FRAME + 16];
  DWORD respLen = 0, outLen = 0;
  BYTE op;
  if (len < 1) return 0;
  op = payload[0];
  if (op == 1) {
    put32(resp, 0);
    memcpy(resp + 4, "mojito-link\n", 12);
    respLen = 4 + 12;
  } else if (op == 2) {
    static char cmd[4096];
    DWORD n = len - 1; if (n >= sizeof(cmd)) n = sizeof(cmd) - 1;
    memcpy(cmd, payload + 1, n); cmd[n] = 0;
    DWORD ec = RunCommand(cmd, resp + 8, MAX_FRAME - 8, &outLen);
    put32(resp, 0); put32(resp + 4, ec);
    respLen = 8 + outLen;
  } else if (op == 3) {
    if (ReadFileCmd(payload + 1, len - 1, resp, &respLen) != 0) respLen = 0;
  } else if (op == 4) {
    if (WriteFileCmd(payload + 1, len - 1, resp, &respLen) != 0) respLen = 0;
  } else {
    put32(resp, 0xFFFFFFFEUL); respLen = 4;
  }
  if (!respLen) { put32(resp, 0xFFFFFFFDUL); respLen = 4; }
  return SendReply(h, pipeIn, resp, respLen);
}

static void LinkLoop(HANDLE h, DWORD pipeIn, DWORD pipeOut) {
  static BYTE rx[131072];
  DWORD rxlen = 0, errors = 0, lastRoleCheck = 0;
  int lasterr = 0;
  while (!g_stop) {
    static BYTE buf[65536];
    DWORD now = GetTickCount();
    if (now - lastRoleCheck > 1000) {
      DWORD c = 0, d = 0;
      DWORD w;
      lastRoleCheck = now;
      if (ForceFlagPresent()) return; /* manual reconnect request */
      w = DesiredRole(&c, &d, 0, 0);
      if (c && d == 0) g_pc_seen = 1;
      /* Only leave for host role once a PC session actually existed. With no
         PC ever attached, stay in function mode and keep the interface open so
         the host can SET_CONFIGURATION whenever it plugs in. */
      if (w != 2 && g_pc_seen) return;
    }
    DWORD inpipe = pipeOut, got = 0;
    int rc = IoCall(h, IOCTL_TRANSFER_OUT, &inpipe, 4, buf, sizeof(buf), 500, &got);
    if (rc == 0) {
      errors = 0;
      if (got > 0) {
        if (rxlen + got > sizeof(rx)) { rxlen = 0; }
        else { memcpy(rx + rxlen, buf, got); rxlen += got; }
        while (rxlen >= 4) {
          DWORD flen = get32(rx);
          if (flen == 0 || flen > MAX_FRAME) { rxlen = 0; break; }
          if (rxlen < 4 + flen) break;
          if (HandleRequest(h, pipeIn, rx + 4, flen) != 0) {
            rxlen = 0; return;
          }
          rxlen -= 4 + flen;
          if (rxlen) memcpy(rx, rx + 4 + flen, rxlen);
        }
      }
    } else if (rc == -1) {
      errors = 0; /* idle poll timeout */
    } else {
      if (rc != lasterr) { LogNum("rx err=", (DWORD)(-rc)); lasterr = rc; }
      /* ERROR_BUSY (170) means the host has not issued SET_CONFIGURATION yet.
         Keep the interface handle open and retry: closing it here resets UFN
         re-enumeration and can livelock the host's SET_CONFIGURATION forever
         (the old 5 s activate/close loop). ERROR_OPERATION_ABORTED (995) is
         also transient. */
      if (rc != -170 && rc != -995) {
        errors++;
        if (errors > 50) return;
      } else {
        errors = 0;
      }
      Sleep(250);
    }
  }
}

static void WorkerLoop(void) {
  DWORD role, lastConn = 0xFFFFFFFFUL, lastDir = 0xFFFFFFFFUL,
        lastType = 0xFFFFFFFFUL, lastRaw = 0xFFFFFFFFUL, lastWant = 0xFFFFFFFFUL;
  int restarts = 0, pcCount = 0;
  DWORD manualUntil = 0;
  LogLine("service worker start\n");
  ConfigureUsbfn();
  LogLine("usbfn configured\n");
  role = RegGetDword(kUrsKey, L"RoleSwitchMode", 0, 0);
  LogNum("startup role=", role);
  Sleep(2000);
  for (;;) {
    wchar_t path[512];
    HANDLE h;
    DWORD pin, pout, want, conn = 0, dir = 0, ptype = 0, raw = 0;
    int target = 0;
    if (g_stop) return;
    if (ConsumeForceFlag()) {
      LogLine("manual force function\n");
      SetRoleSwitchMode(2);
      role = 2;
      g_pc_seen = 0;
      pcCount = 0;
      restarts = 0;
      manualUntil = GetTickCount() + 30000UL;
      RestartUrs();
      LogLine("manual restart URS done\n");
      Sleep(3000);
      continue;
    }
    want = DesiredRole(&conn, &dir, &ptype, &raw);
    /* After a manual reconnect request keep function mode for 30 s while UCSI
       repopulates and the host enumerates the GenericUsbFn interface. */
    if ((int)(manualUntil - GetTickCount()) > 0) want = 2;
    RegSetDword(kLinkKey, L"WantedRole", want);
    RegSetDword(kLinkKey, L"CurrentRole", role);
    if (want != lastWant || conn != lastConn || dir != lastDir || ptype != lastType || raw != lastRaw) {
      LogState("state", role, want, conn, dir, ptype, raw);
      lastWant = want; lastConn = conn; lastDir = dir; lastType = ptype; lastRaw = raw;
    }
    {
      int pcPresent = (conn && dir == 0);
      int periphPresent = (conn && dir != 0);
      if (role == 2 && pcPresent)
        g_pc_seen = 1;
      if (role == 2) {
        if (want == 1 && (g_pc_seen || periphPresent))
          target = 1;
      } else if (role == 1) {
        if (periphPresent) {
          pcCount = 0;
          g_pc_seen = 0;
        } else if (pcPresent) {
          /* PC came back while still in host role. Peripheral attach shows a
             short (about 6-8 s) consumer/DFP transient before provider/source;
             requiring 12 s of continuous PC-like state filters that out and
             then switches back to function. */
          pcCount++;
          if (pcCount == 1) LogLine("host pc candidate\n");
          if (pcCount >= 12) target = 2;
        } else {
          /* No device attached: stay in host indefinitely so any number of
             peripherals can be swapped without leaving host. */
          pcCount = 0;
        }
      }
    }
    if (target != 0 && target != (int)role) {
      if (!SetRoleSwitchMode((DWORD)target)) { LogLine("role set failed\n"); Sleep(1000); continue; }
      role = (DWORD)target;
      LogNum("role set=", role);
      RestartUrs();
      LogLine("restart URS done\n");
      restarts = 0;
      pcCount = 0;
      if (role == 1) {
        /* Record function as next-boot role immediately without restarting
           URS again, so crashes/power loss cannot persist host role. */
        SetRoleSwitchMode(2);
        LogLine("next boot role=2\n");
        g_pc_seen = 0;
      } else {
        g_pc_seen = 0;
      }
      Sleep(3000);
      continue;
    }
    if (role == 1) {
      Sleep(1000);
      continue;
    }
    if (!FindIface(path, 512)) {
      if (restarts < 20) {
        LogLine("restart URS\n");
        RestartUrs();
        restarts++;
        Sleep(5000);
      } else {
        LogLine("interface retry cooldown\n");
        restarts = 0;
        Sleep(5000);
      }
      continue;
    }
    LogLine("interface found\n");
    h = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0,
                    OPEN_EXISTING, FILE_FLAG_OVERLAPPED, 0);
    if (h == INVALID_HANDLE_VALUE) { LogLine("open failed\n"); Sleep(1000); continue; }
    if (!GetPipes(h, &pin, &pout)) { LogLine("pipes failed\n"); CloseHandle(h); Sleep(1000); continue; }
    {
      int arc = IoCall(h, IOCTL_ACTIVATE, 0, 0, 0, 0, 3000, 0);
      if (arc != 0) { LogNum("activate failed err=", (DWORD)(-arc)); CloseHandle(h); Sleep(1000); continue; }
    }
    LogLine("activated\n");
    LinkLoop(h, pin, pout);
    LogLine("link loop exit\n");
    CloseHandle(h);
    restarts = 0;
    Sleep(1000);
  }
}

static DWORD Handler(DWORD ctrl, DWORD evtype, void *data, void *ctx) {
  (void)evtype; (void)data; (void)ctx;
  if (ctrl == 0 /*STOP*/ || ctrl == 5 /*SHUTDOWN*/) g_stop = 1;
  return 0;
}

static void SetSvc(DWORD state, DWORD accept) {
  SERVICE_STATUS ss;
  memset(&ss, 0, sizeof(ss));
  ss.dwServiceType = 0x10;
  ss.dwCurrentState = state;
  ss.dwControlsAccepted = accept;
  SetServiceStatus(g_status_handle, &ss);
}

static void ServiceMain(DWORD argc, wchar_t **argv) {
  (void)argc; (void)argv;
  g_stop = 0;
  LogLine("ServiceMain entry\n");
  g_status_handle = RegisterServiceCtrlHandlerExW(L"MojitoLink", Handler, 0);
  if (!g_status_handle) { LogLine("RegisterServiceCtrlHandlerEx failed\n"); return; }
  SetSvc(2 /*START_PENDING*/, 0);
  g_io_event = CreateEventW(0, TRUE, FALSE, 0);
  if (!g_io_event) { LogLine("CreateEvent failed\n"); SetSvc(1, 0); return; }
  SetSvc(4 /*RUNNING*/, 5 /*STOP|SHUTDOWN*/);
  LogLine("service running\n");
  WorkerLoop();
  SetRoleSwitchMode(2);   /* next boot must start in function mode */
  LogLine("service stopped; next boot role=2\n");
  CloseHandle(g_io_event);
  SetSvc(1 /*STOPPED*/, 0);
}

void mainCRTStartup(void);
void *volatile g_anchor = (void *)&mainCRTStartup;

void mainCRTStartup(void) {
  SERVICE_TABLE_ENTRYW table[2];
  LogLine("main entry\n");
  table[0].lpServiceName = L"MojitoLink";
  table[0].lpServiceProc = (void *)ServiceMain;
  table[1].lpServiceName = 0;
  table[1].lpServiceProc = 0;
  LogLine("dispatcher start\n");
  StartServiceCtrlDispatcherW(table);
  LogLine("dispatcher exit\n");
  ExitProcess(0);
}
