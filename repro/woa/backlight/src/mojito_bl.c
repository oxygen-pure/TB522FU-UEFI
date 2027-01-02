// SPDX-License-Identifier: GPL-2.0
// mojito_bl.sys - Mojito dual KTZ8869A/B backlight driver exposing the
// \Device\ErhaiBacklight IOCTL interface used by qcom_gpu.sys on Erhai.
// Hardware: i2c10 (GPIO8 SDA / GPIO9 SCL) KTZ8869A @0x11,
//           i2c11 (GPIO12 SDA / GPIO13 SCL) KTZ8869B @0x11.
// Bit-bangs TLMM GPIO (base 0xF100000) with 5us delays; no PMIC/QUP writes.
#include <ntddk.h>
NTKERNELAPI NTSTATUS ZwCreateSemaphore(PHANDLE SemaphoreHandle, ACCESS_MASK DesiredAccess,
                                       POBJECT_ATTRIBUTES ObjectAttributes, LONG InitialCount, LONG MaximumCount);
NTKERNELAPI NTSTATUS ZwWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, PLARGE_INTEGER Timeout);
NTKERNELAPI NTSTATUS ZwReleaseSemaphore(HANDLE SemaphoreHandle, LONG ReleaseCount, PLONG PreviousCount);
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#define MOJITO_TLMM_BASE    0x0F100000ULL
#define MOJITO_TLMM_SIZE    0x00010000U
#define TLMM_BIT_OE         (1U << 9)
#define TLMM_IO_OUT         (1U << 1)
#define TLMM_IO_IN          (1U << 0)
#define TLMM_PULL_UP        0x3U
#define TLMM_FUNC_GPIO      0U
#define TLMM_DRV_2MA        (0U << 6)

#define IOCTL_ERHAI_BL_SET     CTL_CODE(0x22, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS) /* 0x222004 */
#define IOCTL_ERHAI_BL_GET     CTL_CODE(0x22, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS) /* 0x222008 */
#define IOCTL_ERHAI_BL_SET_RAW CTL_CODE(0x22, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS) /* 0x22200C */

typedef struct _MOJITO_I2C_BUS {
  UINT32 SdaPin;
  UINT32 SclPin;
  UINT32 OrigSdaCtl;
  UINT32 OrigSclCtl;
  UINT32 Errors;
  UINT32 LastReg;
  UINT32 LastVal;
} MOJITO_I2C_BUS;

static volatile UINT8 *mTlmm;
static HANDLE mBusSem;
static MOJITO_I2C_BUS mBus[2] = {
  { 8, 9, 0, 0, 0, 0, 0 },    // i2c10: KTZ8869A
  { 12, 13, 0, 0, 0, 0, 0 },  // i2c11: KTZ8869B
};
static ULONG mCode = 1628;
static ULONG mRaw = 813;
static ULONG mPrimaryOk, mSecondaryOk, mStage;
static ULONG mSemValid, mSemAttempts, mSemTimeouts;
static LONG mStopSemThread;
static PVOID mSemThreadObj;

static inline volatile UINT32 *PinCtl(UINT32 pin) {
  return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U);
}
static inline volatile UINT32 *PinIo(UINT32 pin) {
  return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U + 4U);
}
static inline UINT32 Rd32(volatile UINT32 *p) { return READ_REGISTER_ULONG((PULONG)p); }
static inline void Wr32(volatile UINT32 *p, UINT32 v) { WRITE_REGISTER_ULONG((PULONG)p, v); }
static void I2cDelay(VOID) { KeStallExecutionProcessor(5); }

static VOID EnsureBusSem(VOID) {
  UNICODE_STRING name;
  OBJECT_ATTRIBUTES oa;
  HANDLE h = NULL;
  if (mBusSem != NULL) return;
  /* mojito_bl is a system-start driver; \BaseNamedObjects may not exist
     yet during DriverEntry, and BlControl may run above PASSIVE_LEVEL on
     some qcom_gpu paths.  Only attempt object creation at PASSIVE_LEVEL;
     DriverEntry starts a passive retry thread and BusLock also retries. */
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
  mSemAttempts++;
  RtlInitUnicodeString(&name, L"\\BaseNamedObjects\\MojitoI2c11");
  InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  if (!NT_SUCCESS(ZwCreateSemaphore(&h, SEMAPHORE_ALL_ACCESS, &oa, 1, 1)) || h == NULL) {
    mSemValid = 0;
    return;
  }
  {
    PVOID old = InterlockedCompareExchangePointer((PVOID volatile *)&mBusSem, h, NULL);
    if (old != NULL) {
      ZwClose(h);
    }
  }
  mSemValid = 1;
}
static VOID SemThread(PVOID Context) {
  (VOID)Context;
  while (!mStopSemThread && mBusSem == NULL) {
    LARGE_INTEGER iv;
    EnsureBusSem();
    if (mBusSem != NULL) break;
    iv.QuadPart = -5000000LL; /* 500 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &iv);
  }
  PsTerminateSystemThread(STATUS_SUCCESS);
}
static BOOLEAN BusLock(VOID) {
  LARGE_INTEGER timeout;
  EnsureBusSem();
  if (mBusSem == NULL) return TRUE;
  timeout.QuadPart = -20000000LL; /* 2 s */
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

static VOID BusInit(MOJITO_I2C_BUS *b) {
  UINT32 sda = Rd32(PinCtl(b->SdaPin));
  UINT32 scl = Rd32(PinCtl(b->SclPin));
  b->OrigSdaCtl = sda;
  b->OrigSclCtl = scl;
  Wr32(PinIo(b->SdaPin), 0);
  Wr32(PinIo(b->SclPin), 0);
  sda = (sda & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_PULL_UP;
  scl = (scl & ~(0x3FFU | TLMM_BIT_OE)) | TLMM_FUNC_GPIO | TLMM_DRV_2MA | TLMM_PULL_UP;
  Wr32(PinCtl(b->SdaPin), sda);
  Wr32(PinCtl(b->SclPin), scl);
}

static VOID SdaLow(MOJITO_I2C_BUS *b) {
  Wr32(PinIo(b->SdaPin), 0);
  Wr32(PinCtl(b->SdaPin), Rd32(PinCtl(b->SdaPin)) | TLMM_BIT_OE);
}
static VOID SdaRel(MOJITO_I2C_BUS *b) {
  Wr32(PinCtl(b->SdaPin), Rd32(PinCtl(b->SdaPin)) & ~TLMM_BIT_OE);
}
static VOID SclLow(MOJITO_I2C_BUS *b) {
  Wr32(PinIo(b->SclPin), 0);
  Wr32(PinCtl(b->SclPin), Rd32(PinCtl(b->SclPin)) | TLMM_BIT_OE);
}
static VOID SclRel(MOJITO_I2C_BUS *b) {
  Wr32(PinCtl(b->SclPin), Rd32(PinCtl(b->SclPin)) & ~TLMM_BIT_OE);
}
static BOOLEAN SdaRead(MOJITO_I2C_BUS *b) {
  return (Rd32(PinIo(b->SdaPin)) & TLMM_IO_IN) != 0;
}

static VOID I2cStart(MOJITO_I2C_BUS *b) {
  SdaRel(b); SclRel(b); I2cDelay();
  SdaLow(b); I2cDelay();
  SclLow(b); I2cDelay();
}
static VOID I2cStop(MOJITO_I2C_BUS *b) {
  SdaLow(b); I2cDelay();
  SclRel(b); I2cDelay();
  SdaRel(b); I2cDelay();
}
static BOOLEAN I2cWriteByte(MOJITO_I2C_BUS *b, UINT8 v) {
  SIZE_T i;
  BOOLEAN ack;
  for (i = 0; i < 8; i++) {
    if (v & (1U << (7U - i))) SdaRel(b); else SdaLow(b);
    I2cDelay();
    SclRel(b); I2cDelay();
    SclLow(b); I2cDelay();
  }
  SdaRel(b); I2cDelay();
  SclRel(b); I2cDelay();
  ack = !SdaRead(b);
  I2cDelay();
  SclLow(b); I2cDelay();
  return ack;
}
static BOOLEAN KtzWrite(MOJITO_I2C_BUS *b, UINT8 reg, UINT8 val) {
  BOOLEAN ok;
  I2cStart(b);
  ok = I2cWriteByte(b, 0x22); // 7-bit address 0x11 << 1
  ok = I2cWriteByte(b, reg) && ok;
  ok = I2cWriteByte(b, val) && ok;
  I2cStop(b);
  b->LastReg = reg; b->LastVal = val;
  if (!ok) b->Errors++;
  return ok;
}

static VOID SaveStatus(VOID) {
  UNICODE_STRING keyName;
  OBJECT_ATTRIBUTES oa;
  HANDLE h = NULL;
  ULONG disp = 0;
  /* qcom_gpu can issue brightness IOCTLs at DISPATCH_LEVEL (or with the
     device lock held); registry APIs are PASSIVE only.  Keep the hardware
     state update but skip the diagnostic write in that case. */
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
  struct { CONST WCHAR *Name; ULONG Value; } vals[] = {
    { L"Stage", mStage }, { L"PrimaryOk", mPrimaryOk },
    { L"SecondaryOk", mSecondaryOk }, { L"PrimaryErrors", mBus[0].Errors },
    { L"SecondaryErrors", mBus[1].Errors }, { L"Code", mCode },
    { L"Raw", mRaw }, { L"LastReg", mBus[0].LastReg },
    { L"LastVal", mBus[0].LastVal },
    { L"SemValid", mSemValid }, { L"SemAttempts", mSemAttempts },
    { L"SemTimeouts", mSemTimeouts },
  };
  SIZE_T i;
  RtlInitUnicodeString(&keyName, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_bl\\Status");
  InitializeObjectAttributes(&oa, &keyName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  if (!NT_SUCCESS(ZwCreateKey(&h, KEY_ALL_ACCESS, &oa, 0, NULL, REG_OPTION_NON_VOLATILE, &disp))) return;
  for (i = 0; i < ARRAY_SIZE(vals); i++) {
    UNICODE_STRING n;
    RtlInitUnicodeString(&n, vals[i].Name);
    (VOID)ZwSetValueKey(h, &n, 0, REG_DWORD, &vals[i].Value, sizeof(ULONG));
  }
  ZwClose(h);
}

static const UINT8 mInitSeq[][2] = {
  { 0x0C, 0x28 }, { 0x0D, 0x1E }, { 0x0E, 0x1F }, { 0x09, 0x99 },
  { 0x02, 0xD2 }, { 0x15, 0xF5 }, { 0x03, 0xED }, { 0x14, 0xAA },
  { 0x11, 0x77 }, { 0x08, 0x77 }, { 0x04, 0x0C }, { 0x05, 0x65 },
  { 0x01, 0x01 },
};

static BOOLEAN KtzInitBus(MOJITO_I2C_BUS *b) {
  BOOLEAN ok = TRUE;
  SIZE_T i;
  BusInit(b);
  for (i = 0; i < ARRAY_SIZE(mInitSeq); i++) {
    ok = KtzWrite(b, mInitSeq[i][0], mInitSeq[i][1]) && ok;
  }
  return ok;
}

static BOOLEAN KtzSetCode(ULONG code) {
  UINT8 lsb, msb, en;
  BOOLEAN a, b;
  if (code > 4095U) code = 4095U;
  lsb = (UINT8)(code & 0xFU);
  msb = (UINT8)((code >> 4) & 0xFFU);
  en = code ? 1U : 0U;
  a = KtzWrite(&mBus[0], 0x04, lsb);
  a = KtzWrite(&mBus[0], 0x05, msb) && a;
  a = KtzWrite(&mBus[0], 0x01, en) && a;
  b = KtzWrite(&mBus[1], 0x04, lsb);
  b = KtzWrite(&mBus[1], 0x05, msb) && b;
  b = KtzWrite(&mBus[1], 0x01, en) && b;
  mCode = code;
  mPrimaryOk = a ? 1 : 0;
  mSecondaryOk = b ? 1 : 0;
  mStage = 0x100U + (a ? 1U : 0U) + (b ? 2U : 0U);
  SaveStatus();
  return a || b;
}

static NTSTATUS BlCreateClose(PDEVICE_OBJECT DevObj, PIRP Irp) {
  (VOID)DevObj;
  Irp->IoStatus.Status = STATUS_SUCCESS;
  Irp->IoStatus.Information = 0;
  IoCompleteRequest(Irp, IO_NO_INCREMENT);
  return STATUS_SUCCESS;
}

static NTSTATUS BlControl(PDEVICE_OBJECT DevObj, PIRP Irp) {
  PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
  ULONG code = sp->Parameters.DeviceIoControl.IoControlCode;
  ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
  ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
  ULONG *buf = (ULONG *)Irp->AssociatedIrp.SystemBuffer;
  NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;
  ULONG info = 0;
  (VOID)DevObj;
  if (!BusLock()) {
    Irp->IoStatus.Status = STATUS_TIMEOUT;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_TIMEOUT;
  }
  if (buf != NULL && code == IOCTL_ERHAI_BL_SET_RAW && inLen >= sizeof(ULONG)) {
    ULONG raw = buf[0];
    ULONG code4095;
    if (raw > 2047U) raw = 2047U;
    code4095 = (raw * 4095U + 1023U) / 2047U;
    (VOID)KtzSetCode(code4095);
    mRaw = raw;
    SaveStatus();
    st = STATUS_SUCCESS;
  } else if (buf != NULL && code == IOCTL_ERHAI_BL_SET && inLen >= sizeof(ULONG)) {
    ULONG pct = buf[0];
    ULONG code4095;
    if (pct > 100U) pct = 100U;
    code4095 = (pct * 4095U + 50U) / 100U;
    (VOID)KtzSetCode(code4095);
    mRaw = (code4095 * 2047U + 2047U) / 4095U;
    SaveStatus();
    st = STATUS_SUCCESS;
  } else if (buf != NULL && code == IOCTL_ERHAI_BL_GET && outLen >= sizeof(ULONG)) {
    buf[0] = mRaw;
    info = sizeof(ULONG);
    st = STATUS_SUCCESS;
  }
  BusUnlock();
  Irp->IoStatus.Status = st;
  Irp->IoStatus.Information = info;
  IoCompleteRequest(Irp, IO_NO_INCREMENT);
  return st;
}

static VOID BlUnload(PDRIVER_OBJECT DriverObject) {
  UNICODE_STRING link;
  SIZE_T i;
  mStopSemThread = 1;
  if (mSemThreadObj != NULL) {
    KeWaitForSingleObject(mSemThreadObj, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(mSemThreadObj);
    mSemThreadObj = NULL;
  }
  if (mBusSem != NULL) { ZwClose(mBusSem); mBusSem = NULL; }
  if (mTlmm != NULL) {
    for (i = 0; i < ARRAY_SIZE(mBus); i++) {
      if (mBus[i].OrigSdaCtl) Wr32(PinCtl(mBus[i].SdaPin), mBus[i].OrigSdaCtl);
      if (mBus[i].OrigSclCtl) Wr32(PinCtl(mBus[i].SclPin), mBus[i].OrigSclCtl);
    }
    MmUnmapIoSpace((PVOID)mTlmm, MOJITO_TLMM_SIZE);
    mTlmm = NULL;
  }
  RtlInitUnicodeString(&link, L"\\DosDevices\\ErhaiBacklight");
  IoDeleteSymbolicLink(&link);
  if (DriverObject->DeviceObject != NULL) IoDeleteDevice(DriverObject->DeviceObject);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
  UNICODE_STRING dev, link;
  PDEVICE_OBJECT devObj = NULL;
  PHYSICAL_ADDRESS pa;
  NTSTATUS st;
  (VOID)RegistryPath;
  pa.QuadPart = MOJITO_TLMM_BASE;
  mTlmm = (volatile UINT8 *)MmMapIoSpaceEx(pa, MOJITO_TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
  if (mTlmm == NULL) return STATUS_INSUFFICIENT_RESOURCES;
  EnsureBusSem();
  if (mBusSem == NULL) {
    HANDLE th = NULL;
    if (NT_SUCCESS(PsCreateSystemThread(&th, THREAD_ALL_ACCESS, NULL, NULL, NULL, SemThread, NULL))) {
      (VOID)ObReferenceObjectByHandle(th, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &mSemThreadObj, NULL);
      ZwClose(th);
    }
  }
  {
    BOOLEAN locked = BusLock();
    mStage = 1;
    mPrimaryOk = KtzInitBus(&mBus[0]) ? 1 : 0;
    mStage = 2;
    mSecondaryOk = KtzInitBus(&mBus[1]) ? 1 : 0;
    mStage = 3;
    (VOID)KtzSetCode(1628);
    if (locked) BusUnlock();
  }
  RtlInitUnicodeString(&dev, L"\\Device\\ErhaiBacklight");
  RtlInitUnicodeString(&link, L"\\DosDevices\\ErhaiBacklight");
  st = IoCreateDevice(DriverObject, 0, &dev, FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN, FALSE, &devObj);
  if (!NT_SUCCESS(st)) { BlUnload(DriverObject); return st; }
  st = IoCreateSymbolicLink(&link, &dev);
  if (!NT_SUCCESS(st)) { IoDeleteDevice(devObj); BlUnload(DriverObject); return st; }
  DriverObject->MajorFunction[IRP_MJ_CREATE] = BlCreateClose;
  DriverObject->MajorFunction[IRP_MJ_CLOSE] = BlCreateClose;
  DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = BlControl;
  DriverObject->DriverUnload = BlUnload;
  SaveStatus();
  return STATUS_SUCCESS;
}
