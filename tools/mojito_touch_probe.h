// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

typedef struct {
  UINT32      Stage;
  EFI_STATUS  Status;
  UINT32      ClockVersion;
  UINT32      ClockMask;
  UINT32      SeHz;
  EFI_STATUS  ClockStatus;
  UINT32      PinCtl[6];
  UINT32      PinIo[6];
  EFI_STATUS  PinsStatus;
  UINT32      SeFw;
  UINT32      SeIfd;
  UINT32      SeActive;
  UINT32      GpiRaw[4];
  EFI_STATUS  SmmuStatus;
  EFI_STATUS  OpenStatus;
  CONST CHAR8 *OpenStage;
  UINT8       ChipId[6];
  UINT32      ChipMatch;
  EFI_STATUS  FwParseStatus;
  UINT32      FwPartitions;
  UINT32      FwCascade;
  EFI_STATUS  FwStatus;
  UINT32      DownloadAttempts;
  UINT32      AutoCopyStart;
  UINT32      Phase3;
  UINT32      BldCrc;
  UINT32      CrcErr;
  UINT32      CascReg;
  UINT32      RegWrite;
  UINT32      BootRdyReg;
  UINT32      DesBack;
  UINT32      SramBefore;
  UINT32      SramBack;
  UINT32      FwVer;
  UINT32      FwValid;
  UINT32      FwX;
  UINT32      FwY;
  UINT32      ResetState;
  UINT32      FrameCount;
  UINT32      FrameValid;
  UINT32      IrqLevel;
  UINT32      IrqHighCount;
  UINT32      FrameChanged;
  UINT32      ScanBest;
  UINT32      ScanNonBlank;
  UINT32      ScanWord0;
  UINT32      RawX;
  UINT32      RawY;
  UINT32      MapX;
  UINT32      MapY;
  UINT32      TouchSeen;
  UINT32      FrameWord0;
  UINT32      FrameWord1;
} MOJITO_TOUCH_PROBE_REPORT;

// Prints one INFO line per interesting field, then returns the stage status.
EFI_STATUS MojitoTouchProbeRun (UINTN Stage, MOJITO_TOUCH_PROBE_REPORT *Report);
