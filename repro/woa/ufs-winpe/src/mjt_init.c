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
#define UFS_TEST_INBOX 0
#define UFS_TEST_ACPI 1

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

typedef struct {
  DWORD cbSize;
  DWORD pad;
  const wchar_t *pszInstanceId;
  const wchar_t *pszzHardwareIds;
  const wchar_t *pszzCompatibleIds;
  const void *pContainerId;
  DWORD CapabilityFlags;
  DWORD pad2;
  const wchar_t *pszDeviceDescription;
  const wchar_t *pszDeviceLocation;
  const void *pSecurityDescriptor;
} SW_DEVICE_CREATE_INFO;

typedef struct {
  DWORD Data1;
  WORD Data2;
  WORD Data3;
  BYTE Data4[8];
} GUID;

typedef struct {
  GUID fmtid;
  DWORD pid;
} DEVPROPKEY;

typedef struct {
  DWORD cbSize;
  GUID ClassGuid;
  DWORD DevInst;
  ULONGLONG Reserved;
} SP_DEVINFO_DATA;

typedef void (*SW_DEVICE_CREATE_CALLBACK)(void *, long, void *, const wchar_t *);
typedef long (*WPE_LOAD_DRIVER_ONLINE)(const wchar_t *, int, unsigned long *);

__declspec(dllimport) void *LoadLibraryW(LPCWSTR);
__declspec(dllimport) void *GetProcAddress(void *, const char *);
__declspec(dllimport) BOOL SetupCopyOEMInfW(const wchar_t *, const wchar_t *, DWORD, DWORD,
                                            wchar_t *, DWORD, DWORD *, wchar_t **);
__declspec(dllimport) BOOL UpdateDriverForPlugAndPlayDevicesW(void *, const wchar_t *,
                                                              const wchar_t *, DWORD, BOOL *);
__declspec(dllimport) BOOL DiInstallDriverW(void *, const wchar_t *, DWORD, BOOL *);
__declspec(dllimport) void *SetupDiGetClassDevsW(const GUID *, const wchar_t *, void *, DWORD);
__declspec(dllimport) BOOL SetupDiEnumDeviceInfo(void *, DWORD, SP_DEVINFO_DATA *);
__declspec(dllimport) BOOL SetupDiGetDeviceRegistryPropertyW(void *, SP_DEVINFO_DATA *, DWORD,
                                                             DWORD *, BYTE *, DWORD, DWORD *);
__declspec(dllimport) BOOL SetupDiGetDeviceInstanceIdW(void *, SP_DEVINFO_DATA *, wchar_t *,
                                                       DWORD, DWORD *);
__declspec(dllimport) BOOL SetupDiDestroyDeviceInfoList(void *);
__declspec(dllimport) BOOL SetupDiGetDevicePropertyW(void *, SP_DEVINFO_DATA *, const DEVPROPKEY *,
                                                     DWORD *, BYTE *, DWORD, DWORD *, DWORD);
__declspec(dllimport) DWORD GetFileSize(HANDLE, DWORD *);
__declspec(dllimport) DWORD SetFilePointer(HANDLE, long, long *, DWORD);
__declspec(dllimport) BOOL ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) BOOL FlushFileBuffers(HANDLE);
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
__declspec(dllimport) long RegLoadKeyW(HANDLE, LPCWSTR, LPCWSTR);
__declspec(dllimport) long RegUnLoadKeyW(HANDLE, LPCWSTR);
__declspec(dllimport) long RegCreateKeyExW(HANDLE, LPCWSTR, DWORD, wchar_t *, DWORD, DWORD, void *, HANDLE *, DWORD *);
__declspec(dllimport) long RegSetValueExW(HANDLE, LPCWSTR, DWORD, DWORD, const BYTE *, DWORD);
__declspec(dllimport) DWORD GetFileAttributesW(LPCWSTR);
__declspec(dllimport) BOOL CreateDirectoryW(LPCWSTR, void *);
__declspec(dllimport) BOOL CopyFileW(LPCWSTR, LPCWSTR, BOOL);
__declspec(dllimport) BOOL DeleteFileW(LPCWSTR);
__declspec(dllimport) long RtlAdjustPrivilege(DWORD, BOOL, BOOL, BOOL *);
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
__declspec(dllimport) BOOL GetExitCodeProcess(HANDLE, DWORD *);
__declspec(dllimport) BOOL TerminateProcess(HANDLE, DWORD);
__declspec(dllimport) long SwDeviceCreate(const wchar_t *, const wchar_t *,
                                          const SW_DEVICE_CREATE_INFO *, DWORD,
                                          const void *, SW_DEVICE_CREATE_CALLBACK,
                                          void *, void **);
__declspec(dllimport) DWORD CM_Get_DevNode_Status(unsigned long *, unsigned long *,
                                                  DWORD, DWORD);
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

static const BYTE g_cert[] = {
  0x30,0x82,0x03,0x3C,0x30,0x82,0x02,0x24,0xA0,0x03,0x02,0x01,0x02,0x02,0x14,0x6D,
  0x51,0x18,0x14,0xB0,0x4A,0x79,0x46,0x9E,0xDC,0x17,0xCB,0xDF,0xFF,0xA5,0x6D,0x82,
  0xA6,0x88,0x7E,0x30,0x0D,0x06,0x09,0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0B,
  0x05,0x00,0x30,0x2D,0x31,0x1A,0x30,0x18,0x06,0x03,0x55,0x04,0x03,0x0C,0x11,0x6D,
  0x6F,0x6A,0x69,0x74,0x6F,0x20,0x74,0x6F,0x75,0x63,0x68,0x20,0x74,0x65,0x73,0x74,
  0x31,0x0F,0x30,0x0D,0x06,0x03,0x55,0x04,0x0A,0x0C,0x06,0x6D,0x6F,0x6A,0x69,0x74,
  0x6F,0x30,0x1E,0x17,0x0D,0x32,0x36,0x31,0x32,0x31,0x36,0x30,0x31,0x34,0x36,0x34,
  0x37,0x5A,0x17,0x0D,0x33,0x36,0x31,0x32,0x31,0x33,0x30,0x31,0x34,0x36,0x34,0x37,
  0x5A,0x30,0x2D,0x31,0x1A,0x30,0x18,0x06,0x03,0x55,0x04,0x03,0x0C,0x11,0x6D,0x6F,
  0x6A,0x69,0x74,0x6F,0x20,0x74,0x6F,0x75,0x63,0x68,0x20,0x74,0x65,0x73,0x74,0x31,
  0x0F,0x30,0x0D,0x06,0x03,0x55,0x04,0x0A,0x0C,0x06,0x6D,0x6F,0x6A,0x69,0x74,0x6F,
  0x30,0x82,0x01,0x22,0x30,0x0D,0x06,0x09,0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,
  0x01,0x05,0x00,0x03,0x82,0x01,0x0F,0x00,0x30,0x82,0x01,0x0A,0x02,0x82,0x01,0x01,
  0x00,0xCD,0xDE,0x43,0x8D,0x50,0xC6,0x1E,0x27,0x05,0xE7,0xFE,0xD3,0x4C,0xB5,0x5F,
  0xE3,0xE1,0xC9,0x37,0xB6,0x84,0xEE,0x47,0x2A,0xA7,0x66,0xC6,0x44,0xA5,0x17,0x71,
  0x71,0xF4,0x0B,0x9B,0xB9,0xCA,0x9C,0x06,0x1E,0x18,0xEF,0xE2,0x1B,0x0E,0xC2,0xC3,
  0xFA,0xDD,0xAA,0x36,0x6F,0xA1,0x21,0x15,0xA4,0x11,0x00,0xD8,0x83,0x5F,0xA7,0xFD,
  0xAD,0x57,0x1E,0x1C,0x50,0x39,0xDF,0x44,0xB7,0x37,0xD9,0x11,0xDA,0xDA,0x83,0xFD,
  0x79,0x5E,0xC6,0xB4,0x17,0x41,0xAB,0x08,0x96,0xEB,0xA4,0x9B,0x56,0xD6,0x9D,0xC5,
  0xC8,0x1C,0x50,0x95,0x88,0x0A,0x9A,0x46,0xDD,0x28,0xB9,0x09,0xA7,0x93,0xB7,0xC6,
  0xA5,0xC7,0xB7,0xC2,0x78,0xB3,0x6B,0xDF,0xB1,0xA5,0x87,0x6B,0x30,0x71,0x1F,0x42,
  0xBE,0x90,0x33,0x38,0x99,0x22,0x05,0x8E,0xC3,0xDE,0x31,0x32,0xD1,0x31,0x17,0x53,
  0xD6,0x29,0xCC,0xB4,0x3B,0x4E,0x6A,0x59,0x05,0x74,0xC3,0x03,0x3B,0x0E,0x17,0xB3,
  0x99,0xE0,0x9A,0x7E,0x14,0x62,0xA5,0x33,0xD8,0x0E,0x3E,0xCF,0xE2,0xE1,0x74,0xF5,
  0xCF,0x81,0xA4,0x3B,0x0C,0xB4,0xDE,0x11,0x71,0xA7,0xAD,0x0D,0xC1,0x51,0x84,0x26,
  0x23,0x43,0x1E,0xC3,0x08,0xE8,0x63,0x43,0x6F,0x6D,0x13,0x6A,0x93,0x26,0x71,0x3D,
  0x1D,0x03,0xB0,0x6F,0xA7,0x9C,0x27,0x58,0x27,0x97,0x1C,0xBA,0x7D,0xF0,0x34,0x5C,
  0xBC,0xA8,0x44,0x9D,0x88,0x80,0x03,0x0E,0x29,0xD4,0xCE,0x00,0x51,0x78,0x52,0xC5,
  0xD6,0xFA,0xC1,0x7C,0x3A,0x5B,0x52,0x05,0x6B,0x2B,0x22,0xAB,0x8F,0x58,0x17,0x58,
  0xD5,0x02,0x03,0x01,0x00,0x01,0xA3,0x54,0x30,0x52,0x30,0x0C,0x06,0x03,0x55,0x1D,
  0x13,0x01,0x01,0xFF,0x04,0x02,0x30,0x00,0x30,0x0E,0x06,0x03,0x55,0x1D,0x0F,0x01,
  0x01,0xFF,0x04,0x04,0x03,0x02,0x07,0x80,0x30,0x13,0x06,0x03,0x55,0x1D,0x25,0x04,
  0x0C,0x30,0x0A,0x06,0x08,0x2B,0x06,0x01,0x05,0x05,0x07,0x03,0x03,0x30,0x1D,0x06,
  0x03,0x55,0x1D,0x0E,0x04,0x16,0x04,0x14,0x05,0x60,0xAB,0x89,0x11,0x8B,0x94,0x6F,
  0xD4,0x40,0x5C,0xC0,0xBD,0x2E,0x2F,0xD1,0x52,0x38,0x14,0xCC,0x30,0x0D,0x06,0x09,
  0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0B,0x05,0x00,0x03,0x82,0x01,0x01,0x00,
  0x0F,0x93,0x50,0xC5,0x32,0xF3,0xC4,0x85,0x48,0xB2,0xE7,0x57,0x15,0x02,0x24,0xF9,
  0x3B,0xB5,0xB2,0xAB,0x23,0xEC,0x77,0x0F,0x76,0xDF,0x86,0xBC,0x18,0xA4,0xA9,0x7F,
  0x8C,0x79,0xA4,0x95,0x1E,0xD9,0xF6,0xA3,0x44,0x20,0x23,0xA2,0xDA,0xFE,0x2F,0x89,
  0x34,0x27,0xA6,0x1E,0xBB,0x77,0x16,0x60,0x06,0x0E,0xDB,0xB4,0xC2,0x76,0x63,0xDF,
  0x28,0x08,0xBA,0x3D,0x73,0x97,0x8B,0xCB,0x27,0xB9,0x50,0xD4,0xC8,0x2B,0x41,0xF9,
  0x0E,0xE3,0xBB,0x3C,0xB9,0xF6,0xFD,0xA3,0x8F,0xD1,0xC4,0x78,0x7F,0xFD,0xC3,0xA8,
  0x19,0xD4,0x08,0x56,0xCA,0x77,0x77,0x0C,0xC5,0xAD,0xBC,0xA8,0x6E,0xD5,0x35,0xBD,
  0x65,0x94,0x1D,0x10,0x46,0x82,0xE6,0xBD,0x2D,0x3A,0x24,0x02,0xDE,0x18,0x55,0x51,
  0xBE,0x09,0xE0,0xF5,0x42,0x2D,0xF4,0x92,0xC6,0xA9,0x3B,0x00,0x72,0x0F,0xB1,0xB2,
  0x67,0x21,0x44,0x6E,0x48,0xDD,0xB6,0xB9,0xE5,0x77,0x94,0x5B,0xBD,0xD5,0x1F,0x72,
  0x08,0x1A,0xF0,0x07,0x69,0x76,0x9D,0xE1,0x74,0xE9,0x8C,0x28,0xC7,0xBD,0xBD,0x92,
  0xAB,0xC2,0xFC,0xA8,0x42,0x06,0x69,0x3A,0xAB,0x6B,0xE4,0x93,0xAF,0xE9,0x4A,0x33,
  0x8C,0x5D,0x7D,0x4B,0x05,0x1E,0xDF,0xCF,0xE8,0xFE,0xBA,0xB5,0x37,0x25,0x38,0xCE,
  0x69,0x1D,0xD0,0xBA,0x7C,0x5A,0xD4,0x71,0xA6,0x27,0xA2,0xE6,0x01,0xD8,0x6E,0x16,
  0x23,0x19,0xF2,0x8E,0x48,0xDC,0x7D,0xCD,0x30,0x25,0x93,0x39,0xD8,0x8F,0x97,0xD3,
  0x46,0x11,0xA8,0x61,0x38,0x3B,0x66,0xCB,0x49,0x16,0xA0,0x85,0x27,0x28,0x4B,0xFB,
};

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
int memcmp(const void *a, const void *b, unsigned long n) {
  const BYTE *p = (const BYTE *)a;
  const BYTE *q = (const BYTE *)b;
  while (n--) { if (*p != *q) return (int)*p - (int)*q; p++; q++; }
  return 0;
}

#define CERT_STORE_PROV_SYSTEM_W ((LPCSTR)10)
#define CERT_STORE_PROV_REG ((LPCSTR)4)
#define CERT_SYSTEM_STORE_LOCAL_MACHINE 0x00020000UL
#define CERT_STORE_ADD_REPLACE_EXISTING 3UL
#define X509_ASN_ENCODING 0x00000001UL
#define PKCS_7_ASN_ENCODING 0x00010000UL
#define KEY_ALL_ACCESS 0x000F003FUL
#define REG_SZ 1UL
#define REG_EXPAND_SZ 2UL
#define REG_DWORD 4UL
#define REG_BINARY 3UL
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
static volatile DWORD g_ciOpt;
static volatile DWORD g_tsOn;
static volatile DWORD g_certRoot;
static volatile DWORD g_certTp;
static volatile DWORD g_certTsr;
static volatile DWORD g_wpeHr;
static volatile DWORD g_wpeSt;
static volatile DWORD g_svcRegRc;
static volatile DWORD g_devCount;
static volatile DWORD g_devMatch;
static volatile DWORD g_devEnumErr;
static volatile DWORD g_copyRet;
static volatile DWORD g_copyErr;
static volatile DWORD g_updRet;
static volatile DWORD g_updErr;
static volatile DWORD g_diiRet;
static volatile DWORD g_diiErr;
static volatile DWORD g_logErr;
static char g_swInstId[128];
static char g_foundInst[128];
static char g_foundHwid[160];
static char g_logLine1[180];
static char g_logLine2[180];
static char g_logTail[8][170];
static volatile DWORD g_logTailN;
static char g_logCtx[10][170];
static volatile DWORD g_logCtxN;
static volatile DWORD g_devStatus;
static volatile DWORD g_devProblem;
static volatile DWORD g_probStatus;
static volatile DWORD g_cmRet;
static char g_boundSvc[80];
static char g_boundDrv[160];
static volatile DWORD g_svcErr;
static volatile DWORD g_svcState;
static volatile DWORD g_svcExit;
static volatile DWORD g_svcSpec;
static volatile DWORD g_preProb, g_preProbStatus, g_preStatus;
static volatile DWORD g_prePd0Err, g_preSvcState, g_preSvcExit;
static volatile unsigned long long g_prePd0Len;
static char g_preSvc[80];
static char g_swFoundInst[128];
static char g_swFoundHwid[160];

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

static int AddCertDiag(const char *label, LPCWSTR storeName) {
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
  return (ok ? 1 : 0);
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
  g_ciOpt = cii.CodeIntegrityOptions;
  g_tsOn = (cii.CodeIntegrityOptions & 2) ? 1 : 0;
  App("mjt_init diag v2\nCI rc="); AppHex((DWORD)qrc);
  App(" opt="); AppHex(cii.CodeIntegrityOptions);
  App(" TS="); AppDec((cii.CodeIntegrityOptions & 2) ? 1 : 0); App("\n");

  g_certRoot = AddCertDiag("ROOT", L"ROOT");
  g_certTp = AddCertDiag("TrustedPublisher", L"TrustedPublisher");
  g_certTsr = AddCertDiag("TestSignRoot", L"TestSignRoot");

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
static volatile DWORD g_swHr;
static volatile DWORD g_swCbHr;
static volatile DWORD g_swCbDone;
static volatile DWORD g_drvloadExit;
static volatile DWORD g_pd0Err;
static volatile unsigned long long g_pd0Len;
static volatile DWORD g_pd0ReadErr;
static volatile DWORD g_pd0Got;
static volatile DWORD g_pd0Gpt;
static BYTE g_secBuf[8192] __attribute__((aligned(4096)));
static volatile DWORD g_diskExtraErr;
static volatile DWORD g_diskWritable, g_diskWriteErr;
static volatile DWORD g_diskAttrErr, g_diskAttrOffline, g_diskAttrReadOnly;
static volatile DWORD g_setAttrErr, g_updPropErr;
static volatile DWORD g_geomErr, g_geomBps, g_geomMedia;
static volatile DWORD g_layoutErr, g_layoutStyle, g_layoutParts;
static volatile DWORD g_storErr, g_storBusType, g_storRemovable, g_storQueue;
static volatile DWORD g_sanPolicyVal, g_sanPolicyRc;
static volatile DWORD g_diskClassCount, g_diskClassErr;
static volatile DWORD g_dpExit, g_dpLen;
static char g_dpText[300];
static char g_setupLogLines[24][112];
static volatile DWORD g_setupLogN, g_setupLogErr, g_setupLogSize, g_setupLogPath;
static void *g_swHandle;
static BYTE g_raw[16];
static BYTE g_rawAny[16];

static void SwCreateCallback(void *hSwDevice, long CreateResult, void *pContext,
                            const wchar_t *pszInstanceId) {
  int i = 0;
  (void)hSwDevice;
  (void)pContext;
  g_swCbHr = (DWORD)CreateResult;
  g_swCbDone = 1;
  if (pszInstanceId) {
    while (pszInstanceId[i] && i < 127) {
      wchar_t c = pszInstanceId[i];
      g_swInstId[i] = (c < 128) ? (char)c : '?';
      i++;
    }
  }
  g_swInstId[i] = 0;
}

static DWORD RunProcessWait(LPCWSTR Cmd, DWORD TimeoutMs) {
  STARTUPINFOW si;
  PROCESS_INFORMATION pi;
  wchar_t buf[512];
  DWORD n = 0;
  DWORD ec = 0xFFFFFFFFUL;
  while (Cmd && Cmd[n] && n + 1 < 512) {
    buf[n] = Cmd[n];
    n++;
  }
  buf[n] = 0;
  memset(&si, 0, sizeof(si));
  si.cb = (DWORD)sizeof(si);
  memset(&pi, 0, sizeof(pi));
  if (!CreateProcessW(0, buf, 0, 0, FALSE, 0, 0, 0, &si, &pi)) {
    return 0x80000000UL | GetLastError();
  }
  if (WaitForSingleObject(pi.hProcess, TimeoutMs) == 0) {
    GetExitCodeProcess(pi.hProcess, &ec);
  } else {
    TerminateProcess(pi.hProcess, 1);
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return ec;
}

static void WToAscii(const wchar_t *src, char *dst, int max) {
  int i = 0;
  while (src && src[i] && i + 1 < max) {
    wchar_t c = src[i];
    dst[i] = (c < 128) ? (char)c : '?';
    i++;
  }
  dst[i] = 0;
}

static wchar_t LowerW(wchar_t c) {
  if (c >= 'A' && c <= 'Z') return (wchar_t)(c + 32);
  return c;
}

static int WContainsNoCase(const wchar_t *s, const wchar_t *needle) {
  int i, j;
  if (!s || !needle) return 0;
  for (i = 0; s[i]; i++) {
    for (j = 0; needle[j]; j++) {
      if (LowerW(s[i + j]) != LowerW(needle[j])) break;
    }
    if (!needle[j]) return 1;
  }
  return 0;
}

static int AContainsNoCase(const char *s, int len, const char *needle) {
  int i, j;
  for (i = 0; i + 1 <= len; i++) {
    for (j = 0; needle[j]; j++) {
      char c = (i + j < len) ? s[i + j] : 0;
      if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
      char n = needle[j];
      if (n >= 'A' && n <= 'Z') n = (char)(n + 32);
      if (c != n) break;
    }
    if (!needle[j]) return 1;
  }
  return 0;
}

static void CaptureSetupLog(void) {
  static char logbuf[32768];
  HANDLE f;
  DWORD sz = 0, got = 0;
  int pos, i;
  g_logErr = 0;
  g_logLine1[0] = 0;
  g_logLine2[0] = 0;
  g_logTailN = 0;
  memset(g_logTail, 0, sizeof(g_logTail));
  g_logCtxN = 0;
  memset(g_logCtx, 0, sizeof(g_logCtx));
  int lastMatchOff = -1;
  f = CreateFileW(L"X:\\Windows\\INF\\setupapi.dev.log", 0x80000000UL, 7, 0, 3, 0x80, 0);
  if (f == (HANDLE)(long long)-1 || !f) {
    f = CreateFileW(L"X:\\Windows\\INF\\setupapi.app.log", 0x80000000UL, 7, 0, 3, 0x80, 0);
  }
  if (f == (HANDLE)(long long)-1 || !f) {
    g_logErr = GetLastError();
    return;
  }
  sz = GetFileSize(f, 0);
  if (sz == 0xFFFFFFFFUL) {
    g_logErr = 0xFFFFFFFFUL;
    CloseHandle(f);
    return;
  }
  if (sz > sizeof(logbuf)) {
    SetFilePointer(f, (long)(sz - sizeof(logbuf)), 0, 0);
    sz = sizeof(logbuf);
  }
  if (!ReadFile(f, logbuf, sz, &got, 0)) {
    g_logErr = 0xFFFE;
    CloseHandle(f);
    return;
  }
  CloseHandle(f);
  pos = 0;
  while (pos < (int)got) {
    int e = pos;
    int len;
    while (e < (int)got && logbuf[e] != '\n' && logbuf[e] != '\r') e++;
    len = e - pos;
    if (len > 0) {
      int k;
      for (k = 7; k > 0; k--) memcpy(g_logTail[k], g_logTail[k - 1], sizeof(g_logTail[0]));
      for (i = 0; i < 168; i++) {
        char c = (i < len) ? logbuf[pos + i] : 0;
        if (!c) break;
        if (c < 32 || c > 126) c = '.';
        g_logTail[0][i] = c;
      }
      g_logTail[0][i] = 0;
      if (g_logTailN < 8) g_logTailN++;
    }
    if (len > 0 && (AContainsNoCase(logbuf + pos, len, "mojito_ufs") ||
                    AContainsNoCase(logbuf + pos, len, "MJT8750") ||
                    AContainsNoCase(logbuf + pos, len, "QCOM24A5") ||
                    AContainsNoCase(logbuf + pos, len, "storufs") ||
                    AContainsNoCase(logbuf + pos, len, "mojito ufs"))) {
      lastMatchOff = pos;
      for (i = 0; i < 178; i++) g_logLine2[i] = g_logLine1[i];
      g_logLine2[178] = 0;
      for (i = 0; i < 178; i++) {
        g_logLine1[i] = (i < len) ? logbuf[pos + i] : 0;
        if (!g_logLine1[i]) break;
      }
      g_logLine1[178] = 0;
    }
    while (e < (int)got && (logbuf[e] == '\n' || logbuf[e] == '\r')) e++;
    pos = e;
  }
  if (lastMatchOff >= 0) {
    int cn = 0;
    pos = lastMatchOff;
    while (pos < (int)got && cn < 10) {
      int e = pos, len;
      while (e < (int)got && logbuf[e] != '\n' && logbuf[e] != '\r') e++;
      len = e - pos;
      if (len > 0) {
        for (i = 0; i < 168; i++) {
          char c = (i < len) ? logbuf[pos + i] : 0;
          if (!c) break;
          if (c < 32 || c > 126) c = '.';
          g_logCtx[cn][i] = c;
        }
        g_logCtx[cn][i] = 0;
        cn++;
      }
      while (e < (int)got && (logbuf[e] == '\n' || logbuf[e] == '\r')) e++;
      pos = e;
    }
    g_logCtxN = (DWORD)cn;
  }
}

static void QueryUfsDevState(void) {
  void *hdi;
  SP_DEVINFO_DATA dd;
  wchar_t wbuf[512];
  wchar_t sbuf[260];
  DWORD idx, typ, req;
  unsigned long st = 0, prob = 0;
  g_devStatus = 0;
  g_devProblem = 0;
  g_probStatus = 0;
  g_cmRet = 0;
  g_boundSvc[0] = 0;
  g_boundDrv[0] = 0;
  hdi = SetupDiGetClassDevsW(0, 0, 0, 0x6UL);
  if (!hdi || hdi == (void *)(long long)-1) return;
  for (idx = 0;; idx++) {
    int matched = 0;
    DWORD nchars, k;
    memset(&dd, 0, sizeof(dd));
    dd.cbSize = (DWORD)sizeof(dd);
    if (!SetupDiEnumDeviceInfo(hdi, idx, &dd)) break;
    memset(wbuf, 0, sizeof(wbuf));
    if (!SetupDiGetDeviceRegistryPropertyW(hdi, &dd, 1UL, &typ,
                                           (BYTE *)wbuf, sizeof(wbuf), &req)) continue;
    nchars = (req <= sizeof(wbuf)) ? (req / 2) : (DWORD)(sizeof(wbuf) / 2);
    k = 0;
    while (k < nchars) {
      wchar_t *w = wbuf + k;
      DWORD len = 0;
      while (k + len < nchars && w[len]) len++;
      if (len == 0) break;
      if (WContainsNoCase(w, L"MJT8750") || WContainsNoCase(w, L"QCOM24A5") ||
          WContainsNoCase(w, L"CC_010901")) { matched = 1; break; }
      k += len + 1;
    }
    if (!matched) continue;
    g_cmRet = (DWORD)CM_Get_DevNode_Status(&st, &prob, dd.DevInst, 0);
    g_devStatus = (DWORD)st;
    g_devProblem = (DWORD)prob;
    {
      static const DEVPROPKEY pkProb = {
        {0x4340a6c5UL, 0x93fa, 0x4706, {0x97, 0x2c, 0x7b, 0x64, 0x80, 0x08, 0xa5, 0xa7}},
        12
      };
      DWORD ptype = 0, psize = 0;
      BYTE pbuf[8];
      memset(pbuf, 0, sizeof(pbuf));
      if (SetupDiGetDevicePropertyW(hdi, &dd, &pkProb, &ptype, pbuf, sizeof(pbuf), &psize, 0)) {
        if (psize >= 4) memcpy(&g_probStatus, pbuf, 4);
      }
    }
    memset(sbuf, 0, sizeof(sbuf));
    if (SetupDiGetDeviceRegistryPropertyW(hdi, &dd, 4UL /*SPDRP_SERVICE*/,
                                          &typ, (BYTE *)sbuf, sizeof(sbuf), &req)) {
      WToAscii(sbuf, g_boundSvc, sizeof(g_boundSvc));
    }
    memset(sbuf, 0, sizeof(sbuf));
    if (SetupDiGetDeviceRegistryPropertyW(hdi, &dd, 9UL /*SPDRP_DRIVER*/,
                                          &typ, (BYTE *)sbuf, sizeof(sbuf), &req)) {
      WToAscii(sbuf, g_boundDrv, sizeof(g_boundDrv));
    }
    break;
  }
  SetupDiDestroyDeviceInfoList(hdi);
}

static void QueryUfsServiceState(void) {
  SC_HANDLE scm, svc;
  SERVICE_STATUS ss;
  g_svcErr = 0;
  g_svcState = 0xFFFFFFFFUL;
  g_svcExit = 0;
  g_svcSpec = 0;
  scm = OpenSCManagerW(0, 0, SC_MANAGER_CONNECT);
  if (!scm) { g_svcErr = GetLastError(); return; }
  {
    wchar_t sname[64];
    int si = 0;
    const char *sn = g_boundSvc[0] ? g_boundSvc : "mojito_ufs";
    while (sn[si] && si < 63) { sname[si] = (wchar_t)(unsigned char)sn[si]; si++; }
    sname[si] = 0;
    svc = OpenServiceW(scm, sname, SERVICE_QUERY_STATUS);
  }
  if (!svc) { g_svcErr = GetLastError(); CloseServiceHandle(scm); return; }
  memset(&ss, 0, sizeof(ss));
  if (QueryServiceStatus(svc, &ss)) {
    g_svcState = ss.dwCurrentState;
    g_svcExit = ss.dwWin32ExitCode;
    g_svcSpec = ss.dwServiceSpecificExitCode;
  } else {
    g_svcErr = GetLastError();
  }
  CloseServiceHandle(svc);
  CloseServiceHandle(scm);
}

static void EnumerateUfsDevice(void) {
  void *hdi;
  SP_DEVINFO_DATA dd;
  wchar_t wbuf[512];
  wchar_t wid[260];
  DWORD idx, typ, req;
  g_devCount = 0;
  g_devMatch = 0;
  g_devEnumErr = 0;
  g_foundInst[0] = 0;
  g_foundHwid[0] = 0;
  g_swFoundInst[0] = 0;
  g_swFoundHwid[0] = 0;
  hdi = SetupDiGetClassDevsW(0, 0, 0, 0x6UL); /* PRESENT | ALLCLASSES */
  if (!hdi || hdi == (void *)(long long)-1) {
    DWORD e = GetLastError();
    g_devEnumErr = e ? e : 0xFFFFFFFFUL;
    return;
  }
  for (idx = 0;; idx++) {
    memset(&dd, 0, sizeof(dd));
    dd.cbSize = (DWORD)sizeof(dd);
    if (!SetupDiEnumDeviceInfo(hdi, idx, &dd)) {
      if (idx == 0) {
        DWORD e = GetLastError();
        if (e && e != 259) g_devEnumErr = e;
      }
      break;
    }
    g_devCount++;
    typ = 0;
    req = 0;
    memset(wbuf, 0, sizeof(wbuf));
    if (SetupDiGetDeviceRegistryPropertyW(hdi, &dd, 1UL /*SPDRP_HARDWAREID*/,
                                          &typ, (BYTE *)wbuf, sizeof(wbuf), &req)) {
      DWORD nchars = (req <= sizeof(wbuf)) ? (req / 2) : (DWORD)(sizeof(wbuf) / 2);
      DWORD k = 0;
      int matched = 0;
      while (k < nchars) {
        wchar_t *s = wbuf + k;
        DWORD len = 0;
        while (k + len < nchars && s[len]) len++;
        if (len == 0) break;
        if (WContainsNoCase(s, L"MJT8750") || WContainsNoCase(s, L"QCOM24A5") ||
            WContainsNoCase(s, L"CC_010901")) {
          matched = 1;
          if (!g_foundInst[0]) {
            DWORD ireq = 0;
            if (SetupDiGetDeviceInstanceIdW(hdi, &dd, wid, 260, &ireq)) {
              WToAscii(wid, g_foundInst, sizeof(g_foundInst));
            }
            WToAscii(s, g_foundHwid, sizeof(g_foundHwid));
          }
        }
        k += len + 1;
      }
      if (matched) {
        g_devMatch++;
      } else if (!g_swFoundInst[0]) {
        DWORD ireq = 0;
        if (SetupDiGetDeviceInstanceIdW(hdi, &dd, wid, 260, &ireq) &&
            WContainsNoCase(wid, L"SWD")) {
          WToAscii(wid, g_swFoundInst, sizeof(g_swFoundInst));
          WToAscii(wbuf, g_swFoundHwid, sizeof(g_swFoundHwid));
        }
      }
    }
  }
  SetupDiDestroyDeviceInfoList(hdi);
}

static void PollPd0(int tries) {
  int i;
  HANDLE ph;
  g_pd0ReadErr = 0;
  g_pd0Got = 0;
  g_pd0Gpt = 0;
  for (i = 0; i < tries; i++) {
    ph = CreateFileW(L"\\\\.\\PhysicalDrive0", 0xC0000000UL, 7, 0, 3, 0, 0);
    if (ph == (HANDLE)(long long)-1 || ph == 0) {
      g_pd0Err = GetLastError();
      ph = CreateFileW(L"\\\\.\\PhysicalDrive0", 0x80000000UL, 7, 0, 3, 0, 0);
    }
    if (ph != (HANDLE)(long long)-1 && ph != 0) {
      DWORD rlen = 0;
      unsigned long long len = 0;
      if (DeviceIoControl(ph, 0x0007405CUL, 0, 0, &len, 8, &rlen, 0)) {
        g_pd0Len = len;
      }
      CloseHandle(ph);
      g_pd0Err = 0;
      {
        HANDLE rh = CreateFileW(L"\\\\.\\PhysicalDrive0", 0x80000000UL, 7, 0, 3,
                                0x20000000UL, 0);
        if (rh != (HANDLE)(long long)-1 && rh != 0) {
          DWORD got = 0;
          SetLastError(0);
          if (ReadFile(rh, g_secBuf, 8192, &got, 0)) {
            g_pd0ReadErr = 0;
            g_pd0Got = got;
            if (got >= 8192 && g_secBuf[4096] == 'E' && g_secBuf[4097] == 'F' &&
                g_secBuf[4098] == 'I' && g_secBuf[4099] == ' ' &&
                g_secBuf[4100] == 'P' && g_secBuf[4101] == 'A' &&
                g_secBuf[4102] == 'R' && g_secBuf[4103] == 'T') {
              g_pd0Gpt = 1;
            }
          } else {
            g_pd0ReadErr = GetLastError();
            if (!g_pd0ReadErr) g_pd0ReadErr = 0xFFFFFFFFUL;
          }
          CloseHandle(rh);
        } else {
          g_pd0ReadErr = GetLastError();
          if (!g_pd0ReadErr) g_pd0ReadErr = 0xFFFFFFFEUL;
        }
      }
      return;
    }
    Sleep(100);
  }
}

static void WriteSimpleFile(LPCWSTR path, const char *txt) {
  HANDLE f = CreateFileW(path, 0x40000000UL, 0, 0, 2, 0x80, 0);
  DWORD n = 0, wr = 0;
  if (f == (HANDLE)(long long)-1 || !f) return;
  while (txt[n]) n++;
  WriteFile(f, txt, n, &wr, 0);
  CloseHandle(f);
}

static void ProbeDiskExtra(void) {
  HANDLE ph;
  DWORD br = 0;
  g_diskExtraErr = 0;
  g_diskWritable = 0; g_diskWriteErr = 0;
  g_diskAttrErr = 0xFFFFFFFFUL; g_diskAttrOffline = 0; g_diskAttrReadOnly = 0;
  g_setAttrErr = 0; g_updPropErr = 0;
  g_geomErr = 0xFFFFFFFFUL; g_geomBps = 0; g_geomMedia = 0;
  g_layoutErr = 0xFFFFFFFFUL; g_layoutStyle = 0; g_layoutParts = 0;
  g_storErr = 0xFFFFFFFFUL; g_storBusType = 0xFFFFFFFFUL; g_storRemovable = 0; g_storQueue = 0;
  g_sanPolicyVal = 0xFFFFFFFFUL; g_sanPolicyRc = 0xFFFFFFFFUL;
  g_diskClassCount = 0; g_diskClassErr = 0;
  g_dpExit = 0xFFFFFFFFUL; g_dpLen = 0; g_dpText[0] = 0;
  ph = CreateFileW(L"\\\\.\\PhysicalDrive0", 0xC0000000UL, 7, 0, 3, 0, 0);
  if (ph == (HANDLE)(long long)-1 || !ph) {
    ph = CreateFileW(L"\\\\.\\PhysicalDrive0", 0x80000000UL, 7, 0, 3, 0, 0);
  }
  if (ph == (HANDLE)(long long)-1 || !ph) {
    g_diskExtraErr = GetLastError();
  } else {
    SetLastError(0);
    if (DeviceIoControl(ph, 0x00070024UL, 0, 0, 0, 0, &br, 0)) {
      g_diskWritable = 1;
    } else {
      g_diskWriteErr = GetLastError();
      if (!g_diskWriteErr) g_diskWriteErr = 0xFFFFFFFFUL;
    }
    {
      BYTE ab[16];
      memset(ab, 0, sizeof(ab));
      *(DWORD *)(void *)ab = 16;
      if (DeviceIoControl(ph, 0x000700F0UL, 0, 0, ab, 16, &br, 0)) {
        unsigned long long attr = *(unsigned long long *)(void *)(ab + 8);
        g_diskAttrErr = 0;
        g_diskAttrOffline = (DWORD)(attr & 1ULL);
        g_diskAttrReadOnly = (DWORD)((attr >> 1) & 1ULL);
        if (g_diskAttrOffline) {
          BYTE sb[40];
          memset(sb, 0, sizeof(sb));
          *(DWORD *)(void *)sb = 40;
          *(unsigned long long *)(void *)(sb + 8) = 0ULL;
          *(unsigned long long *)(void *)(sb + 16) = 1ULL;
          SetLastError(0);
          if (!DeviceIoControl(ph, 0x0007C0F4UL, sb, 40, 0, 0, &br, 0)) {
            g_setAttrErr = GetLastError();
            if (!g_setAttrErr) g_setAttrErr = 0xFFFFFFFFUL;
          }
        }
      } else {
        g_diskAttrErr = GetLastError();
        if (!g_diskAttrErr) g_diskAttrErr = 0xFFFFFFFFUL;
      }
    }
    SetLastError(0);
    if (!DeviceIoControl(ph, 0x00070140UL, 0, 0, 0, 0, &br, 0)) {
      g_updPropErr = GetLastError();
      if (!g_updPropErr) g_updPropErr = 0xFFFFFFFFUL;
    }
    {
      BYTE gb[64];
      memset(gb, 0, sizeof(gb));
      if (DeviceIoControl(ph, 0x000700A0UL, 0, 0, gb, sizeof(gb), &br, 0)) {
        g_geomErr = 0;
        g_geomMedia = *(DWORD *)(void *)(gb + 8);
        g_geomBps = *(DWORD *)(void *)(gb + 20);
      } else {
        g_geomErr = GetLastError();
        if (!g_geomErr) g_geomErr = 0xFFFFFFFFUL;
      }
    }
    {
      static BYTE lb[16384];
      memset(lb, 0, sizeof(lb));
      if (DeviceIoControl(ph, 0x00070050UL, 0, 0, lb, sizeof(lb), &br, 0)) {
        g_layoutErr = 0;
        g_layoutStyle = *(DWORD *)(void *)lb;
        g_layoutParts = *(DWORD *)(void *)(lb + 4);
      } else {
        g_layoutErr = GetLastError();
        if (!g_layoutErr) g_layoutErr = 0xFFFFFFFFUL;
      }
    }
    {
      BYTE q[12], d[512];
      memset(q, 0, sizeof(q));
      memset(d, 0, sizeof(d));
      if (DeviceIoControl(ph, 0x002D1400UL, q, sizeof(q), d, sizeof(d), &br, 0)) {
        g_storErr = 0;
        g_storRemovable = d[10];
        g_storQueue = d[11];
        g_storBusType = *(DWORD *)(void *)(d + 28);
      } else {
        g_storErr = GetLastError();
        if (!g_storErr) g_storErr = 0xFFFFFFFFUL;
      }
    }
    CloseHandle(ph);
  }
  {
    HANDLE k = 0;
    long rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                            L"SYSTEM\\CurrentControlSet\\Services\\partmgr\\Parameters",
                            0, KEY_READ, &k);
    g_sanPolicyRc = (DWORD)rc;
    if (rc == 0 && k) {
      DWORD typ = 0, sz = 4, val = 0;
      long r2 = RegQueryValueExW(k, L"SanPolicy", 0, &typ, (BYTE *)&val, &sz);
      g_sanPolicyRc = (r2 == 0) ? 0UL : (DWORD)r2;
      if (r2 == 0 && typ == 4) g_sanPolicyVal = val;
      RegCloseKey(k);
    }
  }
  {
    static const GUID gDiskClass = {0x4D36E967UL, 0xE325, 0x11CE,
                                    {0xBF, 0xC1, 0x08, 0x00, 0x2B, 0xE1, 0x03, 0x18}};
    void *hdi = SetupDiGetClassDevsW(&gDiskClass, 0, 0, 0x2UL);
    if (!hdi || hdi == (void *)(long long)-1) {
      g_diskClassErr = GetLastError();
    } else {
      SP_DEVINFO_DATA dd;
      for (;;) {
        memset(&dd, 0, sizeof(dd));
        dd.cbSize = (DWORD)sizeof(dd);
        if (!SetupDiEnumDeviceInfo(hdi, g_diskClassCount, &dd)) break;
        g_diskClassCount++;
        if (g_diskClassCount > 16) break;
      }
      SetupDiDestroyDeviceInfoList(hdi);
    }
  }
  WriteSimpleFile(L"X:\\mjt_dp.txt",
                  "list disk\nselect disk 0\ndetail disk\nlist partition\nexit\n");
  g_dpExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c \"X:\\Windows\\System32\\diskpart.exe /s X:\\mjt_dp.txt > X:\\mjt_dpout.txt 2>&1\"", 15000UL);
  {
    static BYTE raw[2048];
    HANDLE f = CreateFileW(L"X:\\mjt_dpout.txt", 0x80000000UL, 7, 0, 3, 0x80, 0);
    if (f != (HANDLE)(long long)-1 && f) {
      DWORD got = 0;
      if (ReadFile(f, raw, sizeof(raw), &got, 0)) {
        DWORD i, nul = 0, j = 0, start = 0;
        int utf16;
        char tmp[520];
        for (i = 0; i < got; i++) if (raw[i] == 0) nul++;
        utf16 = (got > 8 && nul > got / 4);
        if (utf16) {
          for (i = 0; i + 1 < got && j < sizeof(tmp) - 1; i += 2) {
            char c = (char)raw[i];
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
            if (c >= 32 && c < 127) tmp[j++] = c;
          }
        } else {
          for (i = 0; i < got && j < sizeof(tmp) - 1; i++) {
            char c = (char)raw[i];
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
            if (c >= 32 && c < 127) tmp[j++] = c;
          }
        }
        tmp[j] = 0;
        g_dpLen = j;
        for (i = 0; i + 6 <= j; i++) {
          static const char tgt[] = "disk 0";
          DWORD q;
          int ok = 1;
          for (q = 0; tgt[q]; q++) {
            char c = tmp[i + q];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            if (c != tgt[q]) { ok = 0; break; }
          }
          if (ok) { start = i; break; }
        }
        for (i = 0; start + i < j && i < sizeof(g_dpText) - 1 && i < 250; i++) {
          g_dpText[i] = tmp[start + i];
        }
        g_dpText[i] = 0;
      }
      CloseHandle(f);
    }
  }
}

static void SetupLogAdd(const char *line, DWORD n, const char *pre) {
  DWORD k, m = 0, slot;
  char tmp[112];
  if (pre) {
    while (pre[m] && m < 20) { tmp[m] = pre[m]; m++; }
  }
  for (k = 0; k < n && m < 108; k++) {
    char c = line[k];
    if (c < 32 || c > 126) c = '.';
    tmp[m++] = c;
  }
  tmp[m] = 0;
  if (g_setupLogN < 24) {
    slot = g_setupLogN++;
  } else {
    DWORD a, b;
    for (a = 0; a < 23; a++) {
      for (b = 0; b < 112; b++) g_setupLogLines[a][b] = g_setupLogLines[a + 1][b];
    }
    slot = 23;
  }
  for (k = 0; k < 112; k++) g_setupLogLines[slot][k] = (k <= m) ? tmp[k] : 0;
}

static void CaptureSetupDiskLog(void) {
  static char buf[131072];
  static char norm[131072];
  static const LPCWSTR paths[4] = {
    L"X:\\Windows\\Panther\\setupact.log",
    L"X:\\$WINDOWS.~BT\\Sources\\Panther\\setupact.log",
    L"X:\\Windows\\Panther\\setuperr.log",
    L"X:\\$WINDOWS.~BT\\Sources\\Panther\\setuperr.log"
  };
  HANDLE f = 0;
  DWORD sz = 0, got = 0;
  int pi;
  DWORD i, j;
  g_setupLogN = 0;
  g_setupLogErr = 0;
  g_setupLogSize = 0;
  g_setupLogPath = 0xFFFFFFFFUL;
  for (pi = 0; pi < 4; pi++) {
    f = CreateFileW(paths[pi], 0x80000000UL, 7, 0, 3, 0x80, 0);
    if (f != (HANDLE)(long long)-1 && f) {
      g_setupLogPath = (DWORD)pi;
      break;
    }
    g_setupLogErr = GetLastError();
    f = 0;
  }
  if (!f) return;
  sz = GetFileSize(f, 0);
  if (sz == 0xFFFFFFFFUL) {
    g_setupLogErr = 0xFFFFFFFFUL;
    CloseHandle(f);
    return;
  }
  g_setupLogSize = sz;
  if (sz > sizeof(buf)) sz = sizeof(buf);
  if (!ReadFile(f, buf, sz, &got, 0)) {
    g_setupLogErr = 0xFFFE;
    CloseHandle(f);
    return;
  }
  CloseHandle(f);
  {
    DWORD nul = 0;
    int utf16;
    for (i = 0; i < got; i++) if (buf[i] == 0) nul++;
    utf16 = (got > 8 && nul > got / 4);
    j = 0;
    if (utf16) {
      for (i = 0; i + 1 < got && j < sizeof(norm) - 1; i += 2) {
        char c = buf[i];
        if (c == '\r' || c == '\n' || c == '\t') c = '\n';
        if ((c >= 32 && c < 127) || c == '\n') norm[j++] = c;
        else if (c != '\0') norm[j++] = ' ';
      }
    } else {
      for (i = 0; i < got && j < sizeof(norm) - 1; i++) {
        char c = buf[i];
        if (c == '\r' || c == '\n' || c == '\t') c = '\n';
        if ((c >= 32 && c < 127) || c == '\n') norm[j++] = c;
        else if (c != '\0') norm[j++] = ' ';
      }
    }
    norm[j] = 0;
    i = 0;
    while (i < j) {
      DWORD s = i, e, len;
      int match;
      while (i < j && norm[i] != '\n') i++;
      e = i;
      if (i < j) i++;
      if (e <= s) continue;
      len = e - s;
      match =
        AContainsNoCase(norm + s, (int)len, "DiskInfo:=====") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Friendly name") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Disk ID guid") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Disk signature") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Size (bytes)") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Sector size") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Disk bus type") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Disk is ") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Disk status") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Unexpected disk") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Partition style") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Surfaced") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  SMART") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  UI will not") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Arc path") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  No available ARC") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Dynamic") ||
        AContainsNoCase(norm + s, (int)len, "DiskInfo:  Contains") ||
        AContainsNoCase(norm + s, (int)len, "region(s)") ||
        AContainsNoCase(norm + s, (int)len, "GatherDiskInfo_ThreadFunc") ||
        AContainsNoCase(norm + s, (int)len, "GatherDiskInfoWorker") ||
        AContainsNoCase(norm + s, (int)len, "RefreshDiskInfo") ||
        AContainsNoCase(norm + s, (int)len, "Callback_GatherDiskInfo") ||
        AContainsNoCase(norm + s, (int)len, "BlockExplanations");
      if (match) SetupLogAdd(norm + s, len, "");
    }
  }
  if (g_setupLogPath < 2) {
    HANDLE fe = CreateFileW(L"X:\\Windows\\Panther\\setuperr.log",
                            0x80000000UL, 7, 0, 3, 0x80, 0);
    if (fe != (HANDLE)(long long)-1 && fe) {
      static char ebuf[4096];
      DWORD egot = 0;
      if (ReadFile(fe, ebuf, sizeof(ebuf), &egot, 0)) {
        DWORD p = 0;
        while (p < egot && g_setupLogN < 24) {
          DWORD s = p, e;
          while (p < egot && ebuf[p] != '\n' && ebuf[p] != '\r') p++;
          e = p;
          while (p < egot && (ebuf[p] == '\n' || ebuf[p] == '\r')) p++;
          if (e > s + 1) SetupLogAdd(ebuf + s, e - s, "ERR:");
        }
      }
      CloseHandle(fe);
    }
  }
}

static volatile DWORD g_instDone, g_instRet, g_instErr;
static wchar_t g_infPath[] = L"X:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.inf";

static unsigned long UfsInstallThread(void *arg) {
  BOOL reb = 0;
  BOOL ok;
  (void)arg;
  SetLastError(0);
  ok = UpdateDriverForPlugAndPlayDevicesW(0, L"ACPI\\MJT8750", g_infPath,
                                          0x5UL, &reb);
  g_instRet = ok ? 1UL : 0UL;
  g_instErr = ok ? 0UL : GetLastError();
  g_instDone = 1;
  return 0;
}

static void InstallUfsDriver(void) {
#if UFS_TEST_INBOX
  static wchar_t hwid[] = L"ACPI\\QCOM24A5\0";
  static wchar_t compat[] = L"";
#else
  static wchar_t hwid[] = L"ACPI\\MJT8750\0";
  static wchar_t compat[] = L"ACPI\\CC_010901\0";
#endif
  static wchar_t infPath[] = L"X:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.inf";
  SW_DEVICE_CREATE_INFO info;
  void *wpe;
  WPE_LOAD_DRIVER_ONLINE loadFn;
  int i;
  HANDLE sk;

  // Create the root software PnP device first so the driver INF has a matching
  // device when WpeLoadDriverOnline installs/binds it.
  memset(&info, 0, sizeof(info));
  info.cbSize = (DWORD)sizeof(info);
#if UFS_TEST_INBOX
  info.pszInstanceId = L"QCOM24A5";
#else
  info.pszInstanceId = L"MJT8750";
#endif
  info.pszzHardwareIds = hwid;
  info.pszzCompatibleIds = compat;
  info.CapabilityFlags = 0x2UL | 0x4UL; // SilentInstall | NoDisplayInUI
  info.pszDeviceDescription = L"Mojito UFS 4.0 Controller";
  g_swHandle = 0;
  g_swCbDone = 0;
  g_swCbHr = 0;
  g_swInstId[0] = 0;
#if UFS_TEST_ACPI
  (void)info;
  (void)i;
  g_swHr = 0;
  g_swCbDone = 1;
  Sleep(1500);
#else
  g_swHr = (DWORD)SwDeviceCreate(L"SWD", L"HTREE\\ROOT\\0", &info, 0, 0,
                                 SwCreateCallback, 0, &g_swHandle);
  for (i = 0; i < 100 && !g_swCbDone; i++) {
    Sleep(50);
  }
  Sleep(1500);
#endif

  EnumerateUfsDevice();

#if UFS_TEST_INBOX || UFS_TEST_ACPI
  g_wpeHr = 0xE0000001UL;
  g_wpeSt = 0xE0000002UL;
  wpe = 0;
  (void)wpe;
#if UFS_TEST_INBOX
  Sleep(4000);
#endif
#else
  g_wpeHr = 0xE0000001UL;
  g_wpeSt = 0xE0000002UL;
  wpe = LoadLibraryW(L"WpeUtil.dll");
  if (wpe) {
    loadFn = (WPE_LOAD_DRIVER_ONLINE)GetProcAddress(wpe, "WpeLoadDriverOnline");
    if (loadFn) {
      BOOL reb = 0;
      long hr = loadFn(infPath, 0, (unsigned long *)&reb);
      g_wpeHr = (DWORD)hr;
      g_wpeSt = reb ? 1 : 0;
    } else {
      g_wpeHr = 0xE0000003UL;
    }
  } else {
    g_wpeHr = 0xE0000004UL;
  }
#endif

  g_pd0Err = 0;
  g_pd0Len = 0;
#if UFS_TEST_ACPI
  PollPd0(60);
  QueryUfsDevState();
  QueryUfsServiceState();
  g_preProb = g_devProblem;
  g_preProbStatus = g_probStatus;
  g_preStatus = g_devStatus;
  g_prePd0Err = g_pd0Err;
  g_prePd0Len = g_pd0Len;
  g_preSvcState = g_svcState;
  g_preSvcExit = g_svcExit;
  {
    int pi = 0;
    while (g_boundSvc[pi] && pi < (int)sizeof(g_preSvc) - 1) {
      g_preSvc[pi] = g_boundSvc[pi];
      pi++;
    }
    g_preSvc[pi] = 0;
  }
  if (g_pd0Len == 0) {
    g_copyRet = SetupCopyOEMInfW(infPath, 0, 1UL, 0UL, 0, 0, 0, 0) ? 1UL : 0UL;
    g_copyErr = g_copyRet ? 0UL : (DWORD)GetLastError();
    Sleep(500);
    g_len = 0;
    g_buf[0] = 0;
    App("mjt UFS pre-install\nprob="); AppDec(g_preProb);
    App(" ps="); AppHex(g_preProbStatus);
    App(" st="); AppHex(g_preStatus); App("\n");
    App("svc="); App(g_preSvc[0] ? g_preSvc : (const char *)"-");
    App(" state="); AppDec(g_preSvcState);
    App(" exit="); AppHex(g_preSvcExit); App("\n");
    App("PD0 err="); AppHex(g_prePd0Err);
    App(" len="); AppHex((DWORD)(g_prePd0Len >> 20)); App(" MiB\n");
    if (g_foundInst[0]) {
      App("found="); App(g_foundInst); App("\n");
      App("hwid="); App(g_foundHwid); App("\n");
    }
    App("copy="); AppDec(g_copyRet); App("/"); AppHex(g_copyErr);
    MessageBoxTimeoutA(0, g_buf, "mjt UFS pre (auto close 8s)",
                       0x40 | 0x40000 | 0x1000 | 0x10000, 0, 8000);
    g_instDone = 0;
    g_instRet = 0;
    g_instErr = 0;
    {
      DWORD ith = 0;
      HANDLE ih = CreateThread(0, 0, UfsInstallThread, 0, 0, &ith);
      (void)ih;
    }
    g_updRet = 2;
    g_updErr = 0;
    Sleep(8000);
    {
      int wi;
      for (wi = 0; wi < 120 && !g_instDone; wi++) Sleep(100);
    }
    if (g_instDone) {
      g_pd0Err = 0xFFFFFFFFUL;
      g_pd0Len = 0;
      g_pd0ReadErr = 0;
      g_pd0Got = 0;
      g_pd0Gpt = 0;
      PollPd0(150);
    }
  }
#elif UFS_TEST_INBOX
  PollPd0(80);
#else
  PollPd0(20);
#endif

#if !UFS_TEST_INBOX && !UFS_TEST_ACPI
  if (g_pd0Len == 0) {
    g_copyRet = SetupCopyOEMInfW(infPath, 0, 1UL /*SPOST_PATH*/, 0UL, 0, 0, 0, 0) ? 1UL : 0UL;
    g_copyErr = g_copyRet ? 0UL : (DWORD)GetLastError();
    Sleep(500);
    {
      BOOL reb = 0;
      g_updRet = UpdateDriverForPlugAndPlayDevicesW(0, L"ACPI\\MJT8750", infPath,
                                                    0x5UL /*FORCE|NONINTERACTIVE*/,
                                                    &reb) ? 1UL : 0UL;
      g_updErr = g_updRet ? 0UL : (DWORD)GetLastError();
    }
    PollPd0(25);
  }

  if (g_pd0Len == 0) {
    BOOL reb = 0;
    g_diiRet = DiInstallDriverW(0, infPath, 0x2UL /*DIIRFLAG_FORCE_INF*/, &reb) ? 1UL : 0UL;
    g_diiErr = g_diiRet ? 0UL : (DWORD)GetLastError();
    PollPd0(25);
  }
#endif

  CaptureSetupLog();

  sk = 0;
  g_svcRegRc = (DWORD)RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                                    L"SYSTEM\\CurrentControlSet\\Services\\mojito_ufs",
                                    0, KEY_READ, &sk);
  if (g_svcRegRc) {
    sk = 0;
    g_svcRegRc = (DWORD)RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                                      L"SYSTEM\\ControlSet001\\Services\\mojito_ufs",
                                      0, KEY_READ, &sk);
  }
  if (sk) RegCloseKey(sk);
}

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

/* ---- ufs22: offline Windows install into the 80 GiB gap ---- */
static BYTE g_gptSnap[5 * 4096];
static BYTE g_gptNow[5 * 4096];
static DWORD g_snapOk, g_esdFound, g_applyExit, g_drvCopyOk;
static DWORD g_drvDismExit, g_sysRegRc, g_swRegRc, g_certRootRc, g_certTpRc;
static DWORD g_touchCopyOk, g_touchDismExit, g_setupCompleteOk;
static DWORD g_bcdBakOk, g_bcdBootExit, g_bcdEditExit, g_gptRestoreState;
static DWORD g_bcdDel, g_bcdPatchRc, g_bcdTreat, g_bcdSize;
static char g_esdPathA[64];

static unsigned int WLen(const wchar_t *s) {
  unsigned int n = 0;
  while (s && s[n]) n++;
  return n;
}
static int FileExistsW(LPCWSTR p) {
  DWORD a = GetFileAttributesW(p);
  return a != 0xFFFFFFFFUL;
}
static void AAppend(char *dst, const char *src, int max) {
  int n = 0;
  while (dst[n] && n + 1 < max) n++;
  while (src && *src && n + 1 < max) dst[n++] = *src++;
  dst[n] = 0;
}
static int BytesEqual(const BYTE *a, const BYTE *b, DWORD n) {
  DWORD i;
  for (i = 0; i < n; i++) if (a[i] != b[i]) return 0;
  return 1;
}
static long SetRegSz(HANDLE k, const wchar_t *name, const wchar_t *val, DWORD type) {
  DWORD bytes = (WLen(val) + 1) * 2;
  return RegSetValueExW(k, name, 0, type, (const BYTE *)val, bytes);
}
static long SetRegDword(HANDLE k, const wchar_t *name, DWORD val) {
  return RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&val, 4);
}
static long SetRegBin(HANDLE k, const wchar_t *name, const BYTE *data, DWORD len) {
  return RegSetValueExW(k, name, 0, REG_BINARY, data, len);
}
static long SetRegMulti(HANDLE k, const wchar_t *name, const wchar_t *val) {
  BYTE buf[128];
  DWORD i, n = (WLen(val) + 2) * 2;
  if (n > sizeof(buf)) n = sizeof(buf);
  for (i = 0; i < sizeof(buf); i++) buf[i] = 0;
  for (i = 0; i < WLen(val); i++) { buf[i * 2] = (BYTE)(val[i] & 0xff); buf[i * 2 + 1] = (BYTE)(val[i] >> 8); }
  return RegSetValueExW(k, name, 0, 7, buf, n);
}
static HANDLE CreateSubKey(HANDLE root, const wchar_t *path, long *rcOut) {
  HANDLE k = 0;
  DWORD disp = 0;
  long rc = RegCreateKeyExW(root, path, 0, 0, 0, KEY_ALL_ACCESS, 0, &k, &disp);
  if (rcOut) *rcOut = rc;
  return rc == 0 ? k : 0;
}
static int RawReadGpt(void *buf, DWORD bytes) {
  HANDLE h = CreateFileW(L"\\\\.\\PhysicalDrive0", GENERIC_READ, 7, 0, OPEN_EXISTING, 0, 0);
  DWORD got = 0;
  BOOL ok;
  if (h == INVALID_HANDLE_VALUE || !h) return 0;
  SetFilePointer(h, 4096L, 0, 0);
  ok = ReadFile(h, buf, bytes, &got, 0);
  CloseHandle(h);
  return ok && got == bytes;
}
static int RawWriteGpt(const void *buf, DWORD bytes) {
  HANDLE h = CreateFileW(L"\\\\.\\PhysicalDrive0", GENERIC_READ | GENERIC_WRITE, 7, 0, OPEN_EXISTING, 0, 0);
  DWORD wr = 0;
  BOOL ok;
  if (h == INVALID_HANDLE_VALUE || !h) return 0;
  SetFilePointer(h, 4096L, 0, 0);
  ok = WriteFile(h, buf, bytes, &wr, 0);
  if (ok) (void)FlushFileBuffers(h);
  CloseHandle(h);
  return ok && wr == bytes;
}
static void GptRestoreIfNeeded(void) {
  g_gptRestoreState = 1;
  if (!g_snapOk) return;
  if (!RawReadGpt(g_gptNow, sizeof(g_gptNow))) { g_gptRestoreState = 2; return; }
  if (BytesEqual(g_gptSnap, g_gptNow, sizeof(g_gptNow))) { g_gptRestoreState = 0; return; }
  if (!RawWriteGpt(g_gptSnap, sizeof(g_gptSnap))) { g_gptRestoreState = 3; return; }
  if (!RawReadGpt(g_gptNow, sizeof(g_gptNow)) || !BytesEqual(g_gptSnap, g_gptNow, sizeof(g_gptNow))) {
    g_gptRestoreState = 4;
  } else {
    g_gptRestoreState = 5;
  }
}
static void AppLogTail(LPCWSTR path) {
  static BYTE b[700];
  HANDLE f;
  DWORD sz, want, got = 0, i;
  f = CreateFileW(path, GENERIC_READ, 7, 0, OPEN_EXISTING, 0x80, 0);
  if (f == INVALID_HANDLE_VALUE || !f) { App(" [no log]"); return; }
  sz = GetFileSize(f, 0);
  if (sz == 0xFFFFFFFFUL) { CloseHandle(f); App(" [log size err]"); return; }
  want = sz > 600 ? 600 : sz;
  if (sz > want) SetFilePointer(f, (long)(sz - want), 0, 0);
  (void)ReadFile(f, b, want, &got, 0);
  CloseHandle(f);
  App("\n-- ");
  AppW(path);
  App(" --\n");
  for (i = 0; i < got; i++) {
    char c = (char)b[i];
    if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    if (c < 32 || c > 126) c = '.';
    AppCh(c);
  }
}
static long OfflineAddCertStore(const wchar_t *path) {
  long rc = 0;
  HANDLE k = CreateSubKey(HKEY_LOCAL_MACHINE, path, &rc);
  HCERTSTORE h;
  BOOL ok;
  DWORD err;
  if (!k) return rc ? (DWORD)rc : 0xE1000000UL;
  h = CertOpenStore(CERT_STORE_PROV_REG, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, 0, k);
  if (!h) {
    err = GetLastError();
    RegCloseKey(k);
    return 0xE2000000UL | err;
  }
  ok = CertAddEncodedCertificateToStore(h, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
                                        g_cert, sizeof(g_cert),
                                        CERT_STORE_ADD_REPLACE_EXISTING, 0);
  err = ok ? 0 : GetLastError();
  CertCloseStore(h, 0);
  RegCloseKey(k);
  return ok ? 0 : (0xE3000000UL | err);
}
static long OfflineInstallService(void) {
  long rc;
  HANDLE k = 0;
  BOOL old = 0;
  (void)RtlAdjustPrivilege(18, TRUE, FALSE, &old); /* SeBackupPrivilege */
  (void)RtlAdjustPrivilege(19, TRUE, FALSE, &old); /* SeRestorePrivilege */
  rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSYS", L"W:\\Windows\\System32\\config\\SYSTEM");
  if (rc) return (DWORD)rc;
  k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Services\\mojito_ufs", &rc);
  if (k) {
    if (!rc) rc = SetRegSz(k, L"ImagePath", L"\\SystemRoot\\System32\\drivers\\mojito_ufs.sys", REG_EXPAND_SZ);
    if (!rc) rc = SetRegDword(k, L"Type", 1);
    if (!rc) rc = SetRegDword(k, L"Start", 0);
    if (!rc) rc = SetRegDword(k, L"ErrorControl", 1);
    if (!rc) rc = SetRegSz(k, L"Group", L"SCSI Miniport", REG_SZ);
    RegCloseKey(k);
  }
  if (!rc) {
    HANDLE p = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Services\\mojito_ufs\\Parameters", &rc);
    if (p) { RegCloseKey(p); }
  }
  if (!rc) {
    HANDLE p = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Services\\mojito_ufs\\Parameters\\PnpInterface", &rc);
    if (p) {
      if (!rc) rc = SetRegDword(p, L"0", 1);
      if (!rc) rc = SetRegDword(p, L"5", 1);
      if (!rc) rc = SetRegDword(p, L"15", 1);
      if (!rc) rc = SetRegDword(p, L"17", 1);
      RegCloseKey(p);
    }
  }
  if (!rc) {
    HANDLE p = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Services\\mojito_ufs\\Parameters\\Device", &rc);
    if (p) {
      if (!rc) rc = SetRegDword(p, L"BusType", 0x13);
      RegCloseKey(p);
    }
  }
  if (!rc) {
    HANDLE p = HKEY_LOCAL_MACHINE;
    HANDLE q = 0;
    long rc2 = RegOpenKeyExW(p, L"MJTSYS\\ControlSet001\\Services\\mojito_ufs\\Parameters", 0, KEY_ALL_ACCESS, &q);
    if (rc2 == 0 && q) {
      rc = SetRegDword(q, L"BusType", 0x13);
      if (!rc) rc = SetRegDword(q, L"IoTimeoutValue", 0x1E);
      if (!rc) rc = SetRegDword(q, L"StorageSupportedFeatures", 1);
      RegCloseKey(q);
    } else rc = rc2;
  }
  {
    long ur = RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSYS");
    if (!rc && ur) rc = 0xE4000000UL | (DWORD)ur;
  }
  return rc;
}
static long OfflineInstallCert(void) {
  long rc;
  BOOL old = 0;
  (void)RtlAdjustPrivilege(18, TRUE, FALSE, &old);
  (void)RtlAdjustPrivilege(19, TRUE, FALSE, &old);
  rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSW", L"W:\\Windows\\System32\\config\\SOFTWARE");
  if (rc) return (DWORD)rc;
  g_certRootRc = (DWORD)OfflineAddCertStore(L"MJTSW\\Microsoft\\SystemCertificates\\ROOT");
  g_certTpRc = (DWORD)OfflineAddCertStore(L"MJTSW\\Microsoft\\SystemCertificates\\TrustedPublisher");
  (void)OfflineAddCertStore(L"MJTSW\\Microsoft\\SystemCertificates\\TestSignRoot");
  {
    long ur = RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSW");
    if (ur) return 0xE5000000UL | (DWORD)ur;
  }
  return 0;
}
static long OfflineConfigureLink(void) {
  long rc = 0; BOOL old = 0; HANDLE k = 0;
  static const BYTE desc[] = {
    9, 4, 0, 0, 2, 0xFF, 0, 0, 0,
    7, 5, 0x81, 2, 0, 2, 0,
    7, 5, 0x01, 2, 0, 2, 0
  };
  (void)RtlAdjustPrivilege(18, TRUE, FALSE, &old);
  (void)RtlAdjustPrivilege(19, TRUE, FALSE, &old);
  rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSYS", L"W:\\Windows\\System32\\config\\SYSTEM");
  if (rc) return (DWORD)rc;
  k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Services\\MojitoLink", &rc);
  if (k) {
    if (!rc) rc = SetRegSz(k, L"ImagePath", L"C:\\Windows\\System32\\mojito_link.exe", REG_SZ);
    if (!rc) rc = SetRegDword(k, L"Type", 0x10);
    if (!rc) rc = SetRegDword(k, L"Start", 2);
    if (!rc) rc = SetRegDword(k, L"ErrorControl", 1);
    if (!rc) rc = SetRegSz(k, L"ObjectName", L"LocalSystem", REG_SZ);
    if (!rc) rc = SetRegSz(k, L"DisplayName", L"Mojito USB Link", REG_SZ);
    RegCloseKey(k);
  }
  if (!rc) {
    k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Control\\USBFN", &rc);
    if (k) {
      if (!rc) rc = SetRegDword(k, L"idVendor", 0x1209);
      if (!rc) rc = SetRegDword(k, L"idProduct", 0x8752);
      if (!rc) rc = SetRegDword(k, L"bcdDevice", 0x0101);
      if (!rc) rc = SetRegSz(k, L"ManufacturerString", L"mojito", REG_SZ);
      if (!rc) rc = SetRegSz(k, L"ProductString", L"mojito Windows link", REG_SZ);
      if (!rc) rc = SetRegSz(k, L"SerialNumberString", L"MOJITO0001", REG_SZ);
      if (!rc) rc = SetRegSz(k, L"CurrentConfiguration", L"MojitoLink", REG_SZ);
      RegCloseKey(k);
    }
  }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Control\\USBFN\\Default", &rc); if (k) RegCloseKey(k); }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Control\\USBFN\\Configurations", &rc); if (k) RegCloseKey(k); }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Control\\USBFN\\Configurations\\Default", &rc); if (k) { if (!rc) rc = SetRegMulti(k, L"InterfaceList", L"GenericUsbFn"); RegCloseKey(k); } }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Control\\USBFN\\Configurations\\MojitoLink", &rc); if (k) { if (!rc) rc = SetRegMulti(k, L"InterfaceList", L"GenericUsbFn"); RegCloseKey(k); } }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Control\\USBFN\\Interfaces", &rc); if (k) RegCloseKey(k); }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Control\\USBFN\\Interfaces\\GenericUsbFn", &rc); if (k) {
      if (!rc) rc = SetRegSz(k, L"InterfaceGuid", L"{6D1E0B9A-4C2F-4B8E-9A8A-5E2F1C3D7A01}", REG_SZ);
      if (!rc) rc = SetRegBin(k, L"InterfaceDescriptor", desc, sizeof(desc));
      RegCloseKey(k);
  } }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Enum", &rc); if (k) RegCloseKey(k); }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Enum\\ACPI", &rc); if (k) RegCloseKey(k); }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Enum\\ACPI\\QCOM0C8B", &rc); if (k) RegCloseKey(k); }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Enum\\ACPI\\QCOM0C8B\\0", &rc); if (k) RegCloseKey(k); }
  if (!rc) { k = CreateSubKey(HKEY_LOCAL_MACHINE, L"MJTSYS\\ControlSet001\\Enum\\ACPI\\QCOM0C8B\\0\\Device Parameters", &rc); if (k) { if (!rc) rc = SetRegDword(k, L"RoleSwitchMode", 2); RegCloseKey(k); } }
  {
    long ur = RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSYS");
    if (!rc && ur) rc = 0xE6000000UL | (DWORD)ur;
  }
  return rc;
}
static const char g_unattend[] =
  "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
  "<unattend xmlns=\"urn:schemas-microsoft-com:unattend\">\r\n"
  "  <settings pass=\"specialize\">\r\n"
  "    <component name=\"Microsoft-Windows-Deployment\" processorArchitecture=\"arm64\" publicKeyToken=\"31bf3856ad364e35\" language=\"neutral\" versionScope=\"nonSxS\" xmlns:wcm=\"http://schemas.microsoft.com/WMIConfig/2002/State\">\r\n"
  "      <RunSynchronous>\r\n"
  "        <RunSynchronousCommand wcm:action=\"add\">\r\n"
  "          <Order>1</Order>\r\n"
  "          <Path>reg add HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\OOBE /v BypassNRO /t REG_DWORD /d 1 /f</Path>\r\n"
  "        </RunSynchronousCommand>\r\n"
  "        <RunSynchronousCommand wcm:action=\"add\">\r\n"
  "          <Order>2</Order>\r\n"
  "          <Path>reg add HKLM\\SYSTEM\\Setup\\LabConfig /v BypassTPMCheck /t REG_DWORD /d 1 /f</Path>\r\n"
  "        </RunSynchronousCommand>\r\n"
  "        <RunSynchronousCommand wcm:action=\"add\">\r\n"
  "          <Order>3</Order>\r\n"
  "          <Path>reg add HKLM\\SYSTEM\\Setup\\LabConfig /v BypassSecureBootCheck /t REG_DWORD /d 1 /f</Path>\r\n"
  "        </RunSynchronousCommand>\r\n"
  "        <RunSynchronousCommand wcm:action=\"add\">\r\n"
  "          <Order>4</Order>\r\n"
  "          <Path>reg add HKLM\\SYSTEM\\Setup\\LabConfig /v BypassRAMCheck /t REG_DWORD /d 1 /f</Path>\r\n"
  "        </RunSynchronousCommand>\r\n"
  "      </RunSynchronous>\r\n"
  "    </component>\r\n"
  "    <component name=\"Microsoft-Windows-Shell-Setup\" processorArchitecture=\"arm64\" publicKeyToken=\"31bf3856ad364e35\" language=\"neutral\" versionScope=\"nonSxS\">\r\n"
  "      <ComputerName>MOJITO</ComputerName>\r\n"
  "      <TimeZone>China Standard Time</TimeZone>\r\n"
  "    </component>\r\n"
  "  </settings>\r\n"
  "  <settings pass=\"oobeSystem\">\r\n"
  "    <component name=\"Microsoft-Windows-International-Core\" processorArchitecture=\"arm64\" publicKeyToken=\"31bf3856ad364e35\" language=\"neutral\" versionScope=\"nonSxS\">\r\n"
  "      <InputLocale>en-US</InputLocale>\r\n"
  "      <SystemLocale>en-US</SystemLocale>\r\n"
  "      <UILanguage>en-US</UILanguage>\r\n"
  "      <UserLocale>en-US</UserLocale>\r\n"
  "    </component>\r\n"
  "    <component name=\"Microsoft-Windows-Shell-Setup\" processorArchitecture=\"arm64\" publicKeyToken=\"31bf3856ad364e35\" language=\"neutral\" versionScope=\"nonSxS\" xmlns:wcm=\"http://schemas.microsoft.com/WMIConfig/2002/State\">\r\n"
  "      <OOBE>\r\n"
  "        <HideEULAPage>true</HideEULAPage>\r\n"
  "        <HideLocalAccountScreen>true</HideLocalAccountScreen>\r\n"
  "        <HideOEMRegistrationScreen>true</HideOEMRegistrationScreen>\r\n"
  "        <HideOnlineAccountScreens>true</HideOnlineAccountScreens>\r\n"
  "        <HideWirelessSetupInOOBE>true</HideWirelessSetupInOOBE>\r\n"
  "        <ProtectYourPC>3</ProtectYourPC>\r\n"
  "      </OOBE>\r\n"
  "      <UserAccounts>\r\n"
  "        <LocalAccounts>\r\n"
  "          <LocalAccount wcm:action=\"add\">\r\n"
  "            <Name>mojito</Name>\r\n"
  "            <DisplayName>mojito</DisplayName>\r\n"
  "            <Group>Administrators</Group>\r\n"
  "            <Password>\r\n"
  "              <Value>mojito</Value>\r\n"
  "              <PlainText>true</PlainText>\r\n"
  "            </Password>\r\n"
  "          </LocalAccount>\r\n"
  "        </LocalAccounts>\r\n"
  "      </UserAccounts>\r\n"
  "      <AutoLogon>\r\n"
  "        <Enabled>true</Enabled>\r\n"
  "        <Username>mojito</Username>\r\n"
  "        <Password>\r\n"
  "          <Value>mojito</Value>\r\n"
  "          <PlainText>true</PlainText>\r\n"
  "        </Password>\r\n"
  "        <LogonCount>1</LogonCount>\r\n"
  "      </AutoLogon>\r\n"
  "    </component>\r\n"
  "  </settings>\r\n"
  "</unattend>\n";

static const char g_setupcomplete[] =
  "@echo off\r\n"
  "set LOG=C:\\Windows\\Temp\\mjt_setupcomplete.log\r\n"
  "mkdir C:\\Windows\\Temp >nul 2>&1\r\n"
  "echo === mojito ufs28 setupcomplete %DATE% %TIME% === > \"%LOG%\"\r\n"
  "certutil -addstore -f Root C:\\Windows\\System32\\drivers\\mojito_touch\\mjt.crt >> \"%LOG%\" 2>&1\r\n"
  "certutil -addstore -f TrustedPublisher C:\\Windows\\System32\\drivers\\mojito_touch\\mjt.crt >> \"%LOG%\" 2>&1\r\n"
  "pnputil /add-driver C:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.inf /install >> \"%LOG%\" 2>&1\r\n"
  "pnputil /enum-devices /class HIDClass >> \"%LOG%\" 2>&1\r\n"
  "reg query HKLM\\SYSTEM\\CurrentControlSet\\Services\\mojito_touch\\Status >> \"%LOG%\" 2>&1\r\n"
  "bcdedit /enum {current} >> \"%LOG%\" 2>&1\r\n"
  "exit /b 0\n";


/* ---- ufs23: read installed-Windows boot logs from WinPE ---- */
static wchar_t g_winRoot[8];
static BYTE g_diagRaw[65536];
static char g_diagNorm[65536];

static void WCopy(wchar_t *d, const wchar_t *s, int max) {
  int i = 0;
  while (s && s[i] && i + 1 < max) { d[i] = s[i]; i++; }
  d[i] = 0;
}
static void WCat(wchar_t *d, const wchar_t *s, int max) {
  int i = 0, j = 0;
  while (d[i] && i + 1 < max) i++;
  while (s && s[j] && i + j + 1 < max) { d[i + j] = s[j]; j++; }
  d[i + j] = 0;
}
static void WinPath(wchar_t *out, const wchar_t *rel) {
  out[0] = g_winRoot[0]; out[1] = L':'; out[2] = L'\\'; out[3] = 0;
  WCat(out, rel, 128);
}
static int FindWinRoot(void) {
  wchar_t p[96];
  wchar_t c;
  for (c = L'A'; c <= L'Z'; c++) {
    g_winRoot[0] = c; g_winRoot[1] = L':'; g_winRoot[2] = 0;
    WinPath(p, L"Windows\\System32\\config\\SYSTEM");
    if (FileExistsW(p)) return 1;
    WinPath(p, L"Windows\\Panther\\setupact.log");
    if (FileExistsW(p)) return 1;
  }
  return 0;
}
static DWORD ReadLogNorm(LPCWSTR path, DWORD maxread) {
  HANDLE f;
  DWORD sz, want, got = 0, i, j = 0, nul = 0;
  int utf16;
  f = CreateFileW(path, GENERIC_READ, 7, 0, OPEN_EXISTING, 0x80, 0);
  if (f == INVALID_HANDLE_VALUE || !f) return 0;
  sz = GetFileSize(f, 0);
  if (sz == 0xFFFFFFFFUL) { CloseHandle(f); return 0; }
  want = sz > maxread ? maxread : sz;
  if (sz > want) SetFilePointer(f, (long)(sz - want), 0, 0);
  (void)ReadFile(f, g_diagRaw, want, &got, 0);
  CloseHandle(f);
  for (i = 0; i < got; i++) if (g_diagRaw[i] == 0) nul++;
  utf16 = (got > 8 && nul > got / 4);
  if (utf16) {
    for (i = 0; i + 1 < got && j < sizeof(g_diagNorm) - 1; i += 2) {
      char c = (char)g_diagRaw[i];
      if (c == '\r' || c == '\t') c = ' ';
      if (c == '\n' || (c >= 32 && c < 127)) g_diagNorm[j++] = c;
    }
  } else {
    for (i = 0; i < got && j < sizeof(g_diagNorm) - 1; i++) {
      char c = (char)g_diagRaw[i];
      if (c == '\r' || c == '\t') c = ' ';
      if (c == '\n' || (c >= 32 && c < 127)) g_diagNorm[j++] = c;
    }
  }
  g_diagNorm[j] = 0;
  return j;
}
static void AppendLogChars(DWORD cap) {
  DWORD len = 0;
  while (g_diagNorm[len]) len++;
  if (cap < len) {
    DWORD skip = len - cap;
    while (skip < len && g_diagNorm[skip] != '\n') skip++;
    if (skip < len) skip++;
    memcpy(g_diagNorm, g_diagNorm + skip, len - skip);
    g_diagNorm[len - skip] = 0;
  }
  {
    DWORD i = 0;
    while (g_diagNorm[i] && g_len + 1 < sizeof(g_buf)) {
      AppCh(g_diagNorm[i]); i++;
    }
  }
}
static void AppendFilteredLog(DWORD cap) {
  DWORD starts[64];
  DWORD nstart = 0, i = 0, len = 0;
  while (g_diagNorm[len]) len++;
  while (i < len) {
    DWORD s = i, e;
    while (i < len && g_diagNorm[i] != '\n') i++;
    e = i;
    if (i < len) i++;
    if (e <= s) continue;
    if (AContainsNoCase(g_diagNorm + s, (int)(e - s), "error") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "fail") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "0x8") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "0xc") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "specialize") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "sysprep") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "hardware") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "driver") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "unattend") ||
        AContainsNoCase(g_diagNorm + s, (int)(e - s), "setupcomplete")) {
      if (nstart < 64) starts[nstart++] = s;
      else {
        DWORD k;
        for (k = 0; k < 63; k++) starts[k] = starts[k + 1];
        starts[63] = s;
      }
    }
  }
  {
    DWORD begin = nstart > 18 ? nstart - 18 : 0;
    DWORD k;
    for (k = begin; k < nstart; k++) {
      DWORD s = starts[k], e = s;
      while (e < len && g_diagNorm[e] != '\n') e++;
      if (cap < (e - s + 1)) continue;
      if (g_len + (e - s) + 4 > 3900) break;
      {
        DWORD q;
        for (q = s; q < e && g_len + 1 < sizeof(g_buf); q++) AppCh(g_diagNorm[q]);
        AppCh('\n'); cap -= (e - s + 1);
      }
    }
  }
}
static DWORD g_espLogState;
static void CopyLogsToEsp(void) {
  wchar_t p[128];
  static const wchar_t *rels[] = {
    L"Windows\\Panther\\setupact.log",
    L"Windows\\Panther\\setuperr.log",
    L"Windows\\Panther\\UnattendGC\\setupact.log",
    L"Windows\\Panther\\UnattendGC\\setuperr.log",
    L"Windows\\System32\\Sysprep\\Panther\\setupact.log",
    L"Windows\\System32\\Sysprep\\Panther\\setuperr.log",
    L"Windows\\INF\\setupapi.dev.log",
    L"Windows\\Panther\\unattend.xml",
    L"Windows\\Panther\\Unattend\\unattend.xml"
  };
  static const wchar_t *dsts[] = {
    L"S:\\mjtlog\\setupact.log",
    L"S:\\mjtlog\\setuperr.log",
    L"S:\\mjtlog\\unattendgc_setupact.log",
    L"S:\\mjtlog\\unattendgc_setuperr.log",
    L"S:\\mjtlog\\sysprep_setupact.log",
    L"S:\\mjtlog\\sysprep_setuperr.log",
    L"S:\\mjtlog\\setupapi.dev.log",
    L"S:\\mjtlog\\unattend_path.xml",
    L"S:\\mjtlog\\unattend_sub.xml"
  };
  DWORD i, copied = 0;
  if (!FileExistsW(L"S:\\")) {
    WriteSimpleFile(L"X:\\mjt_dp_s.txt",
                    "select disk 0\r\nselect partition 18\r\nassign letter=S\r\nexit\r\n");
    (void)RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\Windows\\System32\\diskpart.exe /s X:\\mjt_dp_s.txt > X:\\mjt_dp_s.log 2>&1", 30000UL);
    Sleep(1500);
  }
  if (!FileExistsW(L"S:\\")) { g_espLogState = 1; return; }
  (void)CreateDirectoryW(L"S:\\mjtlog", 0);
  for (i = 0; i < 9; i++) {
    WinPath(p, rels[i]);
    if (FileExistsW(p) && CopyFileW(p, dsts[i], FALSE)) copied++;
  }
  g_espLogState = 100 + copied;
}
static void DiagWinLogs(void) {
  wchar_t p[128];
  g_len = 0; g_buf[0] = 0;
  App("mjt ufs26 Windows boot diag root="); AppCh((char)g_winRoot[0]); App("\n");
  WinPath(p, L"Windows\\Panther\\setuperr.log");
  if (FileExistsW(p)) {
    App("-- setuperr.log --\n");
    if (ReadLogNorm(p, 8000)) AppendLogChars(1500);
    App("\n");
  }
  WinPath(p, L"Windows\\Panther\\UnattendGC\\setuperr.log");
  if (FileExistsW(p)) {
    App("-- UnattendGC setuperr --\n");
    if (ReadLogNorm(p, 4000)) AppendLogChars(600);
    App("\n");
  }
  WinPath(p, L"Windows\\System32\\Sysprep\\Panther\\setuperr.log");
  if (FileExistsW(p)) {
    App("-- Sysprep setuperr --\n");
    if (ReadLogNorm(p, 4000)) AppendLogChars(600);
    App("\n");
  }
  WinPath(p, L"Windows\\Panther\\setupact.log");
  App("-- setupact filtered --\n");
  if (ReadLogNorm(p, 131072)) AppendFilteredLog(1300);
  CopyLogsToEsp();
  App("\nesp_logs="); AppDec(g_espLogState);
  MessageBoxTimeoutA(0, g_buf, "mjt ufs26 diag (auto close 120s)",
                     0x40 | 0x40000 | 0x1000 | 0x10000, 0, 120000);
  for (;;) Sleep(1000);
}
static int FileContainsAscii(LPCWSTR path, const char *needle) {
  HANDLE f;
  DWORD got = 0, i, j;
  f = CreateFileW(path, GENERIC_READ, 7, 0, OPEN_EXISTING, 0x80, 0);
  if (f == INVALID_HANDLE_VALUE || !f) return 0;
  if (!ReadFile(f, g_diagRaw, sizeof(g_diagRaw) - 1, &got, 0)) { CloseHandle(f); return 0; }
  CloseHandle(f);
  g_diagRaw[got] = 0;
  for (i = 0; i < got; i++) {
    for (j = 0; needle[j] && i + j < got; j++) {
      if (g_diagRaw[i + j] != (BYTE)needle[j]) break;
    }
    if (!needle[j]) return 1;
  }
  return 0;
}
static DWORD BcdFileSize(LPCWSTR path) {
  HANDLE f = CreateFileW(path, GENERIC_READ, 7, 0, OPEN_EXISTING, 0x80, 0);
  DWORD sz;
  if (f == INVALID_HANDLE_VALUE || !f) return 0;
  sz = GetFileSize(f, 0);
  CloseHandle(f);
  return sz == 0xFFFFFFFFUL ? 0 : sz;
}
static long PatchTreatAsSystem(void) {
  wchar_t tmp[] = L"S:\\EFI\\Microsoft\\Boot\\BCD.tmp";
  wchar_t bcd[] = L"S:\\EFI\\Microsoft\\Boot\\BCD";
  long rc;
  BOOL old = 0;
  HANDLE k = 0;
  DeleteFileW(tmp);
  if (!CopyFileW(bcd, tmp, FALSE)) return 0xE6000000UL | GetLastError();
  (void)RtlAdjustPrivilege(18, TRUE, FALSE, &old);
  (void)RtlAdjustPrivilege(19, TRUE, FALSE, &old);
  rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTHIVE", tmp);
  if (rc) { DeleteFileW(tmp); return 0xE7000000UL | (DWORD)rc; }
  rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTHIVE\\Description", 0, KEY_ALL_ACCESS, &k);
  if (rc) {
    k = 0;
    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTHIVE\\System\\Description", 0, KEY_ALL_ACCESS, &k);
  }
  if (rc == 0 && k) {
    rc = SetRegDword(k, L"TreatAsSystem", 1);
    RegCloseKey(k);
  }
  {
    long ur = RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTHIVE");
    if (!rc && ur) rc = 0xE8000000UL | (DWORD)ur;
  }
  if (rc) { DeleteFileW(tmp); return rc; }
  DeleteFileW(bcd);
  if (!CopyFileW(tmp, bcd, FALSE)) rc = 0xE9000000UL | GetLastError();
  DeleteFileW(tmp);
  return rc;
}
static void RepairBcd(void) {
  wchar_t p[128];
  char batch[512];
  DWORD bak = 0, del = 0, logdel = 0, bcdsz = 0, treat = 0, patchrc = 0;
  int ok;
  g_len = 0; g_buf[0] = 0;
  if (!FileExistsW(L"S:\\")) {
    WriteSimpleFile(L"X:\\mjt_dp_s2.txt",
                    "select disk 0\r\nselect partition 18\r\nassign letter=S\r\nexit\r\n");
    (void)RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\Windows\\System32\\diskpart.exe /s X:\\mjt_dp_s2.txt > X:\\mjt_dp_s2.log 2>&1", 30000UL);
    Sleep(1500);
  }
  if (!FileExistsW(L"S:\\")) {
    g_len = 0; g_buf[0] = 0;
    App("mjt ufs25 BCD FAILED: no S: ESP\n");
    MessageBoxTimeoutA(0, g_buf, "mjt ufs25 BCD FAILED (auto close 120s)",
                       0x10 | 0x40000 | 0x1000 | 0x10000, 0, 120000);
    for (;;) Sleep(1000);
  }
  if (FileExistsW(L"S:\\EFI\\Microsoft\\Boot\\BCD")) {
    bak = CopyFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD",
                    L"S:\\EFI\\Microsoft\\Boot\\bcd.winpe", TRUE) ? 1UL : 0UL;
    del = DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD") ? 1UL : 0UL;
    if (FileExistsW(L"S:\\EFI\\Microsoft\\Boot\\BCD")) del = 0;
  }
  if (DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG")) logdel++;
  if (DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG1")) logdel++;
  if (DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG2")) logdel++;

  batch[0] = 0;
  AAppend(batch, "@echo off\r\nX:\\Windows\\System32\\bcdboot.exe ", sizeof(batch));
  { char drv[4]; drv[0] = (char)g_winRoot[0]; drv[1] = ':'; drv[2] = '\\'; drv[3] = 0; AAppend(batch, drv, sizeof(batch)); }
  AAppend(batch, "Windows /s S: /f UEFI > X:\\bcdboot2.log 2>&1\r\nexit /b %errorlevel%\r\n", sizeof(batch));
  WriteSimpleFile(L"X:\\mjt_bcdboot2.cmd", batch);
  g_bcdBootExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_bcdboot2.cmd", 180000UL);

  WriteSimpleFile(L"X:\\mjt_bcd2.cmd",
    "@echo off\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} testsigning on >> X:\\bcdedit2.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} nointegritychecks on >> X:\\bcdedit2.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} hypervisorlaunchtype off >> X:\\bcdedit2.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} recoveryenabled no >> X:\\bcdedit2.log 2>&1\r\n"
    "exit /b 0\r\n");
  g_bcdEditExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_bcd2.cmd", 60000UL);
  bcdsz = BcdFileSize(L"S:\\EFI\\Microsoft\\Boot\\BCD");
  treat = (DWORD)FileContainsAscii(L"S:\\EFI\\Microsoft\\Boot\\BCD", "TreatAsSystem");
  if (!treat && bcdsz > 4096) {
    patchrc = (DWORD)PatchTreatAsSystem();
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG");
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG1");
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG2");
    bcdsz = BcdFileSize(L"S:\\EFI\\Microsoft\\Boot\\BCD");
    treat = (DWORD)FileContainsAscii(L"S:\\EFI\\Microsoft\\Boot\\BCD", "TreatAsSystem");
  }
  ok = (bak == 1 && del == 1 && g_bcdBootExit == 0 && g_bcdEditExit == 0 &&
        patchrc == 0 && bcdsz > 4096 && treat == 1);

  g_len = 0; g_buf[0] = 0;
  App("mjt ufs25 BCD repair root="); AppCh((char)g_winRoot[0]); App("\n");
  App("bak="); AppDec(bak); App(" del="); AppDec(del);
  App(" logs_del="); AppDec(logdel); App("\n");
  App("bcdboot="); AppHex(g_bcdBootExit);
  App(" bcdedit="); AppHex(g_bcdEditExit); App("\n");
  App("patch="); AppHex(patchrc);
  App(" bcd_sz="); AppDec(bcdsz); App(" TreatAsSystem="); AppDec(treat); App("\n");
  if (!ok) {
    AppLogTail(L"X:\\bcdboot2.log");
    AppLogTail(L"X:\\bcdedit2.log");
  }
  MessageBoxTimeoutA(0, g_buf,
                     ok ? "mjt ufs25 BCD OK (reboot in 15s)" :
                          "mjt ufs25 BCD FAILED (auto close 120s)",
                     (ok ? 0x40 : 0x10) | 0x40000 | 0x1000 | 0x10000, 0,
                     ok ? 15000 : 120000);
  if (ok) (void)RunProcessWait(L"X:\\Windows\\System32\\wpeutil.exe reboot", 10000UL);
  for (;;) Sleep(1000);
}
static void ShowInstallResult(int ok) {
  g_len = 0;
  g_buf[0] = 0;
  App("mjt ufs28 offline install\n");
  App("snap="); AppDec(g_snapOk);
  App(" dp="); AppHex(g_dpExit);
  App(" esd="); AppDec(g_esdFound);
  App("\napply="); AppHex(g_applyExit);
  App(" copy="); AppDec(g_drvCopyOk);
  App(" drv="); AppHex(g_drvDismExit);
  App("\nsys="); AppHex(g_sysRegRc);
  App(" sw="); AppHex(g_swRegRc);
  App(" cert="); AppHex(g_certRootRc); App("/"); AppHex(g_certTpRc);
  App("\nbcdbak="); AppDec(g_bcdBakOk);
  App(" bcddel="); AppDec(g_bcdDel);
  App(" bcdboot="); AppHex(g_bcdBootExit);
  App(" bcdedit="); AppHex(g_bcdEditExit);
  App("\ntouchcopy="); AppDec(g_touchCopyOk);
  App(" touchdrv="); AppHex(g_touchDismExit);
  App(" setupcomplete="); AppDec(g_setupCompleteOk);
  App("\nbcdpatch="); AppHex(g_bcdPatchRc);
  App(" bcdsz="); AppDec(g_bcdSize);
  App(" treat="); AppDec(g_bcdTreat);
  App(" gptfix="); AppDec(g_gptRestoreState);
  if (!ok) {
    AppLogTail(L"X:\\mjt_apply_out.txt");
    AppLogTail(L"X:\\dism_drv_out.txt");
    AppLogTail(L"X:\\dism_touch_out.txt");
    AppLogTail(L"X:\\bcdboot.log");
    AppLogTail(L"X:\\bcdedit.log");
  }
  MessageBoxTimeoutA(0, g_buf,
                     ok ? "mjt ufs28 INSTALL OK (reboot in 30s)" :
                          "mjt ufs28 FAILED (auto close 120s)",
                     (ok ? 0x40 : 0x10) | 0x1000 | 0x10000, 0,
                     ok ? 30000 : 120000);
  if (ok) {
    (void)RunProcessWait(L"X:\\Windows\\System32\\wpeutil.exe reboot", 10000UL);
  }
  for (;;) Sleep(1000);
}

static void OfflineInstall(void) {
  static const char dpScript[] =
    "select disk 0\r\n"
    "select partition 19\r\n"
    "assign letter=N\r\n"
    "select partition 21\r\n"
    "format fs=ntfs quick label=Windows\r\n"
    "assign letter=W\r\n"
    "select partition 18\r\n"
    "assign letter=S\r\n"
    "exit\r\n";
  static const char drvScript[] =
    "@echo off\r\n"
    "X:\\Windows\\System32\\dism.exe /Image:W:\\ /Add-Driver /Driver:X:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.inf /ForceUnsigned /LogPath:X:\\dism_drv.log > X:\\dism_drv_out.txt 2>&1\r\n"
    "exit /b %errorlevel%\r\n";
  static const char bcdScript[] =
    "@echo off\r\n"
    "X:\\Windows\\System32\\bcdboot.exe W:\\Windows /s S: /f UEFI > X:\\bcdboot.log 2>&1\r\n"
    "exit /b %errorlevel%\r\n";
  static const char bcdEditScript[] =
    "@echo off\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} testsigning on >> X:\\bcdedit.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} nointegritychecks on >> X:\\bcdedit.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} hypervisorlaunchtype off >> X:\\bcdedit.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} recoveryenabled no >> X:\\bcdedit.log 2>&1\r\n"
    "exit /b 0\r\n";
  wchar_t wpath[64];
  wchar_t wdrvdir[64];
  DWORD i;
  int allOk = 1;

  g_snapOk = RawReadGpt(g_gptSnap, sizeof(g_gptSnap)) ? 1UL : 0UL;
  WriteSimpleFile(L"X:\\mjt_dp.txt", dpScript);
  g_dpExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\Windows\\System32\\diskpart.exe /s X:\\mjt_dp.txt > X:\\mjt_dp.log 2>&1", 300000UL);
  Sleep(3000);

  g_esdFound = FileExistsW(L"N:\\install.esd") ? 1UL : 0UL;
  if (!g_esdFound) {
    for (i = 0; i < 26; i++) {
      wchar_t wc = (wchar_t)(L'A' + i);
      wpath[0] = wc; wpath[1] = L':'; wpath[2] = L'\\';
      wpath[3] = L'i'; wpath[4] = L'n'; wpath[5] = L's'; wpath[6] = L't';
      wpath[7] = L'a'; wpath[8] = L'l'; wpath[9] = L'l'; wpath[10] = L'.';
      wpath[11] = L'e'; wpath[12] = L's'; wpath[13] = L'd'; wpath[14] = 0;
      if (FileExistsW(wpath)) {
        g_esdFound = 1;
        g_esdPathA[0] = (char)wc; g_esdPathA[1] = ':'; g_esdPathA[2] = '\\';
        g_esdPathA[3] = 0;
        AAppend(g_esdPathA, "install.esd", sizeof(g_esdPathA));
        break;
      }
    }
  } else {
    g_esdPathA[0] = 'N'; g_esdPathA[1] = ':'; g_esdPathA[2] = '\\';
    g_esdPathA[3] = 0;
    AAppend(g_esdPathA, "install.esd", sizeof(g_esdPathA));
  }
  if (!g_esdFound || g_esdPathA[0] != 'N' || !FileExistsW(L"W:\\") || !FileExistsW(L"S:\\")) {
    g_applyExit = 0xE0000001UL;
    g_gptRestoreState = 0;
    GptRestoreIfNeeded();
    ShowInstallResult(0);
    return;
  }

  {
    char dyn[1200];
    dyn[0] = 0;
    AAppend(dyn, "@echo off\r\n"
                  "X:\\Windows\\System32\\dism.exe /Apply-Image /ImageFile:", sizeof(dyn));
    AAppend(dyn, g_esdPathA, sizeof(dyn));
    AAppend(dyn, " /Index:1 /ApplyDir:W:\\ /LogPath:X:\\dism_apply.log /LogLevel:2 > X:\\mjt_apply_out.txt 2>&1\r\n"
                 "exit /b %errorlevel%\r\n", sizeof(dyn));
    WriteSimpleFile(L"X:\\mjt_apply.cmd", dyn);
  }
  g_applyExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_apply.cmd", 1500000UL);
  if (g_applyExit != 0 || !FileExistsW(L"W:\\Windows\\System32\\config\\SYSTEM")) {
    allOk = 0;
    GptRestoreIfNeeded();
    ShowInstallResult(0);
    return;
  }

  (void)CreateDirectoryW(L"W:\\Windows\\System32\\drivers\\mojito_ufs", 0);
  {
    static const wchar_t *srcs[] = {
      L"X:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.inf",
      L"X:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.cat",
      L"X:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.sys"
    };
    static const wchar_t *dsts[] = {
      L"W:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.inf",
      L"W:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.cat",
      L"W:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.sys"
    };
    g_drvCopyOk = 0;
    for (i = 0; i < 3; i++) {
      if (CopyFileW(srcs[i], dsts[i], FALSE)) g_drvCopyOk++;
    }
    if (CopyFileW(L"X:\\Windows\\System32\\drivers\\mojito_ufs\\mojito_ufs.sys",
                  L"W:\\Windows\\System32\\drivers\\mojito_ufs.sys", FALSE)) g_drvCopyOk++;
  }
  WriteSimpleFile(L"X:\\mjt_drv.cmd", drvScript);
  g_drvDismExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_drv.cmd", 300000UL);

  (void)CreateDirectoryW(L"W:\\Windows\\System32\\drivers\\mojito_touch", 0);
  {
    static const wchar_t *tsrc[] = {
      L"X:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.inf",
      L"X:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.cat",
      L"X:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.sys",
      L"X:\\Windows\\System32\\drivers\\mojito_touch\\mjt.crt"
    };
    static const wchar_t *tdst[] = {
      L"W:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.inf",
      L"W:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.cat",
      L"W:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.sys",
      L"W:\\Windows\\System32\\drivers\\mojito_touch\\mjt.crt"
    };
    g_touchCopyOk = 0;
    for (i = 0; i < 4; i++) {
      if (CopyFileW(tsrc[i], tdst[i], FALSE)) g_touchCopyOk++;
    }
    if (CopyFileW(L"X:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.sys",
                  L"W:\\Windows\\System32\\drivers\\mojito_touch.sys", FALSE)) g_touchCopyOk++;
  }
  WriteSimpleFile(L"X:\\mjt_touchdrv.cmd",
    "@echo off\r\n"
    "X:\\Windows\\System32\\dism.exe /Image:W:\\ /Add-Driver /Driver:X:\\Windows\\System32\\drivers\\mojito_touch\\mojito_touch.inf /ForceUnsigned /LogPath:X:\\dism_touch.log > X:\\dism_touch_out.txt 2>&1\r\n"
    "exit /b %errorlevel%\r\n");
  g_touchDismExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_touchdrv.cmd", 300000UL);

  g_sysRegRc = (DWORD)OfflineInstallService();
  g_swRegRc = (DWORD)OfflineInstallCert();

  (void)CreateDirectoryW(L"W:\\Windows\\Panther", 0);
  (void)CreateDirectoryW(L"W:\\Windows\\Panther\\Unattend", 0);
  WriteSimpleFile(L"W:\\Windows\\Panther\\unattend.xml", g_unattend);
  WriteSimpleFile(L"W:\\Windows\\Panther\\Unattend\\unattend.xml", g_unattend);
  (void)CreateDirectoryW(L"W:\\Windows\\Setup", 0);
  (void)CreateDirectoryW(L"W:\\Windows\\Setup\\Scripts", 0);
  WriteSimpleFile(L"W:\\Windows\\Setup\\Scripts\\SetupComplete.cmd", g_setupcomplete);
  g_setupCompleteOk = FileExistsW(L"W:\\Windows\\Setup\\Scripts\\SetupComplete.cmd") ? 1UL : 0UL;

  g_bcdBakOk = CopyFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD",
                         L"S:\\EFI\\Microsoft\\Boot\\bcd.winpe", TRUE) ? 1UL : 0UL;
  g_bcdDel = DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD") ? 1UL : 0UL;
  if (FileExistsW(L"S:\\EFI\\Microsoft\\Boot\\BCD")) g_bcdDel = 0;
  DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG");
  DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG1");
  DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG2");
  WriteSimpleFile(L"X:\\mjt_bcdboot.cmd", bcdScript);
  g_bcdBootExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_bcdboot.cmd", 180000UL);
  WriteSimpleFile(L"X:\\mjt_bcd.cmd", bcdEditScript);
  g_bcdEditExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_bcd.cmd", 60000UL);
  g_bcdSize = BcdFileSize(L"S:\\EFI\\Microsoft\\Boot\\BCD");
  g_bcdTreat = (DWORD)FileContainsAscii(L"S:\\EFI\\Microsoft\\Boot\\BCD", "TreatAsSystem");
  g_bcdPatchRc = 0;
  if (!g_bcdTreat && g_bcdSize > 4096) {
    g_bcdPatchRc = (DWORD)PatchTreatAsSystem();
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG");
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG1");
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG2");
    g_bcdSize = BcdFileSize(L"S:\\EFI\\Microsoft\\Boot\\BCD");
    g_bcdTreat = (DWORD)FileContainsAscii(L"S:\\EFI\\Microsoft\\Boot\\BCD", "TreatAsSystem");
  }
  (void)wdrvdir; (void)wpath;

  GptRestoreIfNeeded();
  if (g_dpExit != 0 || !g_snapOk || g_applyExit != 0 || g_drvCopyOk != 4 ||
      g_drvDismExit != 0 || g_touchCopyOk != 5 || g_touchDismExit != 0 ||
      g_setupCompleteOk != 1 || g_sysRegRc != 0 || g_swRegRc != 0 ||
      g_certRootRc != 0 || g_certTpRc != 0 || g_bcdDel != 1 ||
      g_bcdBootExit != 0 || g_bcdEditExit != 0 || g_bcdPatchRc != 0 ||
      g_bcdSize <= 4096 || g_bcdTreat != 1) allOk = 0;
  ShowInstallResult(allOk);
}

#ifdef MJT_MAINT
static DWORD g_maintCopyOk, g_maintDismKeys;
static DWORD g_linkCopyOk, g_linkSvcRc;

static DWORD g_adminRc, g_adminRid, g_adminWas, g_adminVerified, g_adminOldSz, g_adminNewSz;
static char g_alog[8192];
static DWORD g_alen;

static void ALog(const char *s) {
  while (s && *s && g_alen + 1 < sizeof(g_alog)) g_alog[g_alen++] = *s++;
  if (g_alen + 1 < sizeof(g_alog)) g_alog[g_alen] = 0;
}
static void ALogCh(char c) { char t[2]; t[0] = c; t[1] = 0; ALog(t); }
static void ALogDec(DWORD v) {
  char t[12]; int n = 0;
  if (!v) { ALog("0"); return; }
  while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
  while (n--) ALogCh(t[n]);
}
static void ALogHex(DWORD v) {
  static const char hx[] = "0123456789abcdef";
  int i;
  ALog("0x");
  for (i = 7; i >= 0; i--) ALogCh(hx[(v >> (i * 4)) & 15]);
}
static void ALogW(const wchar_t *s) {
  unsigned int i = 0;
  while (s && s[i] && g_alen + 1 < sizeof(g_alog)) { wchar_t c = s[i++]; g_alog[g_alen++] = (c > 0 && c < 128) ? (char)c : '?'; }
  if (g_alen + 1 < sizeof(g_alog)) g_alog[g_alen] = 0;
}
static void ALogHexByte(BYTE v) {
  static const char hx[] = "0123456789abcdef";
  ALogCh(hx[(v >> 4) & 15]); ALogCh(hx[v & 15]);
}
static void ALogHexBytes(const BYTE *b, DWORD n) {
  DWORD i;
  for (i = 0; i < n; i++) { if (i) ALogCh(' '); ALogHexByte(b[i]); }
}
static DWORD Rd32(const BYTE *b, DWORD off) {
  return (DWORD)b[off] | ((DWORD)b[off + 1] << 8) | ((DWORD)b[off + 2] << 16) | ((DWORD)b[off + 3] << 24);
}
static void Wr32(BYTE *b, DWORD off, DWORD v) {
  b[off] = (BYTE)v; b[off + 1] = (BYTE)(v >> 8); b[off + 2] = (BYTE)(v >> 16); b[off + 3] = (BYTE)(v >> 24);
}

static void WAppendCh(wchar_t *d, wchar_t c) {
  unsigned int n = WLen(d); d[n] = c; d[n + 1] = 0;
}
static void WAppendDec(wchar_t *d, DWORD v) {
  wchar_t t[12]; int n = 0;
  if (!v) { WAppendCh(d, L'0'); return; }
  while (v) { t[n++] = (wchar_t)(L'0' + (v % 10)); v /= 10; }
  while (n--) WAppendCh(d, t[n]);
}
static void WAppendHex8(wchar_t *d, DWORD v) {
  static const wchar_t hx[] = L"0123456789ABCDEF";
  int i;
  for (i = 7; i >= 0; i--) WAppendCh(d, hx[(v >> (i * 4)) & 15]);
}

static void FixAdminOffline(void) {
  static BYTE oldc[4096], newc[4096], vbuf[4096], tmp[256];
  static BYTE target[28];
  DWORD csz = 0, vsz = 0, usz = 0, type = 0;
  DWORD nameOff, nameLen, usersOff, userCount, off, parsed, ml, i;
  long rc;
  BOOL old = 0;
  HANDLE kn = 0, ka = 0, kv = 0, km = 0;
  wchar_t mpath[256], mfull[320], ridname[16];
  DWORD rid = 0, mapVal = 0;
  int nameOk = 0, was = 0, canWrite = 1;

  g_alen = 0; g_alog[0] = 0;
  g_adminRc = 0xFFFFFFFFUL; g_adminRid = 0; g_adminWas = 0; g_adminVerified = 0;
  g_adminOldSz = 0; g_adminNewSz = 0;
  ALog("mjt adminfix start\n");
  if (!FileExistsW(L"W:\\Windows\\System32\\config\\SAM")) {
    g_adminRc = 1; ALog("no SAM file\n"); goto done;
  }
  (void)CreateDirectoryW(L"S:\\mjtlog", 0);
  if (CopyFileW(L"W:\\Windows\\System32\\config\\SAM", L"S:\\mjtlog\\SAM.bak", FALSE)) {
    ALog("backup SAM.bak ok\n");
  } else {
    ALog("backup SAM.bak failed err="); ALogHex(GetLastError()); ALog("\n");
  }
  (void)RtlAdjustPrivilege(18, TRUE, FALSE, &old); /* SeBackupPrivilege */
  (void)RtlAdjustPrivilege(19, TRUE, FALSE, &old); /* SeRestorePrivilege */
  rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSAM", L"W:\\Windows\\System32\\config\\SAM");
  ALog("load SAM rc="); ALogDec((DWORD)rc); ALog("\n");
  if (rc) { g_adminRc = 2; goto done; }

  rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTSAM\\SAM\\Domains\\Account\\Users\\Names\\mojito", 0, KEY_READ, &kn);
  ALog("open Names\\mojito rc="); ALogDec((DWORD)rc); ALog("\n");
  if (rc == 0 && kn) {
    usz = sizeof(tmp); type = 0;
    rc = RegQueryValueExW(kn, 0, 0, &type, tmp, &usz);
    ALog("name default rc="); ALogDec((DWORD)rc); ALog(" type="); ALogDec(type); ALog(" sz="); ALogDec(usz); ALog("\n");
    if (rc == 0) {
      if (usz >= 4) rid = Rd32(tmp, 0);
      /* SAM Names\<user> default value stores the RID in the value TYPE field. */
      if (!rid) rid = type;
      g_adminRid = rid;
      ALog("rid="); ALogDec(rid); ALog(" ("); ALogHex(rid); ALog(") type="); ALogDec(type); ALog("\n");
      ALog("name bytes="); ALogHexBytes(tmp, usz > 16 ? 16 : usz); ALog("\n");
    }
  }
  if (kn) { RegCloseKey(kn); kn = 0; }
  if (!rid) { g_adminRc = 3; ALog("no rid\n"); goto unload; }

  rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTSAM\\SAM\\Domains\\Account", 0, KEY_READ, &kv);
  if (rc == 0 && kv) {
    vsz = sizeof(vbuf); type = 0;
    rc = RegQueryValueExW(kv, L"V", 0, &type, vbuf, &vsz);
    ALog("Account V rc="); ALogDec((DWORD)rc); ALog(" type="); ALogDec(type); ALog(" sz="); ALogDec(vsz); ALog("\n");
    if (rc == 0 && vsz >= 12) {
      ALog("V tail="); ALogHexBytes(vbuf + vsz - 12, 12); ALog("\n");
    } else rc = 1;
  } else rc = 1;
  if (kv) { RegCloseKey(kv); kv = 0; }
  if (rc) { g_adminRc = 4; ALog("no domain sid\n"); goto unload; }

  for (i = 0; i < 28; i++) target[i] = 0;
  target[0] = 1; target[1] = 5; target[7] = 5;
  Wr32(target, 8, 21);
  for (i = 0; i < 12; i++) target[12 + i] = vbuf[vsz - 12 + i];
  Wr32(target, 24, rid);
  ALog("target sid="); ALogHexBytes(target, 28); ALog("\n");

  rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTSAM\\SAM\\Domains\\Builtin\\Aliases\\00000220", 0, KEY_READ | 0x0002, &ka);
  ALog("open alias 220 rc="); ALogDec((DWORD)rc); ALog("\n");
  if (rc != 0 || !ka) { g_adminRc = 5; goto unload; }
  csz = sizeof(oldc); type = 0;
  rc = RegQueryValueExW(ka, L"C", 0, &type, oldc, &csz);
  ALog("alias C rc="); ALogDec((DWORD)rc); ALog(" type="); ALogDec(type); ALog(" sz="); ALogDec(csz); ALog("\n");
  if (rc != 0 || csz < 52) { g_adminRc = 6; goto unload; }
  g_adminOldSz = csz;
  nameOff = Rd32(oldc, 16); nameLen = Rd32(oldc, 20);
  usersOff = Rd32(oldc, 40); userCount = Rd32(oldc, 48);
  ALog("nameOff="); ALogDec(nameOff); ALog(" nameLen="); ALogDec(nameLen);
  ALog(" usersOff="); ALogDec(usersOff); ALog(" userCount="); ALogDec(userCount); ALog("\n");
  if (52 + nameOff + nameLen <= csz && nameLen >= 28) {
    wchar_t *wn = (wchar_t *)(void *)(oldc + 52 + nameOff);
    nameOk = 1;
    for (i = 0; i < 14; i++) if (wn[i] != L"Administrators"[i]) { nameOk = 0; break; }
  }
  ALog("name Administrators="); ALogDec(nameOk); ALog("\n");
  ALog("C head="); ALogHexBytes(oldc, csz < 64 ? csz : 64); ALog("\n");
  off = 52 + usersOff; parsed = 0;
  if (usersOff > csz - 52) {
    ALog("bad usersOff\n"); canWrite = 0;
  } else {
    while (off + 8 <= csz) {
      BYTE rev = oldc[off], sc = oldc[off + 1];
      if (rev != 1 || sc == 0 || sc > 15) break;
      ml = 8 + 4 * (DWORD)sc;
      if (off + ml > csz) break;
      if (ml == 28 && memcmp(oldc + off, target, 28) == 0) was = 1;
      ALog("member "); ALogDec(parsed); ALog(" off="); ALogDec(off); ALog(" rev="); ALogDec(rev);
      ALog(" sub="); ALogDec(sc); ALog(" sid="); ALogHexBytes(oldc + off, ml); ALog("\n");
      off += ml; parsed++;
    }
    ALog("parsed="); ALogDec(parsed); ALog(" end="); ALogDec(off); ALog(" sz="); ALogDec(csz); ALog("\n");
    if (!nameOk || parsed != userCount) {
      ALog("structure mismatch -> refuse write\n"); canWrite = 0;
    }
    for (i = off; i < csz; i++) if (oldc[i]) { ALog("nonzero trailing\n"); canWrite = 0; break; }
  }
  g_adminWas = was ? 1UL : 0UL;
  ALog("wasMember="); ALogDec(g_adminWas); ALog(" canWrite="); ALogDec(canWrite); ALog("\n");
  if (was) {
    ALog("alias C already has member\n");
  } else if (!canWrite) {
    g_adminRc = 7; goto unload;
  } else {
    for (i = 0; i < csz; i++) newc[i] = oldc[i];
    Wr32(newc, 48, userCount + 1);
    for (i = 0; i < 28; i++) newc[csz + i] = target[i];
    g_adminNewSz = csz + 28;
    rc = RegSetValueExW(ka, L"C", 0, REG_BINARY, newc, g_adminNewSz);
    ALog("set C rc="); ALogDec((DWORD)rc); ALog(" newSz="); ALogDec(g_adminNewSz); ALog("\n");
    if (rc) { g_adminRc = 8; goto unload; }
  }
  if (ka) { RegCloseKey(ka); ka = 0; }

  /* Mirror membership in Aliases\Members\<domain SID>\<user RID> -> alias RID.
   * Value is stored with type REG_SZ but a 4-byte little-endian DWORD. */
  WCopy(mpath, L"MJTSAM\\SAM\\Domains\\Builtin\\Aliases\\Members\\S-1-5-21-", 256);
  WAppendDec(mpath, Rd32(vbuf, vsz - 12));
  WAppendCh(mpath, L'-'); WAppendDec(mpath, Rd32(vbuf, vsz - 8));
  WAppendCh(mpath, L'-'); WAppendDec(mpath, Rd32(vbuf, vsz - 4));
  ridname[0] = 0; WAppendHex8(ridname, rid);
  WCopy(mfull, mpath, 320); WAppendCh(mfull, L'\\'); WCopy(mfull + WLen(mfull), ridname, 320 - WLen(mfull));
  rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, mfull, 0, 0, 0, KEY_ALL_ACCESS, 0, &km, &i);
  ALog("members key rc="); ALogDec((DWORD)rc); ALog(" name="); ALogW(mfull); ALog("\n");
  if (rc == 0 && km) {
    DWORD av = 0x220;
    rc = RegSetValueExW(km, 0, 0, REG_SZ, (const BYTE *)&av, 4);
    ALog("members value rc="); ALogDec((DWORD)rc); ALog("\n");
    RegCloseKey(km); km = 0;
  }
  if (rc) { g_adminRc = 11; ALog("members map write failed\n"); goto unload; }

  rc = RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSAM");
  ALog("unload rc="); ALogDec((DWORD)rc); ALog("\n");
  if (rc) { g_adminRc = 9; goto done; }
  rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSAMV", L"W:\\Windows\\System32\\config\\SAM");
  ALog("reload verify rc="); ALogDec((DWORD)rc); ALog("\n");
  if (rc == 0) {
    int aliasOk = 0, mapOk = 0;
    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTSAMV\\SAM\\Domains\\Builtin\\Aliases\\00000220", 0, KEY_READ, &ka);
    if (rc == 0 && ka) {
      csz = sizeof(oldc); type = 0;
      rc = RegQueryValueExW(ka, L"C", 0, &type, oldc, &csz);
      if (rc == 0 && csz >= 52) {
        usersOff = Rd32(oldc, 40); off = 52 + usersOff; was = 0;
        while (off + 8 <= csz) {
          BYTE rev = oldc[off], sc = oldc[off + 1];
          if (rev != 1 || sc == 0 || sc > 15) break;
          ml = 8 + 4 * (DWORD)sc;
          if (off + ml > csz) break;
          if (ml == 28 && memcmp(oldc + off, target, 28) == 0) was = 1;
          off += ml;
        }
        aliasOk = was;
        ALog("verify aliasMember="); ALogDec(aliasOk); ALog("\n");
      }
      RegCloseKey(ka); ka = 0;
    }
    {
      wchar_t vpath[360];
      WCopy(vpath, L"MJTSAMV\\SAM\\Domains\\Builtin\\Aliases\\Members\\S-1-5-21-", 360);
      WAppendDec(vpath, Rd32(vbuf, vsz - 12));
      WAppendCh(vpath, L'-'); WAppendDec(vpath, Rd32(vbuf, vsz - 8));
      WAppendCh(vpath, L'-'); WAppendDec(vpath, Rd32(vbuf, vsz - 4));
      WAppendCh(vpath, L'\\'); WAppendHex8(vpath + WLen(vpath), rid);
      rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, vpath, 0, KEY_READ, &ka);
      if (rc == 0 && ka) {
        memset(&mapVal, 0, sizeof(mapVal));
        usz = sizeof(mapVal); type = 0;
        rc = RegQueryValueExW(ka, 0, 0, &type, (BYTE *)&mapVal, &usz);
        ALog("verify members rc="); ALogDec((DWORD)rc); ALog(" type="); ALogDec(type);
        ALog(" sz="); ALogDec(usz); ALog(" val="); ALogHex(mapVal); ALog("\n");
        if (rc == 0 && usz >= 4 && mapVal == 0x220) mapOk = 1;
        RegCloseKey(ka); ka = 0;
      } else ALog("verify members open rc="); ALogDec((DWORD)rc); ALog("\n");
    }
    g_adminVerified = (aliasOk && mapOk) ? 1UL : 0UL;
    (void)RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSAMV");
  }
  if (g_adminVerified) { g_adminRc = 0; ALog("ADMIN OK\n"); }
  else {
    g_adminRc = 10; ALog("verify failed -> restore backup\n");
    (void)CopyFileW(L"S:\\mjtlog\\SAM.bak", L"W:\\Windows\\System32\\config\\SAM", FALSE);
  }
  goto done;

unload:
  if (kn) RegCloseKey(kn);
  if (ka) RegCloseKey(ka);
  if (kv) RegCloseKey(kv);
  (void)RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTSAM");
done:
  ALog("adminRc="); ALogDec(g_adminRc); ALog(" rid="); ALogDec(g_adminRid);
  ALog(" was="); ALogDec(g_adminWas); ALog(" verified="); ALogDec(g_adminVerified);
  ALog(" oldSz="); ALogDec(g_adminOldSz); ALog(" newSz="); ALogDec(g_adminNewSz); ALog("\n");
  (void)CreateDirectoryW(L"S:\\mjtlog", 0);
  WriteSimpleFile(L"S:\\mjtlog\\adminfix.txt", g_alog);
}

static void DumpLinkState(void) {
  long rc; BOOL old = 0; HANDLE k = 0;
  (void)CreateDirectoryW(L"S:\\mjtlog", 0);
  g_len = 0; g_buf[0] = 0;
  App("link diag\nexe="); AppDec(FileExistsW(L"W:\\Windows\\System32\\mojito_link.exe"));
  App(" log="); AppDec(FileExistsW(L"W:\\Windows\\Temp\\mojito_link.log")); App("\n");
  (void)RtlAdjustPrivilege(18, TRUE, FALSE, &old);
  (void)RtlAdjustPrivilege(19, TRUE, FALSE, &old);
  rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTD", L"W:\\Windows\\System32\\config\\SYSTEM");
  App("SysLoad rc="); AppDec((DWORD)rc); App("\n");
  if (!rc) {
    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTD\\ControlSet001\\Services\\MojitoLink", 0, KEY_READ, &k);
    App("SvcKey rc="); AppDec((DWORD)rc); App("\n");
    if (rc == 0 && k) {
      ShowStr(k, L"ImagePath", "ImagePath");
      ShowDword(k, L"Start", "Start");
      ShowDword(k, L"Type", "Type");
      ShowStr(k, L"ObjectName", "ObjectName");
      RegCloseKey(k); k = 0;
    }
    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTD\\ControlSet001\\Enum\\ACPI\\QCOM0C8B\\0\\Device Parameters", 0, KEY_READ, &k);
    App("UrsDp rc="); AppDec((DWORD)rc); App("\n");
    if (rc == 0 && k) { ShowDword(k, L"RoleSwitchMode", "RoleSwitchMode"); RegCloseKey(k); k = 0; }
    rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"MJTD\\ControlSet001\\Control\\USBFN", 0, KEY_READ, &k);
    App("UsbFn rc="); AppDec((DWORD)rc); App("\n");
    if (rc == 0 && k) {
      ShowDword(k, L"idVendor", "idVendor"); ShowDword(k, L"idProduct", "idProduct");
      ShowStr(k, L"CurrentConfiguration", "CurCfg"); RegCloseKey(k); k = 0;
    }
    (void)RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"MJTD");
  }
  WriteSimpleFile(L"S:\\mjtlog\\linkstate.txt", g_buf);
  if (FileExistsW(L"W:\\Windows\\Temp\\mojito_link.log")) {
    (void)CopyFileW(L"W:\\Windows\\Temp\\mojito_link.log", L"S:\\mjtlog\\link_prev.log", FALSE);
  }
  (void)CopyFileW(L"W:\\Windows\\System32\\winevt\\Logs\\System.evtx", L"S:\\mjtlog\\System.evtx", FALSE);
  (void)CopyFileW(L"W:\\Windows\\INF\\setupapi.dev.log", L"S:\\mjtlog\\setupapi.dev.log", FALSE);
  g_len = 0; g_buf[0] = 0;
}

static void ShowMaintResult(int coreOk, int adminOk) {
  int ok = coreOk && adminOk;
  g_len = 0;
  g_buf[0] = 0;
  App("mjt maint keys\n");
  App("snap="); AppDec(g_snapOk);
  App(" dp="); AppHex(g_dpExit);
  App(" copy="); AppDec(g_maintCopyOk);
  App("\ndism keys="); AppHex(g_maintDismKeys);
  App(" sys="); AppHex(g_sysRegRc);
  App(" sw="); AppHex(g_swRegRc);
  App(" cert="); AppHex(g_certRootRc); App("/"); AppHex(g_certTpRc);
  App("\nbcdbak="); AppDec(g_bcdBakOk);
  App(" bcddel="); AppDec(g_bcdDel);
  App(" bcdboot="); AppHex(g_bcdBootExit);
  App(" bcdedit="); AppHex(g_bcdEditExit);
  App("\nbcdpatch="); AppHex(g_bcdPatchRc);
  App(" bcdsz="); AppDec(g_bcdSize);
  App(" treat="); AppDec(g_bcdTreat);
  App(" gptfix="); AppDec(g_gptRestoreState);
  App("\nadmin="); AppHex(g_adminRc);
  App(" rid="); AppDec(g_adminRid);
  App(" was="); AppDec(g_adminWas);
  App(" verified="); AppDec(g_adminVerified);
  App("\nlinkcopy="); AppDec(g_linkCopyOk);
  App(" linksvc="); AppHex(g_linkSvcRc);
  if (!ok) {
    AppLogTail(L"X:\\dism_maint_keys.txt");
    AppLogTail(L"X:\\bcdboot.log");
    AppLogTail(L"X:\\bcdedit.log");
  }
  if (FileExistsW(L"W:\\Windows\\Temp\\mojito_link.log")) {
    AppLogTail(L"W:\\Windows\\Temp\\mojito_link.log");
  }
  (void)CreateDirectoryW(L"S:\\mjtlog", 0);
  WriteSimpleFile(L"S:\\mjtlog\\maint.txt", g_buf);
  MessageBoxTimeoutA(0, g_buf,
                     ok ? "mjt maint keys+admin OK (reboot in 15s)" :
                     coreOk ? "mjt maint core OK, admin FAILED (log on ESP, reboot in 30s)" :
                          "mjt maint FAILED (auto close 120s)",
                     (ok ? 0x40 : coreOk ? 0x30 : 0x10) | 0x1000 | 0x10000, 0,
                     ok ? 15000 : coreOk ? 30000 : 120000);
  if (coreOk) (void)RunProcessWait(L"X:\\Windows\\System32\\wpeutil.exe reboot", 10000UL);
  for (;;) Sleep(1000);
}

static void OfflineMaint(void) {
  static const char dpScript[] =
    "select disk 0\r\n"
    "select partition 21\r\n"
    "assign letter=W\r\n"
    "select partition 18\r\n"
    "assign letter=S\r\n"
    "exit\r\n";
  static const char dismKeys[] =
    "@echo off\r\n"
    "X:\\Windows\\System32\\dism.exe /Image:W:\\ /Add-Driver /Driver:X:\\Windows\\System32\\drivers\\mojito_keys\\mojito_keys.inf /ForceUnsigned /LogPath:X:\\dism_maint_keys.log > X:\\dism_maint_keys.txt 2>&1\r\n"
    "exit /b %errorlevel%\r\n";
  static const char bcdScript[] =
    "@echo off\r\n"
    "X:\\Windows\\System32\\bcdboot.exe W:\\Windows /s S: /f UEFI > X:\\bcdboot.log 2>&1\r\n"
    "exit /b %errorlevel%\r\n";
  static const char bcdEditScript[] =
    "@echo off\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} testsigning on >> X:\\bcdedit.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} nointegritychecks on >> X:\\bcdedit.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} hypervisorlaunchtype off >> X:\\bcdedit.log 2>&1\r\n"
    "X:\\Windows\\System32\\bcdedit.exe /store S:\\EFI\\Microsoft\\Boot\\BCD /set {default} recoveryenabled no >> X:\\bcdedit.log 2>&1\r\n"
    "exit /b 0\r\n";
  wchar_t wdir[128], src[160], dst[160];
  static const wchar_t *exts[] = { L"inf", L"cat", L"sys" };
  DWORD i;
  int allOk = 1;

  g_snapOk = RawReadGpt(g_gptSnap, sizeof(g_gptSnap)) ? 1UL : 0UL;
  WriteSimpleFile(L"X:\\mjt_maint_dp.txt", dpScript);
  g_dpExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\Windows\\System32\\diskpart.exe /s X:\\mjt_maint_dp.txt > X:\\mjt_maint_dp.log 2>&1", 120000UL);
  Sleep(3000);
  if (!FileExistsW(L"W:\\Windows\\System32\\config\\SYSTEM") || !FileExistsW(L"S:\\")) {
    GptRestoreIfNeeded();
    ShowMaintResult(0, 0);
    return;
  }

  DumpLinkState();
  FixAdminOffline();

  (void)CreateDirectoryW(L"S:\\mjtlog", 0);
  if (FileExistsW(L"W:\\Windows\\Temp\\mojito_link.log")) {
    (void)CopyFileW(L"W:\\Windows\\Temp\\mojito_link.log", L"S:\\mjtlog\\link_prev.log", FALSE);
  }
  g_linkCopyOk = 0;
  if (FileExistsW(L"X:\\Windows\\System32\\mjt\\mojito_link.exe") &&
      CopyFileW(L"X:\\Windows\\System32\\mjt\\mojito_link.exe",
                L"W:\\Windows\\System32\\mojito_link.exe", FALSE)) g_linkCopyOk = 1;
  g_linkSvcRc = (DWORD)OfflineConfigureLink();

  g_maintCopyOk = 0;
  wdir[0] = L'W'; wdir[1] = L':'; wdir[2] = L'\\'; wdir[3] = 0;
  WCat(wdir, L"Windows\\System32\\drivers\\mojito_keys", 128);
  (void)CreateDirectoryW(wdir, 0);
  for (i = 0; i < 3; i++) {
    src[0] = L'X'; src[1] = L':'; src[2] = L'\\'; src[3] = 0;
    WCat(src, L"Windows\\System32\\drivers\\mojito_keys\\mojito_keys.", 160);
    WCat(src, exts[i], 160);
    dst[0] = 0;
    WCat(dst, wdir, 160);
    WCat(dst, L"\\mojito_keys.", 160);
    WCat(dst, exts[i], 160);
    if (FileExistsW(src) && CopyFileW(src, dst, FALSE)) g_maintCopyOk++;
  }
  src[0] = L'X'; src[1] = L':'; src[2] = L'\\'; src[3] = 0;
  WCat(src, L"Windows\\System32\\drivers\\mojito_keys\\mjt.crt", 160);
  dst[0] = 0; WCat(dst, wdir, 160); WCat(dst, L"\\mjt.crt", 160);
  if (FileExistsW(src) && CopyFileW(src, dst, FALSE)) g_maintCopyOk++;
  if (CopyFileW(L"X:\\Windows\\System32\\drivers\\mojito_keys\\mojito_keys.sys",
                L"W:\\Windows\\System32\\drivers\\mojito_keys.sys", FALSE)) g_maintCopyOk++;

  WriteSimpleFile(L"X:\\mjt_maint_keys.cmd", dismKeys);
  g_maintDismKeys = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_maint_keys.cmd", 300000UL);
  g_sysRegRc = (DWORD)OfflineInstallService();
  g_swRegRc = (DWORD)OfflineInstallCert();

  g_bcdBakOk = CopyFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD",
                         L"S:\\EFI\\Microsoft\\Boot\\bcd.winpe", TRUE) ? 1UL : 0UL;
  g_bcdDel = DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD") ? 1UL : 0UL;
  if (FileExistsW(L"S:\\EFI\\Microsoft\\Boot\\BCD")) g_bcdDel = 0;
  DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG");
  DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG1");
  DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG2");
  WriteSimpleFile(L"X:\\mjt_bcdboot.cmd", bcdScript);
  g_bcdBootExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_bcdboot.cmd", 180000UL);
  WriteSimpleFile(L"X:\\mjt_bcd.cmd", bcdEditScript);
  g_bcdEditExit = RunProcessWait(L"X:\\Windows\\System32\\cmd.exe /c X:\\mjt_bcd.cmd", 60000UL);
  g_bcdSize = BcdFileSize(L"S:\\EFI\\Microsoft\\Boot\\BCD");
  g_bcdTreat = (DWORD)FileContainsAscii(L"S:\\EFI\\Microsoft\\Boot\\BCD", "TreatAsSystem");
  g_bcdPatchRc = 0;
  if (!g_bcdTreat && g_bcdSize > 4096) {
    g_bcdPatchRc = (DWORD)PatchTreatAsSystem();
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG");
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG1");
    DeleteFileW(L"S:\\EFI\\Microsoft\\Boot\\BCD.LOG2");
    g_bcdSize = BcdFileSize(L"S:\\EFI\\Microsoft\\Boot\\BCD");
    g_bcdTreat = (DWORD)FileContainsAscii(L"S:\\EFI\\Microsoft\\Boot\\BCD", "TreatAsSystem");
  }

  GptRestoreIfNeeded();
  if (g_dpExit != 0 || !g_snapOk || g_maintCopyOk != 5 ||
      g_maintDismKeys != 0 || g_swRegRc != 0 || g_certRootRc != 0 || g_certTpRc != 0 ||
      g_bcdDel != 1 || g_bcdBootExit != 0 || g_bcdEditExit != 0 ||
      g_bcdPatchRc != 0 || g_bcdSize <= 4096 || g_bcdTreat != 1) allOk = 0;
  ShowMaintResult(allOk, g_adminRc == 0 && g_adminVerified == 1);
}
#endif

void mainCRTStartup(void);
void *volatile g_anchor = (void *)&mainCRTStartup;

void mainCRTStartup(void) {
  DWORD tid = 0;
  HANDLE th;
  RunDiag();
  th = CreateThread(0, 0, RunRelayThread, 0, 0, &tid);
  (void)th;
  g_len = 0;
  g_buf[0] = 0;
  App("mjt helper reached WinPE userland\nCI="); AppHex(g_ciOpt);
  App(" TS="); AppDec(g_tsOn);
  App(" cert="); AppDec(g_certRoot); App("/"); AppDec(g_certTp);
  App("/"); AppDec(g_certTsr);
  MessageBoxTimeoutA(0, g_buf, "mjt UFS stage1 (auto close 5s)",
                     0x40 | 0x40000 | 0x1000 | 0x10000, 0, 5000);
  InstallUfsDriver();
#if UFS_TEST_ACPI
  if (g_instDone) {
    QueryUfsDevState();
    QueryUfsServiceState();
  }
#else
  QueryUfsDevState();
  QueryUfsServiceState();
#endif
  g_len = 0;
  g_buf[0] = 0;
  App("mjt UFS acpi-test\nCI="); AppHex(g_ciOpt);
  App(" TS="); AppDec(g_tsOn);
  App(" cert="); AppDec(g_certRoot); App("/"); AppDec(g_certTp);
  App("/"); AppDec(g_certTsr); App("\n");
  App("Sw="); AppHex(g_swHr);
  App(" cb="); AppHex(g_swCbHr);
  App(" done="); AppDec(g_swCbDone);
  App(" inst="); App(g_swInstId); App("\n");
  App("devs="); AppDec(g_devCount);
  App(" match="); AppDec(g_devMatch);
  App(" en="); AppHex(g_devEnumErr); App("\n");
  if (g_foundInst[0]) {
    App("found="); App(g_foundInst); App(" "); App(g_foundHwid); App("\n");
  }
  if (g_swFoundInst[0]) {
    App("swd="); App(g_swFoundInst); App(" "); App(g_swFoundHwid); App("\n");
  }
  App("loadHr="); AppHex(g_wpeHr);
  App(" reb="); AppDec(g_wpeSt); App("\n");
  App("copy="); AppDec(g_copyRet); App("/"); AppHex(g_copyErr);
  App(" upd="); AppDec(g_updRet); App("/"); AppHex(g_updErr);
  App(" dii="); AppDec(g_diiRet); App("/"); AppHex(g_diiErr); App("\n");
  App("install thread done="); AppDec(g_instDone);
  App(" ret="); AppDec(g_instRet); App(" err="); AppHex(g_instErr); App("\n");
  App("PD0 err="); AppHex(g_pd0Err);
  App(" len="); AppHex((DWORD)(g_pd0Len >> 20)); App(" MiB");
  App(" RD="); AppHex(g_pd0ReadErr); App(" got="); AppDec(g_pd0Got);
  App(" GPT="); AppDec(g_pd0Gpt); App("\n");
  App("CM rc="); AppDec(g_cmRet); App(" st="); AppHex(g_devStatus);
  App(" prob="); AppDec(g_devProblem); App("\n");
  App("ProbStatus="); AppHex(g_probStatus); App("\n");
  App("pre prob="); AppDec(g_preProb); App(" ps="); AppHex(g_preProbStatus);
  App(" svc="); App(g_preSvc[0] ? g_preSvc : (const char *)"-");
  App(" st="); AppDec(g_preSvcState);
  App(" PD0="); AppHex(g_prePd0Err); App("\n");
  App("bind svc="); App(g_boundSvc[0] ? g_boundSvc : (const char *)"-");
  App(" drv="); App(g_boundDrv[0] ? g_boundDrv : (const char *)"-"); App("\n");
  App("Svc err="); AppDec(g_svcErr); App(" state="); AppDec(g_svcState);
  App(" exit="); AppHex(g_svcExit); App("\n");
  App("SvcReg rc="); AppDec(g_svcRegRc); App("\n");
  {
    HANDLE sk2 = 0;
    long src2 = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                              L"SYSTEM\\CurrentControlSet\\Services\\mojito_ufs",
                              0, KEY_READ, &sk2);
    if (src2) {
      src2 = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                           L"SYSTEM\\ControlSet001\\Services\\mojito_ufs",
                           0, KEY_READ, &sk2);
    }
    App("svcKey rc="); AppDec((DWORD)src2); App("\n");
    if (src2 == 0 && sk2) {
      ShowStr(sk2, L"ImagePath", "Img");
      ShowDword(sk2, L"Start", "Start");
      RegCloseKey(sk2);
    }
  }
  {
    HANDLE df = CreateFileW(L"X:\\Windows\\System32\\drivers\\mojito_ufs.sys",
                            0x80000000UL, 7, 0, 3, 0x80, 0);
    if (df != (HANDLE)(long long)-1 && df != 0) {
      App("sys file sz="); AppHex(GetFileSize(df, 0)); App("\n");
      CloseHandle(df);
    } else {
      App("sys file err="); AppHex(GetLastError()); App("\n");
    }
  }
  {
    HANDLE k = 0;
    long rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                            L"SYSTEM\\CurrentControlSet\\Services\\mojito_ufs\\Status",
                            0, KEY_READ, &k);
    if (rc) {
      rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                         L"SYSTEM\\ControlSet001\\Services\\mojito_ufs\\Status",
                         0, KEY_READ, &k);
    }
    App(" UfsReg rc="); AppDec((DWORD)rc); App("\n");
    if (rc == 0 && k) {
      ShowDword(k, L"Entry", "Entry");
      ShowDword(k, L"Stage", "Stage");
      ShowDword(k, L"InitStatus", "InitStatus");
      ShowDword(k, L"FaStep", "FaStep");
      ShowDword(k, L"FaNbRanges", "FaNb");
      ShowDword(k, L"FaBusType", "FaBus");
      ShowDword(k, L"FaMmioOk", "FaMmio");
      ShowDword(k, L"FaMapBus", "FaMapBus");
      ShowDword(k, L"FaDmaLo", "FaDma");
      ShowDword(k, L"HwPassive", "HwPass");
      ShowDword(k, L"HwStep", "HwStep");
      ShowDword(k, L"HwErr", "HwErr");
      ShowDword(k, L"PreSrb", "PreSrb");
      ShowDword(k, L"PreBusy", "PreBusy");
      ShowDword(k, L"BusChg", "BusChg");
      ShowDword(k, L"CAP", "CAP");
      ShowDword(k, L"VER", "VER");
      ShowDword(k, L"HCS", "HCS");
      ShowDword(k, L"HCE", "HCE");
      ShowDword(k, L"MCFG", "MCFG");
      ShowDword(k, L"WinBlocksLo", "Blocks");
      RegCloseKey(k);
    }
  }
  MessageBoxTimeoutA(0, g_buf, "mjt UFS post-probe (auto close 5s)",
                     0x40 | 0x40000 | 0x1000 | 0x10000, 0, 5000);
  g_len = 0;
  g_buf[0] = 0;
#ifdef MJT_MAINT
  App("mjt maint keys starting...\n");
  App("copy keys -> dism add-driver -> bcdboot+TreatAsSystem\n");
  MessageBoxTimeoutA(0, g_buf, "mjt maint start (auto close 5s)",
                     0x40 | 0x40000 | 0x1000 | 0x10000, 0, 5000);
  OfflineMaint();
#else
  App("mjt ufs28 fresh install starting...\n");
  App("format W: -> dism apply -> driver/cert/BCD+TreatAsSystem\n");
  MessageBoxTimeoutA(0, g_buf, "mjt ufs28 start (auto close 5s)",
                     0x40 | 0x40000 | 0x1000 | 0x10000, 0, 5000);
  OfflineInstall();
#endif
  for (;;) Sleep(1000);
}
