// SPDX-License-Identifier: GPL-2.0
// mojito_pen_ctl.sys - experimental CPS8601 wireless-charger control for the
// mojito stylus.  Enables the charger (GPIO127 boost / GPIO129 en), polls its
// interrupt status over bit-banged i2c11, replies to the pen's Qi ASK packet
// (interrupt bit5) with the Lenovo pairing FSK packet (Qi command 401:
// 20 04 01 01), and logs the transaction in the registry.  Restores all GPIOs
// and the charger power state when stopped or after the 60 s test window.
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

#define CPS_ADDR            0x41
#define CPS_INT_L           0x0007
#define CPS_INT_H           0x0008
#define CPS_INT_CLR_L       0x0009
#define CPS_INT_CLR_H       0x000A
#define CPS_FSK_CMD_L       0x000B
#define CPS_FSK_CMD_H       0x000C
#define CPS_FSK_DATA        0x0049

typedef struct _PROBE_BUS {
  UINT32 SdaPin;
  UINT32 SclPin;
  UINT32 OrigSdaCtl;
  UINT32 OrigSclCtl;
  UINT32 SdaRelCtl;
  UINT32 SclRelCtl;
  UINT32 SdaDrvCtl;
  UINT32 SclDrvCtl;
} PROBE_BUS;

typedef struct _CTL_STATUS {
  ULONG Version;
  ULONG Phase;              // 1 = running, 2 = finished
  ULONG CpsAckPre;
  ULONG CpsAck;
  ULONG Ver;
  ULONG Pin54Ctl;
  ULONG Pin54Before;
  ULONG Pin54After;
  ULONG Gpio127CtlOrig, Gpio127IoOrig;
  ULONG Gpio129CtlOrig, Gpio129IoOrig;
  ULONG Gpio127CtlAfter, Gpio127IoAfter;
  ULONG Gpio129CtlAfter, Gpio129IoAfter;
  ULONG ActiveMs;
  ULONG Polls;
  ULONG StatusEvents;
  ULONG Bit5Events;
  ULONG ErrorEvents;
  ULONG Retries;
  ULONG FskSent;
  ULONG FskErr;
  ULONG FskWriteUs;
  ULONG LastFskMs;
  ULONG FskCmdAfter;
  ULONG FskCmdLater;
  ULONG FskCmd100;
  ULONG FskCmd500;
  ULONG FskCmd1000;
  ULONG FskCmdEnd;
  ULONG ShadowA8;
  ULONG ShadowAA;
  ULONG CmdClearMs;
  ULONG LastEventMs;
  ULONG FskDataAfter[4];
  ULONG PktEvents;
  ULONG PktHead[64];
  ULONG PktByte1[64];
  ULONG FskTriggerStatus;
  ULONG ErrorSeen;
  ULONG I2cErrors;
  ULONG LastStatus;
  ULONG ChipReg185;
  ULONG ChipReg184;
  ULONG ChipReg14;
  ULONG StatusHist[64];
  ULONG EventMs[64];
  ULONG FirstBit5Ms;
  UINT8 TxRaw[24];
} CTL_STATUS;

static volatile UINT8 *mTlmm;
static PROBE_BUS mBus = { 12, 13, 0, 0 };
static CTL_STATUS mSt;
static volatile LONG mStop;
static PVOID mThreadObj;

static inline volatile UINT32 *PinCtl(UINT32 pin) {
  return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U);
}
static inline volatile UINT32 *PinIo(UINT32 pin) {
  return (volatile UINT32 *)(mTlmm + (SIZE_T)pin * 0x1000U + 4U);
}
static inline UINT32 Rd32(volatile UINT32 *p) { return READ_REGISTER_ULONG((PULONG)p); }
static inline void Wr32(volatile UINT32 *p, UINT32 v) { WRITE_REGISTER_ULONG((PULONG)p, v); }
static void I2cDelay(VOID) { KeMemoryBarrier(); }

static VOID BusInit(PROBE_BUS *b) {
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
static VOID BusRestore(PROBE_BUS *b) {
  Wr32(PinIo(b->SdaPin), 0);
  Wr32(PinIo(b->SclPin), 0);
  if (b->OrigSdaCtl) Wr32(PinCtl(b->SdaPin), b->OrigSdaCtl);
  if (b->OrigSclCtl) Wr32(PinCtl(b->SclPin), b->OrigSclCtl);
}
static VOID SdaLow(PROBE_BUS *b) {
  Wr32(PinCtl(b->SdaPin), b->SdaDrvCtl);
}
static VOID SdaRel(PROBE_BUS *b) {
  Wr32(PinCtl(b->SdaPin), b->SdaRelCtl);
}
static VOID SclLow(PROBE_BUS *b) {
  Wr32(PinCtl(b->SclPin), b->SclDrvCtl);
}
static VOID SclRel(PROBE_BUS *b) {
  Wr32(PinCtl(b->SclPin), b->SclRelCtl);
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
      I2cStop(b); return 2;
    }
  }
  I2cStart(b);
  if (!I2cWriteByte(b, (UINT8)((addr7 << 1) | 1U))) {
    I2cStop(b); return 3;
  }
  for (i = 0; i < len; i++) out[i] = I2cReadByte(b, i + 1U < len);
  I2cStop(b);
  return 0;
}
static ULONG DevWriteReg(PROBE_BUS *b, UINT8 addr7, UINT32 reg, UINT32 regBytes,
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

static UINT8 CpsReadByte(UINT16 reg, BOOLEAN *ok) {
  UINT8 v = 0;
  ULONG e = DevReadReg(&mBus, CPS_ADDR, reg, 2, TRUE, &v, 1);
  if (e != 0) mSt.I2cErrors++;
  if (ok) *ok = (e == 0);
  return v;
}
static ULONG CpsWriteByte(UINT16 reg, UINT8 val) {
  ULONG e = DevWriteReg(&mBus, CPS_ADDR, reg, 2, TRUE, &val, 1);
  if (e != 0) mSt.I2cErrors++;
  return e;
}
static ULONG CpsReadWord(UINT16 reg, BOOLEAN *ok) {
  BOOLEAN a = FALSE, b = FALSE;
  UINT8 lo = CpsReadByte(reg, &a);
  UINT8 hi = CpsReadByte((UINT16)(reg + 1), &b);
  if (ok) *ok = (a && b);
  return (ULONG)lo | ((ULONG)hi << 8);
}
static ULONG CpsSendFsk401(VOID) {
  static const UINT8 pkt[4] = { 0x20, 0x04, 0x01, 0x01 };
  ULONG e = 0;
  SIZE_T i;
  for (i = 0; i < 4; i++) e = CpsWriteByte((UINT16)(CPS_FSK_DATA + i), pkt[i]) | e;
  e = CpsWriteByte(CPS_FSK_CMD_L, 0x10) | e;
  e = CpsWriteByte(CPS_FSK_CMD_H, 0x00) | e;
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
static VOID SleepMs(ULONG ms) {
  LARGE_INTEGER iv;
  iv.QuadPart = -((LONGLONG)ms * 10000LL);
  (VOID)KeDelayExecutionThread(KernelMode, FALSE, &iv);
}

static ULONG ReadIntStatus(VOID) {
  UINT8 buf[2] = { 0, 0 };
  ULONG e = DevReadReg(&mBus, CPS_ADDR, CPS_INT_L, 2, TRUE, buf, 2);
  if (e != 0) { mSt.I2cErrors++; return 0xFFFFFFFFUL; }
  return (ULONG)buf[0] | ((ULONG)buf[1] << 8);
}
static VOID ClearInt(ULONG st) {
  (VOID)CpsWriteByte(CPS_INT_CLR_L, (UINT8)(st & 0xFFU));
  (VOID)CpsWriteByte(CPS_INT_CLR_H, (UINT8)((st >> 8) & 0xFFU));
}

static VOID SaveStatus(VOID) {
  UNICODE_STRING keyName;
  OBJECT_ATTRIBUTES oa;
  HANDLE h = NULL;
  ULONG disp = 0;
  SIZE_T i;
  RtlInitUnicodeString(&keyName, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\mojito_pen_ctl2\\Status");
  InitializeObjectAttributes(&oa, &keyName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  if (!NT_SUCCESS(ZwCreateKey(&h, KEY_ALL_ACCESS, &oa, 0, NULL, REG_OPTION_NON_VOLATILE, &disp))) return;
  {
    struct { CONST WCHAR *Name; const ULONG *Val; } dwords[] = {
      { L"Version", &mSt.Version },
      { L"Phase", &mSt.Phase },
      { L"CpsAckPre", &mSt.CpsAckPre },
      { L"CpsAck", &mSt.CpsAck },
      { L"Ver", &mSt.Ver },
      { L"Pin54Ctl", &mSt.Pin54Ctl },
      { L"Pin54Before", &mSt.Pin54Before },
      { L"Pin54After", &mSt.Pin54After },
      { L"Gpio127CtlOrig", &mSt.Gpio127CtlOrig },
      { L"Gpio127IoOrig", &mSt.Gpio127IoOrig },
      { L"Gpio129CtlOrig", &mSt.Gpio129CtlOrig },
      { L"Gpio129IoOrig", &mSt.Gpio129IoOrig },
      { L"Gpio127CtlAfter", &mSt.Gpio127CtlAfter },
      { L"Gpio127IoAfter", &mSt.Gpio127IoAfter },
      { L"Gpio129CtlAfter", &mSt.Gpio129CtlAfter },
      { L"Gpio129IoAfter", &mSt.Gpio129IoAfter },
      { L"ActiveMs", &mSt.ActiveMs },
      { L"Polls", &mSt.Polls },
      { L"StatusEvents", &mSt.StatusEvents },
      { L"Bit5Events", &mSt.Bit5Events },
      { L"ErrorEvents", &mSt.ErrorEvents },
      { L"Retries", &mSt.Retries },
      { L"FskSent", &mSt.FskSent },
      { L"FirstBit5Ms", &mSt.FirstBit5Ms },
      { L"FskErr", &mSt.FskErr },
      { L"FskWriteUs", &mSt.FskWriteUs },
      { L"LastFskMs", &mSt.LastFskMs },
      { L"FskCmdAfter", &mSt.FskCmdAfter },
      { L"FskCmdLater", &mSt.FskCmdLater },
      { L"FskCmd100", &mSt.FskCmd100 },
      { L"FskCmd500", &mSt.FskCmd500 },
      { L"FskCmd1000", &mSt.FskCmd1000 },
      { L"FskCmdEnd", &mSt.FskCmdEnd },
      { L"ShadowA8", &mSt.ShadowA8 },
      { L"ShadowAA", &mSt.ShadowAA },
      { L"CmdClearMs", &mSt.CmdClearMs },
      { L"LastEventMs", &mSt.LastEventMs },
      { L"FskTriggerStatus", &mSt.FskTriggerStatus },
      { L"ErrorSeen", &mSt.ErrorSeen },
      { L"I2cErrors", &mSt.I2cErrors },
      { L"LastStatus", &mSt.LastStatus },
      { L"ChipReg185", &mSt.ChipReg185 },
      { L"ChipReg184", &mSt.ChipReg184 },
      { L"ChipReg14", &mSt.ChipReg14 },
    };
    struct { CONST WCHAR *Name; const UINT8 *Val; ULONG Len; } bins[] = {
      { L"StatusHist", (const UINT8 *)mSt.StatusHist, (ULONG)sizeof(mSt.StatusHist) },
      { L"EventMs", (const UINT8 *)mSt.EventMs, (ULONG)sizeof(mSt.EventMs) },
      { L"FskDataAfter", (const UINT8 *)mSt.FskDataAfter, (ULONG)sizeof(mSt.FskDataAfter) },
      { L"PktEvents", &mSt.PktEvents },
      { L"PktHead", (const UINT8 *)mSt.PktHead, (ULONG)sizeof(mSt.PktHead) },
      { L"PktByte1", (const UINT8 *)mSt.PktByte1, (ULONG)sizeof(mSt.PktByte1) },
      { L"TxRaw", mSt.TxRaw, (ULONG)sizeof(mSt.TxRaw) },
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

static VOID Worker(PVOID Ctx) {
  LARGE_INTEGER startTime, nowTime;
  ULONG lastSave = 0;
  ULONG lastErrorRetry = 0;
  BOOLEAN f100 = FALSE, f500 = FALSE, f1000 = FALSE;
  BOOLEAN cmdDone = FALSE;
  ULONG lastCmdPoll = 0;
  ULONG lastPeriodicFsk = 0;
  (VOID)Ctx;
  mSt.Phase = 1;
  mSt.Gpio127CtlOrig = Rd32(PinCtl(127));
  mSt.Gpio127IoOrig = Rd32(PinIo(127));
  mSt.Gpio129CtlOrig = Rd32(PinCtl(129));
  mSt.Gpio129IoOrig = Rd32(PinIo(129));
  BusInit(&mBus);
  mSt.CpsAckPre = AddrAck(&mBus, CPS_ADDR) ? 1 : 0;
  SetGpioHigh(127);
  SetGpioHigh(129);
  SleepMs(200);
  mSt.Gpio127CtlAfter = Rd32(PinCtl(127));
  mSt.Gpio127IoAfter = Rd32(PinIo(127));
  mSt.Gpio129CtlAfter = Rd32(PinCtl(129));
  mSt.Gpio129IoAfter = Rd32(PinIo(129));
  mSt.Pin54Ctl = Rd32(PinCtl(54));
  mSt.Pin54Before = Rd32(PinIo(54)) & TLMM_IO_IN;
  mSt.CpsAck = AddrAck(&mBus, CPS_ADDR) ? 1 : 0;
  if (mSt.CpsAck) {
    BOOLEAN ok = FALSE;
    ULONG ver = CpsReadWord(0x0002, &ok);
    if (ok) mSt.Ver = ver;
    { BOOLEAN o2 = FALSE; mSt.ChipReg185 = CpsReadByte(0x0185, &o2); o2 = FALSE; mSt.ChipReg184 = CpsReadByte(0x0184, &o2); o2 = FALSE; mSt.ChipReg14 = CpsReadByte(0x0014, &o2); }
  }
  SaveStatus();
  KeQuerySystemTimePrecise(&startTime);
  if (mSt.CpsAck) {
    (VOID)ExSetTimerResolution(10000, TRUE);
    while (!mStop) {
      ULONG elapsed;
      ULONG st;
      KeQuerySystemTimePrecise(&nowTime);
      elapsed = (ULONG)((nowTime.QuadPart - startTime.QuadPart) / 10000LL);
      mSt.ActiveMs = elapsed;
      if (elapsed >= 8000) break;
      st = ReadIntStatus();
      mSt.Polls++;
      if (st != 0xFFFFFFFFUL) {
        mSt.LastStatus = st;
        if (st != 0) {
          ULONG idx = mSt.StatusEvents;
          if (idx < ARRAY_SIZE(mSt.StatusHist)) {
            mSt.StatusHist[idx] = st;
            mSt.EventMs[idx] = elapsed;
          }
          mSt.StatusEvents++;
          mSt.LastEventMs = elapsed;
          ClearInt(st);
          if (st & 0x20U) {
            ULONG prevBit5 = mSt.LastFskMs;
            mSt.Bit5Events++;
            if (mSt.FirstBit5Ms == 0) mSt.FirstBit5Ms = elapsed ? elapsed : 1;
            if (0) {
              LARGE_INTEGER t0, t1;
              ULONG e;
              KeQuerySystemTimePrecise(&t0);
              e = CpsSendFsk401();
              KeQuerySystemTimePrecise(&t1);
              mSt.FskWriteUs = (ULONG)((t1.QuadPart - t0.QuadPart) / 10LL);
              if (e == 0) {
                if (mSt.FskSent == 0) {
                  BOOLEAN rok = FALSE;
                  mSt.FskTriggerStatus = st;
                  mSt.FskCmdAfter = CpsReadWord(0x000B, &rok);
                  KeStallExecutionProcessor(20000);
                  mSt.FskCmdLater = CpsReadWord(0x000B, &rok);
                  mSt.FskCmdLater = mSt.FskCmdLater;
                }
                mSt.LastFskMs = elapsed;
                mSt.FskSent++;
              } else {
                mSt.FskErr = e;
              }
              mSt.LastFskMs = elapsed;
            }
            {
              UINT8 pkt[9];
              RtlZeroMemory(pkt, sizeof(pkt));
              if (DevReadReg(&mBus, CPS_ADDR, 0x0040, 2, TRUE, pkt, 9) == 0) {
                ULONG pi = mSt.PktEvents;
                if (pi < ARRAY_SIZE(mSt.PktHead)) {
                  mSt.PktHead[pi] = pkt[0];
                  mSt.PktByte1[pi] = pkt[1];
                }
                mSt.PktEvents++;
                if (pkt[0] == 0x84) {
                  SIZE_T qi;
                  for (qi = 0; qi < 9; qi++) mSt.TxRaw[qi] = pkt[qi];
                }
              }
            }
          }
          if (st & 0x1E00U) {
            mSt.ErrorEvents++;
            mSt.ErrorSeen = st;
            if (elapsed - lastErrorRetry >= 1500) {
              lastErrorRetry = elapsed;
              mSt.Retries++;
              SetGpioLow(127); SetGpioLow(129);
              SleepMs(100);
              SetGpioHigh(127); SetGpioHigh(129);
              SleepMs(200);
            }
          }
          SaveStatus();
        }
      }
      if (mSt.FskSent == 0 && elapsed >= 2000) {
        ULONG e;
        lastPeriodicFsk = elapsed;
        e = CpsSendFsk401();
        if (e == 0) {
          mSt.FskSent++;
          mSt.LastFskMs = elapsed;
          if (mSt.FskSent == 1) mSt.FskTriggerStatus = 0x20;
        } else {
          mSt.FskErr = e;
        }
      }
      if (mSt.FskSent != 0 && !cmdDone && elapsed - lastCmdPoll >= 100) {
        BOOLEAN rok = FALSE;
        ULONG cv;
        lastCmdPoll = elapsed;
        cv = CpsReadWord(0x000B, &rok);
        if (rok && (cv & 0x0010U) == 0) {
          UINT8 db[4] = { 0, 0, 0, 0 };
          cmdDone = TRUE;
          mSt.CmdClearMs = elapsed ? elapsed : 1;
          (VOID)DevReadReg(&mBus, CPS_ADDR, CPS_FSK_DATA, 2, TRUE, db, 4);
          mSt.FskDataAfter[0] = db[0];
          mSt.FskDataAfter[1] = db[1];
          mSt.FskDataAfter[2] = db[2];
          mSt.FskDataAfter[3] = db[3];
        }
      }
      if (mSt.FskSent != 0) {
        ULONG since = elapsed - mSt.LastFskMs;
        BOOLEAN rok = FALSE;
        if (!f100 && since >= 100) { f100 = TRUE; mSt.FskCmd100 = CpsReadWord(0x000B, &rok); }
        if (!f500 && since >= 500) { f500 = TRUE; mSt.FskCmd500 = CpsReadWord(0x000B, &rok); }
        if (!f1000 && since >= 1000) { f1000 = TRUE; mSt.FskCmd1000 = CpsReadWord(0x000B, &rok); }
      }
      if (elapsed - lastSave >= 1000) {
        lastSave = elapsed;
        SaveStatus();
      }
      {
        LARGE_INTEGER iv;
        iv.QuadPart = -10000LL;
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &iv);
      }
    }
    (VOID)ExSetTimerResolution(10000, FALSE);
  }
  { BOOLEAN ok = FALSE; mSt.FskCmdEnd = CpsReadWord(0x000B, &ok); mSt.ShadowA8 = CpsReadWord(0x00A8, &ok); mSt.ShadowAA = CpsReadByte(0x00AA, &ok); }
  mSt.ActiveMs = (ULONG)((nowTime.QuadPart - startTime.QuadPart) / 10000LL);
  mSt.Pin54After = Rd32(PinIo(54)) & TLMM_IO_IN;
  RestoreGpio(127, mSt.Gpio127CtlOrig, mSt.Gpio127IoOrig);
  RestoreGpio(129, mSt.Gpio129CtlOrig, mSt.Gpio129IoOrig);
  BusRestore(&mBus);
  mSt.Phase = 2;
  SaveStatus();
  PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID CtlUnload(PDRIVER_OBJECT DriverObject) {
  (VOID)DriverObject;
  mStop = 1;
  if (mThreadObj != NULL) {
    KeWaitForSingleObject(mThreadObj, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(mThreadObj);
    mThreadObj = NULL;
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
  mSt.Version = 2;
  pa.QuadPart = MOJITO_TLMM_BASE;
  mTlmm = (volatile UINT8 *)MmMapIoSpaceEx(pa, MOJITO_TLMM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
  if (mTlmm == NULL) return STATUS_INSUFFICIENT_RESOURCES;
  DriverObject->DriverUnload = CtlUnload;
  st = PsCreateSystemThread(&hThread, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
  if (!NT_SUCCESS(st)) {
    MmUnmapIoSpace((PVOID)mTlmm, MOJITO_TLMM_SIZE);
    mTlmm = NULL;
    return st;
  }
  (VOID)ObReferenceObjectByHandle(hThread, THREAD_ALL_ACCESS, *PsThreadType, KernelMode,
                                  &mThreadObj, NULL);
  ZwClose(hThread);
  return STATUS_SUCCESS;
}
