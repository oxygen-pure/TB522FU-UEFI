// SPDX-License-Identifier: BSD-2-Clause-Patent
// mojito NT36536 touch bring-up, split into selectable stages.
//
//   oem touchprobe 0  parse the FDT only (no MMIO)
//   oem touchprobe 1  QUPv3_1 clocks via EFI_CLOCK_PROTOCOL
//   oem touchprobe 2  read the SPI/reset/IRQ pin registers
//   oem touchprobe 3  mux the SPI pins and pulse reset
//   oem touchprobe 4  clocks + read SE4 version/interface registers
//   oem touchprobe 5  clocks + read four GPI registers
//   oem touchprobe 6  open/close the GPI SMMU domain only
//   oem touchprobe 7  clocks + full GENI SPI/GPI open and close
//   oem touchprobe 8  clocks + pins + open + Novatek chip-ID read
//   oem touchprobe 9  mux the SPI pins and pulse the reset GPIO
//
// Every stage is safe to run from the boot menu; PianoTouchStart itself never
// touches hardware, so a stage that faults cannot break the normal boot.
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DebugLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BaseLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>
#include <Library/FdtLib.h>

#include <Protocol/EFIClock.h>
#include <Protocol/AbsolutePointer.h>
#include <Protocol/DevicePath.h>
#include "PianoGeniSpiGpi.h"
#include "PianoOwnedSmmu.h"
#include "PianoTouchService.h"
#include "PianoTouchNvt.h"
#include "MojitoTouchFirmware.h"
#include "MojitoTouchProbe.h"

#define MOJITO_TLMM        0xF100000U
#define MOJITO_CTL(G)      (MOJITO_TLMM + (G) * 0x1000U)
#define MOJITO_IO(G)       (MOJITO_CTL(G) + 4U)
#define MOJITO_CTL_FIELDS  0x3FFU
#define MOJITO_PIN_COUNT   6U
#define MOJITO_PIN_SPI0    48U
#define MOJITO_PIN_SPI1    49U
#define MOJITO_PIN_SPI2    50U
#define MOJITO_PIN_SPI3    51U
#define MOJITO_PIN_RESET   161U
#define MOJITO_PIN_IRQ     162U
#define MOJITO_SE_PATH     "/soc/qcom,qupv3_1_geni_se@ac0000/spi@a90000"
#define MOJITO_TOUCH_PATH  MOJITO_SE_PATH "/novatek@0"
#define MOJITO_SPI_HZ      19200000U
#define MOJITO_SCREEN_W    3840U
#define MOJITO_SCREEN_H    2560U
#define MOJITO_RAW_X_MAX   2560U
#define MOJITO_RAW_Y_MAX   3840U
#define MOJITO_TRIM_ADDR   0x1FB104U
#define MOJITO_SWRST_ADDR  0x1FB43EU
#define MOJITO_ENG_RST     0x7FFF80U

STATIC CONST UINT32 mPins[MOJITO_PIN_COUNT] = {
  MOJITO_PIN_SPI0, MOJITO_PIN_SPI1, MOJITO_PIN_SPI2,
  MOJITO_PIN_SPI3, MOJITO_PIN_RESET, MOJITO_PIN_IRQ
};

STATIC PIANO_SPI_GPI mSpi;
STATIC PIANO_OWNED_SMMU mSmmu;
STATIC UINT8 mTx[2048];
STATIC UINT8 mRx[2048];
STATIC UINT32 mSeHz;
STATIC CONST VOID *mFdt;

STATIC CONST UINT8 mNt36536Ids[2][6] = {
  { 0x14, 0xFF, 0xFF, 0x23, 0x65, 0x03 },
  { 0x15, 0x0E, 0xFF, 0x23, 0x65, 0x03 },
};
STATIC CONST UINT8 mNt36536Masks[2][6] = {
  { 1, 0, 0, 1, 1, 1 },
  { 1, 1, 0, 1, 1, 1 },
};

STATIC VOID TickDisplay(UINT32 Step);

STATIC EFI_STATUS SpiXfer(CONST UINT8 *Tx, UINT8 *Rx, UINTN Bytes) {
  if (Bytes > sizeof(mTx)) {
    return EFI_BAD_BUFFER_SIZE;
  }
  return PianoGeniSpiGpiTransfer(&mSpi, Tx, Rx, Bytes, 20000);
}

// Novatek commands keep bit 7 clear for reads and set for writes; the helper
// here always emits a write, so OR the bit the vendor driver adds in
// CTP_SPI_WRITE(). Firmware blocks and CRC banks are up to 1 KiB + 1 byte, so
// the staging buffer must hold whole partitions, not just address writes.
STATIC UINT8 mWr[2048];
STATIC EFI_STATUS NvtWrite(CONST UINT8 *Buf, UINTN Len) {
  if (Len == 0 || Len > sizeof(mWr)) {
    return EFI_INVALID_PARAMETER;
  }
  CopyMem(mWr, Buf, Len);
  mWr[0] |= 0x80;
  return SpiXfer(mWr, mRx, Len);
}

STATIC EFI_STATUS NvtSetPage(UINT32 Addr) {
  UINT8 B[3] = { 0xFF, (UINT8)(Addr >> 15), (UINT8)(Addr >> 7) };
  return NvtWrite(B, 3);
}

STATIC EFI_STATUS NvtWriteAddr(UINT32 Addr, UINT8 Data) {
  UINT8 B[2] = { (UINT8)(Addr & 0x7F), Data };
  EFI_STATUS S = NvtSetPage(Addr);
  if (EFI_ERROR(S)) {
    return S;
  }
  return NvtWrite(B, 2);
}

STATIC EFI_STATUS NvtReadAddr(UINT32 Addr, UINT8 *Out, UINTN Bytes) {
  EFI_STATUS S;
  if (Out == NULL || Bytes == 0 || Bytes + 2 > sizeof(mTx)) {
    return EFI_INVALID_PARAMETER;
  }
  S = NvtSetPage(Addr);
  if (EFI_ERROR(S)) {
    return S;
  }
  ZeroMem(mTx, Bytes + 2);
  mTx[0] = (UINT8)(Addr & 0x7F);
  S = SpiXfer(mTx, mRx, Bytes + 2);
  if (!EFI_ERROR(S)) {
    CopyMem(Out, mRx + 2, Bytes);
  }
  return S;
}

// CTL fields: pull [1:0] (0 none, 1 down, 3 up), function [5:2], drive
// [8:6], output enable bit 9.
STATIC VOID SetPinMux(UINT32 Pin, UINT32 Function, UINT32 DriveMa, UINT32 Pull) {
  UINT32 Ctl = MmioRead32(MOJITO_CTL(Pin));
  UINT32 Value = (Ctl & ~MOJITO_CTL_FIELDS) | (Pull & 3U) |
                 ((Function & 0xFU) << 2) | ((DriveMa & 7U) << 6);
  MmioWrite32(MOJITO_CTL(Pin), Value);
  MemoryFence();
}

// Reset is an active-high GPIO output; the IO register drives bit 1, bit 0 is
// the input value.
STATIC VOID SetPinReset(VOID) {
  UINT32 Ctl = MmioRead32(MOJITO_CTL(MOJITO_PIN_RESET));
  MmioWrite32(MOJITO_CTL(MOJITO_PIN_RESET), (Ctl & ~MOJITO_CTL_FIELDS) | BIT9);
  MmioWrite32(MOJITO_IO(MOJITO_PIN_RESET), BIT1);
  MemoryFence();
  gBS->Stall(10000);
  MmioWrite32(MOJITO_IO(MOJITO_PIN_RESET), 0U);
  MemoryFence();
  gBS->Stall(60000);
}

// IRQ line: GPIO input, pull-up, function 0 (TCS panel IRQ is active high).
STATIC VOID ConfigureIrqPin(VOID) {
  UINT32 Ctl = MmioRead32(MOJITO_CTL(MOJITO_PIN_IRQ));
  MmioWrite32(MOJITO_CTL(MOJITO_PIN_IRQ), (Ctl & ~MOJITO_CTL_FIELDS) | 3U);
  MemoryFence();
}

STATIC EFI_STATUS ClocksOn(MOJITO_TOUCH_PROBE_REPORT *R) {
  STATIC CONST CHAR8 *Names[] = {
    "gcc_qupv3_wrap_1_m_ahb_clk", "gcc_qupv3_wrap_1_s_ahb_clk",
    "gcc_qupv3_wrap1_core_2x_clk", "gcc_qupv3_wrap1_core_clk",
    "gcc_qupv3_wrap1_s4_clk"
  };
  UINTN Ids[ARRAY_SIZE(Names)];
  EFI_CLOCK_PROTOCOL *Clock = NULL;
  EFI_GUID Guid = EFI_CLOCK_PROTOCOL_GUID;

  R->ClockStatus = gBS->LocateProtocol(&Guid, NULL, (VOID **)&Clock);
  if (EFI_ERROR(R->ClockStatus) || Clock == NULL) {
    return EFI_UNSUPPORTED;
  }
  R->ClockVersion = Clock->Version;
  if (Clock->Version != 0x1000b || Clock->GetClockID == NULL ||
      Clock->EnableClock == NULL || Clock->IsClockEnabled == NULL ||
      Clock->IsClockOn == NULL || Clock->GetClockFreqHz == NULL ||
      Clock->SetClockFreqHz == NULL) {
    return EFI_UNSUPPORTED;
  }
  for (UINTN I = 0; I < ARRAY_SIZE(Names); ++I) {
    BOOLEAN Enabled = FALSE, On = FALSE;
    UINT32 Hz = 0;
    EFI_STATUS S = Clock->GetClockID(Clock, Names[I], &Ids[I]);
    if (!EFI_ERROR(S) && I == ARRAY_SIZE(Names) - 1) {
      S = Clock->IsClockEnabled(Clock, Ids[I], &Enabled);
      if (!EFI_ERROR(S) && !Enabled) {
        EFI_STATUS Rate = Clock->GetClockFreqHz(Clock, Ids[I], &Hz);
        if (Rate == EFI_NOT_STARTED) {
          Rate = Clock->SetClockFreqHz(Clock, Ids[I], MOJITO_SPI_HZ,
                                       EFI_CLOCK_FREQUENCY_HZ_EXACT, &Hz);
        }
        if (EFI_ERROR(Rate)) {
          S = Rate;
        }
      }
    }
    if (!EFI_ERROR(S)) {
      S = Clock->EnableClock(Clock, Ids[I]);
      if (!EFI_ERROR(S)) {
        R->ClockMask |= 1U << I;
      }
    }
    if (!EFI_ERROR(S)) {
      S = Clock->IsClockOn(Clock, Ids[I], &On);
      if (!EFI_ERROR(S) && !On) {
        S = EFI_NOT_READY;
      }
    }
    if (EFI_ERROR(S)) {
      R->ClockStatus = S;
      DEBUG((DEBUG_WARN, "MOJITO_TOUCH_CLOCK_FAIL name=%a status=%r\n", Names[I], S));
      return S;
    }
  }
  R->ClockStatus = Clock->GetClockFreqHz(Clock, Ids[ARRAY_SIZE(Names) - 1], &mSeHz);
  R->SeHz = mSeHz;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_CLOCK_OK version=%x mask=%x se_hz=%u\n",
         R->ClockVersion, R->ClockMask, mSeHz));
  return R->ClockStatus;
}

STATIC INTN MatchChip(CONST UINT8 Id[6]) {
  for (INTN Row = 0; Row < 2; ++Row) {
    UINTN I = 0;
    for (; I < 6; ++I) {
      if (mNt36536Masks[Row][I] && Id[I] != mNt36536Ids[Row][I]) {
        break;
      }
    }
    if (I == 6) {
      return Row;
    }
  }
  return -1;
}

STATIC EFI_STATUS PinsRead(MOJITO_TOUCH_PROBE_REPORT *R) {
  for (UINTN I = 0; I < MOJITO_PIN_COUNT; ++I) {
    R->PinCtl[I] = MmioRead32(MOJITO_CTL(mPins[I]));
    R->PinIo[I] = MmioRead32(MOJITO_IO(mPins[I]));
  }
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_PINS ctl=%08x %08x %08x %08x %08x %08x\n",
         R->PinCtl[0], R->PinCtl[1], R->PinCtl[2], R->PinCtl[3], R->PinCtl[4], R->PinCtl[5]));
  return EFI_SUCCESS;
}

STATIC EFI_STATUS PinsWrite(MOJITO_TOUCH_PROBE_REPORT *R, BOOLEAN PulseReset) {
  // Pulls follow the TB522FU touch pinctrl: data/clock down, CS up.
  SetPinMux(MOJITO_PIN_SPI0, 1, 2, 1);
  SetPinMux(MOJITO_PIN_SPI1, 1, 2, 1);
  SetPinMux(MOJITO_PIN_SPI2, 1, 6, 1);
  SetPinMux(MOJITO_PIN_SPI3, 1, 4, 3);
  if (PulseReset) {
    SetPinReset();
  }
  return PinsRead(R);
}

STATIC EFI_STATUS SeRead(MOJITO_TOUCH_PROBE_REPORT *R) {
  R->SeFw = MmioRead32(0xA90068U);
  R->SeIfd = MmioRead32(0xA90064U);
  R->SeActive = MmioRead32(0xA90040U);
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SE fw=%08x ifd=%08x active=%08x\n",
         R->SeFw, R->SeIfd, R->SeActive));
  return EFI_SUCCESS;
}

STATIC EFI_STATUS GpiRead(MOJITO_TOUCH_PROBE_REPORT *R) {
  STATIC CONST UINT32 Offsets[4] = { 0x0U, 0x1000U, 0x3088U, 0x3200U };
  for (UINTN I = 0; I < 4; ++I) {
    R->GpiRaw[I] = MmioRead32(0xA00000U + Offsets[I]);
  }
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_GPI raw=%08x %08x %08x %08x\n",
         R->GpiRaw[0], R->GpiRaw[1], R->GpiRaw[2], R->GpiRaw[3]));
  return EFI_SUCCESS;
}

STATIC EFI_STATUS SmmuProbe(MOJITO_TOUCH_PROBE_REPORT *R) {
  PIANO_DMA_DEVICE Device = {
    .Name = "gpi1", .StreamId = 0xB6, .AddressBits = 32,
    .CacheLine = 64, .ReserveAcrossExit = TRUE
  };
  EFI_STATUS S = PianoOwnedSmmuOpenGpi(mFdt, &mSmmu, &Device);
  R->SmmuStatus = S;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SMMU open=%r\n", S));
  if (!EFI_ERROR(S)) {
    EFI_STATUS C = PianoOwnedSmmuClose(&mSmmu);
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SMMU close=%r\n", C));
    if (EFI_ERROR(C) && !EFI_ERROR(R->SmmuStatus)) {
      R->SmmuStatus = C;
    }
  }
  return R->SmmuStatus;
}

STATIC EFI_STATUS SpiOpen(MOJITO_TOUCH_PROBE_REPORT *R) {
  // A previous failed Close keeps Started set; each stage starts fresh.
  ZeroMem(&mSpi, sizeof(mSpi));
  EFI_STATUS S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
  R->OpenStatus = S;
  R->OpenStage = mSpi.Stage;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_OPEN status=%r stage=%a\n",
         S, mSpi.Stage ? mSpi.Stage : "?"));
  if (!EFI_ERROR(S)) {
    EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
    if (EFI_ERROR(C)) {
      R->OpenStatus = C;
    }
  }
  return R->OpenStatus;
}

STATIC EFI_STATUS ChipIdRead(MOJITO_TOUCH_PROBE_REPORT *R) {
  ZeroMem(&mSpi, sizeof(mSpi));
  EFI_STATUS S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
  R->OpenStatus = S;
  R->OpenStage = mSpi.Stage;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_OPEN status=%r stage=%a\n",
         S, mSpi.Stage ? mSpi.Stage : "?"));
  if (EFI_ERROR(S)) {
    return S;
  }
  S = NvtWriteAddr(MOJITO_ENG_RST, 0x5A);
  gBS->Stall(10000);
  if (!EFI_ERROR(S)) {
    S = NvtWriteAddr(MOJITO_SWRST_ADDR, 0x69);
    gBS->Stall(5000);
  }
  if (!EFI_ERROR(S)) {
    S = NvtReadAddr(MOJITO_TRIM_ADDR, R->ChipId, sizeof(R->ChipId));
  }
  if (!EFI_ERROR(S)) {
    R->ChipMatch = (UINT32)MatchChip(R->ChipId);
  } else {
    R->ChipMatch = MAX_UINT32;
  }
  DEBUG((DEBUG_WARN,
    "MOJITO_TOUCH_PROBE_RESULT status=%r id=%02x %02x %02x %02x %02x %02x match=%u\n",
    S, R->ChipId[0], R->ChipId[1], R->ChipId[2], R->ChipId[3], R->ChipId[4],
    R->ChipId[5], R->ChipMatch));
  {
    EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
  }
  return S;
}


// ---- NT36536 firmware download (HW-CRC cascade) --------------------------

STATIC EFI_STATUS NvtWriteBlock(UINT32 Addr, CONST UINT8 *Data, UINTN Len) {
  EFI_STATUS S;
  if (Len == 0 || Len + 1 > sizeof(mTx)) {
    return EFI_INVALID_PARAMETER;
  }
  S = NvtSetPage(Addr);
  if (EFI_ERROR(S)) {
    return S;
  }
  mTx[0] = (UINT8)(Addr & 0x7F);
  CopyMem(mTx + 1, Data, Len);
  return NvtWrite(mTx, Len + 1);
}

STATIC EFI_STATUS WriteBank(UINT32 DesAddr, UINT32 Sram, UINT32 LenAddr,
                            UINT32 Size, UINT32 CrcAddr, UINT32 Crc) {
  UINT8 B[5];
  EFI_STATUS S = NvtSetPage(DesAddr);
  if (EFI_ERROR(S)) {
    return S;
  }
  B[0] = (UINT8)(DesAddr & 0x7F);
  B[1] = (UINT8)Sram;
  B[2] = (UINT8)(Sram >> 8);
  B[3] = (UINT8)(Sram >> 16);
  S = NvtWrite(B, 4);
  if (EFI_ERROR(S)) {
    return S;
  }
  B[0] = (UINT8)(LenAddr & 0x7F);
  B[1] = (UINT8)Size;
  B[2] = (UINT8)(Size >> 8);
  B[3] = (UINT8)(Size >> 16);
  S = NvtWrite(B, 4);
  if (EFI_ERROR(S)) {
    return S;
  }
  B[0] = (UINT8)(CrcAddr & 0x7F);
  B[1] = (UINT8)Crc;
  B[2] = (UINT8)(Crc >> 8);
  B[3] = (UINT8)(Crc >> 16);
  B[4] = (UINT8)(Crc >> 24);
  return NvtWrite(B, 5);
}

// One full HW-CRC download round, as nvt_download_firmware_hw_crc.
STATIC EFI_STATUS DownloadAttempt(MOJITO_TOUCH_PROBE_REPORT *R,
                                  CONST PIANO_NVT_IMAGE *Image,
                                  CONST PIANO_NVT_MAP *Map,
                                  BOOLEAN EngReset) {
  EFI_STATUS S = EFI_SUCCESS;
  if (EngReset) {
    // Generic vendor path: the engineering reset puts the MCU back into its
    // phase-I download entry. The panel-follower path assumes the panel did
    // this already, which is not true when UEFI inherits the display.
    S = NvtWriteAddr(MOJITO_ENG_RST, 0x5A);
    gBS->Stall(10000);
  }
  if (!EFI_ERROR(S)) {
    S = NvtWriteAddr(gPianoNvtHwRegs[0].SwrstSif, 0x69);
    gBS->Stall(5000);
  }
  if (!EFI_ERROR(S)) {
    S = WriteBank(Map->IlmDes, Image->Part[0].SramAddr, Map->IlmLength,
                  Image->Part[0].Size, Map->GIlmChecksum, Image->Part[0].Crc);
  }
  if (!EFI_ERROR(S)) {
    S = WriteBank(Map->DlmDes, Image->Part[1].SramAddr, Map->DlmLength,
                  Image->Part[1].Size, Map->GDlmChecksum, Image->Part[1].Crc);
  }
  if (!EFI_ERROR(S) && Image->Cascade2ndHeader) {
    S = NvtWriteAddr(Map->TxAutoCopyEn, 0x56);
    if (!EFI_ERROR(S)) {
      UINT8 Value = 0;
      EFI_STATUS Read = NvtReadAddr(Map->TxAutoCopyEn, &Value, 1);
      if (!EFI_ERROR(Read)) {
        R->AutoCopyStart = Value;
      } else {
        S = Read;
      }
    }
  }
  for (UINT32 P = 0; !EFI_ERROR(S) && P < Image->Count; ++P) {
    UINT32 Total = Image->Part[P].Size + 1;
    if (Image->Part[P].Size == 0) {
      continue;
    }
    for (UINT32 O = 0; !EFI_ERROR(S) && O < Total; O += 1024) {
      UINT32 Len = MIN(1024U, Total - O);
      S = NvtWriteBlock(Image->Part[P].SramAddr + O,
                        mMojitoTouchFirmware + Image->Part[P].BinAddr + O, Len);
    }
  }
  if (!EFI_ERROR(S) && Image->Cascade2ndHeader) {
    UINT8 Value = 0xFF;
    BOOLEAN Copied = FALSE;
    for (UINT32 I = 0; I < 200; ++I) {
      S = NvtReadAddr(Map->TxAutoCopyEn, &Value, 1);
      if (EFI_ERROR(S)) {
        break;
      }
      if (Value == 0) {
        Copied = TRUE;
        break;
      }
      gBS->Stall(1000);
    }
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_FW_AUTOCOPY status=%r value=%02x\n", S, Value));
    if (!Copied && !EFI_ERROR(S)) {
      S = EFI_TIMEOUT;
    }
  }
  if (!EFI_ERROR(S)) {
    // Match the vendor exactly: two-byte event writes. The extra bytes the
    // NT36532 port sent would clear unrelated event-map fields here.
    UINT8 Clear[2] = { 0x60, 0x00 };
    UINT8 Crc[2] = { 0x50, 0xAE };
    S = NvtSetPage(Map->EventBuf);
    if (!EFI_ERROR(S)) {
      S = NvtWrite(Clear, sizeof(Clear));
    }
    if (!EFI_ERROR(S)) {
      S = NvtWrite(Crc, sizeof(Crc));
    }
  }
  if (!EFI_ERROR(S)) {
    S = NvtWriteAddr(Map->BootRdy, 1);
    gBS->Stall(5000);
  }
  if (!EFI_ERROR(S)) {
    UINT8 State = 0;
    BOOLEAN Running = FALSE;
    for (UINT32 I = 0; I < 10; ++I) {
      gBS->Stall(10000);
      S = NvtReadAddr(Map->EventBuf + 0x60, &State, 1);
      if (EFI_ERROR(S)) {
        break;
      }
      if (State >= 0xA0 && State <= 0xAF) {
        Running = TRUE;
        break;
      }
    }
    R->ResetState = State;
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_FW_STATE state=%02x running=%u status=%r\n",
           State, Running, S));
    if (!Running && !EFI_ERROR(S)) {
      S = EFI_DEVICE_ERROR;
    }
  }
  return S;
}

// Vendor nvt_phase3_dummy_recover: stop a CRC auto reboot and return to phase II.
STATIC VOID Phase3Recover(VOID) {
  UINT8 Value = 0;
  for (UINT32 I = 0; I < 5; ++I) {
    NvtWriteAddr(gPianoNvtHwRegs[0].SwrstSif, 0xAA);
    NvtWriteAddr(gPianoNvtHwRegs[0].SwrstSif, 0xAA);
    gBS->Stall(1000);
    NvtWriteAddr(0x1FB535, 0xA5);
    if (!EFI_ERROR(NvtReadAddr(0x1FB535, &Value, 1)) && Value == 0xA5) {
      break;
    }
  }
  Value = 0;
  if (!EFI_ERROR(NvtReadAddr(0x3F035, &Value, 1)) && Value == 0xA5) {
    NvtWriteAddr(0x3F035, 0x00);
  }
}

STATIC EFI_STATUS DownloadFirmware(MOJITO_TOUCH_PROBE_REPORT *R) {
  PIANO_NVT_IMAGE Image;
  PIANO_NVT_MAP Map;
  EFI_STATUS S = PianoNvtParseImage(mMojitoTouchFirmware, mMojitoTouchFirmwareBytes, &Image);
  R->FwParseStatus = S;
  R->FwPartitions = Image.Count;
  R->FwCascade = Image.Cascade2ndHeader;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_FW_PARSE status=%r parts=%u cascade=%u ver=%02x\n",
         S, Image.Count, Image.Cascade2ndHeader, Image.FwVer));
  if (EFI_ERROR(S)) {
    R->FwStatus = S;
    return S;
  }
  PianoNvtMemoryMap(1, Image.Cascade2ndHeader, &Map);
  for (UINT32 Attempt = 0; Attempt < 3; ++Attempt) {
    BOOLEAN EngReset = Attempt != 1;
    R->DownloadAttempts = Attempt + 1;
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_FW_ATTEMPT index=%u eng_reset=%u\n",
           Attempt + 1, EngReset));
    S = DownloadAttempt(R, &Image, &Map, EngReset);
    if (!EFI_ERROR(S)) {
      break;
    }
    // Why did the round fail: phase III dummy byte plus BLD CRC verdict.
    {
      UINT8 Dummy[3] = { 0, 0, 0 };
      UINT8 CrcFlags[2] = { 0, 0 };
      UINT8 CrcErr = 0;
      if (!EFI_ERROR(SpiXfer(Dummy, mRx, sizeof(Dummy)))) {
        R->Phase3 = mRx[2] == 0xFC;
      }
      if (!EFI_ERROR(NvtReadAddr(0x1FB532, CrcFlags, sizeof(CrcFlags)))) {
        R->BldCrc = (UINT32)CrcFlags[0] | ((UINT32)CrcFlags[1] << 8);
      }
      if (!EFI_ERROR(NvtReadAddr(0x1FB535, &CrcErr, 1))) {
        R->CrcErr = CrcErr;
      }
      DEBUG((DEBUG_WARN,
        "MOJITO_TOUCH_FW_DIAG attempt=%u phase3=%u bld=%04x crcerr=%02x\n",
        Attempt + 1, R->Phase3, R->BldCrc, R->CrcErr));
    }
    Phase3Recover();
  }
  R->FwStatus = S;
  if (!EFI_ERROR(S)) {
    UINT8 Info[39];
    S = NvtReadAddr(Map.EventBuf + 0x78, Info, sizeof(Info));
    if (!EFI_ERROR(S)) {
      R->FwVer = Info[0];
      R->FwValid = (UINT8)(Info[0] + Info[1]) == 0xFF;
      R->FwX = Info[2];
      R->FwY = Info[3];
      DEBUG((DEBUG_WARN, "MOJITO_TOUCH_FW_INFO ver=%02x valid=%u x=%u y=%u fmt=%u\n",
             Info[0], R->FwValid, Info[2], Info[3], Info[13]));
    }
  }
  R->FwStatus = S;
  return S;
}

// ---- download register write/read-back probe -----------------------------

STATIC EFI_STATUS RegisterProbe(MOJITO_TOUCH_PROBE_REPORT *R) {
  UINT8 Value = 0;
  UINT8 Read = 0;
  EFI_STATUS S = NvtReadAddr(0x1FB12C, &Value, 1);
  if (!EFI_ERROR(S)) {
    R->CascReg = Value;
  }
  S = NvtWriteAddr(0x1FB535, 0xA5);
  if (!EFI_ERROR(S)) {
    S = NvtReadAddr(0x1FB535, &Read, 1);
  }
  R->RegWrite = Read;
  NvtWriteAddr(0x1FB535, 0x00);
  S = NvtWriteAddr(0x1FB50D, 1);
  if (!EFI_ERROR(S)) {
    S = NvtReadAddr(0x1FB50D, &Read, 1);
  }
  R->BootRdyReg = Read;
  {
    UINT8 Flags[2] = { 0, 0 };
    if (!EFI_ERROR(NvtReadAddr(0x1FB532, Flags, sizeof(Flags)))) {
      R->BldCrc = (UINT32)Flags[0] | ((UINT32)Flags[1] << 8);
    }
  }
  // A plain bank register that must hold a value: ILM_DES low byte.
  {
    UINT8 Back = 0;
    EFI_STATUS W = NvtWriteAddr(0x1FCC30, 0x5A);
    if (!EFI_ERROR(W)) {
      W = NvtReadAddr(0x1FCC30, &Back, 1);
    }
    R->DesBack = Back;
  }
  // Event-buffer SRAM must accept and return a byte; this is not a strobe.
  {
    UINT8 Before = 0;
    UINT8 Back = 0;
    EFI_STATUS W = NvtReadAddr(0x130960, &Before, 1);
    if (!EFI_ERROR(W)) {
      W = NvtWriteAddr(0x130960, 0x5A);
    }
    if (!EFI_ERROR(W)) {
      W = NvtReadAddr(0x130960, &Back, 1);
    }
    R->SramBefore = Before;
    R->SramBack = Back;
    NvtWriteAddr(0x130960, Before);
  }
  DEBUG((DEBUG_WARN,
         "MOJITO_TOUCH_REGPROBE casc=%02x write=%02x bootrdy=%02x bld=%04x des=%02x "
         "sram=%02x/%02x status=%r\n",
         R->CascReg, R->RegWrite, R->BootRdyReg, R->BldCrc, R->DesBack,
         R->SramBefore, R->SramBack, S));
  return S;
}

// ---- raw touch calibration -----------------------------------------------

STATIC EFI_STATUS RawTouchProbe(MOJITO_TOUCH_PROBE_REPORT *R) {
  BOOLEAN Own = FALSE;
  EFI_STATUS S = EFI_SUCCESS;
  if (!mSpi.Open) {
    S = PinsWrite(R, TRUE);
    if (!EFI_ERROR(S)) {
      ZeroMem(&mSpi, sizeof(mSpi));
      S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
    }
    if (!EFI_ERROR(S)) {
      S = DownloadFirmware(R);
    }
    if (EFI_ERROR(S)) {
      if (mSpi.Open) {
        (VOID)PianoGeniSpiGpiClose(&mSpi);
      }
      return S;
    }
    Own = TRUE;
  }
  for (UINT32 K = 0; K < 200 && !R->TouchSeen; ++K) {
    UINT8 Frame[121];
    UINT8 Sum = 0;
    TickDisplay(K);
    NvtSetPage(0x130900);
    ZeroMem(mTx, 122);
    if (EFI_ERROR(SpiXfer(mTx, mRx, 122))) {
      continue;
    }
    CopyMem(Frame, mRx + 2, sizeof(Frame));
    for (UINT32 I = 0; I < 64; ++I) {
      Sum = (UINT8)(Sum + Frame[I]);
    }
    if ((UINT8)(Sum + Frame[64]) != 0) {
      continue;
    }
    for (UINT32 I = 0; I < 10; ++I) {
      CONST UINT8 *Slot = &Frame[I * 6];
      UINT8 Id = (UINT8)(Slot[0] >> 3);
      UINT8 Act = (UINT8)(Slot[0] & 7U);
      if (Id == 0 || Id > 10 || (Act != 1 && Act != 2)) {
        continue;
      }
      UINT32 X = ((UINT32)Slot[1] << 8) | Slot[2];
      UINT32 Y = ((UINT32)Slot[3] << 8) | Slot[4];
      if (X >= MOJITO_RAW_X_MAX * 10U || Y >= MOJITO_RAW_Y_MAX * 10U) {
        continue;
      }
      R->RawX = X;
      R->RawY = Y;
      R->MapX = Y / 10U;
      R->MapY = (MOJITO_RAW_X_MAX - 1U) - (X / 10U);
      R->TouchSeen = 1;
      break;
    }
    gBS->Stall(15000);
  }
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_RAW seen=%u raw=%u,%u map=%u,%u status=%r\n",
         R->TouchSeen, R->RawX, R->RawY, R->MapX, R->MapY, S));
  if (Own) {
    EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
  }
  return S;
}

// ---- report location scan ------------------------------------------------

STATIC EFI_STATUS ScanReportPages(MOJITO_TOUCH_PROBE_REPORT *R) {
  STATIC CONST UINT32 Addrs[] = {
    0x130900, 0x130980, 0x130A00, 0x130A80, 0x130B00,
    0x12FF00, 0x131000, 0x100000, 0x110000, 0x000000
  };
  R->ScanBest = MAX_UINT32;
  for (UINT32 I = 0; I < ARRAY_SIZE(Addrs); ++I) {
    UINT8 Frame[121];
    UINT8 Sum = 0;
    UINT32 NonBlank = 0;
    EFI_STATUS S = NvtSetPage(Addrs[I]);
    if (EFI_ERROR(S)) {
      continue;
    }
    ZeroMem(mTx, 122);
    S = SpiXfer(mTx, mRx, 122);
    if (EFI_ERROR(S)) {
      continue;
    }
    CopyMem(Frame, mRx + 2, sizeof(Frame));
    for (UINT32 K = 0; K < 64; ++K) {
      Sum = (UINT8)(Sum + Frame[K]);
      if (Frame[K] != 0xFF && Frame[K] != 0x00) {
        ++NonBlank;
      }
    }
    BOOLEAN Good = (UINT8)(Sum + Frame[64]) == 0;
    DEBUG((DEBUG_WARN,
      "MOJITO_TOUCH_SCAN addr=%06x good=%u nonblank=%u head=%02x%02x%02x%02x "
      "csum=%02x\n", Addrs[I], Good, NonBlank, Frame[0], Frame[1], Frame[2],
      Frame[3], Frame[64]));
    if (Good && NonBlank && R->ScanBest == MAX_UINT32) {
      R->ScanBest = I;
      R->ScanNonBlank = NonBlank;
      R->ScanWord0 = (UINT32)Frame[0] | ((UINT32)Frame[1] << 8) |
                     ((UINT32)Frame[2] << 16) | ((UINT32)Frame[3] << 24);
    }
  }
  return EFI_SUCCESS;
}

// ---- display tick (TE refresh) -------------------------------------------

STATIC VOID TickDisplay(UINT32 Step) {
  // The touch engine only scans while the panel refreshes. Toggle a single
  // pixel in the bottom-right corner: enough to flush a frame, invisible.
  volatile UINT32 *Fb = (volatile UINT32 *)(UINTN)0xFC800000U;
  Fb[(UINTN)(MOJITO_SCREEN_H - 1) * MOJITO_SCREEN_W + (MOJITO_SCREEN_W - 1)] =
    (Step & 1) ? 0xFFFFFFFFU : 0x00000000U;
  MemoryFence();
}

// ---- raw report frames (no parsing yet) ----------------------------------

STATIC EFI_STATUS ReportFrames(MOJITO_TOUCH_PROBE_REPORT *R) {
  UINT8 State = 0;
  UINT8 Frame[121];
  EFI_STATUS S;
  ConfigureIrqPin();
  S = NvtReadAddr(0x130960, &State, 1);
  R->ResetState = State;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_REPORT_STATE state=%02x status=%r\n", State, S));
  if (EFI_ERROR(S)) {
    return S;
  }
  for (UINT32 K = 0; K < 50; ++K) {
    UINT8 Sum = 0;
    UINT32 Level = MmioRead32(MOJITO_IO(MOJITO_PIN_IRQ)) & 1U;
    if (K == 0) {
      R->IrqLevel = Level;
    }
    R->IrqHighCount += Level ? 1 : 0;
    ZeroMem(mTx, 122);
    S = SpiXfer(mTx, mRx, 122);
    if (EFI_ERROR(S)) {
      break;
    }
    CopyMem(Frame, mRx + 2, sizeof(Frame));
    for (UINT32 I = 0; I < 64; ++I) {
      Sum = (UINT8)(Sum + Frame[I]);
    }
    BOOLEAN Good = (UINT8)(Sum + Frame[64]) == 0;
    BOOLEAN Blank = TRUE;
    for (UINT32 I = 0; I < 64; ++I) {
      if (Frame[I] != 0xFF && Frame[I] != 0x00) {
        Blank = FALSE;
        break;
      }
    }
    if (!Blank) {
      ++R->FrameChanged;
    }
    if (K == 0 || !Blank) {
      R->FrameWord0 = (UINT32)Frame[0] | ((UINT32)Frame[1] << 8) |
                      ((UINT32)Frame[2] << 16) | ((UINT32)Frame[3] << 24);
      R->FrameWord1 = (UINT32)Frame[4] | ((UINT32)Frame[5] << 8) |
                      ((UINT32)Frame[6] << 16) | ((UINT32)Frame[7] << 24);
    }
    if (Good) {
      ++R->FrameValid;
    }
    ++R->FrameCount;
    if (K < 8 || !Blank) {
      DEBUG((DEBUG_WARN,
        "MOJITO_TOUCH_FRAME index=%u irq=%u status=%r good=%u sum=%02x csum=%02x "
        "head=%02x%02x%02x%02x%02x%02x%02x%02x slot0=%02x%02x%02x%02x%02x%02x\n",
        K, Level, S, Good, Sum, Frame[64], Frame[0], Frame[1], Frame[2], Frame[3],
        Frame[4], Frame[5], Frame[6], Frame[7], Frame[6], Frame[7], Frame[8],
        Frame[9], Frame[10], Frame[11]));
    }
    gBS->Stall(50000);
  }
  return S;
}

EFI_STATUS MojitoTouchProbeRun(UINTN Stage, MOJITO_TOUCH_PROBE_REPORT *R) {
  EFI_STATUS S = EFI_SUCCESS;

  if (R == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  ZeroMem(R, sizeof(*R));
  R->Stage = (UINT32)Stage;
  R->ChipMatch = MAX_UINT32;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_STAGE begin stage=%u fdt=%p\n", (UINT32)Stage, mFdt));
  if (Stage > 17 || mFdt == NULL) {
    R->Status = EFI_INVALID_PARAMETER;
    return R->Status;
  }
  if (Stage == 0) {
    R->Status = FdtPathOffset(mFdt, MOJITO_TOUCH_PATH) >= 0 ? EFI_SUCCESS : EFI_NOT_FOUND;
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_STAGE node_status=%r\n", R->Status));
    return R->Status;
  }
  if (Stage == 1 || Stage == 4 || Stage == 5 || Stage == 7 || Stage == 8 ||
      Stage == 10 || Stage == 11 || Stage == 12 || Stage == 13 ||
      Stage == 15 || Stage == 16 || Stage == 17) {
    S = ClocksOn(R);
    if (EFI_ERROR(S)) {
      R->Status = S;
      return S;
    }
  }
  switch (Stage) {
    case 1: break;
    case 2: S = PinsRead(R); break;
    case 3: S = PinsWrite(R, FALSE); break;
    case 4: S = SeRead(R); break;
    case 5: S = GpiRead(R); break;
    case 6: S = SmmuProbe(R); break;
    case 7: S = SpiOpen(R); break;
    case 8: S = PinsWrite(R, FALSE); if (!EFI_ERROR(S)) { S = ChipIdRead(R); } break;
    case 9: S = PinsWrite(R, TRUE); break;
    case 10:
      ZeroMem(&mSpi, sizeof(mSpi));
      S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
      R->OpenStatus = S;
      R->OpenStage = mSpi.Stage;
      if (!EFI_ERROR(S)) {
        S = DownloadFirmware(R);
        EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
        DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
      }
      break;
    case 17:
      S = RawTouchProbe(R);
      break;
    case 15:
      ZeroMem(&mSpi, sizeof(mSpi));
      S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
      R->OpenStatus = S;
      R->OpenStage = mSpi.Stage;
      if (!EFI_ERROR(S)) {
        S = ScanReportPages(R);
        EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
        DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
      }
      break;
    case 16:
      S = PinsWrite(R, TRUE);
      if (!EFI_ERROR(S)) {
        ZeroMem(&mSpi, sizeof(mSpi));
        S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
        R->OpenStatus = S;
        R->OpenStage = mSpi.Stage;
        if (!EFI_ERROR(S)) {
          S = DownloadFirmware(R);
          if (!EFI_ERROR(S)) {
            ConfigureIrqPin();
            for (UINT32 K = 0; K < 50; ++K) {
              UINT8 Frame[121];
              UINT8 Sum = 0;
              TickDisplay(K);
              NvtSetPage(0x130900);
              ZeroMem(mTx, 122);
              if (EFI_ERROR(SpiXfer(mTx, mRx, 122))) {
                break;
              }
              CopyMem(Frame, mRx + 2, sizeof(Frame));
              for (UINT32 I = 0; I < 64; ++I) {
                Sum = (UINT8)(Sum + Frame[I]);
              }
              BOOLEAN Good = (UINT8)(Sum + Frame[64]) == 0;
              UINT32 Level = MmioRead32(MOJITO_IO(MOJITO_PIN_IRQ)) & 1U;
              R->IrqHighCount += Level ? 1 : 0;
              BOOLEAN Blank = TRUE;
              for (UINT32 I = 0; I < 64; ++I) {
                if (Frame[I] != 0xFF && Frame[I] != 0x00) {
                  Blank = FALSE;
                  break;
                }
              }
              if (!Blank) {
                ++R->FrameChanged;
                R->FrameWord0 = (UINT32)Frame[0] | ((UINT32)Frame[1] << 8) |
                                ((UINT32)Frame[2] << 16) | ((UINT32)Frame[3] << 24);
              }
              if (Good) {
                ++R->FrameValid;
              }
              ++R->FrameCount;
              if (!Blank || K < 3) {
                DEBUG((DEBUG_WARN,
                  "MOJITO_TOUCH_ANIM index=%u irq=%u good=%u head=%02x%02x%02x%02x\n",
                  K, Level, Good, Frame[0], Frame[1], Frame[2], Frame[3]));
              }
              gBS->Stall(50000);
            }
          }
          EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
          DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
        }
      }
      break;
    case 13:
      // Hardware reset first: the vendor probe pulses reset-gpios before the
      // first download; the panel-follower Linux path inherited that state.
      S = PinsWrite(R, TRUE);
      if (!EFI_ERROR(S)) {
        ZeroMem(&mSpi, sizeof(mSpi));
        S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
        R->OpenStatus = S;
        R->OpenStage = mSpi.Stage;
        if (!EFI_ERROR(S)) {
          S = DownloadFirmware(R);
          EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
          DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
        }
      }
      break;
    case 12:
      ZeroMem(&mSpi, sizeof(mSpi));
      S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
      R->OpenStatus = S;
      R->OpenStage = mSpi.Stage;
      if (!EFI_ERROR(S)) {
        S = RegisterProbe(R);
        EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
        DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
      }
      break;
    case 11:
      ZeroMem(&mSpi, sizeof(mSpi));
      S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
      R->OpenStatus = S;
      R->OpenStage = mSpi.Stage;
      if (!EFI_ERROR(S)) {
        S = ReportFrames(R);
        EFI_STATUS C = PianoGeniSpiGpiClose(&mSpi);
        DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SPI_CLOSE status=%r\n", C));
      }
      break;
    default: S = EFI_INVALID_PARAMETER; break;
  }
  R->Status = S;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_STAGE done stage=%u status=%r\n", (UINT32)Stage, S));
  return S;
}

// ---- product input service -------------------------------------------------


STATIC struct {
  BOOLEAN Started,Busy,Published,Pending,Unavailable;
  UINT8 Step;
  EFI_HANDLE Handle;
  EFI_EVENT Wait;
  EFI_ABSOLUTE_POINTER_PROTOCOL Pointer;
  EFI_ABSOLUTE_POINTER_MODE Mode;
  EFI_ABSOLUTE_POINTER_STATE State;
  UINT32 Frames,Errors,Contacts;
  UINT64 LastRead,Frequency;
} mSvc;

STATIC CONST struct {
  VENDOR_DEVICE_PATH Vendor;
  EFI_DEVICE_PATH_PROTOCOL End;
} mSvcPath = {
  { { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof(VENDOR_DEVICE_PATH), 0 } },
    { 0x9F3B6C2F, 0x1D47, 0x4A85, { 0xB0, 0xE6, 0x5C, 0x7D, 0x8A, 0x91, 0xF2, 0xB5 } } },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof(EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

STATIC EFI_STATUS EFIAPI PointerReset(EFI_ABSOLUTE_POINTER_PROTOCOL *This, BOOLEAN Extended) {
  (VOID)Extended;
  if (This != &mSvc.Pointer) {
    return EFI_INVALID_PARAMETER;
  }
  mSvc.Pending = FALSE;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI PointerGetState(EFI_ABSOLUTE_POINTER_PROTOCOL *This,
                                         EFI_ABSOLUTE_POINTER_STATE *State) {
  if (This != &mSvc.Pointer || State == NULL || !mSvc.Pending) {
    return EFI_NOT_READY;
  }
  *State = mSvc.State;
  mSvc.Pending = FALSE;
  return EFI_SUCCESS;
}

STATIC VOID EFIAPI PointerWait(EFI_EVENT Event, VOID *Context) {
  (VOID)Context;
  if (mSvc.Pending) {
    gBS->SignalEvent(Event);
  }
}

STATIC EFI_STATUS PublishPointer(VOID) {
  mSvc.Mode = (EFI_ABSOLUTE_POINTER_MODE){
    0, 0, 0, MOJITO_SCREEN_W - 1, MOJITO_SCREEN_H - 1, 0, 0
  };
  mSvc.Pointer.Reset = PointerReset;
  mSvc.Pointer.GetState = PointerGetState;
  mSvc.Pointer.Mode = &mSvc.Mode;
  EFI_STATUS S = gBS->CreateEvent(EVT_NOTIFY_WAIT, TPL_CALLBACK, PointerWait, NULL, &mSvc.Wait);
  if (EFI_ERROR(S)) {
    mSvc.Wait = NULL;
    return S;
  }
  mSvc.Pointer.WaitForInput = mSvc.Wait;
  S = gBS->InstallMultipleProtocolInterfaces(&mSvc.Handle,
        &gEfiDevicePathProtocolGuid, &mSvcPath,
        &gEfiAbsolutePointerProtocolGuid, &mSvc.Pointer, NULL);
  if (EFI_ERROR(S)) {
    gBS->CloseEvent(mSvc.Wait);
    mSvc.Wait = NULL;
    mSvc.Handle = NULL;
    return S;
  }
  mSvc.Published = TRUE;
  (VOID)gBS->ConnectController(mSvc.Handle, NULL, NULL, TRUE);
  return EFI_SUCCESS;
}

STATIC EFI_STATUS UnpublishPointer(VOID) {
  if (!mSvc.Published) {
    return EFI_SUCCESS;
  }
  EFI_STATUS S = gBS->DisconnectController(mSvc.Handle, NULL, NULL);
  if (EFI_ERROR(S) && S != EFI_NOT_FOUND && S != EFI_NOT_STARTED) {
    return S;
  }
  S = gBS->UninstallMultipleProtocolInterfaces(mSvc.Handle,
        &gEfiDevicePathProtocolGuid, &mSvcPath,
        &gEfiAbsolutePointerProtocolGuid, &mSvc.Pointer, NULL);
  if (EFI_ERROR(S)) {
    return S;
  }
  mSvc.Published = FALSE;
  mSvc.Handle = NULL;
  if (mSvc.Wait != NULL) {
    S = gBS->CloseEvent(mSvc.Wait);
    mSvc.Wait = NULL;
  }
  return S;
}

// Parse the 121-byte frame: MT-B, 16-bit coordinates in tenths of a pixel.
STATIC VOID ServiceFrame(VOID) {
  UINT8 Frame[121];
  UINT8 Sum = 0;
  INT32 Xr = -1, Yr = -1;
  UINT32 Count = 0;
  if (!mSpi.Open) {
    return;
  }
  // The firmware only scans while the panel refreshes; tickle a pixel.
  TickDisplay(mSvc.Frames & 1U);
  NvtSetPage(0x130900);
  ZeroMem(mTx, 122);
  if (EFI_ERROR(SpiXfer(mTx, mRx, 122))) {
    ++mSvc.Errors;
    return;
  }
  CopyMem(Frame, mRx + 2, sizeof(Frame));
  for (UINT32 I = 0; I < 64; ++I) {
    Sum = (UINT8)(Sum + Frame[I]);
  }
  if ((UINT8)(Sum + Frame[64]) != 0) {
    ++mSvc.Errors;
    return;
  }
  ++mSvc.Frames;
  for (UINT32 I = 0; I < 10; ++I) {
    CONST UINT8 *Slot = &Frame[I * 6];
    UINT8 Id = (UINT8)(Slot[0] >> 3);
    UINT8 Act = (UINT8)(Slot[0] & 7U);
    if (Id == 0 || Id > 10 || (Act != 1 && Act != 2)) {
      continue;
    }
    UINT32 X = ((UINT32)Slot[1] << 8) | Slot[2];
    UINT32 Y = ((UINT32)Slot[3] << 8) | Slot[4];
    if (X >= MOJITO_RAW_X_MAX * 10U || Y >= MOJITO_RAW_Y_MAX * 10U) {
      continue;
    }
    if (Count++ == 0) {
      Xr = (INT32)(X / 10U);
      Yr = (INT32)(Y / 10U);
    }
  }
  UINT32 Buttons = Count ? EFI_ABSP_TouchActive : 0;
  UINT64 Sx = mSvc.State.CurrentX;
  UINT64 Sy = mSvc.State.CurrentY;
  if (Count) {
    // Raw frame is portrait: swap the axes and invert X (TB522FU mapping).
    Sx = (UINT64)Yr;
    Sy = (UINT64)((INT32)MOJITO_RAW_X_MAX - 1 - Xr);
    if (Sx >= MOJITO_SCREEN_W) {
      Sx = MOJITO_SCREEN_W - 1;
    }
    if (Sy >= MOJITO_SCREEN_H) {
      Sy = MOJITO_SCREEN_H - 1;
    }
  }
  if (Count) {
    ++mSvc.Contacts;
  }
  if (Buttons != mSvc.State.ActiveButtons || Sx != mSvc.State.CurrentX ||
      Sy != mSvc.State.CurrentY) {
    mSvc.State.CurrentX = Sx;
    mSvc.State.CurrentY = Sy;
    mSvc.State.CurrentZ = 0;
    mSvc.State.ActiveButtons = Buttons;
    mSvc.Pending = TRUE;
    if (mSvc.Wait != NULL) {
      gBS->SignalEvent(mSvc.Wait);
    }
  }
}

VOID PianoTouchPump(VOID) {
  if (!mSvc.Started || mSvc.Busy || mSvc.Unavailable) {
    return;
  }
  mSvc.Busy = TRUE;
  if (mSvc.Step == 1) {
    MOJITO_TOUCH_PROBE_REPORT Report;
    EFI_STATUS S = PinsWrite(&Report, TRUE);
    if (!EFI_ERROR(S)) {
      S = ClocksOn(&Report);
    }
    if (!EFI_ERROR(S)) {
      ZeroMem(&mSpi, sizeof(mSpi));
      S = PianoGeniSpiGpiOpen(&mSpi, mFdt, mSeHz, MOJITO_SPI_HZ);
    }
    if (!EFI_ERROR(S)) {
      S = DownloadFirmware(&Report);
    }
    if (!EFI_ERROR(S)) {
      S = PublishPointer();
    }
    if (!EFI_ERROR(S)) {
      mSvc.Step = 2;
      DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SERVICE ready fw=%02x state=%02x\n",
             Report.FwVer, Report.ResetState));
    } else {
      mSvc.Unavailable = TRUE;
      DEBUG((DEBUG_WARN, "MOJITO_TOUCH_SERVICE failed status=%r stage=%a\n",
             S, mSpi.Stage ? mSpi.Stage : "?"));
      if (mSpi.Open) {
        (VOID)PianoGeniSpiGpiClose(&mSpi);
      }
    }
    mSvc.Busy = FALSE;
    return;
  }
  if (mSvc.Step == 2) {
    UINT64 Now = GetPerformanceCounter();
    UINT64 Gap = mSvc.Frequency / 100U;   // 10 ms
    if (mSvc.LastRead != 0 && Now - mSvc.LastRead < Gap) {
      mSvc.Busy = FALSE;
      return;
    }
    mSvc.LastRead = Now;
    ServiceFrame();
  }
  mSvc.Busy = FALSE;
}

EFI_STATUS PianoTouchStart(IN CONST VOID *Fdt) {
  if (mSvc.Started) {
    return EFI_ALREADY_STARTED;
  }
  if (Fdt == NULL || FdtPathOffset(Fdt, MOJITO_TOUCH_PATH) < 0) {
    DEBUG((DEBUG_WARN, "MOJITO_TOUCH_START status=%r\n", EFI_NOT_FOUND));
    return EFI_NOT_FOUND;
  }
  mFdt = Fdt;
  UINT64 Start = 0, End = 0;
  mSvc.Frequency = GetPerformanceCounterProperties(&Start, &End);
  if (mSvc.Frequency < 1000000ULL || Start == End) {
    return EFI_UNSUPPORTED;
  }
  mSvc.Started = TRUE;
  mSvc.Step = 1;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_START armed fdt=%p\n", Fdt));
  return EFI_SUCCESS;
}

VOID PianoTouchReplay(VOID) {
  DEBUG((DEBUG_WARN,
    "MOJITO_TOUCH_STATUS step=%u frames=%u errors=%u contacts=%u pending=%u "
    "published=%u unavailable=%u\n",
    mSvc.Step, mSvc.Frames, mSvc.Errors, mSvc.Contacts, mSvc.Pending,
    mSvc.Published, mSvc.Unavailable));
}

EFI_STATUS PianoTouchStop(IN VOID *Context, OUT PIANO_PRODUCT_INPUT_RETIRE_REPORT *Report) {
  (VOID)Context;
  if (Report == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  ZeroMem(Report, sizeof(*Report));
  Report->Revision = 1;
  Report->Started = mSvc.Started;
  EFI_STATUS Input = UnpublishPointer();
  EFI_STATUS Hardware = EFI_SUCCESS;
  if (mSpi.Open) {
    Hardware = PianoGeniSpiGpiClose(&mSpi);
  }
  mSvc.Started = FALSE;
  mSvc.Unavailable = TRUE;
  Report->Clean = !EFI_ERROR(Input) && !EFI_ERROR(Hardware);
  Report->Returned = Report->Clean;
  Report->Status = EFI_ERROR(Input) ? Input : Hardware;
  Report->Timer = EFI_SUCCESS;
  Report->Protocols = Input;
  DEBUG((DEBUG_WARN, "MOJITO_TOUCH_STOP clean=%u input=%r hardware=%r\n",
         Report->Clean, Input, Hardware));
  return Report->Status;
}
