// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// Diagnostic marker for foreign OS handoff (Windows bring-up).
//
// Paints solid squares directly into the GOP framebuffer at three firmware
// events, so the last reached stage stays visible on screen after a hang:
//
//   (  0, 0)  white  driver loaded and ReadyToBoot signalled
//   ( 96, 0)  red    ExitBootServices event group signalled
//   (192, 0)  green  SetVirtualAddressMap / VirtualAddressChange signalled
//   (288, 0)  yellow Oryon/Gunyah errata patch applied to a loaded image
//   (384, 0)  magenta gRT->SetVirtualAddressMap entered
//
// The driver also wraps gBS->ExitBootServices to patch the Windows loader
// before the real handoff: Gunyah (EL2) traps ACTLR_EL1 and AMCNTENSET0_EL0
// accesses from EL1, and winload reads them unconditionally, which hangs the
// machine immediately after ExitBootServices (same-SoC WOA bring-up reports).
// The wrapper rewrites those instructions in EfiLoaderCode pages:
//   MRS xN, ACTLR_EL1      -> MOV xN, #0
//   MSR ACTLR_EL1, xN      -> NOP
//   MRS x8, AMCNTENSET0_EL0-> MOV x8, #0
//
// Direct MMIO writes are used because boot services (and GOP.Blt) are gone
// after ExitBootServices. The image is a runtime driver so its code and data
// survive ExitBootServices; the framebuffer mapping and the MMU state stay as
// the firmware left them until the OS installs its own page tables.
//
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiDriverEntryPoint.h>
#include <Library/DebugLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/BlockIo.h>
#include <Guid/EventGroup.h>
#include <Guid/FileInfo.h>
#include <Library/PrintLib.h>

#define ACTLR_MRS_MASK   0xFFFFFFE0U
#define ACTLR_MRS        0xD5381020U   // mrs xN, actlr_el1
#define ACTLR_MSR        0xD5181020U   // msr actlr_el1, xN
#define MOV_ZERO         0xD2800000U   // movz xN, #0
#define NOP_INSN         0xD503201FU
#define AMCNT_MRS        0xD53BD2A8U   // mrs x8, amcntenset0_el0
#define MOV_X8_ZERO      0xD2800008U

#define MARK_SIZE   96
#define CACHE_LINE  64

STATIC UINT8   *mFrameBuffer;
STATIC UINT32   mPitch;
STATIC UINT32   mWidth;
STATIC UINT32   mHeight;
STATIC BOOLEAN  mBlueFormat;
STATIC EFI_EXIT_BOOT_SERVICES  mOriginalExitBootServices;
STATIC EFI_SET_VIRTUAL_ADDRESS_MAP mOriginalSvam;
STATIC UINT64 mEbsTtbr1;
STATIC UINT64 mVbar;
STATIC UINT32 mTextGuard;
STATIC UINT32 mIrqGuard;
STATIC UINT8  mIrqEntryBackup[0x60];
STATIC UINT32 mSvamCalls;
STATIC UINT64 mSvamStatus;
STATIC EFI_IMAGE_START mOriginalStartImage;
STATIC UINT32 mSiCount;
STATIC UINT64 mSiStatus[8];
STATIC UINT64 mSiMpidr[8];
STATIC UINTN    mActlrPatched;
STATIC UINTN    mAmcntPatched;

#define MAX_PE_RECORDS  128
typedef struct {
  UINT64  Base;
  UINT64  Size;
  UINT32  Actlr;
  UINT32  Amcnt;
  UINT32  Psci;
  CHAR8   Name[20];
} PE_RECORD;

STATIC PE_RECORD  mPeRecords[MAX_PE_RECORDS];
STATIC UINTN      mPeRecordCount;
STATIC UINT64     mEbsLr;
STATIC UINTN      mSavedMapSize;
STATIC UINTN      mSavedDescSize;
STATIC UINTN      mEbsCalls;
STATIC EFI_STATUS mEbsStatus;
STATIC VOID ArmSampleTimer (IN UINT64 Seconds100);
VOID IrqHandler (VOID);
VOID IrqEntry (VOID);
STATIC UINT8      mMapBuffer[65536] __attribute__ ((aligned (8)));
STATIC UINT8      mLogBuffer[65536] __attribute__ ((aligned (8)));
STATIC EFI_HANDLE mHandles[64];

STATIC
UINTN
LocateHandles (
  IN  EFI_GUID    *Guid,
  OUT EFI_HANDLE  *Handles,
  IN  UINTN       Max
  )
{
  UINTN       Size = Max * sizeof (EFI_HANDLE);
  EFI_STATUS  Status;

  Status = gBS->LocateHandle (ByProtocol, Guid, NULL, &Size, Handles);
  if (EFI_ERROR (Status)) {
    return 0;
  }
  return Size / sizeof (EFI_HANDLE);
}

STATIC
VOID
CleanCache (
  IN UINTN  Start,
  IN UINTN  Length
  )
{
  UINTN  Address = Start & ~(UINTN)(CACHE_LINE - 1);
  UINTN  End     = (Start + Length + CACHE_LINE - 1) & ~(UINTN)(CACHE_LINE - 1);

  while (Address < End) {
    __asm__ __volatile__ ("dc civac, %0" : : "r" (Address) : "memory");
    Address += CACHE_LINE;
  }

  __asm__ __volatile__ ("dsb sy" : : : "memory");
}

STATIC CONST UINT8  mLetters[26][5] = {
  {0x7e, 0x11, 0x11, 0x11, 0x7e}, {0x7f, 0x49, 0x49, 0x49, 0x36}, {0x3e, 0x41, 0x41, 0x41, 0x22},
  {0x7f, 0x41, 0x41, 0x22, 0x1c}, {0x7f, 0x49, 0x49, 0x49, 0x41}, {0x7f, 0x09, 0x09, 0x09, 0x01},
  {0x3e, 0x41, 0x49, 0x49, 0x7a}, {0x7f, 0x08, 0x08, 0x08, 0x7f}, {0x00, 0x41, 0x7f, 0x41, 0x00},
  {0x20, 0x40, 0x41, 0x3f, 0x01}, {0x7f, 0x08, 0x14, 0x22, 0x41}, {0x7f, 0x40, 0x40, 0x40, 0x40},
  {0x7f, 0x02, 0x0c, 0x02, 0x7f}, {0x7f, 0x04, 0x08, 0x10, 0x7f}, {0x3e, 0x41, 0x41, 0x41, 0x3e},
  {0x7f, 0x09, 0x09, 0x09, 0x06}, {0x3e, 0x41, 0x51, 0x21, 0x5e}, {0x7f, 0x09, 0x19, 0x29, 0x46},
  {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7f, 0x01, 0x01}, {0x3f, 0x40, 0x40, 0x40, 0x3f},
  {0x1f, 0x20, 0x40, 0x20, 0x1f}, {0x3f, 0x40, 0x38, 0x40, 0x3f}, {0x63, 0x14, 0x08, 0x14, 0x63},
  {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}
};

STATIC CONST UINT8  mDigits[10][5] = {
  {0x3e, 0x51, 0x49, 0x45, 0x3e}, {0x00, 0x42, 0x7f, 0x40, 0x00}, {0x42, 0x61, 0x51, 0x49, 0x46},
  {0x21, 0x41, 0x45, 0x4b, 0x31}, {0x18, 0x14, 0x12, 0x7f, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
  {0x3c, 0x4a, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03}, {0x36, 0x49, 0x49, 0x49, 0x36},
  {0x06, 0x49, 0x49, 0x29, 0x1e}
};

STATIC
CONST UINT8 *
Glyph (
  IN CHAR8  Ch
  )
{
  STATIC CONST UINT8  Space[5] = { 0 };
  STATIC CONST UINT8  Dash[5]  = { 8, 8, 8, 8, 8 };
  STATIC CONST UINT8  Dot[5]   = { 0, 0, 0x60, 0x60, 0 };

  if ((Ch >= 'a') && (Ch <= 'z')) {
    Ch = (CHAR8)(Ch - 'a' + 'A');
  }
  if ((Ch >= 'A') && (Ch <= 'Z')) {
    return mLetters[Ch - 'A'];
  }
  if ((Ch >= '0') && (Ch <= '9')) {
    return mDigits[Ch - '0'];
  }
  if (Ch == '-') {
    return Dash;
  }
  if (Ch == '.') {
    return Dot;
  }
  return Space;
}

STATIC
VOID
DrawChar (
  IN CHAR8   Ch,
  IN UINT32  X,
  IN UINT32  Y,
  IN UINT32  Scale,
  IN UINT32  Color
  )
{
  CONST UINT8  *G = Glyph (Ch);
  UINT32       Col;
  UINT32       Row;
  UINT32       Dx;
  UINT32       Dy;

  for (Col = 0; Col < 5; Col++) {
    for (Row = 0; Row < 7; Row++) {
      if ((G[Col] & (1U << Row)) == 0) {
        continue;
      }
      for (Dy = 0; Dy < Scale; Dy++) {
        volatile UINT32  *Line = (volatile UINT32 *)(mFrameBuffer +
                                                    (UINTN)(Y + Row * Scale + Dy) * mPitch +
                                                    (UINTN)(X + Col * Scale) * 4);
        for (Dx = 0; Dx < Scale; Dx++) {
          Line[Dx] = Color;
        }
      }
    }
  }
}

STATIC
VOID
DrawText (
  IN CONST CHAR8  *String,
  IN UINT32       X,
  IN UINT32       Y,
  IN UINT32       Scale,
  IN UINT32       Color
  )
{
  UINT32  Index;

  for (Index = 0; String[Index] != 0; Index++) {
    DrawChar (String[Index], X + Index * 6 * Scale, Y, Scale, Color);
  }
}

STATIC
UINT32
Pixel (
  IN UINT8  R,
  IN UINT8  G,
  IN UINT8  B
  )
{
  if (mBlueFormat) {
    return (UINT32)R << 16 | (UINT32)G << 8 | B;
  }
  return (UINT32)B << 16 | (UINT32)G << 8 | R;
}

STATIC
VOID
PaintRect (
  IN UINT32  X,
  IN UINT32  Y,
  IN UINT32  W,
  IN UINT32  H,
  IN UINT8   Red,
  IN UINT8   Green,
  IN UINT8   Blue
  )
{
  UINT32  Row;
  UINT32  Col;
  UINT32  Value;

  if (mFrameBuffer == NULL) {
    return;
  }
  if ((W == 0) || (H == 0) || (X + W > mWidth) || (Y + H > mHeight)) {
    return;
  }

  Value = Pixel (Red, Green, Blue);
  for (Row = 0; Row < H; Row++) {
    volatile UINT32  *Line = (volatile UINT32 *)(mFrameBuffer + (UINTN)(Y + Row) * mPitch + (UINTN)X * 4);
    for (Col = 0; Col < W; Col++) {
      Line[Col] = Value;
    }
  }

  CleanCache ((UINTN)(mFrameBuffer + (UINTN)Y * mPitch + (UINTN)X * 4),
              (UINTN)H * mPitch);
}

STATIC
VOID
Paint (
  IN UINT32  X,
  IN UINT32  Y,
  IN UINT32  R,
  IN UINT8   Red,
  IN UINT8   Green,
  IN UINT8   Blue
  )
{
  (VOID)R;
  PaintRect (X, Y, MARK_SIZE, MARK_SIZE, Red, Green, Blue);
}

STATIC VOID EFIAPI ExitLateNotify (IN EFI_EVENT Event, IN VOID *Context);

STATIC
VOID
EFIAPI
ReadyNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  Paint (0, 0, 0, 255, 255, 255);
}

STATIC
VOID
EFIAPI
ExitNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  Paint (MARK_SIZE, 0, 0, 255, 0, 0);
}

STATIC
__attribute__((unused)) VOID
EFIAPI
ExitLateNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  Paint (900, 0, 0, 255, 0, 255);                  // magenta: late EBS handler ran
  DrawText ("LATE", 8, 1450, 4, Pixel (255, 0, 255));
  CleanCache ((UINTN)mFrameBuffer + 1450 * mPitch, (UINTN)40 * mPitch);
}

STATIC
VOID
EFIAPI
VirtualNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  Paint (MARK_SIZE * 2, 0, 0, 0, 255, 0);
}

#define PSCI_X6      0xD2800003180002D5ULL
#define PSCI_X7      0xD2800002D2800003ULL
#define PSCI_X9      0xD2800001D2800002ULL
#define PSCI_X10     0x18000240D2800001ULL
#define PSCI_X10_MASK 0xFFFFFF7FFFFFFFFFULL

STATIC UINTN  mPsciPatched;

STATIC
VOID
PatchRange (
  IN UINT8  *Start,
  IN UINT8  *End
  )
{
  UINT8  *Ptr;

  for (Ptr = Start; Ptr + sizeof (UINT32) <= End; Ptr += sizeof (UINT32)) {
    UINT32  Insn = *(volatile UINT32 *)Ptr;
    UINT32  Replacement;

    if ((Insn & ACTLR_MRS_MASK) == ACTLR_MRS) {
      Replacement = MOV_ZERO | (Insn & 0x1F);
      mActlrPatched++;
    } else if ((Insn & ACTLR_MRS_MASK) == ACTLR_MSR) {
      Replacement = NOP_INSN;
      mActlrPatched++;
    } else if (Insn == AMCNT_MRS) {
      Replacement = MOV_X8_ZERO;
      mAmcntPatched++;
    } else {
      continue;
    }

    *(volatile UINT32 *)Ptr = Replacement;
  }
}

// Same-site patch as the SM8750 KernelErrataPatcher: winload/kernel call the
// PSCI memory-protect wrapper with mov x3/x2/x1 = 0 and an ldr w0 literal.
// Under Gunyah that call fails and Windows halts, so replace the function
// prologue with an early return.
STATIC
VOID
PatchPsciMemProtect (
  IN UINT8  *Start,
  IN UINT8  *End
  )
{
  UINT8  *Ptr;

  for (Ptr = Start; Ptr + 2 * sizeof (UINT64) <= End; Ptr += sizeof (UINT32)) {
    UINT64  Word = *(volatile UINT64 *)Ptr;

    if (Word == PSCI_X6) {
      if ((*(volatile UINT64 *)(Ptr + 8) == PSCI_X9) && (Ptr - 32 >= Start)) {
        *(volatile UINT32 *)(Ptr - 32) = 0xD65F03C0U;    // ret
        mPsciPatched++;
      }
    } else if (Word == PSCI_X7) {
      UINT64  Next = *(volatile UINT64 *)(Ptr + 8) & PSCI_X10_MASK;
      if ((Next == PSCI_X10) && (Ptr - 28 >= Start)) {
        *(volatile UINT32 *)(Ptr - 28) = 0xD65F03C0U;    // ret
        mPsciPatched++;
      }
    }
  }
}

STATIC
BOOLEAN
PatchPeImage (
  IN UINT8  *Base,
  IN UINT8  *Limit,
  OUT UINTN *ImageSize
  )
{
  UINT32  Lfanew;
  UINT16  Machine;
  UINT16  NumSec;
  UINT16  OptSize;
  UINT8   *Opt;
  UINT8   *Sec;
  UINT8   *ImgEnd;
  UINT32  SizeOfImage;
  UINT16  Index;
  UINTN   Patched = mActlrPatched + mAmcntPatched + mPsciPatched;
  UINTN   Actlr0  = mActlrPatched;
  UINTN   Amcnt0  = mAmcntPatched;
  UINTN   Psci0   = mPsciPatched;
  CHAR8   PeName[20];

  if ((UINTN)(Limit - Base) < 0x40) {
    return FALSE;
  }
  if (*(UINT16 *)Base != 0x5A4D) {
    return FALSE;
  }

  Lfanew = *(UINT32 *)(Base + 0x3C);
  if ((Lfanew < 0x40) || (Lfanew > 0x1000) || (Base + Lfanew + 24 > Limit)) {
    return FALSE;
  }
  if (*(UINT32 *)(Base + Lfanew) != 0x00004550U) {
    return FALSE;
  }

  Machine = *(UINT16 *)(Base + Lfanew + 4);
  NumSec  = *(UINT16 *)(Base + Lfanew + 6);
  OptSize = *(UINT16 *)(Base + Lfanew + 20);
  if ((Machine != 0xAA64U) || (NumSec == 0) || (NumSec > 96)) {
    return FALSE;
  }
  *ImageSize = 0;

  Opt = Base + Lfanew + 24;
  if ((Opt + OptSize > Limit) || (OptSize < 0x70)) {
    return FALSE;
  }
  if (*(UINT16 *)Opt != 0x20BU) {
    return FALSE;
  }

  SizeOfImage = *(UINT32 *)(Opt + 56);
  ImgEnd      = Base + SizeOfImage;
  if (ImgEnd > Limit) {
    ImgEnd = Limit;
  }
  *ImageSize = (UINTN)(ImgEnd - Base);
  ZeroMem (PeName, sizeof (PeName));

  // Capture the export-directory DLL name so the on-screen log identifies
  // which loaded module this record belongs to.
  {
    UINT32  ExpRva  = *(UINT32 *)(Opt + 112);
    UINT32  ExpSize = *(UINT32 *)(Opt + 116);
    if ((ExpRva != 0) && (ExpSize >= 40) && (Base + ExpRva + 40 <= ImgEnd)) {
      UINT32  NameRva = *(UINT32 *)(Base + ExpRva + 12);
      if ((NameRva != 0) && (Base + NameRva + 1 < ImgEnd)) {
        UINTN  I;
        for (I = 0; (I < 19) && (Base + NameRva + I < ImgEnd) && (Base[NameRva + I] != 0); I++) {
          PeName[I] = (CHAR8)Base[NameRva + I];
        }
        PeName[I] = 0;
      }
    }
  }

  Sec = Opt + OptSize;
  if (Sec + NumSec * 40 > Limit) {
    return FALSE;
  }

  for (Index = 0; Index < NumSec; Index++) {
    UINT8   *Section = Sec + Index * 40;
    UINT32  VirtualSize = *(UINT32 *)(Section + 8);
    UINT32  VirtualAddr = *(UINT32 *)(Section + 12);
    UINT32  RawSize     = *(UINT32 *)(Section + 16);
    UINT32  Chars       = *(UINT32 *)(Section + 36);
    UINTN   Length;
    UINT8   *Start;
    UINT8   *End;

    if ((Chars & 0x20000000U) == 0) {      // IMAGE_SCN_MEM_EXECUTE
      continue;
    }
    Length = VirtualSize ? VirtualSize : RawSize;
    if (Length == 0) {
      continue;
    }
    Start = Base + VirtualAddr;
    End   = Start + Length;
    if ((Start >= ImgEnd) || (Start < Base)) {
      continue;
    }
    if (End > ImgEnd) {
      End = ImgEnd;
    }
    PatchRange (Start, End);
    PatchPsciMemProtect (Start, End);
  }

  if (mPeRecordCount < MAX_PE_RECORDS) {
    mPeRecords[mPeRecordCount].Base  = (UINT64)(UINTN)Base;
    mPeRecords[mPeRecordCount].Size  = SizeOfImage;
    mPeRecords[mPeRecordCount].Actlr = (UINT32)(mActlrPatched - Actlr0);
    mPeRecords[mPeRecordCount].Amcnt = (UINT32)(mAmcntPatched - Amcnt0);
    mPeRecords[mPeRecordCount].Psci  = (UINT32)(mPsciPatched - Psci0);
    CopyMem (mPeRecords[mPeRecordCount].Name, PeName, sizeof (PeName));
    mPeRecordCount++;
  }

  return (mActlrPatched + mAmcntPatched + mPsciPatched) != Patched;
}

STATIC
__attribute__((unused)) VOID
PatchWindowsLoader (
  VOID
  )
{
  EFI_STATUS             Status;
  UINTN                  MapSize;
  UINTN                  MapKey;
  UINTN                  DescSize;
  UINT32                 DescVer;
  EFI_MEMORY_DESCRIPTOR  *Map;
  EFI_MEMORY_DESCRIPTOR  *Entry;
  UINTN                  Index;

  // Any pool allocation here would change the memory-map key winload already
  // holds and force ExitBootServices to fail/retry. Use static storage only.
  MapSize = sizeof (mMapBuffer);
  Map     = (EFI_MEMORY_DESCRIPTOR *)mMapBuffer;
  Status  = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer);
  if (EFI_ERROR (Status)) {
    return;
  }
  mSavedMapSize  = MapSize;
  mSavedDescSize = DescSize;

  for (Index = 0; Index < MapSize / DescSize; Index++) {
    UINT8  *Start;
    UINT8  *End;
    UINT8  *Ptr;

    Entry = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Index * DescSize);
    if ((Entry->Type != EfiLoaderCode) && (Entry->Type != EfiLoaderData) &&
        (Entry->Type != EfiBootServicesCode) && (Entry->Type != EfiBootServicesData) &&
        (Entry->Type != EfiConventionalMemory))
    {
      continue;
    }

    Start = (UINT8 *)(UINTN)Entry->PhysicalStart;
    End   = Start + Entry->NumberOfPages * EFI_PAGE_SIZE;

    // Boot Manager images and winload are LoaderCode; also patch any code
    // that is not inside a PE section header the scan can recognise.
    if (Entry->Type == EfiLoaderCode) {
      PatchRange (Start, End);
    }

    // winload maps ntoskrnl itself, into LoaderData/BootServices memory.
    // Walk pages for PE images and patch only executable sections.
    for (Ptr = Start; Ptr + 0x1000 <= End; Ptr += 0x1000) {
      if (*(UINT16 *)Ptr != 0x5A4D) {
        continue;
      }
      UINTN  ImageSize = 0;

      if (PatchPeImage (Ptr, End, &ImageSize) && (ImageSize != 0)) {
        WriteBackInvalidateDataCacheRange (Ptr, ImageSize);
        InvalidateInstructionCacheRange (Ptr, ImageSize);
      }
    }
  }

  DEBUG ((DEBUG_WARN, "MJT_ERRATA_PATCH actlr=%u amcntenset0=%u psci=%u\n",
          (UINT32)mActlrPatched, (UINT32)mAmcntPatched, (UINT32)mPsciPatched));

  if ((mActlrPatched + mAmcntPatched + mPsciPatched) != 0) {
    Paint (MARK_SIZE * 3, 0, 0, 255, 255, 0);
  }

  // Count bars at y=110, 32x32 each: yellow=ACTLR, cyan=AMCNTEN, magenta=PSCI.
  for (Index = 0; (Index < mActlrPatched) && (Index < 8); Index++) {
    PaintRect (Index * 40, 110, 32, 32, 255, 255, 0);
  }
  for (Index = 0; (Index < mAmcntPatched) && (Index < 4); Index++) {
    PaintRect (380 + Index * 40, 110, 32, 32, 0, 255, 255);
  }
  for (Index = 0; (Index < mPsciPatched) && (Index < 4); Index++) {
    PaintRect (560 + Index * 40, 110, 32, 32, 255, 0, 255);
  }
}


STATIC
__attribute__((unused)) VOID
WriteLogFile (
  VOID
  )
{
  EFI_STATUS                     Status;
  UINTN                          Count;
  UINTN                          Index;
  UINTN                          FsIndex;
  EFI_HANDLE                     *Handles;
  EFI_BLOCK_IO_PROTOCOL          *Bio;
  EFI_BLOCK_IO_PROTOCOL          *Target;
  CHAR8                          *Buf;
  UINTN                          Len;
  UINTN                          BufSize = sizeof (mLogBuffer);

  Buf = (CHAR8 *)mLogBuffer;
  ZeroMem (Buf, BufSize);

  Len = AsciiSPrint (
          Buf,
          BufSize,
          "MJTLOG01\r\nactlr=%u amcntenset0=%u psci=%u pe=%u\r\n",
          (UINT32)mActlrPatched,
          (UINT32)mAmcntPatched,
          (UINT32)mPsciPatched,
          (UINT32)mPeRecordCount
          );

  for (Index = 0; (Index < mPeRecordCount) && (Len + 128 < BufSize); Index++) {
    Len += AsciiSPrint (
             Buf + Len,
             BufSize - Len,
             "pe[%u] base=0x%lx size=0x%lx actlr=%u amcnt=%u psci=%u\r\n",
             (UINT32)Index,
             mPeRecords[Index].Base,
             mPeRecords[Index].Size,
             mPeRecords[Index].Actlr,
             mPeRecords[Index].Amcnt,
             mPeRecords[Index].Psci
             );
  }

  if (Len + 128 < BufSize) {
    Len += AsciiSPrint (
             Buf + Len,
             BufSize - Len,
             "gop=0x%lx pitch=%u %ux%u\r\n",
             (UINT64)(UINTN)mFrameBuffer,
             mPitch,
             mWidth,
             mHeight
             );
  }

  Target  = NULL;
  Handles = mHandles;
  Count   = LocateHandles (&gEfiBlockIoProtocolGuid, mHandles, 64);
  {
    // The ESP is the only ~1 GiB partition; write the log into its last
    // 64 KiB, which are outside the FAT data. Match by media size so the
    // 512-byte and 4 KiB logical-block variants both work.
    for (FsIndex = 0; FsIndex < Count; FsIndex++) {
      if (EFI_ERROR (gBS->HandleProtocol (Handles[FsIndex], &gEfiBlockIoProtocolGuid, (VOID **)&Bio))) {
        continue;
      }
      if ((Bio->Media == NULL) || Bio->Media->ReadOnly || (Bio->Media->BlockSize == 0)) {
        continue;
      }
      if (((Bio->Media->LastBlock + 1) * Bio->Media->BlockSize >= (1000ULL << 20)) &&
          ((Bio->Media->LastBlock + 1) * Bio->Media->BlockSize <= (1200ULL << 20)))
      {
        Target = Bio;
        break;
      }
    }
  }

  if (Target != NULL) {
    UINTN  BlockSize = Target->Media->BlockSize;
    UINTN  Blocks    = BufSize / BlockSize;
    Status = Target->WriteBlocks (
                      Target,
                      Target->Media->MediaId,
                      Target->Media->LastBlock + 1 - Blocks,
                      Blocks * BlockSize,
                      Buf
                      );
    if (!EFI_ERROR (Status)) {
      Paint (MARK_SIZE * 6, 0, 0, 0, 0, 255);      // blue: raw log written
      DEBUG ((DEBUG_WARN, "MJT_RAWLOG written at lba=%lx size=%u\n",
              (UINT64)(Target->Media->LastBlock + 1 - Blocks), (UINT32)BlockSize));
    }
  }

}

STATIC
EFI_STATUS
EFIAPI
HookedSvam (
  IN UINTN                  MemoryMapSize,
  IN UINTN                  DescriptorSize,
  IN UINT32                 DescriptorVersion,
  IN EFI_MEMORY_DESCRIPTOR  *VirtualMap
  )
{
  Paint (MARK_SIZE * 4, 0, 0, 255, 0, 255);
  mSvamCalls++;
  mSvamStatus = mOriginalSvam (MemoryMapSize, DescriptorSize, DescriptorVersion, VirtualMap);
  return mSvamStatus;
}

STATIC CHAR8  mFaultPdb[80];
STATIC UINT32 mFaultTds;
STATIC UINT32 mFaultCk;

STATIC
VOID
ProbeFaultImage (
  IN UINT64  Addr,
  IN UINT32  X,
  IN UINT32  Y
  )
{
  CHAR8   Line[128];
  UINT64  Off;
  UINT64  Base;
  UINT32  Col = Pixel (255, 255, 0);

  for (Off = 0; Off < 0x2000000ULL; Off += 0x1000) {
    UINT32  Lfanew;
    UINT32  Sig;
    UINT16  Machine;
    UINT32  SizeOfImage;
    UINT8   *Opt;

    Base = (Addr & ~0xFFFULL) - Off;
    if (Base < 0x100000ULL) {
      break;
    }
    if (*(volatile UINT16 *)(UINTN)Base != 0x5A4D) {
      continue;
    }
    Lfanew = *(volatile UINT32 *)(UINTN)(Base + 0x3C);
    if ((Lfanew < 0x40) || (Lfanew > 0x1000)) {
      continue;
    }
    Sig = *(volatile UINT32 *)(UINTN)(Base + Lfanew);
    if (Sig != 0x00004550U) {
      continue;
    }
    Machine = *(volatile UINT16 *)(UINTN)(Base + Lfanew + 4);
    if (Machine != 0xAA64U) {
      continue;
    }
    Opt = (UINT8 *)(UINTN)(Base + Lfanew + 24);
    if (*(volatile UINT16 *)Opt != 0x20BU) {
      continue;
    }
    SizeOfImage = *(volatile UINT32 *)(Opt + 56);
    if ((Addr >= Base) && (Addr < Base + SizeOfImage)) {
      CHAR8  Name[20];
      ZeroMem (Name, sizeof (Name));
      {
        UINT32  ExpRva = *(volatile UINT32 *)(Opt + 112);
        if ((ExpRva != 0) && (Base + ExpRva + 40 < Base + SizeOfImage)) {
          UINT32  NameRva = *(volatile UINT32 *)(UINTN)(Base + ExpRva + 12);
          if ((NameRva != 0) && (Base + NameRva + 1 < Base + SizeOfImage)) {
            UINTN  I;
            for (I = 0; (I < 19) && (Base + NameRva + I < Base + SizeOfImage) &&
                        (*(volatile CHAR8 *)(UINTN)(Base + NameRva + I) != 0); I++) {
              Name[I] = *(volatile CHAR8 *)(UINTN)(Base + NameRva + I);
            }
          }
        }
      }
      // Capture module identity: PE TimeDateStamp/CheckSum and CodeView PDB name.
      mFaultTds = *(volatile UINT32 *)(UINTN)(Base + Lfanew + 8);
      mFaultCk  = *(volatile UINT32 *)(Opt + 64);
      ZeroMem (mFaultPdb, sizeof (mFaultPdb));
      {
        UINT32  Nrva = *(volatile UINT32 *)(Opt + 108);
        if (Nrva > 6) {
          UINT32  DbgRva  = *(volatile UINT32 *)(Opt + 112 + 6 * 8);
          UINT32  DbgSize = *(volatile UINT32 *)(Opt + 112 + 6 * 8 + 4);
          UINT32  E;
          if ((DbgRva != 0) && (DbgSize >= 28) && (DbgRva + DbgSize < SizeOfImage)) {
            for (E = 0; E + 28 <= DbgSize; E += 28) {
              UINT32  Type = *(volatile UINT32 *)(UINTN)(Base + DbgRva + E + 12);
              UINT32  Raw  = *(volatile UINT32 *)(UINTN)(Base + DbgRva + E + 20);
              if ((Type == 2) && (Raw != 0) && (Raw + 28 < SizeOfImage) &&
                  (*(volatile UINT32 *)(UINTN)(Base + Raw) == 0x53445352U)) {
                UINT8  *Path = (UINT8 *)(UINTN)(Base + Raw + 24);
                UINTN  I;
                UINTN  Start = 0;
                UINTN  Limit = SizeOfImage - Raw - 24;
                if (Limit > 200) {
                  Limit = 200;
                }
                for (I = 0; I < Limit; I++) {
                  CHAR8 C = (CHAR8)Path[I];
                  if (C == 0) {
                    break;
                  }
                  if ((C == '\\') || (C == '/')) {
                    Start = I + 1;
                  }
                }
                for (I = 0; (I < sizeof (mFaultPdb) - 1) && (Start + I < Limit); I++) {
                  CHAR8 C = (CHAR8)Path[Start + I];
                  if ((C == 0) || (C < 0x20) || (C > 0x7E)) {
                    break;
                  }
                  mFaultPdb[I] = C;
                }
                break;
              }
            }
          }
        }
      }
      AsciiSPrint (Line, sizeof (Line), "FA %a B%lx O%lx S%luK",
                   Name, Base, Addr - Base, (UINT64)(SizeOfImage >> 10));
      DrawText (Line, X, Y, 3, Col);
      return;
    }
  }
  AsciiSPrint (Line, sizeof (Line), "FA none");
  DrawText (Line, X, Y, 3, Col);
}

STATIC
__attribute__((unused)) VOID
TextLog (
  VOID
  )
{
  CHAR8                          Line[160];
  UINT32                         Y     = 170;
  UINT32                         Col   = Pixel (255, 255, 255);
  UINT32                         Scale = 4;
  EFI_STATUS                     Status;
  UINTN                          MapSize;
  UINTN                          MapKey;
  UINTN                          DescSize;
  UINT32                         DescVer;
  EFI_MEMORY_DESCRIPTOR          *Map;
  EFI_MEMORY_DESCRIPTOR          *Entry;
  UINTN                          Index;
  UINTN                          Count;
  EFI_HANDLE                     *Handles;
  EFI_BLOCK_IO_PROTOCOL          *Bio;
  UINTN                          Shown;
  UINTN                          LrOwner = MAX_UINTN;

  if (mFrameBuffer == NULL) {
    return;
  }

  AsciiSPrint (Line, sizeof (Line), "MJT AC%u AM%u PS%u PE%u",
               (UINT32)mActlrPatched, (UINT32)mAmcntPatched,
               (UINT32)mPsciPatched, (UINT32)mPeRecordCount);
  DrawText (Line, 8, Y, Scale, Col);
  Y += 34;

  AsciiSPrint (Line, sizeof (Line), "LR %lx", mEbsLr);
  DrawText (Line, 8, Y, Scale, Col);
  Y += 34;

  {
    EFI_MEMORY_DESCRIPTOR  *LrDesc = NULL;
    UINTN                  MapSize2 = 0;
    UINTN                  MapKey2;
    UINTN                  DescSize2;
    UINT32                 DescVer2;

    MapSize2 = sizeof (mMapBuffer);
    {
      EFI_MEMORY_DESCRIPTOR *M2 = (EFI_MEMORY_DESCRIPTOR *)mMapBuffer;
      if (1) {
        if (!EFI_ERROR (gBS->GetMemoryMap (&MapSize2, M2, &MapKey2, &DescSize2, &DescVer2))) {
          UINTN J;
          for (J = 0; J < MapSize2 / DescSize2; J++) {
            EFI_MEMORY_DESCRIPTOR *D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)M2 + J * DescSize2);
            if ((mEbsLr >= D->PhysicalStart) &&
                (mEbsLr < D->PhysicalStart + D->NumberOfPages * EFI_PAGE_SIZE))
            {
              LrDesc = D;
              break;
            }
          }
          if (LrDesc != NULL) {
            AsciiSPrint (Line, sizeof (Line), "LRM %u %lx %luM",
                         (UINT32)LrDesc->Type, (UINT64)LrDesc->PhysicalStart,
                         (UINT64)((LrDesc->NumberOfPages * EFI_PAGE_SIZE) >> 20));
          } else {
            AsciiSPrint (Line, sizeof (Line), "LRM none");
          }
        }
      }
    }
    DrawText (Line, 8, Y, Scale, Col);
    Y += 34;
  }

  for (Index = 0; Index < mPeRecordCount; Index++) {
    if ((mEbsLr >= mPeRecords[Index].Base) &&
        (mEbsLr <  mPeRecords[Index].Base + mPeRecords[Index].Size))
    {
      LrOwner = Index;
    }
  }
  if (LrOwner != MAX_UINTN) {
    AsciiSPrint (Line, sizeof (Line), "LRO %a B%lx O%lx S%luK",
                 mPeRecords[LrOwner].Name,
                 mPeRecords[LrOwner].Base,
                 mEbsLr - mPeRecords[LrOwner].Base,
                 (UINT64)(mPeRecords[LrOwner].Size >> 10));
  } else {
    AsciiSPrint (Line, sizeof (Line), "LRO none");
  }
  DrawText (Line, 8, Y, Scale, Col);
  Y += 34;

  for (Index = 0; (Index < mPeRecordCount) && (Index < 28); Index++) {
    AsciiSPrint (Line, sizeof (Line), "%u %a %lx %luK A%u",
                 (UINT32)Index, mPeRecords[Index].Name,
                 mPeRecords[Index].Base,
                 (UINT64)(mPeRecords[Index].Size >> 10),
                 mPeRecords[Index].Actlr);
    DrawText (Line, 8, Y, 3, Col);
    Y += 24;
  }

  MapSize = sizeof (mMapBuffer);
  Map     = (EFI_MEMORY_DESCRIPTOR *)mMapBuffer;
  Status  = gBS->GetMemoryMap (&MapSize, Map, &MapKey, &DescSize, &DescVer);
  if (!EFI_ERROR (Status)) {
    {
      {
        Shown = 0;
        for (Index = 0; (Index < MapSize / DescSize) && (Shown < 6); Index++) {
          UINT64  Bytes;

          Entry = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Index * DescSize);
          Bytes = Entry->NumberOfPages * EFI_PAGE_SIZE;
          if (Bytes < (256ULL << 20)) {
            continue;
          }
          AsciiSPrint (Line, sizeof (Line), "M%u %lx %luM",
                       (UINT32)Entry->Type, (UINT64)Entry->PhysicalStart,
                       (UINT64)(Bytes >> 20));
          DrawText (Line, 8, Y, 3, Col);
          Y += 24;
          Shown++;
        }
      }
    }
  }

  Handles = mHandles;
  Count   = LocateHandles (&gEfiBlockIoProtocolGuid, mHandles, 64);
  if (Count != 0) {
    Shown = 0;
    for (Index = 0; (Index < Count) && (Shown < 3); Index++) {
      if (EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiBlockIoProtocolGuid, (VOID **)&Bio))) {
        continue;
      }
      if (Bio->Media == NULL) {
        continue;
      }
      AsciiSPrint (Line, sizeof (Line), "B%u %luM S%u R%u",
                   (UINT32)Index,
                   (UINT64)(((Bio->Media->LastBlock + 1) * Bio->Media->BlockSize) >> 20),
                   (UINT32)Bio->Media->BlockSize,
                   (UINT32)Bio->Media->ReadOnly);
      DrawText (Line, 8, Y, 3, Col);
      Y += 24;
      Shown++;
    }
  }

  ProbeFaultImage (0xD6F61758ULL, 8, 1150);

  // Right column: raw map diagnostics (overlaps, zero pages, attributes).
  {
    UINT32  X = 1500;
    UINT32  Y2 = 170;
    UINTN   MapSize3 = 0;
    UINTN   MapKey3;
    UINTN   DescSize3;
    UINT32  DescVer3;

    MapSize3 = sizeof (mMapBuffer);
    if (!EFI_ERROR (gBS->GetMemoryMap (&MapSize3, (EFI_MEMORY_DESCRIPTOR *)mMapBuffer,
                                      &MapKey3, &DescSize3, &DescVer3)))
    {
      EFI_MEMORY_DESCRIPTOR  *M3 = (EFI_MEMORY_DESCRIPTOR *)mMapBuffer;
      UINTN                  N3 = MapSize3 / DescSize3;
      UINTN                  I3;
      UINT64                 MaxEnd = 0;
      UINTN                  Ovl    = 0;
      UINTN                  Zero   = 0;

      AsciiSPrint (Line, sizeof (Line), "MAP n%u d%u v%u",
                   (UINT32)N3, (UINT32)DescSize3, (UINT32)DescVer3);
      DrawText (Line, X, Y2, 3, Col);
      Y2 += 24;

      for (I3 = 0; I3 < N3; I3++) {
        EFI_MEMORY_DESCRIPTOR  *D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)M3 + I3 * DescSize3);
        UINT64                 End = D->PhysicalStart + D->NumberOfPages * EFI_PAGE_SIZE;

        if (D->NumberOfPages == 0) {
          Zero++;
        }
        if ((D->PhysicalStart < MaxEnd) && (Ovl < 3)) {
          AsciiSPrint (Line, sizeof (Line), "OVL %u %lx -> %u %lx",
                       (UINT32)I3, (UINT64)D->PhysicalStart,
                       (UINT32)D->Type, (UINT64)MaxEnd);
          DrawText (Line, X, Y2, 3, Col);
          Y2 += 24;
          Ovl++;
        }
        if (End > MaxEnd) {
          MaxEnd = End;
        }
      }

      AsciiSPrint (Line, sizeof (Line), "ZERO %u", (UINT32)Zero);
      DrawText (Line, X, Y2, 3, Col);
      Y2 += 24;

      for (I3 = 0; I3 < N3; I3++) {
        EFI_MEMORY_DESCRIPTOR  *D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)M3 + I3 * DescSize3);
        UINT64                 MB = (D->NumberOfPages * EFI_PAGE_SIZE) >> 20;

        if ((D->Type == EfiMemoryMappedIO) ||
            ((D->Type == EfiConventionalMemory) && (MB < 512)))
        {
          continue;
        }
        AsciiSPrint (Line, sizeof (Line), "D%u t%u %lx %luM a%lx",
                     (UINT32)I3, (UINT32)D->Type, (UINT64)D->PhysicalStart,
                     (UINT64)MB, (UINT64)D->Attribute);
        DrawText (Line, X, Y2, 3, Col);
        Y2 += 24;
      }
    }
  }

  CleanCache ((UINTN)mFrameBuffer, (UINTN)Y * mPitch);
}

STATIC
__attribute__((unused)) VOID
DumpMemoryMap (
  VOID
  )
{
  CHAR8   Line[96];
  UINTN   MapSize;
  UINTN   MapKey;
  UINTN   DescSize;
  UINT32  DescVer;
  UINTN   N;
  UINTN   I;
  UINTN   Ovl     = 0;
  UINTN   Zero    = 0;
  UINTN   Unalign = 0;
  UINT64  TotalConv = 0;
  UINT64  MaxEnd  = 0;

  MapSize = sizeof (mMapBuffer);
  if (EFI_ERROR (gBS->GetMemoryMap (&MapSize, (EFI_MEMORY_DESCRIPTOR *)mMapBuffer,
                                   &MapKey, &DescSize, &DescVer))) {
    return;
  }
  N = MapSize / DescSize;
  for (I = 0; I < N; I++) {
    EFI_MEMORY_DESCRIPTOR  *D = (EFI_MEMORY_DESCRIPTOR *)(mMapBuffer + I * DescSize);
    UINT64                 Bytes = D->NumberOfPages * EFI_PAGE_SIZE;
    if (D->NumberOfPages == 0) {
      Zero++;
    }
    if ((D->PhysicalStart & 0xFFF) != 0) {
      Unalign++;
    }
    if ((I > 0) && (D->PhysicalStart < MaxEnd)) {
      Ovl++;
    }
    if (D->Type == EfiConventionalMemory) {
      TotalConv += Bytes;
    }
    if (D->PhysicalStart + Bytes > MaxEnd) {
      MaxEnd = D->PhysicalStart + Bytes;
    }
  }
  PaintRect (0, 0, mWidth, 1400, 0, 0, 0);
  CleanCache ((UINTN)mFrameBuffer, (UINTN)1400 * mPitch);

  AsciiSPrint (Line, sizeof (Line), "MAP n%u d%u v%u TOT%luM OVL%u Z%u UAL%u",
               (UINT32)N, (UINT32)DescSize, DescVer,
               TotalConv >> 20, (UINT32)Ovl, (UINT32)Zero, (UINT32)Unalign);
  DrawText (Line, 8, 40, 3, Pixel (255, 255, 0));

  for (I = 0; I < N; I++) {
    EFI_MEMORY_DESCRIPTOR  *D = (EFI_MEMORY_DESCRIPTOR *)(mMapBuffer + I * DescSize);
    UINT32                 Col = (I < 40) ? 0 : 1;
    UINT32                 Row = (I < 40) ? (UINT32)I : (UINT32)(I - 40);
    if (Row >= 40) {
      break;
    }
    AsciiSPrint (Line, sizeof (Line), "%u t%u %lx %luM a%lx",
                 (UINT32)I, (UINT32)D->Type, (UINT64)D->PhysicalStart,
                 (UINT64)((D->NumberOfPages * EFI_PAGE_SIZE) >> 20),
                 (UINT64)D->Attribute);
    DrawText (Line, 8 + Col * 1900, 90 + Row * 32, 3, Pixel (255, 255, 255));
  }
  CleanCache ((UINTN)mFrameBuffer, (UINTN)1300 * mPitch);
}

STATIC
EFI_STATUS
EFIAPI
HookExitBootServices (
  IN EFI_HANDLE  ImageHandle,
  IN UINTN       MapKey
  )
{
  static BOOLEAN  Patched;

  EFI_STATUS  Status;
  UINT64      Lr;
  static BOOLEAN Armed;

  __asm__ __volatile__ ("mov %0, x30" : "=r" (Lr));
  mEbsLr = Lr;
  if (!Patched) {
    __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (mEbsTtbr1));
  }

  if (!Patched) {
    Patched = TRUE;
  }

  mEbsCalls++;
  Status = mOriginalExitBootServices (ImageHandle, MapKey);
  mEbsStatus = Status;

  if ((Status == EFI_SUCCESS) && !Armed) {
    Armed = TRUE;
    CopyMem ((VOID *)(UINTN)IrqEntry, mIrqEntryBackup, sizeof (mIrqEntryBackup));
    CleanCache ((UINTN)(UINT64)(UINTN)IrqEntry, sizeof (mIrqEntryBackup));
    InvalidateInstructionCacheRange ((VOID *)(UINTN)IrqEntry, sizeof (mIrqEntryBackup));
    {
      UINT64  VbNow;
      UINT64  H2 = (UINT64)(UINTN)IrqEntry;
      UINT32  C2[5];
      UINTN   Q;
      UINT32  *Slots[2];
      CHAR8   L8[96];
      __asm__ __volatile__ ("mrs %0, vbar_el1" : "=r" (VbNow));
      C2[0] = 0xD2800000U | ((UINT32)(H2 & 0xFFFF) << 5) | 16;
      C2[1] = 0xF2A00000U | ((UINT32)((H2 >> 16) & 0xFFFF) << 5) | 16;
      C2[2] = 0xF2C00000U | ((UINT32)((H2 >> 32) & 0xFFFF) << 5) | 16;
      C2[3] = 0xF2E00000U | ((UINT32)((H2 >> 48) & 0xFFFF) << 5) | 16;
      C2[4] = 0xD61F0200U;
      Slots[0] = (UINT32 *)(UINTN)(VbNow + 0x080);   // EL1 with SP_EL0
      Slots[1] = (UINT32 *)(UINTN)(VbNow + 0x280);   // EL1 with SP_ELx
      for (Q = 0; Q < 2; Q++) {
        UINTN  K;
        for (K = 0; K < 5; K++) {
          Slots[Q][K] = C2[K];
        }
        CleanCache ((UINTN)Slots[Q], 32);
        InvalidateInstructionCacheRange ((VOID *)Slots[Q], 32);
      }
      AsciiSPrint (L8, sizeof (L8), "VB old %lx now %lx", mVbar, VbNow);
      DrawText (L8, 8, 2170, 4, Pixel (0, 255, 255));
      CleanCache ((UINTN)mFrameBuffer + 2170 * mPitch, (UINTN)40 * mPitch);
    }
    ArmSampleTimer (15);
    __asm__ __volatile__ ("msr daifclr, #2");
    {
      UINT64 Ctl, Frq;
      CHAR8  L7[96];
      volatile UINTN Spin;
      __asm__ __volatile__ ("mrs %0, cntp_ctl_el0" : "=r" (Ctl));
      __asm__ __volatile__ ("mrs %0, cntfrq_el0" : "=r" (Frq));
      AsciiSPrint (L7, sizeof (L7), "ARM t%lx f%lx LR %lx", Ctl, Frq, mEbsLr);
      DrawText (L7, 8, 2210, 4, Pixel (255, 255, 0));
      CleanCache ((UINTN)mFrameBuffer + 2210 * mPitch, (UINTN)40 * mPitch);
      for (Spin = 0; Spin < 300000000; Spin++) {
        __asm__ __volatile__ ("nop");
      }
      {
        UINT64 Ctl2, Ist, Daif, Hpp, Grp, Pmr, Sre;
        UINT32 Isen;
        CHAR8  L9[112];
        __asm__ __volatile__ ("mrs %0, cntp_ctl_el0" : "=r" (Ctl2));
        __asm__ __volatile__ ("mrs %0, daif" : "=r" (Daif));
        __asm__ __volatile__ ("mrs %0, icc_hppir1_el1" : "=r" (Hpp));
        __asm__ __volatile__ ("mrs %0, icc_igrpen1_el1" : "=r" (Grp));
        __asm__ __volatile__ ("mrs %0, icc_pmr_el1" : "=r" (Pmr));
        __asm__ __volatile__ ("mrs %0, icc_sre_el1" : "=r" (Sre));
        Isen = *(volatile UINT32 *)(UINTN)0x16090000ULL;   // GICR_ISENABLER0
        Ist  = (Ctl2 >> 2) & 1;
        AsciiSPrint (L9, sizeof (L9), "TST c%lx i%lx g%x h%lx p%lx m%lx s%lx d%lx",
                     Ctl2, Ist, Isen, Hpp, Grp, Pmr, Sre, Daif);
        DrawText (L9, 8, 2290, 4, Pixel (0, 255, 0));
        CleanCache ((UINTN)mFrameBuffer + 2290 * mPitch, (UINTN)44 * mPitch);
      }
      {
        UINT32 Dctl, Dctl2, Typer = 0, Isen2 = 0;
        UINTN  Frame = 0xFF;
        UINTN  Fi;
        CHAR8  LA[112];
        Dctl  = *(volatile UINT32 *)(UINTN)0x16000000ULL;   // GICD_CTLR
        // With DS=1 the group enable is bit0; also set bit1 for the two-state layout.
        *(volatile UINT32 *)(UINTN)0x16000000ULL = Dctl | 3U;
        do {
          Dctl2 = *(volatile UINT32 *)(UINTN)0x16000000ULL;
        } while ((Dctl2 & (1U << 31)) != 0);   // wait for RWP to clear
        for (Fi = 0; Fi < 8; Fi++) {
          UINT64 Rd = 0x16080000ULL + Fi * 0x40000ULL;
          UINT64 Sgi = Rd + 0x10000ULL;
          UINT32 T = *(volatile UINT32 *)(UINTN)(Rd + 8);
          if ((T == 0) || (T == 0xFFFFFFFFU)) {
            continue;
          }
          *(volatile UINT32 *)(UINTN)(Sgi + 0x100) = 1U << 14;
          if ((*(volatile UINT32 *)(UINTN)(Sgi + 0x100) & ((1U << 14) | (1U << 30))) != 0) {
            Frame = Fi; Typer = T;
            Isen2 = *(volatile UINT32 *)(UINTN)(Sgi + 0x100);
            break;
          }
        }
        AsciiSPrint (LA, sizeof (LA), "GIC f%u c%x>%x t%x i%x",
                     (UINT32)Frame, Dctl, Dctl2, Typer, Isen2);
        DrawText (LA, 8, 2330, 4, Pixel (0, 255, 255));
        CleanCache ((UINTN)mFrameBuffer + 2330 * mPitch, (UINTN)44 * mPitch);
      }
      ArmSampleTimer (15);
      for (Spin = 0; Spin < 300000000; Spin++) {
        __asm__ __volatile__ ("nop");
      }
    }
  }

  {
    CHAR8  L6[96];
    AsciiSPrint (L6, sizeof (L6), "RET S%x N%u", (UINT32)Status, (UINT32)mEbsCalls);
    DrawText (L6, 8, 1530, 5, (Status == EFI_SUCCESS) ? Pixel (0, 255, 0) : Pixel (255, 0, 0));
    CleanCache ((UINTN)mFrameBuffer + 1530 * mPitch, (UINTN)50 * mPitch);
  }
  Paint (MARK_SIZE * 5, 0, 0, 255, 165, 0);        // orange: EBS returned to caller

  // Green square = this EBS call returned EFI_SUCCESS, red = failure.
  PaintRect (MARK_SIZE * 7 + (mEbsCalls - 1) * 28, 16, 24, 24,
             (Status == EFI_SUCCESS) ? 0 : 255,
             (Status == EFI_SUCCESS) ? 255 : 0,
             0);

  {
    CHAR8  Line[64];
    AsciiSPrint (Line, sizeof (Line), "EBS %u S%x", (UINT32)mEbsCalls, (UINT32)Status);
    DrawText (Line, 8, 1000, 4, Pixel (255, 255, 255));
    CleanCache ((UINTN)mFrameBuffer + 1000 * mPitch,
                (UINTN)40 * mPitch);
  }

  return Status;
}

STATIC
VOID
ExceptionMarker (
  VOID
  )
{
  UINT64  Esr;
  UINT64  Elr;
  UINT64  Far;
  UINT64  Spsr;
  CHAR8   Line[128];

  UINT64  X23;
  UINT64  X22;
  UINT64  X21;
  UINT64  X19;
  UINT64  Ttbr1;
  UINT32  Prev0 = 0;
  UINT32  Prev1 = 0;
  __asm__ __volatile__ ("mov %0, x23" : "=r" (X23));
  __asm__ __volatile__ ("mov %0, x22" : "=r" (X22));
  __asm__ __volatile__ ("mov %0, x21" : "=r" (X21));
  __asm__ __volatile__ ("mov %0, x19" : "=r" (X19));
  __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (Ttbr1));
  __asm__ __volatile__ ("mrs %0, esr_el1"  : "=r" (Esr));
  __asm__ __volatile__ ("mrs %0, elr_el1"  : "=r" (Elr));
  __asm__ __volatile__ ("mrs %0, far_el1"  : "=r" (Far));
  __asm__ __volatile__ ("mrs %0, spsr_el1" : "=r" (Spsr));

  PaintRect (0, 1580, mWidth, 580, 160, 0, 0);
  AsciiSPrint (Line, sizeof (Line), "EXC ESR %lx", Esr);
  DrawText (Line, 8, 1600, 6, Pixel (255, 255, 255));
  {
    UINTN  I;
    UINTN  Owner = MAX_UINTN;
    for (I = 0; I < mPeRecordCount; I++) {
      if ((Elr >= mPeRecords[I].Base) && (Elr < mPeRecords[I].Base + mPeRecords[I].Size)) {
        Owner = I;
      }
    }
    if (Owner != MAX_UINTN) {
      AsciiSPrint (Line, sizeof (Line), "ELR %lx %a +%lx", Elr,
                   mPeRecords[Owner].Name, Elr - mPeRecords[Owner].Base);
    } else {
      AsciiSPrint (Line, sizeof (Line), "ELR %lx", Elr);
    }
  }
  DrawText (Line, 8, 1660, 6, Pixel (255, 255, 255));
  AsciiSPrint (Line, sizeof (Line), "FAR %lx SPSR %lx", Far, Spsr);
  DrawText (Line, 8, 1720, 6, Pixel (255, 255, 255));

  // Identify the faulting image, the faulting instruction and the FAR owner.
  ProbeFaultImage (Elr, 8, 1800);
  {
    CHAR8  L2[128];
    UINT32 Insn = 0;
    UINTN  J;
    if ((Elr & 0xFFF) <= 0xFFC) {
      Insn = *(volatile UINT32 *)(UINTN)Elr;
    }
    AsciiSPrint (L2, sizeof (L2), "INS %x", Insn);
    DrawText (L2, 8, 1840, 5, Pixel (255, 255, 255));

    AsciiSPrint (L2, sizeof (L2), "FARM none");
    if ((mSavedMapSize != 0) && (mSavedDescSize != 0)) {
      for (J = 0; J < mSavedMapSize / mSavedDescSize; J++) {
        EFI_MEMORY_DESCRIPTOR *D = (EFI_MEMORY_DESCRIPTOR *)(mMapBuffer + J * mSavedDescSize);
        if ((Far >= D->PhysicalStart) && (Far < D->PhysicalStart + D->NumberOfPages * EFI_PAGE_SIZE)) {
          AsciiSPrint (L2, sizeof (L2), "FARM t%u %lx %luM",
                       (UINT32)D->Type, (UINT64)D->PhysicalStart,
                       (UINT64)((D->NumberOfPages * EFI_PAGE_SIZE) >> 20));
          break;
        }
      }
    }
    DrawText (L2, 8, 1880, 5, Pixel (255, 255, 255));

    AsciiSPrint (L2, sizeof (L2), "PDB %a TD %x CK %x", mFaultPdb, mFaultTds, mFaultCk);
    DrawText (L2, 8, 1920, 4, Pixel (255, 255, 255));
    AsciiSPrint (L2, sizeof (L2), "R23 %lx R22 %lx R21 %lx R19 %lx", X23, X22, X21, X19);
    DrawText (L2, 8, 1950, 4, Pixel (255, 255, 255));
    if ((Elr & 0xFFF) > 0xF) {
      Prev0 = *(volatile UINT32 *)(UINTN)(Elr - 16);
      Prev1 = *(volatile UINT32 *)(UINTN)(Elr - 12);
    }
    AsciiSPrint (L2, sizeof (L2), "PREV %x %x T1 %lx E %lx", Prev0, Prev1, Ttbr1, mEbsTtbr1);
    DrawText (L2, 8, 1980, 4, Pixel (255, 255, 255));
    __asm__ __volatile__ ("mrs %0, mpidr_el1" : "=r" (X22));   // reuse X22 for MPIDR
    AsciiSPrint (L2, sizeof (L2), "CPU %lx EB %u S%x SV %u S%x",
                 X22, (UINT32)mEbsCalls, (UINT32)mEbsStatus,
                 mSvamCalls, (UINT32)mSvamStatus);
    DrawText (L2, 8, 2010, 4, Pixel (255, 255, 255));
    AsciiSPrint (L2, sizeof (L2), "SI %u %lx %lx %lx %lx", mSiCount,
                 mSiStatus[0], mSiStatus[1], mSiStatus[2], mSiStatus[3]);
    DrawText (L2, 8, 2040, 4, Pixel (255, 255, 255));
    AsciiSPrint (L2, sizeof (L2), "FB %lx VB %lx DW %x G %x %x", mFrameBuffer, mVbar,
                 (UINT32)(*(volatile UINT32 *)(UINTN)(UINT64)(UINTN)DrawText),
                 mTextGuard, mIrqGuard);
    DrawText (L2, 8, 2070, 4, Pixel (255, 255, 255));
  }
  CleanCache ((UINTN)mFrameBuffer + 1580 * mPitch, (UINTN)600 * mPitch);

  for (;;) {
    __asm__ __volatile__ ("wfi");
  }
}

STATIC UINT64  mSamples[8];
STATIC UINTN   mSampleCount;

__attribute__ ((naked, used))
VOID
IrqEntry (
  VOID
  )
{
  __asm__ __volatile__ (
    "sub sp, sp, #176\n"
    "stp x0,  x1,  [sp, #0]\n"
    "stp x2,  x3,  [sp, #16]\n"
    "stp x4,  x5,  [sp, #32]\n"
    "stp x6,  x7,  [sp, #48]\n"
    "stp x8,  x9,  [sp, #64]\n"
    "stp x10, x11, [sp, #80]\n"
    "stp x12, x13, [sp, #96]\n"
    "stp x14, x15, [sp, #112]\n"
    "stp x16, x17, [sp, #128]\n"
    "str x18, [sp, #144]\n"
    "str x30, [sp, #152]\n"
    "bl IrqHandler\n"
    "ldp x0,  x1,  [sp, #0]\n"
    "ldp x2,  x3,  [sp, #16]\n"
    "ldp x4,  x5,  [sp, #32]\n"
    "ldp x6,  x7,  [sp, #48]\n"
    "ldp x8,  x9,  [sp, #64]\n"
    "ldp x10, x11, [sp, #80]\n"
    "ldp x12, x13, [sp, #96]\n"
    "ldp x14, x15, [sp, #112]\n"
    "ldp x16, x17, [sp, #128]\n"
    "ldr x18, [sp, #144]\n"
    "ldr x30, [sp, #152]\n"
    "add sp, sp, #176\n"
    "eret\n"
    );
}

STATIC
VOID
ArmSampleTimer (
  IN UINT64  Seconds100
  )
{
  UINT64  Freq;
  UINT64  GicrRd = 0x16080000ULL;
  UINT64  Gicr = GicrRd + 0x10000;
  UINT64  Ticks;
  UINT32  Wak;

  // Wake the redistributor and enable Group1 delivery at EL1.
  Wak = *(volatile UINT32 *)(UINTN)(GicrRd + 0x14);
  *(volatile UINT32 *)(UINTN)(GicrRd + 0x14) = Wak & ~2U;
  while ((*(volatile UINT32 *)(UINTN)(GicrRd + 0x14) & 4U) != 0) {
  }
  __asm__ __volatile__ ("msr icc_pmr_el1, %0" :: "r" ((UINT64)0xF0));
  __asm__ __volatile__ ("msr icc_igrpen1_el1, %0" :: "r" ((UINT64)1));

  *(volatile UINT32 *)(UINTN)(Gicr + 0x100)       = (1U << 14) | (1U << 30);
  *(volatile UINT8  *)(UINTN)(Gicr + 0x400 + 14)  = 0x00;

  __asm__ __volatile__ ("mrs %0, cntfrq_el0" : "=r" (Freq));
  if (Freq == 0) {
    Freq = 19200000;
  }
  Ticks = (Freq / 100) * Seconds100;
  if (Ticks > (Freq / 20)) {
    Ticks = Freq / 20;
  }
  __asm__ __volatile__ ("msr cntp_tval_el0, %0" :: "r" (Ticks));
  __asm__ __volatile__ ("msr cntp_ctl_el0, %0"  :: "r" ((UINT64)1));
}

__attribute__ ((used, noinline))
VOID
IrqHandler (
  VOID
  )
{
  UINT64  Elr;
  UINT64  Iar;
  CHAR8   Line[96];

  __asm__ __volatile__ ("mrs %0, icc_iar1_el1" : "=r" (Iar));

  if ((Iar & 0xFFFFFF) < 32) {
    __asm__ __volatile__ ("mrs %0, elr_el1" : "=r" (Elr));
    mSamples[mSampleCount & 7] = Elr;
    mSampleCount++;
    PaintRect (0, 2250, 1600, 180, 0, 0, 0);
    AsciiSPrint (Line, sizeof (Line), "H %u I%x ELR %lx", (UINT32)mSampleCount,
                 (UINT32)(Iar & 0xFFFFFF), Elr);
    if (mSampleCount <= 2) {
      CHAR8  Lw[128];
      UINT32 W0 = 0, W1 = 0, W2 = 0, W3 = 0;
      if ((Elr & 0xFFF) >= 0x10) {
        W0 = *(volatile UINT32 *)(UINTN)(Elr - 8);
        W1 = *(volatile UINT32 *)(UINTN)(Elr - 4);
        W2 = *(volatile UINT32 *)(UINTN)Elr;
        W3 = *(volatile UINT32 *)(UINTN)(Elr + 4);
      }
      AsciiSPrint (Lw, sizeof (Lw), "E %x %x %x %x", W0, W1, W2, W3);
      DrawText (Lw, 8, 2180, 4, Pixel (255, 128, 0));
      CleanCache ((UINTN)mFrameBuffer + 2180 * mPitch, (UINTN)40 * mPitch);
    }
    DrawText (Line, 8, 2270, 4, Pixel (255, 255, 255));
    CleanCache ((UINTN)mFrameBuffer + 2250 * mPitch, (UINTN)200 * mPitch);
    ArmSampleTimer (15);          // 0.15 s between samples
  }

  __asm__ __volatile__ ("msr icc_eoir1_el1, %0" :: "r" (Iar));
}

STATIC
__attribute__((unused)) EFI_STATUS
EFIAPI
HookStartImage (
  IN  EFI_HANDLE  ImageHandle,
  OUT UINTN       *ExitDataSize,
  OUT CHAR16      **ExitData
  )
{
  EFI_STATUS  Status;
  UINT64      Mpidr;

  if (mOriginalStartImage == NULL) {
    return EFI_UNSUPPORTED;
  }
  Status = mOriginalStartImage (ImageHandle, ExitDataSize, ExitData);
  if (mSiCount < 8) {
    __asm__ __volatile__ ("mrs %0, mpidr_el1" : "=r" (Mpidr));
    mSiStatus[mSiCount] = Status;
    mSiMpidr[mSiCount]  = Mpidr;
    mSiCount++;
  }
  return Status;
}

STATIC
VOID
InstallExceptionMarker (
  VOID
  )
{
  UINT64  Vbar;
  UINT64  Handler = (UINT64)(UINTN)ExceptionMarker;
  UINT32  Code[5];
  UINTN   Pull;
  UINT32  *Sync;
  UINT32  *Serr;

  __asm__ __volatile__ ("mrs %0, vbar_el1" : "=r" (Vbar));
  if (Vbar == 0) {
    return;
  }

  Code[0] = 0xD2800000U | ((UINT32)(Handler & 0xFFFF) << 5) | 16;
  Code[1] = 0xF2A00000U | ((UINT32)((Handler >> 16) & 0xFFFF) << 5) | 16;
  Code[2] = 0xF2C00000U | ((UINT32)((Handler >> 32) & 0xFFFF) << 5) | 16;
  Code[3] = 0xF2E00000U | ((UINT32)((Handler >> 48) & 0xFFFF) << 5) | 16;
  Code[4] = 0xD61F0200U;    // br x16

  Sync = (UINT32 *)(UINTN)(Vbar + 0x200);
  Serr = (UINT32 *)(UINTN)(Vbar + 0x380);
  mVbar = Vbar;
  for (Pull = 0; Pull < 5; Pull++) {
    Sync[Pull] = Code[Pull];
    Serr[Pull] = Code[Pull];
  }
  CleanCache ((UINTN)Sync, 32);
  CleanCache ((UINTN)Serr, 32);
  InvalidateInstructionCacheRange ((VOID *)(UINTN)Sync, 32);
  InvalidateInstructionCacheRange ((VOID *)(UINTN)Serr, 32);
  DEBUG ((DEBUG_WARN, "MJT_EXCVEC vbar=%lx handler=%lx\n", Vbar, Handler));
}

EFI_STATUS
EFIAPI
EbsMarkerEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                    Status;
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop;
  EFI_EVENT                     Event;

  InstallExceptionMarker ();
  mTextGuard = *(volatile UINT32 *)(UINTN)(UINT64)(UINTN)DrawText;
  mIrqGuard  = *(volatile UINT32 *)(UINTN)(UINT64)(UINTN)IrqEntry;
  CopyMem (mIrqEntryBackup, (VOID *)(UINTN)IrqEntry, sizeof (mIrqEntryBackup));

  mOriginalStartImage = gBS->StartImage;

  mOriginalExitBootServices = gBS->ExitBootServices;
  if (mOriginalExitBootServices != NULL) {
    gBS->ExitBootServices = HookExitBootServices;
    // Windows validates the table header CRC before it trusts the table.
    gBS->Hdr.CRC32 = 0;
    gBS->CalculateCrc32 ((UINT8 *)gBS, sizeof (EFI_BOOT_SERVICES), &gBS->Hdr.CRC32);
  }

  mOriginalSvam = gRT->SetVirtualAddressMap;
  if (mOriginalSvam != NULL) {
    gRT->SetVirtualAddressMap = HookedSvam;
    gRT->Hdr.CRC32 = 0;
    gBS->CalculateCrc32 ((UINT8 *)gRT, sizeof (EFI_RUNTIME_SERVICES), &gRT->Hdr.CRC32);
  }

  Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (EFI_ERROR (Status) || Gop == NULL || Gop->Mode == NULL || Gop->Mode->Info == NULL) {
    return EFI_SUCCESS;
  }

  if (Gop->Mode->Info->PixelFormat == PixelBlueGreenRedReserved8BitPerColor) {
    mBlueFormat = TRUE;
  } else if (Gop->Mode->Info->PixelFormat == PixelRedGreenBlueReserved8BitPerColor) {
    mBlueFormat = FALSE;
  } else {
    return EFI_SUCCESS;
  }

  mFrameBuffer = (UINT8 *)(UINTN)Gop->Mode->FrameBufferBase;
  mPitch       = Gop->Mode->Info->PixelsPerScanLine * 4;
  mWidth       = Gop->Mode->Info->HorizontalResolution;
  mHeight      = Gop->Mode->Info->VerticalResolution;

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  ReadyNotify,
                  NULL,
                  &gEfiEventReadyToBootGuid,
                  &Event
                  );
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  ExitNotify,
                  NULL,
                  &gEfiEventExitBootServicesGuid,
                  &Event
                  );
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  VirtualNotify,
                  NULL,
                  &gEfiEventVirtualAddressChangeGuid,
                  &Event
                  );
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  DEBUG ((DEBUG_WARN, "MJT_EBS_MARKER gop=%p base=%lx pitch=%u %ux%u blue=%u\n",
          Gop, (UINT64)Gop->Mode->FrameBufferBase, mPitch, mWidth, mHeight, mBlueFormat));
  return EFI_SUCCESS;
}