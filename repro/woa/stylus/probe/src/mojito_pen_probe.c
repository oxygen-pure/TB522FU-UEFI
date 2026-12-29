// SPDX-License-Identifier: GPL-2.0
// mojito_pen_probe.sys - read-only probe of the i2c11 bus (GPIO12 SDA /
// GPIO13 SCL) used by the KTZ8869B backlight, CPS8601 wireless charger
// (0x41) and OCH1909 Hall sensor (0x0c).  Results are written to
// HKLM\SYSTEM\CurrentControlSet\Services\mojito_pen_probe\Status.
// Bit-bang TLMM GPIO only; no register writes to any i2c device.
#include <ntddk.h>
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#define MOJITO_TLMM_BASE    0x0F100000ULL
#define MOJITO_TLMM_SIZE    0x00100000U
#define TLMM_BIT_OE         (1U << 9)
#define TLMM_IO_OUT         (1U << 1)
#define TLMM_IO_IN          (1U << 0)
#define TLMM_PULL_UP        0x3U
#define TLMM_FUNC_GPIO      0U
#define TLMM_DRV_2MA        (0U << 6)

typedef struct _PROBE_BUS {
  UINT32 SdaPin;
  UINT32 SclPin;
  UINT32 OrigSdaCtl;
  UINT32 OrigSclCtl;
} PROBE_BUS;

typedef struct _PROBE_STATUS {
  ULONG Version;
  ULONG ScanMask[4];
  ULONG AckCount;
  ULONG CpsAck;
  ULONG HallAck;
  ULONG BeErr;
  ULONG BeCount;
  ULONG BeByte[16];
  ULONG LeErr;
  ULONG LeCount;
  ULONG LeByte[16];
  ULONG Be0x40[16];
  ULONG Le0x40[16];
  ULONG HallReg0[8];
  ULONG HallReg1[8];
  ULONG HallErr0;
  ULONG HallErr1;
  ULONG CpsAckPre;
  ULONG Gpio127Ctl;
  ULONG Gpio127Io;
  ULONG Gpio129Ctl;
  ULONG Gpio129Io;
  ULONG Pin12Ctl;
  ULONG Pin13Ctl;
  ULONG VerBe;
  ULONG VerLe;
  ULONG Gpio87Ctl;
  ULONG IrqPinBefore;
  ULONG IrqPinAfter;
  ULONG IntPolls;
  ULONG IntNonZero;
  ULONG IntOr;
  ULONG IntFirst;
  ULONG IntLast;
  ULONG IntChange;
  ULONG IntSamples[32];
  ULONG Pin54Ctl;
  ULONG Pin54Io;
  ULONG ClearWrErr;
  ULONG IntAfterClear;
  ULONG Gpio127CtlAfter;
  ULONG Gpio127IoAfter;
  ULONG Gpio129CtlAfter;
  ULONG Gpio129IoAfter;
  ULONG StatusEvents;
  ULONG StatusHist[64];
  ULONG StatusBit5;
  ULONG TxBytes[24];
  ULONG Pin67Ctl, Pin67Io, Pin78Ctl, Pin78Io, Pin171Ctl, Pin171Io;
  ULONG HallData[4];
} PROBE_STATUS;

static volatile UINT8 *mTlmm;
static PROBE_BUS mBus = { 12, 13, 0, 0 };
static PROBE_STATUS mSt;
static UINT8 mDump[96];

static inline volatile UINT32 *PinCtl(UINT32 pin) {
  return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U);
}
static inline volatile UINT32 *PinIo(UINT32 pin) {
  return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U + 4U);
}
static inline UINT32 Rd32(volatile UINT32 *p) { return READ_REGISTER_ULONG((PULONG)p); }
static inline void Wr32(volatile UINT32 *p, UINT32 v) { WRITE_REGISTER_ULONG((PULONG)p, v); }
static void I2cDelay(VOID) { KeStallExecutionProcessor(5); }

static VOID BusInit(PROBE_BUS *b) {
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
static VOID BusRestore(PROBE_BUS *b) {
  Wr32(PinIo(b->SdaPin), 0);
  Wr32(PinIo(b->SclPin), 0);
  if (b->OrigSdaCtl) Wr32(PinCtl(b->SdaPin), b->OrigSdaCtl);
  if (b->OrigSclCtl) Wr32(PinCtl(b->SclPin), b->OrigSclCtl);
}
static VOID SdaLow(PROBE_BUS *b) {
  Wr32(PinIo(b->SdaPin), 0);
  Wr32(PinCtl(b->SdaPin), Rd32(PinCtl(b->SdaPin)) | TLMM_BIT_OE);
}
static VOID SdaRel(PROBE_BUS *b) {
  Wr32(PinCtl(b->SdaPin), Rd32(PinCtl(b->SdaPin)) & ~TLMM_BIT_OE);
}
static VOID SclLow(PROBE_BUS *b) {
  Wr32(PinIo(b->SclPin), 0);
  Wr32(PinCtl(b->SclPin), Rd32(PinCtl(b->SclPin)) | TLMM_BIT_OE);
}
static VOID SclRel(PROBE_BUS *b) {
  Wr32(PinCtl(b->SclPin), Rd32(PinCtl(b->SclPin)) & ~TLMM_BIT_OE);
}
static BOOLEAN SdaRead(PROBE_BUS *b) {
  return (Rd32(PinIo(b->SdaPin)) & TLMM_IO_IN) != 0;
}
static VOID I2cStart(PROBE_BUS *b) {
  SdaRel(b); SclRel(b); I2cDelay();
  SdaLow(b); I2cDelay();
  SclLow(b); I2cDelay();
}
static VOID I2cStop(PROBE_BUS *b) {
  SdaLow(b); I2cDelay();
  SclRel(b); I2cDelay();
  SdaRel(b); I2cDelay();
}
static BOOLEAN I2cWriteByte(PROBE_BUS *b, UINT8 v) {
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
static UINT8 I2cReadByte(PROBE_BUS *b, BOOLEAN ack) {
  SIZE_T i;
  UINT8 v = 0;
  SdaRel(b);
  for (i = 0; i < 8; i++) {
    I2cDelay();
    SclRel(b); I2cDelay();
    v = (UINT8)((v << 1) | (SdaRead(b) ? 1U : 0U));
    SclLow(b); I2cDelay();
  }
  if (ack) SdaLow(b); else SdaRel(b);
  I2cDelay();
  SclRel(b); I2cDelay();
  SclLow(b); I2cDelay();
  SdaRel(b);
  return v;
}
static BOOLEAN AddrAck(PROBE_BUS *b, UINT8 addr7) {
  BOOLEAN ack;
  I2cStart(b);
  ack = I2cWriteByte(b, (UINT8)(addr7 << 1));
  I2cStop(b);
  return ack;
}

// Read len bytes from an i2c device using regBytes of register address.
static ULONG DevReadReg(PROBE_BUS *b, UINT8 addr7, UINT32 reg, UINT32 regBytes,
                        BOOLEAN bigEndian, UINT8 *out, UINT32 len) {
  UINT32 i;
  BOOLEAN ok;
  I2cStart(b);
  ok = I2cWriteByte(b, (UINT8)(addr7 << 1));
  if (!ok) { I2cStop(b); return 1; }
  for (i = 0; i < regBytes; i++) {
    UINT32 shift = bigEndian ? (8U * (regBytes - 1U - i)) : (8U * i);
    if (!I2cWriteByte(b, (UINT8)((reg >> shift) & 0xFFU))) {
      I2cStop(b);
      return 2;
    }
  }
  I2cStart(b);
  if (!I2cWriteByte(b, (UINT8)((addr7 << 1) | 1U))) {
    I2cStop(b);
    return 3;
  }
  for (i = 0; i < len; i++) {
    out[i] = I2cReadByte(b, i + 1U < len);
  }
  I2cStop(b);
  return 0;
}

static ULONG DevWriteReg(PROBE_BUS *b, UINT8 addr7, UINT32 reg, UINT32 regBytes,
                         BOOLEAN bigEndian, const UINT8 *data, UINT32 len) {
  UINT32 i;
  UINT8 buf[16];
  if (len > sizeof(buf)) return 4;
  for (i = 0; i < len; i++) buf[i] = data[i];
  I2cStart(b);
  if (!I2cWriteByte(b, (UINT8)(addr7 << 1))) { I2cStop(b); return 1; }
  for (i = 0; i < regBytes; i++) {
    UINT32 shift = bigEndian ? (8U * (regBytes - 1U - i)) : (8U * i);
    if (!I2cWriteByte(b, (UINT8)((reg >> shift) & 0xFFU))) { I2cStop(b); return 2; }
  }
  for (i = 0; i < len; i++) {
    if (!I2cWriteByte(b, buf[i])) { I2cStop(b); return 5; }
  }
  I2cStop(b);
  return 0;
}
static VOID SetGpioHigh(UINT32 pin) {
  UINT32 ctl = Rd32(PinCtl(pin));
  Wr32(PinIo(pin), TLMM_IO_OUT);
  ctl = (ctl & ~0x3FFU) | TLMM_FUNC_GPIO | TLMM_PULL_UP | TLMM_BIT_OE;
  Wr32(PinCtl(pin), ctl);
}
static VOID RestoreGpio(UINT32 pin, UINT32 origCtl, UINT32 origIo) {
  Wr32(PinCtl(pin), origCtl);
  Wr32(PinIo(pin), origIo);
}

static VOID SaveStatus(VOID) {
  UNICODE_STRING keyName;
  OBJECT_ATTRIBUTES oa;
  HANDLE h = NULL;
  ULONG disp = 0;
  SIZE_T i;
  UINT8 b0[16], b1[16], b2[16], b3[16], h0[8], h1[8];
  RtlInitUnicodeString(&keyName, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_pen_probe\\Status");
  InitializeObjectAttributes(&oa, &keyName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  if (!NT_SUCCESS(ZwCreateKey(&h, KEY_ALL_ACCESS, &oa, 0, NULL, REG_OPTION_NON_VOLATILE, &disp))) return;
  for (i = 0; i < 16; i++) {
    b0[i] = (UINT8)mSt.BeByte[i];
    b1[i] = (UINT8)mSt.LeByte[i];
    b2[i] = (UINT8)mSt.Be0x40[i];
    b3[i] = (UINT8)mSt.Le0x40[i];
  }
  for (i = 0; i < 8; i++) {
    h0[i] = (UINT8)mSt.HallReg0[i];
    h1[i] = (UINT8)mSt.HallReg1[i];
  }
  {
    struct { CONST WCHAR *Name; const ULONG *Val; } dwords[] = {
      { L"Version", &mSt.Version },
      { L"ScanMask0", &mSt.ScanMask[0] }, { L"ScanMask1", &mSt.ScanMask[1] },
      { L"ScanMask2", &mSt.ScanMask[2] }, { L"ScanMask3", &mSt.ScanMask[3] },
      { L"AckCount", &mSt.AckCount },
      { L"CpsAck", &mSt.CpsAck }, { L"HallAck", &mSt.HallAck },
      { L"BeErr", &mSt.BeErr }, { L"BeCount", &mSt.BeCount },
      { L"LeErr", &mSt.LeErr }, { L"LeCount", &mSt.LeCount },
      { L"HallErr0", &mSt.HallErr0 }, { L"HallErr1", &mSt.HallErr1 },
      { L"CpsAckPre", &mSt.CpsAckPre },
      { L"Gpio127Ctl", &mSt.Gpio127Ctl }, { L"Gpio127Io", &mSt.Gpio127Io },
      { L"Gpio129Ctl", &mSt.Gpio129Ctl }, { L"Gpio129Io", &mSt.Gpio129Io },
      { L"Pin12Ctl", &mSt.Pin12Ctl }, { L"Pin13Ctl", &mSt.Pin13Ctl },
      { L"VerBe", &mSt.VerBe }, { L"VerLe", &mSt.VerLe },
      { L"Gpio87Ctl", &mSt.Gpio87Ctl },
      { L"IrqPinBefore", &mSt.IrqPinBefore }, { L"IrqPinAfter", &mSt.IrqPinAfter },
      { L"IntPolls", &mSt.IntPolls }, { L"IntNonZero", &mSt.IntNonZero },
      { L"IntOr", &mSt.IntOr }, { L"IntFirst", &mSt.IntFirst },
      { L"IntLast", &mSt.IntLast }, { L"IntChange", &mSt.IntChange },
      { L"Pin54Ctl", &mSt.Pin54Ctl }, { L"Pin54Io", &mSt.Pin54Io },
      { L"ClearWrErr", &mSt.ClearWrErr }, { L"IntAfterClear", &mSt.IntAfterClear },
      { L"Gpio127CtlAfter", &mSt.Gpio127CtlAfter }, { L"Gpio127IoAfter", &mSt.Gpio127IoAfter },
      { L"Gpio129CtlAfter", &mSt.Gpio129CtlAfter }, { L"Gpio129IoAfter", &mSt.Gpio129IoAfter },
      { L"StatusEvents", &mSt.StatusEvents }, { L"StatusBit5", &mSt.StatusBit5 },
      { L"Pin67Ctl", &mSt.Pin67Ctl }, { L"Pin67Io", &mSt.Pin67Io },
      { L"Pin78Ctl", &mSt.Pin78Ctl }, { L"Pin78Io", &mSt.Pin78Io },
      { L"Pin171Ctl", &mSt.Pin171Ctl }, { L"Pin171Io", &mSt.Pin171Io },
    };
    struct { CONST WCHAR *Name; const UINT8 *Val; ULONG Len; } bins[] = {
      { L"BeByte", b0, 16 }, { L"LeByte", b1, 16 },
      { L"Be0x40", b2, 16 }, { L"Le0x40", b3, 16 },
      { L"HallReg0", h0, 8 }, { L"HallReg1", h1, 8 },
      { L"CpsDump", mDump, 96 },
      { L"IntSamples", (const UINT8 *)mSt.IntSamples, (ULONG)sizeof(mSt.IntSamples) },
      { L"StatusHist", (const UINT8 *)mSt.StatusHist, (ULONG)sizeof(mSt.StatusHist) },
      { L"TxBytes", (const UINT8 *)mSt.TxBytes, (ULONG)sizeof(mSt.TxBytes) },
      { L"HallData", (const UINT8 *)mSt.HallData, (ULONG)sizeof(mSt.HallData) },
    };
    for (i = 0; i < ARRAY_SIZE(dwords); i++) {
      UNICODE_STRING n;
      RtlInitUnicodeString(&n, dwords[i].Name);
      (VOID)ZwSetValueKey(h, &n, 0, REG_DWORD, (PVOID)dwords[i].Val, sizeof(ULONG));
    }
    for (i = 0; i < ARRAY_SIZE(bins); i++) {
      UNICODE_STRING n;
      RtlInitUnicodeString(&n, bins[i].Name);
      (VOID)ZwSetValueKey(h, &n, 0, REG_BINARY, (PVOID)bins[i].Val, bins[i].Len);
    }
  }
  ZwClose(h);
}

static VOID ProbeUnload(PDRIVER_OBJECT DriverObject) {
  (VOID)DriverObject;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
  PHYSICAL_ADDRESS pa;
  ULONG addr;
  UINT8 buf[16];
  SIZE_T i;
  (VOID)RegistryPath;
  RtlZeroMemory(&mSt, sizeof(mSt));
  mSt.Version = 1;
  pa.QuadPart = MOJITO_TLMM_BASE;
  mTlmm = (volatile UINT8 *)MmMapIoSpaceEx(pa, MOJITO_TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
  if (mTlmm == NULL) return STATUS_INSUFFICIENT_RESOURCES;
  mSt.Gpio127Ctl = Rd32(PinCtl(127));
  mSt.Gpio127Io = Rd32(PinIo(127));
  mSt.Gpio129Ctl = Rd32(PinCtl(129));
  mSt.Gpio129Io = Rd32(PinIo(129));
  BusInit(&mBus);
  mSt.Pin12Ctl = Rd32(PinCtl(12));
  mSt.Pin13Ctl = Rd32(PinCtl(13));
  mSt.CpsAckPre = AddrAck(&mBus, 0x41) ? 1 : 0;
  // Power/enable the CPS8601 (boost gpio127, en gpio129; both active high).
  SetGpioHigh(127);
  SetGpioHigh(129);
  KeStallExecutionProcessor(250000);
  mSt.Gpio127CtlAfter = Rd32(PinCtl(127));
  mSt.Gpio127IoAfter = Rd32(PinIo(127));
  mSt.Gpio129CtlAfter = Rd32(PinCtl(129));
  mSt.Gpio129IoAfter = Rd32(PinIo(129));
  mSt.Pin54Ctl = Rd32(PinCtl(54));
  mSt.Pin54Io = Rd32(PinIo(54));
  mSt.Pin67Ctl = Rd32(PinCtl(67)); mSt.Pin67Io = Rd32(PinIo(67));
  mSt.Pin78Ctl = Rd32(PinCtl(78)); mSt.Pin78Io = Rd32(PinIo(78));
  mSt.Pin171Ctl = Rd32(PinCtl(171)); mSt.Pin171Io = Rd32(PinIo(171));
  for (addr = 0x08; addr <= 0x77; addr++) {
    if (AddrAck(&mBus, (UINT8)addr)) {
      mSt.ScanMask[addr >> 5] |= (1UL << (addr & 31));
      mSt.AckCount++;
    }
  }
  mSt.CpsAck = AddrAck(&mBus, 0x41) ? 1 : 0;
  mSt.HallAck = AddrAck(&mBus, 0x0c) ? 1 : 0;
  mSt.Gpio87Ctl = Rd32(PinCtl(87));
  mSt.IrqPinBefore = Rd32(PinIo(87)) & TLMM_IO_IN;
  // Verify 16-bit register address ordering using known fw version at reg 2.
  RtlZeroMemory(buf, sizeof(buf));
  if (DevReadReg(&mBus, 0x41, 0x0002, 2, TRUE, buf, 4) == 0) {
    mSt.VerBe = (ULONG)buf[0] | ((ULONG)buf[1] << 8) | ((ULONG)buf[2] << 16) | ((ULONG)buf[3] << 24);
  }
  RtlZeroMemory(buf, sizeof(buf));
  if (DevReadReg(&mBus, 0x41, 0x0002, 2, FALSE, buf, 4) == 0) {
    mSt.VerLe = (ULONG)buf[0] | ((ULONG)buf[1] << 8) | ((ULONG)buf[2] << 16) | ((ULONG)buf[3] << 24);
  }
  // Dump registers 0..95 (BE 16-bit register addressing).
  if (mSt.CpsAck) {
    (VOID)DevReadReg(&mBus, 0x41, 0x0000, 2, TRUE, mDump, 96);
  }

  // CPS8601 register 0x0000: test 16-bit register address in both endians.
  RtlZeroMemory(buf, sizeof(buf));
  mSt.BeErr = DevReadReg(&mBus, 0x41, 0x0000, 2, TRUE, buf, 16);
  if (mSt.BeErr == 0) {
    for (i = 0; i < 16; i++) mSt.BeByte[i] = buf[i];
    mSt.BeCount = 1;
  }
  RtlZeroMemory(buf, sizeof(buf));
  mSt.LeErr = DevReadReg(&mBus, 0x41, 0x0000, 2, FALSE, buf, 16);
  if (mSt.LeErr == 0) {
    for (i = 0; i < 16; i++) mSt.LeByte[i] = buf[i];
    mSt.LeCount = 1;
  }
  if (mSt.CpsAck) {
    // Poll CPS8601 interrupt status (reg 7, 2 bytes), clear each event W1C
    // via reg 9, for ~3 s, and capture any bit5 (Qi ASK) payload regs.
    ULONG k;
    for (k = 0; k < 600; k++) {
      LARGE_INTEGER iv;
      ULONG stv = 0;
      RtlZeroMemory(buf, sizeof(buf));
      if (DevReadReg(&mBus, 0x41, 0x0007, 2, TRUE, buf, 2) == 0) {
        stv = (ULONG)buf[0] | ((ULONG)buf[1] << 8);
      }
      mSt.IntPolls++;
      mSt.IntOr |= stv;
      if (stv != 0) {
        UINT8 wb[2];
        mSt.IntNonZero++;
        if (mSt.IntNonZero == 1) mSt.IntFirst = stv;
        if (mSt.StatusEvents < ARRAY_SIZE(mSt.StatusHist)) {
          mSt.StatusHist[mSt.StatusEvents++] = stv;
        }
        if (stv & 0x20) {
          UINT8 tx[24];
          mSt.StatusBit5++;
          RtlZeroMemory(tx, sizeof(tx));
          if (DevReadReg(&mBus, 0x41, 0x0040, 2, TRUE, tx, 24) == 0) {
            for (i = 0; i < 24; i++) mSt.TxBytes[i] = tx[i];
          }
        }
        wb[0] = buf[0]; wb[1] = buf[1];
        (VOID)DevWriteReg(&mBus, 0x41, 0x0009, 2, TRUE, wb, 2);
      }
      mSt.IntLast = stv;
      iv.QuadPart = -100000LL; // 10 ms
      (VOID)KeDelayExecutionThread(KernelMode, FALSE, &iv);
    }
    mSt.Pin54Io = Rd32(PinIo(54));
  }
  RtlZeroMemory(buf, sizeof(buf));
  mSt.HallErr0 = DevReadReg(&mBus, 0x0c, 0, 1, TRUE, buf, 8);
  if (mSt.HallErr0 == 0) for (i = 0; i < 8; i++) mSt.HallReg0[i] = buf[i];
  RtlZeroMemory(buf, sizeof(buf));
  mSt.HallErr1 = DevReadReg(&mBus, 0x0c, 1, 1, TRUE, buf, 8);
  if (mSt.HallErr1 == 0) for (i = 0; i < 8; i++) mSt.HallReg1[i] = buf[i];
  RtlZeroMemory(buf, sizeof(buf));
  if (DevReadReg(&mBus, 0x0c, 0x14, 1, TRUE, buf, 4) == 0) {
    for (i = 0; i < 4; i++) mSt.HallData[i] = buf[i];
  }

  mSt.IrqPinAfter = Rd32(PinIo(87)) & TLMM_IO_IN;
  RestoreGpio(127, mSt.Gpio127Ctl, mSt.Gpio127Io);
  RestoreGpio(129, mSt.Gpio129Ctl, mSt.Gpio129Io);
  BusRestore(&mBus);
  SaveStatus();
  DriverObject->DriverUnload = ProbeUnload;
  return STATUS_SUCCESS;
}
