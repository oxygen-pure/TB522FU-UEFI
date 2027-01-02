// SPDX-License-Identifier: GPL-2.0
// mojito_pen.sys - resident CPS8601 wireless charger / pen dock telemetry.
//
// Polls the CPS8601 (i2c11 @0x41, bit-banged GPIO12/13) while a pen is on the
// magnetic charger: replies to Qi ASK (INT bit5) with the Lenovo FSK 401 packet
// (20 04 01 01, wakes the pen's BLE advertising), reads the 0x85/0x84 status
// packets (MAC, pen type, charging state, SoC) and writes Present/Docked/
// Charging/Soc plus diagnostics to Services\mojito_pen\Status for Mojito 控制中心.
// When no pen answers for a few seconds the charger is powered down and only
// pulsed briefly every couple of seconds, so idle power stays low.
#include <ntddk.h>
#include "mojito_pen_api.h"
NTKERNELAPI NTSTATUS ZwCreateSemaphore(PHANDLE SemaphoreHandle, ACCESS_MASK DesiredAccess,
                                       POBJECT_ATTRIBUTES ObjectAttributes, LONG InitialCount, LONG MaximumCount);
NTKERNELAPI NTSTATUS ZwWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, PLARGE_INTEGER Timeout);
NTKERNELAPI NTSTATUS ZwReleaseSemaphore(HANDLE SemaphoreHandle, LONG ReleaseCount, PLONG PreviousCount);
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#define MOJITO_TLMM_BASE    0x0F100000ULL
#define MOJITO_TLMM_SIZE    0x00100000U
#define TLMM_BIT_OE         (1U << 9)
#define TLMM_IO_OUT         (1U << 1)
#define TLMM_IO_IN          (1U << 0)
#define TLMM_PULL_UP        0x3U
#define TLMM_FUNC_GPIO      0U
#define TLMM_DRV_2MA        (0U << 6)

#define CPS_ADDR            0x41
#define CPS_INT_L           0x0007
#define CPS_INT_H           0x0008
#define CPS_INT_CLR_L       0x0009
#define CPS_INT_CLR_H       0x000A
#define CPS_FSK_CMD_L       0x000B
#define CPS_FSK_CMD_H       0x000C
#define CPS_FSK_DATA        0x0049
#define CPS_TX_PKT          0x0040

#define DOCK_TIMEOUT_MS     6000UL
#define SEARCH_PERIOD_MS    1800UL
#define DOCK_POLL_MS        120UL

typedef struct _PEN_BUS {
  UINT32 SdaPin;
  UINT32 SclPin;
  UINT32 OrigSdaCtl;
  UINT32 OrigSclCtl;
  UINT32 SdaRelCtl;
  UINT32 SclRelCtl;
  UINT32 SdaDrvCtl;
  UINT32 SclDrvCtl;
} PEN_BUS;

typedef struct _PEN_STATUS {
  ULONG DriverVersion;
  ULONG Present;
  ULONG Docked;
  ULONG Charging;
  ULONG Soc;
  ULONG ChargeState;
  ULONG PenType;
  ULONG QiSeen;
  ULONG FskSent;
  ULONG Polls;
  ULONG I2cErrors;
  ULONG LastStatus;
  ULONG LastPktHdr;
  ULONG LastPktMs;
  ULONG LastActivityMs;
  ULONG Active;
  ULONG HallNear;
  ULONG HallOk;
  ULONG HallStatus;
  ULONG HallRaw;
  ULONG CpsAck;
  ULONG Power;
  ULONG Gpio127Ctl;
  ULONG Gpio129Ctl;
  ULONG Reserved[4];
  UINT8 LastPkt[16];
  UINT8 PenMac[6];
  UINT8 Pad[2];
} PEN_STATUS;

static volatile UINT8 *mTlmm;
static PEN_BUS mBus = { 12, 13, 0, 0, 0, 0, 0, 0 };
static PEN_STATUS mSt;
static volatile LONG mStop;
static PVOID mThreadObj;
static ULONGLONG mStartMs;
static UINT64 mLastFskMs;
static HANDLE mBusSem;
static ULONG mSemValid, mSemTimeouts;
static BOOLEAN mHallReady;
static volatile LONG mHidActivity;
static volatile LONG mHidActivityTime;
static volatile LONG mControlQueries;
static volatile LONG mControlActivityCalls;
static PDEVICE_OBJECT mPenDevice;

static inline volatile UINT32 *PinCtl(UINT32 pin) {
  return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U);
}
static inline volatile UINT32 *PinIo(UINT32 pin) {
  return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U + 4U);
}
static inline UINT32 Rd32(volatile UINT32 *p) { return READ_REGISTER_ULONG((PULONG)p); }
static inline void Wr32(volatile UINT32 *p, UINT32 v) { WRITE_REGISTER_ULONG((PULONG)p, v); }
static UINT64 NowMs(VOID) {
  LARGE_INTEGER t;
  KeQuerySystemTimePrecise(&t);
  return (UINT64)(t.QuadPart / 10000LL);
}
static VOID SleepMs(ULONG ms) {
  LARGE_INTEGER iv;
  iv.QuadPart = -((LONGLONG)ms * 10000LL);
  (VOID)KeDelayExecutionThread(KernelMode, FALSE, &iv);
}
static VOID DelayUs(VOID) { KeStallExecutionProcessor(5); }

static VOID BusInit(PEN_BUS *b) {
  UINT32 sda = Rd32(PinCtl(b->SdaPin));
  UINT32 scl = Rd32(PinCtl(b->SclPin));
  b->OrigSdaCtl = sda;
  b->OrigSclCtl = scl;
  sda = (sda & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_PULL_UP;
  scl = (scl & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_PULL_UP;
  b->SdaRelCtl = sda;
  b->SclRelCtl = scl;
  b->SdaDrvCtl = sda | TLMM_BIT_OE;
  b->SclDrvCtl = scl | TLMM_BIT_OE;
  Wr32(PinIo(b->SdaPin), 0);
  Wr32(PinIo(b->SclPin), 0);
  Wr32(PinCtl(b->SdaPin), b->SdaRelCtl);
  Wr32(PinCtl(b->SclPin), b->SclRelCtl);
}
static VOID BusRestore(PEN_BUS *b) {
  Wr32(PinIo(b->SdaPin), 0);
  Wr32(PinIo(b->SclPin), 0);
  if (b->OrigSdaCtl) Wr32(PinCtl(b->SdaPin), b->OrigSdaCtl);
  if (b->OrigSclCtl) Wr32(PinCtl(b->SclPin), b->OrigSclCtl);
}
static VOID SdaLow(PEN_BUS *b) { Wr32(PinCtl(b->SdaPin), b->SdaDrvCtl); }
static VOID SdaRel(PEN_BUS *b) { Wr32(PinCtl(b->SdaPin), b->SdaRelCtl); }
static VOID SclLow(PEN_BUS *b) { Wr32(PinCtl(b->SclPin), b->SclDrvCtl); }
static VOID SclRel(PEN_BUS *b) { Wr32(PinCtl(b->SclPin), b->SclRelCtl); }
static BOOLEAN SdaRead(PEN_BUS *b) { return (Rd32(PinIo(b->SdaPin)) & TLMM_IO_IN) != 0; }
static VOID I2cStart(PEN_BUS *b) { SdaRel(b); SclRel(b); DelayUs(); SdaLow(b); DelayUs(); SclLow(b); DelayUs(); }
static VOID I2cStop(PEN_BUS *b) { SdaLow(b); DelayUs(); SclRel(b); DelayUs(); SdaRel(b); DelayUs(); }
static BOOLEAN I2cWriteByte(PEN_BUS *b, UINT8 v) {
  SIZE_T i; BOOLEAN ack;
  for (i = 0; i < 8; i++) {
    if (v & (1U << (7U - i))) SdaRel(b); else SdaLow(b);
    DelayUs(); SclRel(b); DelayUs(); SclLow(b); DelayUs();
  }
  SdaRel(b); DelayUs(); SclRel(b); DelayUs(); ack = !SdaRead(b); DelayUs(); SclLow(b); DelayUs();
  return ack;
}
static UINT8 I2cReadByte(PEN_BUS *b, BOOLEAN ack) {
  SIZE_T i; UINT8 v = 0;
  SdaRel(b);
  for (i = 0; i < 8; i++) {
    DelayUs(); SclRel(b); DelayUs(); v = (UINT8)((v << 1) | (SdaRead(b) ? 1U : 0U)); SclLow(b); DelayUs();
  }
  if (ack) SdaLow(b); else SdaRel(b);
  DelayUs(); SclRel(b); DelayUs(); SclLow(b); DelayUs(); SdaRel(b);
  return v;
}
static ULONG DevReadReg(PEN_BUS *b, UINT8 addr7, UINT32 reg, UINT32 regBytes,
                        BOOLEAN bigEndian, UINT8 *out, UINT32 len) {
  UINT32 i; BOOLEAN ok;
  I2cStart(b);
  ok = I2cWriteByte(b, (UINT8)(addr7 << 1));
  if (!ok) { I2cStop(b); return 1; }
  for (i = 0; i < regBytes; i++) {
    UINT32 shift = bigEndian ? (8U * (regBytes - 1U - i)) : (8U * i);
    if (!I2cWriteByte(b, (UINT8)((reg >> shift) & 0xFFU))) { I2cStop(b); return 2; }
  }
  I2cStart(b);
  if (!I2cWriteByte(b, (UINT8)((addr7 << 1) | 1U))) { I2cStop(b); return 3; }
  for (i = 0; i < len; i++) out[i] = I2cReadByte(b, i + 1U < len);
  I2cStop(b);
  return 0;
}
static ULONG DevWriteReg(PEN_BUS *b, UINT8 addr7, UINT32 reg, UINT32 regBytes,
                         BOOLEAN bigEndian, const UINT8 *data, UINT32 len) {
  UINT32 i;
  I2cStart(b);
  if (!I2cWriteByte(b, (UINT8)(addr7 << 1))) { I2cStop(b); return 1; }
  for (i = 0; i < regBytes; i++) {
    UINT32 shift = bigEndian ? (8U * (regBytes - 1U - i)) : (8U * i);
    if (!I2cWriteByte(b, (UINT8)((reg >> shift) & 0xFFU))) { I2cStop(b); return 2; }
  }
  for (i = 0; i < len; i++) {
    if (!I2cWriteByte(b, data[i])) { I2cStop(b); return 5; }
  }
  I2cStop(b);
  return 0;
}
static BOOLEAN BusIdle(VOID);
static BOOLEAN BusLock(VOID);
static VOID BusUnlock(VOID);

static ULONG DevWriteRaw(PEN_BUS *b, UINT8 addr7, const UINT8 *data, UINT32 len) {
  UINT32 i;
  I2cStart(b);
  if (!I2cWriteByte(b, (UINT8)(addr7 << 1))) { I2cStop(b); return 1; }
  for (i = 0; i < len; i++) {
    if (!I2cWriteByte(b, data[i])) { I2cStop(b); return 5; }
  }
  I2cStop(b);
  return 0;
}
static VOID InitHall(VOID) {
  static const UINT8 c0[] = { 0x30, 0x01 };
  static const UINT8 c1[] = { 0x20, 0x02, 0x60 };
  static const UINT8 c2[] = { 0x26, 0x05, 0x53, 0x01, 0xC6 };
  static const UINT8 c3[] = { 0x27, 0xF7, 0x20, 0xF8, 0xE6 };
  static const UINT8 c4[] = { 0x21, 0x04 };
  if (!BusIdle() || !BusLock()) return;
  (VOID)DevWriteRaw(&mBus, 0x0c, c0, sizeof(c0));
  SleepMs(20);
  {
    UINT8 id[2] = { 0, 0 };
    (VOID)DevReadReg(&mBus, 0x0c, 0x00, 1, TRUE, id, 2);
    mSt.HallStatus = id[1];
  }
  (VOID)DevWriteRaw(&mBus, 0x0c, c1, sizeof(c1));
  (VOID)DevWriteRaw(&mBus, 0x0c, c2, sizeof(c2));
  (VOID)DevWriteRaw(&mBus, 0x0c, c3, sizeof(c3));
  SleepMs(20);
  (VOID)DevWriteRaw(&mBus, 0x0c, c4, sizeof(c4));
  BusUnlock();
}
static BOOLEAN AddrAck(PEN_BUS *b, UINT8 addr7) {
  BOOLEAN ack;
  I2cStart(b);
  ack = I2cWriteByte(b, (UINT8)(addr7 << 1));
  I2cStop(b);
  return ack;
}
static ULONG CpsWriteByte(UINT16 reg, UINT8 val) {
  ULONG e = DevWriteReg(&mBus, CPS_ADDR, reg, 2, TRUE, &val, 1);
  if (e != 0) mSt.I2cErrors++;
  return e;
}
static ULONG CpsReadWord(UINT16 reg, BOOLEAN *ok) {
  UINT8 buf[2] = { 0, 0 };
  ULONG e = DevReadReg(&mBus, CPS_ADDR, reg, 2, TRUE, buf, 2);
  if (e != 0) { mSt.I2cErrors++; if (ok) *ok = FALSE; return 0xFFFFFFFFUL; }
  if (ok) *ok = TRUE;
  return (ULONG)buf[0] | ((ULONG)buf[1] << 8);
}
static ULONG CpsSendFsk401(VOID) {
  static const UINT8 pkt[4] = { 0x20, 0x04, 0x01, 0x01 };
  ULONG e = 0; SIZE_T i;
  for (i = 0; i < 4; i++) e |= CpsWriteByte((UINT16)(CPS_FSK_DATA + i), pkt[i]);
  e |= CpsWriteByte(CPS_FSK_CMD_L, 0x10);
  e |= CpsWriteByte(CPS_FSK_CMD_H, 0x00);
  return e;
}
static VOID SetGpioHigh(UINT32 pin) {
  UINT32 ctl = Rd32(PinCtl(pin));
  Wr32(PinIo(pin), TLMM_IO_OUT);
  ctl = (ctl & ~0x3FFU) | TLMM_FUNC_GPIO | TLMM_PULL_UP | TLMM_BIT_OE;
  Wr32(PinCtl(pin), ctl);
}
static VOID SetGpioLow(UINT32 pin) {
  UINT32 ctl = Rd32(PinCtl(pin));
  Wr32(PinIo(pin), 0);
  ctl = (ctl & ~0x3FFU) | TLMM_FUNC_GPIO | TLMM_PULL_UP | TLMM_BIT_OE;
  Wr32(PinCtl(pin), ctl);
}
static VOID RestoreGpio(UINT32 pin, UINT32 ctl, UINT32 io) {
  Wr32(PinCtl(pin), ctl);
  Wr32(PinIo(pin), io);
}
static ULONG mGpio127CtlOrig, mGpio127IoOrig, mGpio129CtlOrig, mGpio129IoOrig;
static VOID CpsPower(BOOLEAN on) {
  if (on) { SetGpioHigh(127); SetGpioHigh(129); }
  else { SetGpioLow(127); SetGpioLow(129); }
  mSt.Power = on ? 1U : 0U;
  mSt.Gpio127Ctl = Rd32(PinCtl(127));
  mSt.Gpio129Ctl = Rd32(PinCtl(129));
}

static BOOLEAN BusIdle(VOID) {
  return (Rd32(PinIo(mBus.SdaPin)) & TLMM_IO_IN) != 0 &&
         (Rd32(PinIo(mBus.SclPin)) & TLMM_IO_IN) != 0;
}
static BOOLEAN BusLock(VOID) {
  LARGE_INTEGER timeout;
  if (mBusSem == NULL) return TRUE;
  timeout.QuadPart = -500000LL; /* 50 ms */
  if (ZwWaitForSingleObject(mBusSem, FALSE, &timeout) != STATUS_SUCCESS) {
    InterlockedIncrement((volatile LONG *)&mSemTimeouts);
    return FALSE;
  }
  return TRUE;
}
static VOID BusUnlock(VOID) {
  LONG prev = 0;
  if (mBusSem != NULL) (VOID)ZwReleaseSemaphore(mBusSem, 1, &prev);
}

static ULONG RegReadStatusDword(PCWSTR Name, ULONG Default) {
  UNICODE_STRING kn, vn;
  OBJECT_ATTRIBUTES oa;
  HANDLE h = NULL;
  UCHAR buf[128];
  PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
  ULONG len = 0, val = Default;
  RtlInitUnicodeString(&kn, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_pen\\Status");
  InitializeObjectAttributes(&oa, &kn, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  if (!NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &oa))) return Default;
  RtlInitUnicodeString(&vn, Name);
  if (NT_SUCCESS(ZwQueryValueKey(h, &vn, KeyValuePartialInformation, info, sizeof(buf), &len)) &&
      info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
    val = *(ULONG *)info->Data;
  }
  ZwClose(h);
  return val;
}

static VOID RegWriteStatusDword(PCWSTR Name, ULONG Value) {
  RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_pen\\Status",
                        Name, REG_DWORD, &Value, sizeof(Value));
}

static VOID PenFillQuery(MOJITO_PEN_QUERY *q) {
  LONG act, atime;
  ULONG v;
  RtlZeroMemory(q, sizeof(*q));
  q->Size = sizeof(*q);
  q->Version = MOJITO_PEN_API_VERSION;
  q->DriverVersion = mSt.DriverVersion;
  q->Present = mSt.Present;
  q->Docked = mSt.Docked;
  q->Charging = mSt.Charging;
  q->Soc = mSt.Soc;
  q->ChargeState = mSt.ChargeState;
  q->PenType = mSt.PenType;
  q->QiSeen = mSt.QiSeen;
  q->FskSent = mSt.FskSent;
  q->Polls = mSt.Polls;
  q->I2cErrors = mSt.I2cErrors;
  q->LastStatus = mSt.LastStatus;
  q->LastActivityMs = mSt.LastActivityMs;
  q->Active = mSt.Active;
  q->HallNear = mSt.HallNear;
  q->HallOk = mSt.HallOk;
  q->HallStatus = mSt.HallStatus;
  q->HallRaw = mSt.HallRaw;
  q->CpsAck = mSt.CpsAck;
  q->Power = mSt.Power;
  q->SemValid = mSemValid;
  q->SemTimeouts = mSemTimeouts;
  act = InterlockedCompareExchange(&mHidActivity, 0, 0);
  atime = InterlockedCompareExchange(&mHidActivityTime, 0, 0);
  if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
    v = RegReadStatusDword(L"HidActivity", 0);
    if ((LONG)v > act) act = (LONG)v;
    v = RegReadStatusDword(L"HidActivityTime", 0);
    if ((LONG)v > atime) atime = (LONG)v;
  }
  q->HidActivity = (ULONG)act;
  q->HidActivityTime = (ULONG)atime;
  q->ControlQueries = (ULONG)InterlockedIncrement(&mControlQueries);
  q->ControlActivityCalls = (ULONG)InterlockedCompareExchange(&mControlActivityCalls, 0, 0);
}

static NTSTATUS PenCreateClose(PDEVICE_OBJECT DevObj, PIRP Irp) {
  UNREFERENCED_PARAMETER(DevObj);
  Irp->IoStatus.Status = STATUS_SUCCESS;
  Irp->IoStatus.Information = 0;
  IoCompleteRequest(Irp, IO_NO_INCREMENT);
  return STATUS_SUCCESS;
}

static NTSTATUS PenControl(PDEVICE_OBJECT DevObj, PIRP Irp) {
  PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
  ULONG code = sp->Parameters.DeviceIoControl.IoControlCode;
  ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
  PVOID buf = Irp->AssociatedIrp.SystemBuffer;
  NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;
  ULONG info = 0;
  UNREFERENCED_PARAMETER(DevObj);
  if (code == MOJITO_PEN_IOCTL_QUERY) {
    if (buf != NULL && outLen >= sizeof(MOJITO_PEN_QUERY)) {
      PenFillQuery((MOJITO_PEN_QUERY *)buf);
      info = sizeof(MOJITO_PEN_QUERY);
      st = STATUS_SUCCESS;
    } else {
      st = STATUS_BUFFER_TOO_SMALL;
    }
  } else if (code == MOJITO_PEN_IOCTL_ACTIVITY) {
    LONG v = InterlockedIncrement(&mHidActivity);
    LARGE_INTEGER now;
    ULONG unix = 0;
    KeQuerySystemTimePrecise(&now);
    if (now.QuadPart > 116444736000000000LL) {
      unix = (ULONG)((now.QuadPart - 116444736000000000LL) / 10000000LL);
    }
    InterlockedExchange(&mHidActivityTime, (LONG)unix);
    InterlockedIncrement(&mControlActivityCalls);
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
      RegWriteStatusDword(L"HidActivity", (ULONG)v);
      RegWriteStatusDword(L"HidActivityTime", unix);
    }
    if (buf != NULL && outLen >= sizeof(ULONG)) {
      *(ULONG *)buf = (ULONG)v;
      info = sizeof(ULONG);
    }
    st = STATUS_SUCCESS;
  }
  Irp->IoStatus.Status = st;
  Irp->IoStatus.Information = info;
  IoCompleteRequest(Irp, IO_NO_INCREMENT);
  return st;
}

static VOID SaveStatus(VOID) {
  UNICODE_STRING keyName;
  OBJECT_ATTRIBUTES oa;
  HANDLE h = NULL;
  ULONG disp = 0;
  SIZE_T i;
  struct { CONST WCHAR *Name; const ULONG *Val; } dwords[] = {
    { L"PenDriverVersion", &mSt.DriverVersion },
    { L"SemValid", &mSemValid },
    { L"SemTimeouts", &mSemTimeouts },
    { L"Present", &mSt.Present },
    { L"Docked", &mSt.Docked },
    { L"Charging", &mSt.Charging },
    { L"Soc", &mSt.Soc },
    { L"ChargeState", &mSt.ChargeState },
    { L"PenType", &mSt.PenType },
    { L"QiSeen", &mSt.QiSeen },
    { L"FskSent", &mSt.FskSent },
    { L"Polls", &mSt.Polls },
    { L"I2cErrors", &mSt.I2cErrors },
    { L"LastStatus", &mSt.LastStatus },
    { L"LastPktHdr", &mSt.LastPktHdr },
    { L"LastPktMs", &mSt.LastPktMs },
    { L"LastActivityMs", &mSt.LastActivityMs },
    { L"Active", &mSt.Active },
    { L"HallNear", &mSt.HallNear },
    { L"HallOk", &mSt.HallOk },
    { L"HallStatus", &mSt.HallStatus },
    { L"HallRaw", &mSt.HallRaw },
    { L"CpsAck", &mSt.CpsAck },
    { L"Power", &mSt.Power },
    { L"Gpio127Ctl", &mSt.Gpio127Ctl },
    { L"Gpio129Ctl", &mSt.Gpio129Ctl },
  };
  RtlInitUnicodeString(&keyName, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_pen\\Status");
  InitializeObjectAttributes(&oa, &keyName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  if (!NT_SUCCESS(ZwCreateKey(&h, KEY_ALL_ACCESS, &oa, 0, NULL, REG_OPTION_NON_VOLATILE, &disp))) return;
  for (i = 0; i < ARRAY_SIZE(dwords); i++) {
    UNICODE_STRING n;
    RtlInitUnicodeString(&n, dwords[i].Name);
    (VOID)ZwSetValueKey(h, &n, 0, REG_DWORD, (PVOID)dwords[i].Val, sizeof(ULONG));
  }
  {
    UNICODE_STRING n;
    RtlInitUnicodeString(&n, L"LastPkt");
    (VOID)ZwSetValueKey(h, &n, 0, REG_BINARY, mSt.LastPkt, sizeof(mSt.LastPkt));
  }
  ZwClose(h);
}

static VOID MarkUndocked(VOID) {
  mSt.Present = 0;
  mSt.Docked = 0;
  mSt.Charging = 0;
  mSt.Soc = 0xFF;
  mSt.ChargeState = 0xFF;
  mSt.FskSent = 0;
  mSt.QiSeen = 0;
  mSt.Active = 0;
  mLastFskMs = 0;
  SaveStatus();
}

static VOID ParsePacket(const UINT8 *pkt, ULONG len, UINT64 now) {
  UINT64 ms = now - mStartMs;
  mSt.LastPktHdr = pkt[0];
  mSt.LastPktMs = (ULONG)ms;
  mSt.LastActivityMs = (ULONG)ms;
  RtlCopyMemory(mSt.LastPkt, pkt, len > sizeof(mSt.LastPkt) ? sizeof(mSt.LastPkt) : len);
  mSt.QiSeen++;
  mSt.Present = 1;
  mSt.Docked = 1;
  if (pkt[0] == 0x85 && len >= 9) {
    mSt.PenType = pkt[1];
    mSt.PenMac[0] = pkt[7]; mSt.PenMac[1] = pkt[6]; mSt.PenMac[2] = pkt[5];
    mSt.PenMac[3] = pkt[4]; mSt.PenMac[4] = pkt[3]; mSt.PenMac[5] = pkt[2];
    if (pkt[8] <= 100) mSt.Soc = pkt[8];
  } else if (pkt[0] == 0x84 && len >= 9) {
    switch (pkt[1]) {
      case 1:
        mSt.PenMac[0] = pkt[7]; mSt.PenMac[1] = pkt[6]; mSt.PenMac[2] = pkt[5];
        mSt.PenMac[3] = pkt[4]; mSt.PenMac[4] = pkt[3]; mSt.PenMac[5] = pkt[2];
        if (pkt[8] <= 100) mSt.Soc = pkt[8];
        break;
      case 2:
        mSt.ChargeState = pkt[2];
        mSt.PenType = pkt[3];
        if (pkt[4] <= 100) mSt.Soc = pkt[4];
        mSt.Charging = (pkt[2] == 1) ? 1U : 0U;
        break;
      case 3:
        /* firmware/reboot status; keep docked state */
        break;
      default:
        break;
    }
  }
}

static VOID ReadHall(VOID) {
  UINT8 b[4] = { 0, 0, 0, 0 };
  ULONG val;
  if (!BusIdle() || !BusLock()) return;
  if (DevReadReg(&mBus, 0x0c, 0x14, 1, TRUE, b, 4) == 0) {
    mSt.HallOk = 1;
    mSt.HallStatus = b[1];
    val = ((ULONG)b[2] << 8) | b[3];
    mSt.HallRaw = val;
    mSt.HallNear = ((((val - 0x2e2bUL) & 0xFFFFFFFFUL) >> 2) & 0x3FFFUL) <= 0xD50UL ? 1U : 0U;
    if (val != 0 || b[1] != 0) mHallReady = TRUE;
  } else {
    mSt.HallOk = 0;
  }
  BusUnlock();
}

static VOID PollOnce(UINT64 now) {
  ULONG st;
  BOOLEAN ok;
  BOOLEAN powerCycle = FALSE;
  if (!BusIdle()) return;
  if (!BusLock()) return;
  if (!BusIdle()) { BusUnlock(); return; }
  mSt.CpsAck = AddrAck(&mBus, CPS_ADDR) ? 1U : 0U;
  st = CpsReadWord(CPS_INT_L, &ok);
  mSt.Polls++;
  if (!ok || st == 0xFFFFFFFFUL) { mSt.I2cErrors++; BusUnlock(); return; }
  mSt.LastStatus = st;
  if (st != 0) {
    (VOID)CpsWriteByte(CPS_INT_CLR_L, (UINT8)(st & 0xFFU));
    (VOID)CpsWriteByte(CPS_INT_CLR_H, (UINT8)((st >> 8) & 0xFFU));
  }
  if (st & 0x20U) {
    UINT8 pkt[9];
    mSt.Present = 1;
    mSt.Docked = 1;
    mSt.LastActivityMs = (ULONG)(now - mStartMs);
    if (mSt.QiSeen == 0 && (mLastFskMs == 0 || now - mLastFskMs >= 1000ULL)) {
      if (CpsSendFsk401() == 0) {
        mSt.FskSent++;
        mLastFskMs = now;
      }
    }
    RtlZeroMemory(pkt, sizeof(pkt));
    if (DevReadReg(&mBus, CPS_ADDR, CPS_TX_PKT, 2, TRUE, pkt, 9) == 0) {
      if (pkt[0] == 0x85 || pkt[0] == 0x84) ParsePacket(pkt, 9, now);
    } else {
      mSt.I2cErrors++;
    }
  }
  if (st & 0x1E00U) powerCycle = TRUE;
  BusUnlock();
  if (powerCycle) {
    /* hard error flags: power-cycle the transmitter outside the bus lock */
    CpsPower(FALSE);
    SleepMs(60);
    CpsPower(TRUE);
    SleepMs(150);
  }
}

static VOID Worker(PVOID Ctx) {
  UINT64 lastSave = 0;
  (VOID)Ctx;
  mStartMs = NowMs();
  InitHall();
  ReadHall();
  CpsPower(FALSE);
  {
    UINT64 lastHallRead = 0;
    UINT64 lastHallInit = 0;
    while (!mStop) {
      UINT64 now = NowMs();
      if (!mHallReady && now - lastHallInit >= 2000ULL) {
        lastHallInit = now;
        InitHall();
        ReadHall();
      }
      if (now - lastHallRead >= 400ULL) { lastHallRead = now; ReadHall(); }
    if (!mSt.HallNear) {
      if (mSt.Power) CpsPower(FALSE);
      if (mSt.Docked || mSt.Present) MarkUndocked();
      else if (now - lastSave >= 1000ULL) { lastSave = now; SaveStatus(); }
      SleepMs(200);
      continue;
    }
    /* Hall near: pen is on the magnetic charger. Keep CPS powered and poll. */
    mSt.Docked = 1;
    mSt.Active = 1;
    if (!mSt.Power) {
      CpsPower(TRUE);
      mLastFskMs = 0;
      SleepMs(150);
    }
    PollOnce(now);
    /* Keep the last Qi charging state while Hall still sees the pen docked;
       only Hall-far (MarkUndocked) clears Present/Charging/Soc. */
      if (now - lastSave >= 1000ULL) { lastSave = now; SaveStatus(); }
      SleepMs(DOCK_POLL_MS);
    }
  }
  CpsPower(FALSE);
  RestoreGpio(127, mGpio127CtlOrig, mGpio127IoOrig);
  RestoreGpio(129, mGpio129CtlOrig, mGpio129IoOrig);
  BusRestore(&mBus);
  mSt.Present = 0;
  mSt.Docked = 0;
  mSt.Charging = 0;
  mSt.Active = 0;
  SaveStatus();
  PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS PenShutdown(PDEVICE_OBJECT DevObj, PIRP Irp) {
  UNREFERENCED_PARAMETER(DevObj);
  mStop = 1;
  if (mThreadObj != NULL) {
    KeWaitForSingleObject(mThreadObj, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(mThreadObj);
    mThreadObj = NULL;
  }
  CpsPower(FALSE);
  RestoreGpio(127, mGpio127CtlOrig, mGpio127IoOrig);
  RestoreGpio(129, mGpio129CtlOrig, mGpio129IoOrig);
  BusRestore(&mBus);
  mSt.Present = 0;
  mSt.Docked = 0;
  mSt.Charging = 0;
  mSt.Active = 0;
  SaveStatus();
  Irp->IoStatus.Status = STATUS_SUCCESS;
  Irp->IoStatus.Information = 0;
  IoCompleteRequest(Irp, IO_NO_INCREMENT);
  return STATUS_SUCCESS;
}

static VOID PenUnload(PDRIVER_OBJECT DriverObject) {
  (VOID)DriverObject;
  mStop = 1;
  if (mThreadObj != NULL) {
    KeWaitForSingleObject(mThreadObj, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(mThreadObj);
    mThreadObj = NULL;
  }
  if (mBusSem != NULL) {
    ZwClose(mBusSem);
    mBusSem = NULL;
  }
  if (mPenDevice != NULL) {
    UNICODE_STRING link;
    IoUnregisterShutdownNotification(mPenDevice);
    RtlInitUnicodeString(&link, L"\\DosDevices\\MojitoPen");
    IoDeleteSymbolicLink(&link);
    IoDeleteDevice(mPenDevice);
    mPenDevice = NULL;
  }
  if (mTlmm != NULL) {
    MmUnmapIoSpace((PVOID)mTlmm, MOJITO_TLMM_SIZE);
    mTlmm = NULL;
  }
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
  PHYSICAL_ADDRESS pa;
  HANDLE hThread = NULL;
  NTSTATUS st;
  (VOID)RegistryPath;
  RtlZeroMemory(&mSt, sizeof(mSt));
  mSt.DriverVersion = 1;
  mSt.Soc = 0xFF;
  mSt.ChargeState = 0xFF;
  pa.QuadPart = MOJITO_TLMM_BASE;
  mTlmm = (volatile UINT8 *)MmMapIoSpaceEx(pa, MOJITO_TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
  if (mTlmm == NULL) return STATUS_INSUFFICIENT_RESOURCES;
  mGpio127CtlOrig = Rd32(PinCtl(127));
  mGpio127IoOrig = Rd32(PinIo(127));
  mGpio129CtlOrig = Rd32(PinCtl(129));
  mGpio129IoOrig = Rd32(PinIo(129));
  {
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    NTSTATUS sst;
    RtlInitUnicodeString(&name, L"\\BaseNamedObjects\\MojitoI2c11");
    InitializeObjectAttributes(&oa, &name,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE | OBJ_OPENIF,
                               NULL, NULL);
    mBusSem = NULL;
    sst = ZwCreateSemaphore(&mBusSem, SEMAPHORE_ALL_ACCESS, &oa, 1, 1);
    if (NT_SUCCESS(sst) && mBusSem != NULL) {
      mSemValid = 1;
    } else {
      mBusSem = NULL;
      mSemValid = 0;
    }
  }
  BusInit(&mBus);
  mHidActivity = (LONG)RegReadStatusDword(L"HidActivity", 0);
  mHidActivityTime = (LONG)RegReadStatusDword(L"HidActivityTime", 0);
  SaveStatus();
  {
    UNICODE_STRING devName, linkName;
    RtlInitUnicodeString(&devName, L"\\Device\\MojitoPen");
    RtlInitUnicodeString(&linkName, L"\\DosDevices\\MojitoPen");
    st = IoCreateDevice(DriverObject, 0, &devName, FILE_DEVICE_UNKNOWN,
                        FILE_DEVICE_SECURE_OPEN, FALSE, &mPenDevice);
    if (!NT_SUCCESS(st)) {
      RestoreGpio(127, mGpio127CtlOrig, mGpio127IoOrig);
      RestoreGpio(129, mGpio129CtlOrig, mGpio129IoOrig);
      BusRestore(&mBus);
      if (mBusSem != NULL) { ZwClose(mBusSem); mBusSem = NULL; }
      MmUnmapIoSpace((PVOID)mTlmm, MOJITO_TLMM_SIZE);
      mTlmm = NULL;
      return st;
    }
    st = IoCreateSymbolicLink(&linkName, &devName);
    if (!NT_SUCCESS(st)) {
      IoDeleteDevice(mPenDevice);
      mPenDevice = NULL;
      RestoreGpio(127, mGpio127CtlOrig, mGpio127IoOrig);
      RestoreGpio(129, mGpio129CtlOrig, mGpio129IoOrig);
      BusRestore(&mBus);
      if (mBusSem != NULL) { ZwClose(mBusSem); mBusSem = NULL; }
      MmUnmapIoSpace((PVOID)mTlmm, MOJITO_TLMM_SIZE);
      mTlmm = NULL;
      return st;
    }
    DriverObject->MajorFunction[IRP_MJ_CREATE] = PenCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = PenCreateClose;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = PenControl;
    DriverObject->MajorFunction[IRP_MJ_SHUTDOWN] = PenShutdown;
    (VOID)IoRegisterShutdownNotification(mPenDevice);
  }
  DriverObject->DriverUnload = PenUnload;
  st = PsCreateSystemThread(&hThread, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
  if (!NT_SUCCESS(st)) {
    RestoreGpio(127, mGpio127CtlOrig, mGpio127IoOrig);
    RestoreGpio(129, mGpio129CtlOrig, mGpio129IoOrig);
    BusRestore(&mBus);
    if (mBusSem != NULL) { ZwClose(mBusSem); mBusSem = NULL; }
    if (mPenDevice != NULL) {
      UNICODE_STRING link;
      IoUnregisterShutdownNotification(mPenDevice);
      RtlInitUnicodeString(&link, L"\\DosDevices\\MojitoPen");
      IoDeleteSymbolicLink(&link);
      IoDeleteDevice(mPenDevice);
      mPenDevice = NULL;
    }
    MmUnmapIoSpace((PVOID)mTlmm, MOJITO_TLMM_SIZE);
    mTlmm = NULL;
    return st;
  }
  (VOID)ObReferenceObjectByHandle(hThread, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &mThreadObj, NULL);
  ZwClose(hThread);
  return STATUS_SUCCESS;
}
