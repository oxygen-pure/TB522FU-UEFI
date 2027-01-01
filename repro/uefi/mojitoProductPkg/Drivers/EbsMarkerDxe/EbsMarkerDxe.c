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
#include <Protocol/MemoryAttribute.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/BlockIo.h>
#include <Guid/EventGroup.h>
#include <Guid/FileInfo.h>
#include <Guid/FileSystemInfo.h>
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

// 1 = forward winload's SetVirtualAddressMap into the firmware implementation
//     (test whether it still hangs with asserts disabled), 0 = fake success.
#ifndef SVAM_FORWARD
#define SVAM_FORWARD  1
#endif

STATIC UINT8   *mFrameBuffer;
STATIC UINT32   mPitch;
STATIC UINT32   mWidth;
STATIC UINT32   mHeight;
STATIC BOOLEAN  mBlueFormat;
STATIC EFI_EXIT_BOOT_SERVICES  mOriginalExitBootServices;
STATIC EFI_SET_VIRTUAL_ADDRESS_MAP mOriginalSvam;
STATIC UINT64 mEbsTtbr1;
STATIC UINT64 mVbar;

// Version-specific winload/ntoskrnl locations.  Windows 11 26100.6584 (old
// WinPE), 26300 (official Setup media, winload 26100.9444) and the
// 2026-12 update (winload/kernel 26100.10248) have different PE layouts;
// all addresses below were verified against the respective binaries.
typedef struct {
  CONST CHAR8  *Name;
  UINT32       RetRva;        // EBS return site (cmp w19,#1)
  UINT32       RestoreRva;    // post-EBS context restore call
  UINT32       RestoreWord;   // expected bl encoding at RestoreRva
  UINT32       PreSwitchRva;  // pre-EBS context switch call
  UINT32       PreSwitchWord; // expected bl encoding at PreSwitchRva
  UINT32       SwitchFnRva;   // context switch helper target
  UINT32       SvamRva;       // ldr x8,[..]; mov x15,x8 at +4
  UINT32       OptFnRva;      // RtlQueryFeatureConfiguration prologue
  UINT32       ProbeWord2Rva; // optional debug word (0 = none)
  UINT32       WalkerRva;     // bl page-table walker in final trampoline
  UINT32       WalkerWord;    // expected bl encoding
  UINT32       CtxDOff;       // loader context D offset
  UINT32       F7Off;         // final jump target (ntos entry) global
  UINT32       StkOff;        // handoff stack global
  UINT32       BootOptOff;    // boot-option store (old diagnostics only)
  UINT32       NtosEntryRva;  // ntoskrnl PE entry RVA
  UINT32       NtosAmu1Rva;   // cbz w8 -> b skip (AMCNTENSET0 read)
  UINT32       NtosAmu2Rva;   // tbz w8,#8 -> b skip (AMUSERENR access)
  BOOLEAN      NtosBcStub;    // old-layout bugcheck print stub valid
} WL_LAYOUT;

STATIC WL_LAYOUT  mLayoutOld = {
  "old", 0x173C4, 0x173D4, 0x9400B653U, 0x173A4, 0x9400B65FU, 0x44D20,
  0x17A10, 0x5C290, 0x16FC4, 0x20EC4, 0x9406A285U,
  0x31F420, 0x31F738, 0x31F578, 0x31E520,
  0xA87BA0, 0x48C0F4, 0x49E7A0, TRUE
};
STATIC WL_LAYOUT  mLayoutNew = {
  "new", 0x17534, 0x17544, 0x9400C737U, 0x17514, 0x9400C743U, 0x49220,
  0x17B78, 0x609C8, 0, 0x2166C, 0x9406C6C7U,
  0x338B80, 0x338E98, 0x338CD8, 0,
  0xAA2B90, 0x487DE4, 0x49A770, FALSE
};
STATIC WL_LAYOUT  mLayoutNew10248 = {
  "new10248", 0x177F4, 0x17804, 0x9400C87BU, 0x177D4, 0x9400C887U, 0x499F0,
  0x17E38, 0x612B0, 0, 0x226AC, 0x9406D3D3U,
  0x33C600, 0x33C8F8, 0x33C758, 0,
  0xAB6F20, 0x48CD94, 0x4A0DA0, FALSE
};
STATIC WL_LAYOUT *mWlLayout;
STATIC UINT64     mWlBase;

STATIC
BOOLEAN
IsWinloadPe (
  IN UINT64  Base
  )
{
  UINT32  Lf;
  UINT32  SoI;

  if ((Base == 0) || ((Base & 0xFFF) != 0)) {
    return FALSE;
  }
  if (*(volatile UINT16 *)(UINTN)Base != 0x5A4D) {
    return FALSE;
  }
  Lf = *(volatile UINT32 *)(UINTN)(Base + 0x3C);
  if ((Lf < 0x40) || (Lf > 0x1000)) {
    return FALSE;
  }
  if (*(volatile UINT32 *)(UINTN)(Base + Lf) != 0x00004550U) {
    return FALSE;
  }
  SoI = *(volatile UINT32 *)(UINTN)(Base + Lf + 24 + 56);
  return (SoI >= 0x20000) && (SoI <= 0x800000);
}

STATIC
VOID
DetectWinloadLayout (
  IN UINT64  Lr
  )
{
  WL_LAYOUT  *Trials[3];
  UINTN      Index;

  if (mWlLayout != NULL) {
    return;
  }
  Trials[0] = &mLayoutOld;
  Trials[1] = &mLayoutNew;
  Trials[2] = &mLayoutNew10248;
  for (Index = 0; Index < 3; Index++) {
    WL_LAYOUT  *Lay = Trials[Index];
    UINT64     Wl;

    if ((Lr & 0xFFF) != (Lay->RetRva & 0xFFF)) {
      continue;
    }
    Wl = Lr - Lay->RetRva;
    if (!IsWinloadPe (Wl)) {
      continue;
    }
    if (*(volatile UINT32 *)(UINTN)Lr != 0x7100067FU) {
      continue;
    }
    if (*(volatile UINT32 *)(UINTN)(Wl + Lay->RestoreRva) != Lay->RestoreWord) {
      continue;
    }
    mWlLayout = Lay;
    mWlBase   = Wl;
    return;
  }
}

__attribute__((unused)) VOID MojitoStage (UINT32 N);
STATIC EFI_STATUS EFIAPI HookedSvam (UINTN, UINTN, UINT32, EFI_MEMORY_DESCRIPTOR *);
__attribute__((naked, used)) VOID LocalSwitch (UINT64, UINT64, UINT64, UINT64, UINT64);
__attribute__((naked, used)) UINT64 ProbeD (UINT64, UINT64, UINT64, UINT64, UINT64, UINT64);
STATIC __attribute__((unused)) UINT64 AtS1E1 (UINT64 Va);

STATIC UINT32 mTextGuard;
STATIC UINT32 mIrqGuard;
STATIC UINT8  mIrqEntryBackup[0x60];
STATIC UINT32 mSvamCalls;
STATIC UINT64 mSvamStatus;
STATIC UINT32 mProbeFlag;      // 0x11 installed, 0xEE bad site, 0xDD no pad
STATIC UINT32 mProbeWord;      // site instruction read at install time
STATIC UINT64 mProbeStubOff;   // stub RVA inside winload
STATIC UINT32 mProbeWord2;     // TransferToKernel site word
STATIC EFI_IMAGE_START mOriginalStartImage;
STATIC UINT32 mSiCount;
STATIC UINT64 mSiStatus[8];
STATIC UINT64 mSiMpidr[8];
STATIC UINTN    mActlrPatched;
STATIC UINTN    mAmcntPatched;
STATIC UINTN    mPsciPatched;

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
STATIC UINT8      mRawBlock[65536] __attribute__ ((aligned (4096)));
STATIC EFI_HANDLE mHandles[64];
STATIC EFI_HANDLE mEbsScanHandles[1024];
STATIC UINT32     mEbsSfsLocSt;
STATIC UINT32     mEbsBioLocSt;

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

STATIC UINT32 mMmLogCount;
STATIC UINT64 mMmLastTcr = ~0ULL;
STATIC UINT64 mMmLastT0;
STATIC UINT64 mMmLastT1;
STATIC UINT64 mMmLogTcr[8];
STATIC UINT64 mMmLogT0[8];
STATIC UINT64 mMmLogT1[8];
STATIC UINT32 mMmLogN;
STATIC UINT64 mMmEvtStatus;
STATIC UINT64 mMmSetStatus;
STATIC UINT64 mCapTt[2];      // [0]=caller LR, [1]=loader block argument
STATIC UINT64 mSwCap[5];       // [0..3]=TTBR0,TTBR1,TCR,MAIR; [4]=1 marker
STATIC UINT8  mExcStack[0x8000] __attribute__ ((aligned (16)));
STATIC UINT8  mSvamStack[0x8000] __attribute__ ((aligned (16)));
STATIC UINT8  mSvamMapCopy[0x10000] __attribute__ ((aligned (16)));
typedef struct {
  UINT64  Fn;
  UINT64  T0;
  UINT64  T1;
  UINT64  Tcr;
  UINT64  Sctlr;
  UINT64  Mair;
  UINT64  StackTop;
  UINT64  Status;
  UINT64  Saved[12];
  UINT64  LdT0;
  UINT64  LdT1;
  UINT64  LdTcr;
  UINT64  LdSctlr;
  UINT64  LdMair;
  UINT64  LdDaif;
  UINT64  LdSp;
  UINT64  MarkFn;
  UINT64  MapUse;
} SVAM_CALL_CTX;
STATIC SVAM_CALL_CTX mSvamCtx;
STATIC UINT64 CallSvamFw (UINT64, UINT64, UINT64, UINT64, SVAM_CALL_CTX *);
STATIC UINT64 mFwMm[5];        // firmware TTBR0,TTBR1,TCR,SCTLR,MAIR at EBS
STATIC UINT64 mSwitchBase;     // winload base
STATIC UINT32 mSwPatched;

// Persistent boot diagnostics: NV variables survive a failed/hung handoff so
// the next boot can display the previous boot's last reached stage on screen
// and Windows can read the full record with GetFirmwareEnvironmentVariable.
#define EBS_DIAG_VAR       L"MojitoEbsDiag"
#define EBS_DIAG_PREV_VAR  L"MojitoEbsPrev"
#define EBS_DIAG_BOOT_VAR  L"MojitoEbsBoot"
#define EBS_DIAG_ATTR      (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS)

STATIC EFI_GUID mEbsDiagGuid = {
  0x6D1F8C42, 0x3B7A, 0x4E55, { 0x9C, 0x0D, 0x2A, 0x8E, 0x5F, 0x71, 0xB3, 0xD9 }
};
STATIC CHAR8   mEbsPrevText[384];
STATIC UINT32  mEbsBootNo;
STATIC BOOLEAN mEbsDiagInitDone;
STATIC BOOLEAN mEbsRawLoaded;
STATIC UINT32  mEbsRawBoot;
STATIC BOOLEAN mEbsRawWriteEnabled;

#define EBS_RAW_FILE  L"\\MJEBSDIAG.TXT"
#define EBS_RAW_VAR   L"MojitoEbsRaw"

STATIC EFI_STATUS  mEbsRawLoadSt = EFI_NOT_STARTED;
STATIC EFI_STATUS  mEbsRawStoreSt = EFI_NOT_STARTED;
STATIC UINTN       mEbsRawVolSize;
STATIC UINTN       mEbsSfsCount;
STATIC UINTN       mEbsBioCount;
STATIC UINTN       mEbsWbCount;
STATIC CHAR8       mEbsRawMethod = '?';

STATIC
VOID
EbsRawDiag (
  IN UINT32  Stage,
  IN EFI_STATUS  StoreStatus
  )
{
  CHAR8  Buf[128];
  UINTN  Len;

  Len = AsciiSPrint (
          Buf, sizeof (Buf),
          "stage=%u sfs=%u/%x bio=%u/%x wb=%u m=%c load=%x store=%x size=%lu",
          Stage, (UINT32)mEbsSfsCount, mEbsSfsLocSt,
          (UINT32)mEbsBioCount, mEbsBioLocSt, (UINT32)mEbsWbCount,
          mEbsRawMethod, (UINT32)mEbsRawLoadSt, (UINT32)StoreStatus,
          (UINT64)mEbsRawVolSize);
  gRT->SetVariable (EBS_RAW_VAR, &mEbsDiagGuid, EBS_DIAG_ATTR, Len + 1, Buf);
}

STATIC
EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *
EbsFindRawFs (
  VOID
  )
{
  UINTN                            Count;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  UINT8                            InfoBuf[sizeof (EFI_FILE_SYSTEM_INFO) + 64];
  UINTN                            InfoSize;
  EFI_FILE_SYSTEM_INFO             *Info;

  {
    UINTN  Size = sizeof (mEbsScanHandles);
    EFI_STATUS  LocSt = gBS->LocateHandle (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL,
                                           &Size, mEbsScanHandles);
    mEbsSfsLocSt = (UINT32)LocSt;
    Count = EFI_ERROR (LocSt) ? 0 : Size / sizeof (EFI_HANDLE);
  }
  mEbsSfsCount = Count;
  for (Index = 0; Index < Count; Index++) {
    Fs = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (mEbsScanHandles[Index], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) ||
        (Fs == NULL)) {
      continue;
    }
    Root = NULL;
    if (EFI_ERROR (Fs->OpenVolume (Fs, &Root)) || (Root == NULL)) {
      continue;
    }
    ZeroMem (InfoBuf, sizeof (InfoBuf));
    InfoSize = sizeof (InfoBuf);
    if (!EFI_ERROR (Root->GetInfo (Root, &gEfiFileSystemInfoGuid, &InfoSize, InfoBuf)) &&
        (InfoSize >= sizeof (EFI_FILE_SYSTEM_INFO))) {
      Info = (EFI_FILE_SYSTEM_INFO *)InfoBuf;
      if (!Info->ReadOnly && (Info->VolumeSize >= (7ULL << 20)) &&
          (Info->VolumeSize <= (9ULL << 20))) {
        mEbsRawVolSize = (UINTN)Info->VolumeSize;
        Root->Close (Root);
        return Fs;
      }
    }
    Root->Close (Root);
  }
  return NULL;
}

STATIC
EFI_BLOCK_IO_PROTOCOL *
EbsFindRawBio (
  VOID
  )
{
  UINTN                   Count;
  UINTN                   Index;
  EFI_BLOCK_IO_PROTOCOL   *Bio;
  EFI_BLOCK_IO_PROTOCOL   *Fallback = NULL;

  {
    UINTN  Size = sizeof (mEbsScanHandles);
    EFI_STATUS  LocSt = gBS->LocateHandle (ByProtocol, &gEfiBlockIoProtocolGuid, NULL,
                                           &Size, mEbsScanHandles);
    mEbsBioLocSt = (UINT32)LocSt;
    Count = EFI_ERROR (LocSt) ? 0 : Size / sizeof (EFI_HANDLE);
  }
  mEbsBioCount = Count;
  mEbsWbCount = 0;
  for (Index = 0; Index < Count; Index++) {
    Bio = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (mEbsScanHandles[Index], &gEfiBlockIoProtocolGuid, (VOID **)&Bio)) ||
        (Bio == NULL) || (Bio->Media == NULL) || !Bio->Media->MediaPresent ||
        (Bio->Media->BlockSize < 512) || (Bio->Media->BlockSize > 4096) ||
        Bio->Media->ReadOnly) {
      continue;
    }
    {
      UINT64  Bytes = (Bio->Media->LastBlock + 1) * Bio->Media->BlockSize;
      if ((Bytes >= (4ULL << 20)) && (Bytes <= (16ULL << 20)) &&
          (Bio->Media->LastBlock >= 1)) {
        mEbsWbCount++;
        if ((Bytes >= (7ULL << 20)) && (Bytes <= (9ULL << 20))) {
          mEbsRawVolSize = (UINTN)Bytes;
          return Bio;
        }
        if (Fallback == NULL) {
          Fallback = Bio;
        }
      }
    }
  }
  if (Fallback != NULL) {
    mEbsRawVolSize = (UINTN)((Fallback->Media->LastBlock + 1) * Fallback->Media->BlockSize);
  }
  return Fallback;
}

STATIC
BOOLEAN
EbsRawParse (
  IN  UINT8  *Data,
  IN  UINTN  Size
  )
{
  UINTN  Index;

  if ((Size < 16) || (CompareMem (Data, "MJEBS1 ", 7) != 0)) {
    return FALSE;
  }
  for (Index = 0; Index + 1 < sizeof (mEbsPrevText) && Index < Size &&
                  Data[Index] != 0; Index++) {
    mEbsPrevText[Index] = (CHAR8)Data[Index];
  }
  mEbsPrevText[Index] = 0;
  for (Index = 0; Index + 5 < Size && Data[Index] != 0; Index++) {
    if (CompareMem (Data + Index, "boot=", 5) == 0) {
      UINT32  Value = 0;
      UINTN   Pos = Index + 5;
      while (Pos < Size && Data[Pos] >= '0' && Data[Pos] <= '9') {
        Value = Value * 10 + (UINT32)(Data[Pos] - '0');
        if (Value >= 0x7FFFFFFFU) {
          Value = 0;
          break;
        }
        Pos++;
      }
      mEbsRawBoot = Value;
      break;
    }
  }
  return TRUE;
}

STATIC
VOID
EbsRawLoad (
  VOID
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  EFI_BLOCK_IO_PROTOCOL            *Bio;
  UINTN                            Size;
  EFI_STATUS                       St;
  EFI_STATUS                       SfsSt = EFI_NOT_FOUND;
  BOOLEAN                          BioTried = FALSE;

  mEbsRawLoaded = FALSE;
  mEbsRawBoot   = 0;
  mEbsRawLoadSt = EFI_NOT_STARTED;
  mEbsRawStoreSt = EFI_NOT_STARTED;
  mEbsRawVolSize = 0;
  mEbsSfsCount = 0;
  mEbsBioCount = 0;
  mEbsWbCount = 0;
  mEbsSfsLocSt = 0;
  mEbsBioLocSt = 0;
  mEbsRawMethod = '?';
  ZeroMem (mEbsPrevText, sizeof (mEbsPrevText));

  Fs = EbsFindRawFs ();
  if (Fs != NULL) {
    Root = NULL;
    St = Fs->OpenVolume (Fs, &Root);
    if (!EFI_ERROR (St) && (Root != NULL)) {
      File = NULL;
      St = Root->Open (Root, &File, EBS_RAW_FILE, EFI_FILE_MODE_READ, 0);
      if (!EFI_ERROR (St) && (File != NULL)) {
        ZeroMem (mRawBlock, sizeof (mRawBlock));
        Size = sizeof (mRawBlock) - 1;
        St = File->Read (File, &Size, mRawBlock);
        File->Close (File);
        Root->Close (Root);
        SfsSt = St;
        mEbsRawLoadSt = St;
        if (!EFI_ERROR (St) && EbsRawParse (mRawBlock, Size)) {
          mEbsRawMethod = 'F';
          mEbsRawLoaded = TRUE;
          return;
        }
      } else {
        SfsSt = St;
        Root->Close (Root);
      }
    } else {
      SfsSt = St;
      if (Root != NULL) {
        Root->Close (Root);
      }
    }
  }

  Bio = EbsFindRawBio ();
  if (Bio != NULL) {
    UINTN  BlockSize = Bio->Media->BlockSize;
    BioTried = TRUE;
    ZeroMem (mRawBlock, sizeof (mRawBlock));
    St = Bio->ReadBlocks (Bio, Bio->Media->MediaId, Bio->Media->LastBlock,
                          BlockSize, mRawBlock);
    mEbsRawLoadSt = St;
    if (!EFI_ERROR (St) && EbsRawParse (mRawBlock, BlockSize)) {
      mEbsRawMethod = 'B';
      mEbsRawLoaded = TRUE;
      return;
    }
  }
  if (!BioTried) {
    mEbsRawLoadSt = SfsSt;
  }
}

STATIC
VOID
EbsRawStore (
  IN CONST CHAR8  *Text,
  IN UINTN        Len
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  UINT8                            InfoBuf[sizeof (EFI_FILE_INFO) + 64];
  UINTN                            InfoSize;
  EFI_BLOCK_IO_PROTOCOL            *Bio;
  EFI_STATUS                       St;
  EFI_STATUS                       SfsSt = EFI_NOT_FOUND;

  if (!mEbsRawWriteEnabled || (Text == NULL)) {
    return;
  }
  mEbsRawStoreSt = EFI_NOT_FOUND;
  mEbsSfsCount = 0;
  mEbsBioCount = 0;
  mEbsWbCount = 0;

  Fs = EbsFindRawFs ();
  if (Fs != NULL) {
    Root = NULL;
    St = Fs->OpenVolume (Fs, &Root);
    if (!EFI_ERROR (St) && (Root != NULL)) {
      File = NULL;
      St = Root->Open (Root, &File, EBS_RAW_FILE,
                       EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
      if (!EFI_ERROR (St) && (File != NULL)) {
        ZeroMem (InfoBuf, sizeof (InfoBuf));
        InfoSize = sizeof (InfoBuf);
        St = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, InfoBuf);
        if (!EFI_ERROR (St) && (InfoSize >= sizeof (EFI_FILE_INFO))) {
          ((EFI_FILE_INFO *)InfoBuf)->FileSize = 0;
          St = File->SetInfo (File, &gEfiFileInfoGuid, InfoSize, InfoBuf);
        }
        if (!EFI_ERROR (St)) {
          UINTN  WriteSize = Len;
          St = File->Write (File, &WriteSize, (VOID *)Text);
          if (!EFI_ERROR (St) && (WriteSize != Len)) {
            St = EFI_DEVICE_ERROR;
          }
        }
        if (!EFI_ERROR (St)) {
          St = File->Flush (File);
        }
        File->Close (File);
        Root->Close (Root);
        SfsSt = St;
        mEbsRawStoreSt = St;
        if (!EFI_ERROR (St)) {
          mEbsRawMethod = 'F';
          return;
        }
      } else {
        SfsSt = St;
        Root->Close (Root);
      }
    } else {
      SfsSt = St;
      if (Root != NULL) {
        Root->Close (Root);
      }
    }
  }

  Bio = EbsFindRawBio ();
  if (Bio != NULL) {
    UINTN  BlockSize = Bio->Media->BlockSize;
    if (Len < BlockSize) {
      ZeroMem (mRawBlock, sizeof (mRawBlock));
      CopyMem (mRawBlock, Text, Len);
      St = Bio->WriteBlocks (Bio, Bio->Media->MediaId, Bio->Media->LastBlock,
                              BlockSize, mRawBlock);
      if (!EFI_ERROR (St)) {
        St = Bio->FlushBlocks (Bio);
      }
      mEbsRawStoreSt = St;
      if (!EFI_ERROR (St)) {
        mEbsRawMethod = 'B';
        return;
      }
    }
  }
  if (!EFI_ERROR (SfsSt)) {
    mEbsRawStoreSt = EFI_DEVICE_ERROR;
  } else if (SfsSt != EFI_NOT_FOUND) {
    mEbsRawStoreSt = SfsSt;
  }
}

STATIC
VOID
EbsDiagInit (
  VOID
  )
{
  UINT32      Boot = 0;
  UINTN       Size = sizeof (Boot);
  UINTN       PrevSize;
  EFI_STATUS  St;

  if (mEbsDiagInitDone) {
    return;
  }

  St = gRT->GetVariable (EBS_DIAG_BOOT_VAR, &mEbsDiagGuid, NULL, &Size, &Boot);
  if (St == EFI_UNSUPPORTED) {
    /* Runtime variable services are not dispatched yet; retry at the next event. */
    mEbsDiagInitDone = FALSE;
    return;
  }
  if (mEbsRawLoaded) {
    mEbsBootNo = mEbsRawBoot + 1;
  } else {
    if (EFI_ERROR (St) || (Size != sizeof (Boot)) || (Boot >= 0x7FFFFFFFU)) {
      Boot = 0;
    }
    Boot++;
    mEbsBootNo = Boot;
  }
  mEbsDiagInitDone = TRUE;
  {
    UINT32  BootValue = mEbsBootNo;
    gRT->SetVariable (EBS_DIAG_BOOT_VAR, &mEbsDiagGuid, EBS_DIAG_ATTR,
                      sizeof (BootValue), &BootValue);
  }

  if (mEbsRawLoaded) {
    if (mEbsPrevText[0] != 0) {
      UINTN  PrevLen = 0;
      while ((PrevLen + 1 < sizeof (mEbsPrevText)) && (mEbsPrevText[PrevLen] != 0)) {
        PrevLen++;
      }
      gRT->SetVariable (EBS_DIAG_PREV_VAR, &mEbsDiagGuid, EBS_DIAG_ATTR,
                        PrevLen + 1, mEbsPrevText);
    }
  } else {
    ZeroMem (mEbsPrevText, sizeof (mEbsPrevText));
    PrevSize = sizeof (mEbsPrevText) - 1;
    St = gRT->GetVariable (EBS_DIAG_VAR, &mEbsDiagGuid, NULL, &PrevSize, mEbsPrevText);
    if (!EFI_ERROR (St) && (PrevSize > 0)) {
      if (PrevSize >= sizeof (mEbsPrevText)) {
        PrevSize = sizeof (mEbsPrevText) - 1;
      }
      mEbsPrevText[PrevSize] = 0;
      {
        UINTN  I;
        for (I = 0; I < PrevSize; I++) {
          if (mEbsPrevText[I] == 0) {
            PrevSize = I;
            break;
          }
        }
      }
      mEbsPrevText[PrevSize] = 0;
      gRT->SetVariable (EBS_DIAG_PREV_VAR, &mEbsDiagGuid, EBS_DIAG_ATTR,
                        PrevSize + 1, mEbsPrevText);
    }
  }
}

STATIC
VOID
EbsDiagWrite (
  IN UINT32  Stage
  )
{
  CHAR8  Buf[384];
  UINTN  Len;

  if (!mEbsDiagInitDone) {
    EbsDiagInit ();
  }
  if (!mEbsDiagInitDone) {
    return;
  }
  Len = AsciiSPrint (
          Buf,
          sizeof (Buf),
          "MJEBS1 boot=%u stage=%u lay=%a wl=0x%lx lr=0x%lx ebsc=%u ebst=0x%x "
          "sw=%u swb=0x%lx pf=0x%x pw=0x%x p2=0x%x stub=0x%lx ac=%u am=%u ps=%u "
          "pe=%u svc=%u svs=0x%x si=%u fb=0x%lx vb=0x%lx w=%u h=%u pitch=%u",
          mEbsBootNo,
          Stage,
          (mWlLayout != NULL) ? mWlLayout->Name : "none",
          mWlBase,
          mEbsLr,
          (UINT32)mEbsCalls,
          (UINT32)mEbsStatus,
          (UINT32)mSwPatched,
          mSwitchBase,
          mProbeFlag,
          mProbeWord,
          mProbeWord2,
          mProbeStubOff,
          (UINT32)mActlrPatched,
          (UINT32)mAmcntPatched,
          (UINT32)mPsciPatched,
          (UINT32)mPeRecordCount,
          (UINT32)mSvamCalls,
          (UINT32)mSvamStatus,
          (UINT32)mSiCount,
          (UINT64)(UINTN)mFrameBuffer,
          mVbar,
          mWidth,
          mHeight,
          mPitch
          );
  if (Len >= sizeof (Buf)) {
    Len = sizeof (Buf) - 1;
  }
  gRT->SetVariable (EBS_DIAG_VAR, &mEbsDiagGuid, EBS_DIAG_ATTR, Len + 1, Buf);
  if (mEbsRawWriteEnabled) {
    EbsRawStore (Buf, Len);
    EbsRawDiag (Stage, mEbsRawStoreSt);
  }
}

STATIC
VOID
EbsDiagDrawPrev (
  VOID
  )
{
  CHAR8  Line[400];

  if ((mFrameBuffer == NULL) || (mEbsPrevText[0] == 0)) {
    return;
  }
  AsciiSPrint (Line, sizeof (Line), "PREV %a", mEbsPrevText);
  DrawText (Line, 8, 2320, 2, Pixel (255, 255, 255));
  CleanCache ((UINTN)mFrameBuffer + 2320 * mPitch, (UINTN)40 * mPitch);
}
STATIC UINT64 mApT0[8], mApT1[8], mApTcr[8];
STATIC UINT32 mApN;
STATIC EFI_ALLOCATE_PAGES mOriginalAllocatePages;

STATIC
VOID
EFIAPI
MmLogNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINT64  T0, T1, Tcr;

  __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (T0));
  __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (T1));
  __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (Tcr));
  if ((Tcr == mMmLastTcr) && (T0 == mMmLastT0) && (T1 == mMmLastT1)) {
    return;
  }
  mMmLastTcr = Tcr;
  mMmLastT0  = T0;
  mMmLastT1  = T1;
  if (mMmLogCount < 8) {
    mMmLogTcr[mMmLogCount] = Tcr;
    mMmLogT0[mMmLogCount]  = T0;
    mMmLogT1[mMmLogCount]  = T1;
    mMmLogN++;
  }
  mMmLogCount++;
}

STATIC
VOID
EFIAPI
ReadyNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EbsRawLoad ();
  EbsDiagInit ();
  EbsRawDiag (0, mEbsRawLoadSt);
  mEbsRawWriteEnabled = TRUE;
  EbsDiagWrite (1);
  Paint (0, 0, 0, 255, 255, 255);
  EbsDiagWrite (2);
  {
    EFI_EVENT  LateEvent;
    gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ExitLateNotify, NULL,
                        &gEfiEventExitBootServicesGuid, &LateEvent);
  }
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
  EbsDiagWrite (3);
}

STATIC
__attribute__((unused)) VOID
SetupSampler (
  VOID
  )
{
  UINT64  GicrRd = 0x16080000ULL;
  UINT64  Gicr = GicrRd + 0x10000;
  UINT32  Wak;
  UINTN   Wg = 0;
  UINT32  Dctl;

  Wak = *(volatile UINT32 *)(UINTN)(GicrRd + 0x14);
  *(volatile UINT32 *)(UINTN)(GicrRd + 0x14) = Wak & ~2U;
  while ((*(volatile UINT32 *)(UINTN)(GicrRd + 0x14) & 4U) != 0) {
    if (++Wg > 200000) {
      break;
    }
  }
  __asm__ __volatile__ ("msr icc_pmr_el1, %0" :: "r" ((UINT64)0xF0));
  __asm__ __volatile__ ("msr icc_igrpen1_el1, %0" :: "r" ((UINT64)1));

  Dctl = *(volatile UINT32 *)(UINTN)0x16000000ULL;
  *(volatile UINT32 *)(UINTN)0x16000000ULL = Dctl | 3U;   // DS=1: group enable is bit0

  *(volatile UINT32 *)(UINTN)(Gicr + 0x100)      = (1U << 30);
    *(volatile UINT8  *)(UINTN)(Gicr + 0x400 + 30) = 0x00;
  {
    CHAR8  Lg[64];
    AsciiSPrint (Lg, sizeof (Lg), "G1 c%x i%x",
                 (UINT32)(*(volatile UINT32 *)(UINTN)0x16000000ULL),
                 (UINT32)(*(volatile UINT32 *)(UINTN)(Gicr + 0x100)));
    DrawText (Lg, 8, 1470, 4, Pixel (0, 255, 0));
    CleanCache ((UINTN)mFrameBuffer + 1470 * mPitch, (UINTN)40 * mPitch);
  }
}

STATIC UINT32 EncMovz (UINT32 Rd, UINT32 Imm, UINT32 Hw) {
  return 0xD2800000U | ((Hw & 3U) << 21) | ((Imm & 0xFFFFU) << 5) | (Rd & 0x1FU);
}
STATIC UINT32 EncMovk (UINT32 Rd, UINT32 Imm, UINT32 Hw) {
  return 0xF2800000U | ((Hw & 3U) << 21) | ((Imm & 0xFFFFU) << 5) | (Rd & 0x1FU);
}
STATIC __attribute__((unused)) UINT32 EncMovzW (UINT32 Rd, UINT32 Imm, UINT32 Hw) {
  return 0x52800000U | ((Hw & 3U) << 21) | ((Imm & 0xFFFFU) << 5) | (Rd & 0x1FU);
}
STATIC __attribute__((unused)) UINT32 EncMovkW (UINT32 Rd, UINT32 Imm, UINT32 Hw) {
  return 0x72800000U | ((Hw & 3U) << 21) | ((Imm & 0xFFFFU) << 5) | (Rd & 0x1FU);
}

STATIC const UINT32 mBcStub[] = {
0xAA0003F3U,0xAA0103F4U,0xAA0203F5U,0xAA0303F6U,0xAA0403F7U,0xAA0503F8U,0xAA1E03F9U,0xD10203FFU,0x52800020U,0x97FAE08BU,0x100019C0U,0x97FAE059U,0x100019E1U,0xAA1303E0U,0x9400009EU,0x500019A1U,0xAA1403E0U,0x9400009BU,0x10001981U,0xAA1503E0U,0x94000098U,0x50001941U,0xAA1603E0U,0x94000095U,0x10001921U,0xAA1703E0U,0x94000092U,0x500018E1U,0xAA1803E0U,0x9400008FU,0x100018C1U,0xAA1903E0U,0x9400008CU,0x50001880U,0x97FAE042U,0xD10042BDU,0xB94003A0U,0x9400009DU,0xB94007A0U,0x9400009BU,0xB9400BA0U,0x94000099U,0xB9400FA0U,0x94000097U,0x10001760U,0x97FAE037U,0xB94013A0U,0x94000093U,0xB94017A0U,0x94000091U,0xB9401BA0U,0x9400008FU,0xB9401FA0U,0x9400008DU,0xD29A7289U,0xF2A004A9U,0xCB09033CU,0xD294B409U,0xF2A01AC9U,0x8B090389U,0xF9400136U,0x50001561U,0xAA1603E0U,0x9400006DU,0xD2800017U,0xD294B409U,0xF2A01AC9U,0x8B090389U,0xEB0902DFU,0x54000200U,0xAA1603E0U,0x97F64501U,0x340001A0U,0xF9401ACDU,0xB40000EDU,0xB94042CEU,0xEB0D02BFU,0x54000083U,0x8B0E01AEU,0xEB0E02BFU,0x54000103U,0xF94002D6U,0x910006F7U,0xF10402FFU,0x54FFFDA3U,0x50001320U,0x97FAE00EU,0x1400001EU,0xAA1603F8U,0xAA0D03F6U,0xCB0D01D7U,0x100011E1U,0xAA1603E0U,0x9400004FU,0x500011A1U,0xAA1703E0U,0x9400004CU,0x10001180U,0x97FAE002U,0x7940B301U,0xF9403302U,0xD341FC21U,0xF100C03FU,0x54000049U,0xD2800601U,0x910083E3U,0xD2800004U,0xEB01009FU,0x540000A2U,0x78647845U,0x38246865U,0x91000484U,0x17FFFFFBU,0x3824687FU,0x910083E0U,0x97FADFF1U,0x14000037U,0x9274CEB3U,0xD2808014U,0xAA1303E0U,0x97F644D0U,0x340001A0U,0x79400260U,0x528B49A1U,0x6B01001FU,0x54000121U,0xB9403E60U,0x7140041FU,0x540000C2U,0x8B00026DU,0xB94001A0U,0x5288AA01U,0x6B01001FU,0x540000E0U,0xD1400673U,0xF1000694U,0x54FFFDE1U,0x50000D60U,0x97FADFDAU,0x14000020U,0xAA0D03F8U,0x10000C61U,0xAA1303E0U,0x9400001DU,0xB9405300U,0x50000C01U,0xAA0003E0U,0x94000019U,0xB9408B00U,0x34000280U,0x8B00026EU,0xB9400DC0U,0x34000220U,0x8B000279U,0x10000B20U,0x97FADFC9U,0x910083E3U,0xD2800004U,0x38646B25U,0x340000C5U,0xF100BC9FU,0x54000082U,0x38246865U,0x91000484U,0x17FFFFFAU,0x3824687FU,0x910083E0U,0x97FADFBDU,0x14000003U,0x100009A0U,0x97FADFBAU,0x14000000U,0xAA1E03FAU,0xAA0003FBU,0xAA0103E0U,0x97FADFB5U,0x910083E1U,0xAA0103E2U,0xD2800785U,0x9AC52766U,0x92400CC6U,0x9100C0C7U,0x91015CC8U,0xF10024DFU,0x9A8890E6U,0x38001446U,0xB4000065U,0xD10010A5U,0x17FFFFF7U,0x3900005FU,0xAA0103E0U,0x97FADFA5U,0xAA1A03FEU,0xD65F03C0U,0xAA1E03FAU,0xAA0003FBU,0x910083E1U,0xAA0103E2U,0x52800385U,0x1AC52766U,0x12000CC6U,0x1100C0C7U,0x11015CC8U,0x710024DFU,0x1A8890E6U,0x38001446U,0x34000065U,0x510010A5U,0x17FFFFF7U,0x52800406U,0x38001446U,0x3900005FU,0xAA0103E0U,0x97FADF8FU,0xAA1A03FEU,0xD65F03C0U,0x55420A0DU,0x45484347U,0x00204B43U,0x20430A0DU,0x0A0D0020U,0x00203150U,0x32500A0DU,0x0A0D0020U,0x00203350U,0x34500A0DU,0x0A0D0020U,0x00203550U,0x524C0A0DU,0x0A0D0020U,0x00203049U,0x31490A0DU,0x0A0D0020U,0x00204648U,0x424D0A0DU,0x0A0D0020U,0x0020534DU,0x4E4D0A0DU,0x0A0D0020U,0x00464E4DU,0x42500A0DU,0x0A0D0020U,0x00205350U,0x4E500A0DU,0x0A0D0020U,0x00464E50U,0x4E500A0DU,0x00000045U
};

STATIC BOOLEAN WriteNtWord (
  UINT64  NtBase, UINT64 K0, UINT64 K1,
  UINT64  FwT0, UINT64 FwT1, UINT64 FwTcr, UINT64 FwSct, UINT64 FwMair,
  UINT64  Rva, UINT32 NewVal, UINT32 ExpectVal
  )
{
  UINT64  Va = NtBase + Rva;
  UINT64  Vp = ProbeD (K0, K1, 0x15B5513511ULL, 0x30D0595DULL,
                       0xFFBB4400ULL, Va);
  if (Vp & 1) {
    return FALSE;
  }
  {
    UINT64  Pa   = Vp & 0x000FFFFFFFFFF000ULL;
    UINT64  Cell = Pa | (Va & 0xFFFULL);
    UINT64  Pf = ProbeD (FwT0, FwT1, FwTcr, FwSct, FwMair, Pa);
    if ((Pf & 1) || (*(volatile UINT32 *)(UINTN)Cell != ExpectVal)) {
      return FALSE;
    }
    *(volatile UINT32 *)(UINTN)Cell = NewVal;
    CleanCache ((UINTN)Cell, 4);
    InvalidateInstructionCacheRange ((VOID *)(UINTN)Cell, 4);
  }
  return TRUE;
}

STATIC BOOLEAN WriteNtWordForce (
  UINT64  NtBase, UINT64 K0, UINT64 K1,
  UINT64  FwT0, UINT64 FwT1, UINT64 FwTcr, UINT64 FwSct, UINT64 FwMair,
  UINT64  Rva, UINT32 NewVal
  )
{
  UINT64  Va = NtBase + Rva;
  UINT64  Vp = ProbeD (K0, K1, 0x15B5513511ULL, 0x30D0595DULL,
                       0xFFBB4400ULL, Va);
  if (Vp & 1) {
    return FALSE;
  }
  {
    UINT64  Pa   = Vp & 0x000FFFFFFFFFF000ULL;
    UINT64  Cell = Pa | (Va & 0xFFFULL);
    UINT64  Pf = ProbeD (FwT0, FwT1, FwTcr, FwSct, FwMair, Pa);
    if (Pf & 1) {
      return FALSE;
    }
    *(volatile UINT32 *)(UINTN)Cell = NewVal;
    CleanCache ((UINTN)Cell, 4);
    InvalidateInstructionCacheRange ((VOID *)(UINTN)Cell, 4);
  }
  return TRUE;
}

#define NT_PROBE_RVA   0xA87D68ULL
#define NT_PROBE_WORD  0xB949A668U

STATIC
__attribute__((unused)) VOID
InstallWinloadProbe (
  VOID
  )
{
  UINT64  Wl;
  UINT64  CtxD;
  WL_LAYOUT  *Lay;
  UINT32  Lfanew;
  UINT32  SoI;
  UINT64  Stub = 0;
  UINT64  P;
  UINT32  *S;
  UINTN   N = 0;
  UINT64  Fb;
  UINT64  Off;
  EFI_MEMORY_ATTRIBUTE_PROTOCOL  *Map = NULL;
  CHAR8   L[96];

  if ((mEbsLr == 0) || (mWlLayout == NULL) || (mWlBase == 0)) {
    return;
  }
  Lay = mWlLayout;
  Wl = mWlBase;
  CtxD = Wl + Lay->CtxDOff;
  mProbeWord = *(volatile UINT32 *)(UINTN)(Wl + Lay->SvamRva + 4);
  mProbeWord2 = (Lay->ProbeWord2Rva != 0) ?
                *(volatile UINT32 *)(UINTN)(Wl + Lay->ProbeWord2Rva) : 0;
  Lfanew = *(volatile UINT32 *)(UINTN)(Wl + 0x3C);
  if ((Lfanew < 0x40) || (Lfanew > 0x1000)) {
    return;
  }
  SoI = *(volatile UINT32 *)(UINTN)(Wl + Lfanew + 24 + 56);
  if ((SoI < 0x20000) || (SoI > 0x800000)) {
    return;
  }
  for (P = Wl + 0x2000; P + 0x80 < Wl + SoI; P += 16) {
    UINTN  I;
    for (I = 0; I < 0x80; I++) {
      if (*(volatile UINT8 *)(UINTN)(P + I) != 0) {
        break;
      }
    }
    if (I == 0x80) {
      Stub = P;
      break;
    }
  }
  if (Stub == 0) {
    mProbeFlag = 0xDD;
    DrawText ("WP no pad", 8, 1560, 4, Pixel (255, 0, 0));
    return;
  }

  {
    EFI_STATUS  Clr = EFI_NOT_FOUND;
    if (!EFI_ERROR (gBS->LocateProtocol (&gEfiMemoryAttributeProtocolGuid, NULL, (VOID **)&Map)) && (Map != NULL)) {
      Clr = Map->ClearMemoryAttributes (Map, Wl, SoI, EFI_MEMORY_RO);
    }
    {
      CHAR8  Lm[64];
      AsciiSPrint (Lm, sizeof (Lm), "MAP %u %x", (Map != NULL) ? 1U : 0U, (UINT32)Clr);
      DrawText (Lm, 8, 1620, 4, Pixel (0, 255, 255));
      CleanCache ((UINTN)mFrameBuffer + 1620 * mPitch, (UINTN)40 * mPitch);
    }
  }

  Fb  = (UINT64)(UINTN)mFrameBuffer;
  Off = 0;
  S = (UINT32 *)(UINTN)Stub;
  // Capture stub: save x20 (loader block) and the caller's LR (x30) into
  // mCapTt[], then execute the displaced `cmp w19,#1` and return.
  {
    UINT64  Cap = (UINT64)(UINTN)mCapTt;
    UINT64  Ret = Wl + Lay->RetRva + 4;
    S[N++] = EncMovz (9, (UINT32)(Cap & 0xFFFF), 0);
    S[N++] = EncMovk (9, (UINT32)((Cap >> 16) & 0xFFFF), 1);
    S[N++] = EncMovk (9, (UINT32)((Cap >> 32) & 0xFFFF), 2);
    S[N++] = EncMovk (9, (UINT32)((Cap >> 48) & 0xFFFF), 3);
    S[N++] = 0xF9000134U;                       // str x20, [x9]
    S[N++] = 0xF94007AAU;                       // ldr x10, [x29, #8]
    S[N++] = 0xF900052AU;                       // str x10, [x9, #8]
    S[N++] = 0x7100067FU;                       // cmp w19, #1
    S[N++] = EncMovz (16, (UINT32)(Ret & 0xFFFF), 0);
    S[N++] = EncMovk (16, (UINT32)((Ret >> 16) & 0xFFFF), 1);
    S[N++] = EncMovk (16, (UINT32)((Ret >> 32) & 0xFFFF), 2);
    S[N++] = EncMovk (16, (UINT32)((Ret >> 48) & 0xFFFF), 3);
    S[N++] = 0xD61F0200U;                       // br x16
  }
  (VOID)Fb;
  (VOID)Off;
  CleanCache (Stub, N * 4);
  InvalidateInstructionCacheRange ((VOID *)(UINTN)Stub, N * 4);

  // Patch the EBS return site so the loader block and caller are captured.
  if (*(volatile UINT32 *)(UINTN)(Wl + Lay->RetRva) == 0x7100067FU) {
    INT64  D2 = (INT64)Stub - (INT64)(Wl + Lay->RetRva);
    UINT32 B2 = 0x14000000U | ((UINT32)((D2 >> 2) & 0x3FFFFFFU));
    *(volatile UINT32 *)(UINTN)(Wl + Lay->RetRva) = B2;
    CleanCache (Wl + Lay->RetRva, 4);
    InvalidateInstructionCacheRange ((VOID *)(UINTN)(Wl + Lay->RetRva), 4);
    DrawText ("CAP EBS", 8, 1270, 4, Pixel (0, 255, 0));
    CleanCache ((UINTN)mFrameBuffer + 1270 * mPitch, (UINTN)40 * mPitch);
  }

  // winload's post-EBS context restore hangs under Gunyah (its context
  // switch touches HCR_EL2/hvc when context[+48] > EL1). We switch to
  // context D ourselves at the end of the EBS hook instead.
  if (*(volatile UINT32 *)(UINTN)(Wl + Lay->RestoreRva) == Lay->RestoreWord) {
    *(volatile UINT32 *)(UINTN)(Wl + Lay->RestoreRva) = 0xD503201FU;
    CleanCache (Wl + Lay->RestoreRva, 4);
    InvalidateInstructionCacheRange ((VOID *)(UINTN)(Wl + Lay->RestoreRva), 4);
  }

  // Snapshot of the winload boot-option store at EBS time, plus loader
  // context diagnostics.  The boot-option store is only valid for the old
  // layout (the new layout's store offset was not mapped offline).
  {
    UINT64  G  = (Lay->BootOptOff != 0) ? (Wl + Lay->BootOptOff) : 0;
    CHAR8   Ls[96];
    if (G != 0) {
      UINT64  P0 = *(volatile UINT64 *)(UINTN)(G + 0x00);
      UINT64  P10 = *(volatile UINT64 *)(UINTN)(G + 0x10);
      UINT64  P50 = *(volatile UINT64 *)(UINTN)(G + 0x50);
      UINT64  P58 = *(volatile UINT64 *)(UINTN)(G + 0x58);
      AsciiSPrint (Ls, sizeof (Ls), "EP %lx %lx %lx %lx T%u/%u E%x/%x",
                   P0, P10, P50, P58,
                   mMmLogCount, mMmLogN,
                   (UINT32)mMmEvtStatus, (UINT32)mMmSetStatus);
      DrawText (Ls, 8, 1150, 4, Pixel (0, 255, 255));
      CleanCache ((UINTN)mFrameBuffer + 1150 * mPitch, (UINTN)40 * mPitch);
    }
    {
      UINT64  T0g = *(volatile UINT64 *)(UINTN)(CtxD + 56);
      UINT64  T1g = *(volatile UINT64 *)(UINTN)(CtxD + 64);
      UINT64  C0  = *(volatile UINT64 *)(UINTN)(CtxD - 0x60);
      UINT64  C8  = *(volatile UINT64 *)(UINTN)(CtxD - 0x60 + 8);
      UINT64  D0  = *(volatile UINT64 *)(UINTN)(CtxD);
      UINT64  D8  = *(volatile UINT64 *)(UINTN)(CtxD + 8);
      AsciiSPrint (Ls, sizeof (Ls), "PG %lx %lx C %lx %lx D %lx %lx",
                   T0g, T1g, C0, C8, D0, D8);
      DrawText (Ls, 8, 1400, 3, Pixel (255, 255, 0));
      AsciiSPrint (Ls, sizeof (Ls), "LV C%x/%x D%x/%x",
                   *(volatile UINT32 *)(UINTN)(CtxD - 0x60 + 48),
                   *(volatile UINT32 *)(UINTN)(CtxD - 0x60 + 52),
                   *(volatile UINT32 *)(UINTN)(CtxD + 48),
                   *(volatile UINT32 *)(UINTN)(CtxD + 52));
      DrawText (Ls, 8, 400, 3, Pixel (255, 200, 0));
      CleanCache ((UINTN)mFrameBuffer + 400 * mPitch, (UINTN)30 * mPitch);
      CleanCache ((UINTN)mFrameBuffer + 1400 * mPitch, (UINTN)30 * mPitch);
      {
        UINT32  Ai;
        for (Ai = 0; (Ai < mApN) && (Ai < 4); Ai++) {
          AsciiSPrint (Ls, sizeof (Ls), "AP%u %lx %lx %lx",
                       Ai, mApT0[Ai], mApT1[Ai], mApTcr[Ai]);
          DrawText (Ls, 8, 450 + Ai * 30, 3, Pixel (255, 128, 128));
          CleanCache ((UINTN)mFrameBuffer + (450 + Ai * 30) * mPitch, (UINTN)30 * mPitch);
        }
        if (mSwCap[4] != 0) {
          AsciiSPrint (Ls, sizeof (Ls), "SW %lx %lx %lx %lx",
                       mSwCap[0], mSwCap[1], mSwCap[2], mSwCap[3]);
          DrawText (Ls, 8, 1440, 3, Pixel (0, 255, 128));
          CleanCache ((UINTN)mFrameBuffer + 1440 * mPitch, (UINTN)30 * mPitch);
        }
        {
          UINT64  Wp = *(volatile UINT64 *)(UINTN)(CtxD - 0x80);
          UINT32  Wv = (Wp != 0) ? *(volatile UINT32 *)(UINTN)Wp : 0xDEAD;
          AsciiSPrint (Ls, sizeof (Ls), "W19 %lx -> %x", Wp, Wv);
          DrawText (Ls, 8, 900 + 4 * 30, 3, Pixel (255, 160, 0));
          CleanCache ((UINTN)mFrameBuffer + 1020 * mPitch, (UINTN)30 * mPitch);
        }
      }
    }
    // NOTE: never dereference arbitrary physical addresses here; the firmware
    // identity map does not cover every DRAM page (level-2 translation faults
    // were hit when probing PA 0xDF168FE0).
  }

  // Simpler route: the boot-option store holds loader-space VAs that the
  // firmware page tables cannot translate.  Make every store lookup report
  // "not found" (STATUS_OBJECT_NAME_NOT_FOUND) so winload falls back to its
  // built-in defaults instead of dereferencing those pointers.
  {
    UINT64  Opt = Wl + Lay->OptFnRva;
    if (*(volatile UINT32 *)(UINTN)Opt == 0xA9BD7BFDU) {
      *(volatile UINT32 *)(UINTN)Opt = 0x52800680U;   // movz w0,#0x34
      *(volatile UINT32 *)(UINTN)(Opt + 4) = 0x72B80000U;   // movk w0,#0xC000,lsl16
      *(volatile UINT32 *)(UINTN)(Opt + 8) = 0xD65F03C0U;   // ret
      CleanCache (Opt, 12);
      InvalidateInstructionCacheRange ((VOID *)(UINTN)Opt, 12);
      mProbeFlag |= 0x100;
      DrawText ("OPT NF", 8, 1210, 4, Pixel (0, 255, 0));
      CleanCache ((UINTN)mFrameBuffer + 1210 * mPitch, (UINTN)40 * mPitch);
    }
  }

  // Skip the huge/cyclic page-table walker called from the final trampoline.
  if (*(volatile UINT32 *)(UINTN)(Wl + Lay->WalkerRva) == Lay->WalkerWord) {
    *(volatile UINT32 *)(UINTN)(Wl + Lay->WalkerRva) = 0xD503201FU;
    CleanCache (Wl + Lay->WalkerRva, 4);
    InvalidateInstructionCacheRange ((VOID *)(UINTN)(Wl + Lay->WalkerRva), 4);
    DrawText ("SKIP WALK", 8, 1270, 4, Pixel (0, 255, 0));
    CleanCache ((UINTN)mFrameBuffer + 1270 * mPitch, (UINTN)40 * mPitch);
  }


  // Redirect winload's SetVirtualAddressMap call site into our hook.
  {
    UINT64  Svam = Wl + Lay->SvamRva;
    if (*(volatile UINT32 *)(UINTN)(Svam + 4) == 0xAA0803EFU) {
      UINT64  Lit = Stub + 0x70;
      UINT64  Hook = (UINT64)(UINTN)HookedSvam;
      INT64   D;
      UINT32  Insn;
      *(volatile UINT64 *)(UINTN)Lit = Hook;
      CleanCache (Lit, 8);
      D = (INT64)Lit - (INT64)Svam;
      Insn = 0x58000000U | ((((UINT32)(D >> 2)) & 0x7FFFFU) << 5) | 15U;
      *(volatile UINT32 *)(UINTN)Svam = Insn;
      *(volatile UINT32 *)(UINTN)(Svam + 4) = 0xD503201FU;
      CleanCache (Svam, 8);
      InvalidateInstructionCacheRange ((VOID *)(UINTN)Svam, 8);
      DrawText ("SVAM redir", 8, 1240, 4, Pixel (255, 0, 255));
      CleanCache ((UINTN)mFrameBuffer + 1240 * mPitch, (UINTN)40 * mPitch);
    }
  }

  // AT-probe the final handoff pointers under both page-table configs:
  // context D and the kernel TCR/SCTLR being switched to at 0x6320.
  {
    UINT64  F7   = *(volatile UINT64 *)(UINTN)(Wl + Lay->F7Off);
    UINT64  Stk  = *(volatile UINT64 *)(UINTN)(Wl + Lay->StkOff);
    UINT64  T0g  = *(volatile UINT64 *)(UINTN)(CtxD + 56);
    UINT64  T1g  = *(volatile UINT64 *)(UINTN)(CtxD + 64);
    UINT64  D0   = *(volatile UINT64 *)(UINTN)(CtxD + 56);
    UINT64  D1   = *(volatile UINT64 *)(UINTN)(CtxD + 64);
    UINT64  Dt   = *(volatile UINT64 *)(UINTN)(CtxD + 72);
    UINT64  Ds   = *(volatile UINT64 *)(UINTN)(CtxD + 8);
    UINT64  Dm   = *(volatile UINT64 *)(UINTN)(CtxD + 80);
    UINT64  Pte  = 0xFFFFF6FB7DBEDF68ULL;
    UINT64  As = 0, Af = 0, Ap = 0, Bs = 0, Bf = 0, Bp = 0;
    CHAR8   La[128];
    if ((F7 != 0) && (Stk != 0) && (D0 != 0) && (D1 != 0)) {
      UINT64  K0 = (T0g != 0) ? T0g : D0;
      UINT64  K1 = (T1g != 0) ? T1g : D1;
      As = ProbeD (D0, D1, Dt, Ds, Dm, Stk);
      Af = ProbeD (D0, D1, Dt, Ds, Dm, F7);
      Ap = ProbeD (D0, D1, Dt, Ds, Dm, Pte);
      Bs = ProbeD (K0, K1, 0x15B5513511ULL, 0x30D0595DULL, 0xFFBB4400ULL, Stk);
      Bf = ProbeD (K0, K1, 0x15B5513511ULL, 0x30D0595DULL, 0xFFBB4400ULL, F7);
      Bp = ProbeD (K0, K1, 0x15B5513511ULL, 0x30D0595DULL, 0xFFBB4400ULL, Pte);
    }
    AsciiSPrint (La, sizeof (La), "ATD %u%u%u ATK %u%u%u",
                 (UINT32)(!(As & 1)), (UINT32)(!(Af & 1)), (UINT32)(!(Ap & 1)),
                 (UINT32)(!(Bs & 1)), (UINT32)(!(Bf & 1)), (UINT32)(!(Bp & 1)));
    DrawText (La, 1400, 400, 3, Pixel (0, 255, 255));
    AsciiSPrint (La, sizeof (La), "F7V %lx S %lx", F7, Stk);
    DrawText (La, 1400, 430, 3, Pixel (0, 255, 255));
    AsciiSPrint (La, sizeof (La), "KPA %lx %lx %lx",
                 (Bs & 0x000FFFFFFFFFF000ULL) >> 12,
                 (Bf & 0x000FFFFFFFFFF000ULL) >> 12,
                 (Bp & 0x000FFFFFFFFFF000ULL) >> 12);
    DrawText (La, 1400, 460, 3, Pixel (255, 255, 0));
    // Read F7's physical page through the firmware identity map (if present)
    // and dump its first words to identify the target image.
    {
      UINT64  FwT0, FwT1, FwTcr, FwSct, FwMair;
      UINT64  Pa  = Bf & 0x000FFFFFFFFFF000ULL;
      UINT64  Cell = Pa | (F7 & 0xFFFULL);
      UINT64  Pf;
      UINT32  W0 = 0, W1 = 0, W2 = 0, W3 = 0;
      __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (FwT0));
      __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (FwT1));
      __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (FwTcr));
      __asm__ __volatile__ ("mrs %0, sctlr_el1" : "=r" (FwSct));
      __asm__ __volatile__ ("mrs %0, mair_el1"  : "=r" (FwMair));
      Pf = ProbeD (FwT0, FwT1, FwTcr, FwSct, FwMair, Pa);
      if ((!(Pf & 1)) && (Pa != 0)) {
        W0 = *(volatile UINT32 *)(UINTN)Cell;
        W1 = *(volatile UINT32 *)(UINTN)(Cell + 4);
        W2 = *(volatile UINT32 *)(UINTN)(Cell + 8);
        W3 = *(volatile UINT32 *)(UINTN)(Cell + 12);
      }
      AsciiSPrint (La, sizeof (La), "NFW %u %lx %x %x %x %x",
                   (UINT32)(!(Pf & 1)), Pa, W0, W1, W2, W3);
      DrawText (La, 1400, 520, 3, Pixel (0, 255, 128));
      CleanCache ((UINTN)mFrameBuffer + 520 * mPitch, (UINTN)30 * mPitch);
      // NTOS checkpoint: F7 is ntoskrnl's PE entry point.  Match the entry
      // RVA for this layout, then patch the two AMU instructions that fault
      // under Gunyah (amcntenset0_el0 and amuserenr_el0).
      if ((F7 & 0xFFFFFULL) == (Lay->NtosEntryRva & 0xFFFFFULL)) {
        UINT64  NtBase = F7 - Lay->NtosEntryRva;
        UINT64  K0n = (T0g != 0) ? T0g : D0;
        UINT64  K1n = (T1g != 0) ? T1g : D1;
        {
          UINT32  Pat[2][3] = {
            { Lay->NtosAmu1Rva, 0x340000C8U, 0x14000006U },
            { Lay->NtosAmu2Rva, 0x36400088U, 0x14000004U }
          };
          UINTN   Pi;
          UINTN   POk = 0;
          for (Pi = 0; Pi < 2; Pi++) {
            UINT64  Va = NtBase + Pat[Pi][0];
            UINT64  Vp = ProbeD (K0n, K1n, 0x15B5513511ULL, 0x30D0595DULL,
                                 0xFFBB4400ULL, Va);
            if (!(Vp & 1)) {
              UINT64  Vpa   = Vp & 0x000FFFFFFFFFF000ULL;
              UINT64  Vcell = Vpa | (Va & 0xFFFULL);
              UINT64  Vpf = ProbeD (FwT0, FwT1, FwTcr, FwSct, FwMair, Vpa);
              if (!(Vpf & 1) &&
                  (*(volatile UINT32 *)(UINTN)Vcell == Pat[Pi][1])) {
                *(volatile UINT32 *)(UINTN)Vcell = Pat[Pi][2];
                CleanCache ((UINTN)Vcell, 4);
                InvalidateInstructionCacheRange ((VOID *)(UINTN)Vcell, 4);
                POk++;
              }
            }
          }
          AsciiSPrint (La, sizeof (La), "PATCH %u/2", POk);
          DrawText (La, 1400, 610, 3, Pixel (0, 255, 255));
        }
        // Hook bugcheck core RVA 0x25C650 -> ntos-resident print stub at
        // RVA 0x6211C0.  The stub's relative calls/addresses are tied to the
        // old ntoskrnl layout, so only install it for the old layout.
        if (Lay->NtosBcStub) {
          UINT32  BcBranch = 0x14000000U |
                             ((UINT32)(((0x6211C0ULL - 0x25C650ULL) >> 2) & 0x03FFFFFFULL));
          UINTN   Wi;
          UINTN   WOk = 0;
          for (Wi = 0; Wi < (sizeof (mBcStub) / sizeof (mBcStub[0])); Wi++) {
            if (WriteNtWordForce (NtBase, K0n, K1n, FwT0, FwT1, FwTcr, FwSct, FwMair,
                                  0x6211C0ULL + Wi * 4, mBcStub[Wi])) {
              WOk++;
            }
          }
          if (WriteNtWord (NtBase, K0n, K1n, FwT0, FwT1, FwTcr, FwSct, FwMair,
                           0x25C650ULL, BcBranch, 0xD503237FU)) {
            WOk++;
          }
          AsciiSPrint (La, sizeof (La), "BCSTUB %u/%u", (UINT32)WOk,
                       (UINT32)((sizeof (mBcStub) / sizeof (mBcStub[0])) + 1));
          DrawText (La, 1400, 640, 3, Pixel (0, 255, 255));
        }
      }
    }
    {
      UINT64  Es = (UINT64)(UINTN)mExcStack;
      UINT64  FwT0, FwT1, FwTcr, FwSct, FwMair;
      UINT64  Md, Mk, Mf;
      UINT64  K0x = (T0g != 0) ? T0g : D0;
      UINT64  K1x = (T1g != 0) ? T1g : D1;
      __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (FwT0));
      __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (FwT1));
      __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (FwTcr));
      __asm__ __volatile__ ("mrs %0, sctlr_el1" : "=r" (FwSct));
      __asm__ __volatile__ ("mrs %0, mair_el1"  : "=r" (FwMair));
      Md = ProbeD (D0, D1, Dt, Ds, Dm, Es);
      Mk = ProbeD (K0x, K1x, 0x15B5513511ULL, 0x30D0595DULL, 0xFFBB4400ULL, Es);
      Mf = ProbeD (FwT0, FwT1, FwTcr, FwSct, FwMair, Es);
      AsciiSPrint (La, sizeof (La), "MST D%u K%u F%u E%lx %lx",
                   (UINT32)(!(Md & 1)), (UINT32)(!(Mk & 1)), (UINT32)(!(Mf & 1)),
                   Es, (Mk & 0x000FFFFFFFFFF000ULL));
      DrawText (La, 1400, 490, 3, Pixel (0, 255, 255));
    }
    CleanCache ((UINTN)mFrameBuffer + 400 * mPitch, (UINTN)140 * mPitch);
  }

  if (Map != NULL) {
    Map->SetMemoryAttributes (Map, Wl, SoI, EFI_MEMORY_RO);
  }
  mProbeFlag = 0x11;
  mProbeStubOff = Stub - Wl;
  AsciiSPrint (L, sizeof (L), "WP OK %lx %a", Stub - Wl, Lay->Name);
  DrawText (L, 8, 1560, 4, Pixel (0, 255, 0));
  {
    CHAR8  Lr2[64];
    AsciiSPrint (Lr2, sizeof (Lr2), "WPR %x S %x",
                 *(volatile UINT32 *)(UINTN)(Wl + Lay->SvamRva),
                 *(volatile UINT32 *)(UINTN)Stub);
    DrawText (Lr2, 8, 1650, 4, Pixel (255, 128, 0));
    CleanCache ((UINTN)mFrameBuffer + 1650 * mPitch, (UINTN)40 * mPitch);
  }
  CleanCache ((UINTN)mFrameBuffer + 1560 * mPitch, (UINTN)40 * mPitch);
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
  SetupSampler ();
  InstallWinloadProbe ();
  EbsDiagWrite (4);
  DrawText ("LATE+GIC", 8, 1450, 4, Pixel (255, 0, 255));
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
VOID
SvamMark (
  IN UINT32  N
  )
{
  CHAR8  S[16];
  if (mFrameBuffer == NULL) {
    return;
  }
  AsciiSPrint (S, sizeof (S), "SV%u", N);
  DrawText (S, 1400, 2000, 4, Pixel (0, 255, 255));
  CleanCache ((UINTN)mFrameBuffer + 2000 * mPitch, (UINTN)40 * mPitch);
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
  // No framebuffer drawing here: after winload restores the loader page-table
  // world, the framebuffer is not mapped there.
  mSvamCalls++;
#if SVAM_FORWARD
  // Forward to the firmware implementation in the firmware world, on a
  // driver-resident stack (winload's stack is loader-VA only and would fault
  // after LocalSwitch), then switch back to the caller's context.
  if (mOriginalSvam != NULL) {
    mSvamCtx.Fn       = (UINT64)(UINTN)mOriginalSvam;
    mSvamCtx.T0       = mFwMm[0];
    mSvamCtx.T1       = mFwMm[1];
    mSvamCtx.Tcr      = mFwMm[2];
    mSvamCtx.Sctlr    = mFwMm[3];
    mSvamCtx.Mair     = mFwMm[4];
    mSvamCtx.StackTop = ((UINT64)(UINTN)(mSvamStack + sizeof (mSvamStack))) & ~0xFULL;
    mSvamCtx.Status   = 0;
    mSvamCtx.MarkFn   = (UINT64)(UINTN)SvamMark;
    mSvamCtx.MapUse   = (UINT64)(UINTN)VirtualMap;
    if ((VirtualMap != NULL) && (MemoryMapSize > 0) &&
        (MemoryMapSize <= sizeof (mSvamMapCopy))) {
      CopyMem (mSvamMapCopy, VirtualMap, MemoryMapSize);
      CleanCache ((UINTN)mSvamMapCopy, MemoryMapSize);
      mSvamCtx.MapUse = (UINT64)(UINTN)mSvamMapCopy;
    }
    mSvamStatus  = (EFI_STATUS)CallSvamFw ((UINT64)MemoryMapSize,
                                           (UINT64)DescriptorSize,
                                           (UINT64)DescriptorVersion,
                                           mSvamCtx.MapUse, &mSvamCtx);
  } else {
    mSvamStatus = EFI_SUCCESS;
  }
#else
  // Diagnostic: do not forward to the firmware SVAM (it hangs). Pretend success
  // so winload continues to the page-table rebuild / TransferToKernel.
  // Minimal SVAM contract: for every runtime descriptor, VirtualStart must be
  // filled in by SetVirtualAddressMap.  We keep an identity mapping.
  if ((VirtualMap != NULL) && (DescriptorSize >= 40)) {
    UINTN  Index;
    UINTN  Count;

    Count = MemoryMapSize / DescriptorSize;
    if (Count > 4096) {
      Count = 4096;
    }
    for (Index = 0; Index < Count; Index++) {
      EFI_MEMORY_DESCRIPTOR  *Desc;

      Desc = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)VirtualMap + Index * DescriptorSize);
      if ((Desc->Attribute & EFI_MEMORY_RUNTIME) != 0) {
        Desc->VirtualStart = Desc->PhysicalStart;
      }
    }
  }
  mSvamStatus = EFI_SUCCESS;
#endif
  return (EFI_STATUS)mSvamStatus;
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
  DetectWinloadLayout (Lr);
  EbsDiagDrawPrev ();
  if (!Patched) {
    __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (mEbsTtbr1));
  }

  if (!Patched) {
    Patched = TRUE;
    if (mFrameBuffer != NULL) {
      UINT64  Isar1 = 0, Pfr0 = 0;
      CHAR8   Lp[96];
      __asm__ __volatile__ ("mrs %0, id_aa64isar1_el1" : "=r" (Isar1));
      __asm__ __volatile__ ("mrs %0, id_aa64pfr0_el1" : "=r" (Pfr0));
      AsciiSPrint (Lp, sizeof (Lp), "ID1 %lx PFR0 %lx APA %u API %u",
                   Isar1, Pfr0,
                   (UINT32)((Isar1 >> 4) & 0xF), (UINT32)((Isar1 >> 8) & 0xF));
      DrawText (Lp, 8, 1030, 4, Pixel (0, 255, 255));
      CleanCache ((UINTN)mFrameBuffer + 1030 * mPitch, (UINTN)40 * mPitch);
      {
        UINT64  Pv = 0x0000000080000000ULL, Ps = 0, Pa = 0;
        CHAR8   Lq[96];
        __asm__ __volatile__ ("msr daifset, #2");
        __asm__ __volatile__ (
          "mov x13, %2\n"
          ".inst 0xDAC123ED\n"     // paciza x13 (current APIA key)
          "mov %0, x13\n"
          ".inst 0xDAC133ED\n"     // autiza x13
          "mov %1, x13\n"
          : "=&r" (Ps), "=&r" (Pa)
          : "r" (Pv)
          : "x13");
        __asm__ __volatile__ ("msr daifclr, #2");
        AsciiSPrint (Lq, sizeof (Lq), "PACI S%lx A%lx", Ps, Pa);
        DrawText (Lq, 8, 1060, 4, Pixel (255, 128, 0));
        CleanCache ((UINTN)mFrameBuffer + 1060 * mPitch, (UINTN)40 * mPitch);
      }
    }
  }

  mEbsCalls++;
  {
    UINT64  T0b, T1b, Tcrb, Scb, T0a, T1a, Tcra, Sca;
    CHAR8   Lm[96];
    __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (T0b));
    __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (T1b));
    __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (Tcrb));
    __asm__ __volatile__ ("mrs %0, sctlr_el1" : "=r" (Scb));
    {
      UINT64  Mairb;
      __asm__ __volatile__ ("mrs %0, mair_el1" : "=r" (Mairb));
      mFwMm[0] = T0b; mFwMm[1] = T1b; mFwMm[2] = Tcrb; mFwMm[3] = Scb; mFwMm[4] = Mairb;
    }
    Status = mOriginalExitBootServices (ImageHandle, MapKey);
    mEbsRawWriteEnabled = FALSE;
    mEbsStatus = Status;
    EbsDiagWrite ((Status == EFI_SUCCESS) ? 6 : 5);
    __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (T0a));
    __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (T1a));
    __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (Tcra));
    __asm__ __volatile__ ("mrs %0, sctlr_el1" : "=r" (Sca));
    if (mFrameBuffer != NULL) {
      AsciiSPrint (Lm, sizeof (Lm), "MB0 %x %x T1 %x %x", (UINT32)T0b, (UINT32)(T0b >> 32), (UINT32)T1b, (UINT32)(T1b >> 32));
      DrawText (Lm, 8, 1280, 3, Pixel (0, 255, 255));
      AsciiSPrint (Lm, sizeof (Lm), "MB1 %x %x S %x", (UINT32)Tcrb, (UINT32)(Tcrb >> 32), (UINT32)Scb);
      DrawText (Lm, 8, 1310, 3, Pixel (0, 255, 255));
      AsciiSPrint (Lm, sizeof (Lm), "MA0 %x %x T1 %x %x", (UINT32)T0a, (UINT32)(T0a >> 32), (UINT32)T1a, (UINT32)(T1a >> 32));
      DrawText (Lm, 8, 1340, 3, Pixel (255, 255, 0));
      AsciiSPrint (Lm, sizeof (Lm), "MA1 %x %x S %x", (UINT32)Tcra, (UINT32)(Tcra >> 32), (UINT32)Sca);
      DrawText (Lm, 8, 1370, 3, Pixel (255, 255, 0));
      CleanCache ((UINTN)mFrameBuffer + 1280 * mPitch, (UINTN)120 * mPitch);
    }
  }

  if ((Status == EFI_SUCCESS) && !Armed) {
    Armed = TRUE;
    MojitoStage (40);
    CopyMem ((VOID *)(UINTN)IrqEntry, mIrqEntryBackup, sizeof (mIrqEntryBackup));
    MojitoStage (41);
    CleanCache ((UINTN)(UINT64)(UINTN)IrqEntry, sizeof (mIrqEntryBackup));
    MojitoStage (42);
    InvalidateInstructionCacheRange ((VOID *)(UINTN)IrqEntry, sizeof (mIrqEntryBackup));
    MojitoStage (43);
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
      DrawText (L8, 8, 2050, 4, Pixel (0, 255, 255));
      CleanCache ((UINTN)mFrameBuffer + 2050 * mPitch, (UINTN)40 * mPitch);
    }
    MojitoStage (44);
    // Re-install the SVAM hook: RuntimeDxe may have overwritten the entry
    // after this driver loaded.
    {
      CHAR8  Lh[96];
      if (gRT->SetVirtualAddressMap != HookedSvam) {
        mOriginalSvam = gRT->SetVirtualAddressMap;
      }
      gRT->SetVirtualAddressMap = HookedSvam;
      AsciiSPrint (Lh, sizeof (Lh), "SVH %lx %lx",
                   (UINT64)(UINTN)mOriginalSvam, (UINT64)(UINTN)HookedSvam);
      DrawText (Lh, 8, 1600, 4, Pixel (255, 255, 0));
      CleanCache ((UINTN)mFrameBuffer + 1600 * mPitch, (UINTN)40 * mPitch);
    }
    {
      UINT64 Gicr2 = 0x16090000ULL;
      *(volatile UINT32 *)(UINTN)(Gicr2 + 0x80)       |= (1U << 30);
      *(volatile UINT32 *)(UINTN)(Gicr2 + 0xC04)      &= ~(3U << 28);
      *(volatile UINT8  *)(UINTN)(Gicr2 + 0x400 + 30) = 0x00;
      *(volatile UINT32 *)(UINTN)(Gicr2 + 0x100)      = (1U << 30);
    }
  
    __asm__ __volatile__ ("msr daifclr, #2");
    {
      CHAR8  Lt[64];
      UINT64 Tc;
      __asm__ __volatile__ ("mrs %0, cntp_ctl_el0" : "=r" (Tc));
      AsciiSPrint (Lt, sizeof (Lt), "TA c%lx", Tc);
      DrawText (Lt, 8, 1540, 4, Pixel (255, 255, 0));
      CleanCache ((UINTN)mFrameBuffer + 1540 * mPitch, (UINTN)40 * mPitch);
    }
    MojitoStage (45);
    MojitoStage (46);
    {
      CHAR8  Lg2[96];
      UINT64 P1, Pm2, Df, Ctl3, Hp2, Rp;
      __asm__ __volatile__ ("mrs %0, icc_igrpen1_el1" : "=r" (P1));
      __asm__ __volatile__ ("mrs %0, icc_pmr_el1" : "=r" (Pm2));
      __asm__ __volatile__ ("mrs %0, daif" : "=r" (Df));
      __asm__ __volatile__ ("mrs %0, cntp_ctl_el0" : "=r" (Ctl3));
      __asm__ __volatile__ ("mrs %0, icc_hppir1_el1" : "=r" (Hp2));
      __asm__ __volatile__ ("mrs %0, icc_rpr_el1" : "=r" (Rp));
      AsciiSPrint (Lg2, sizeof (Lg2), "G3 c%x i%x p%lx m%lx d%lx t%lx h%lx r%lx f%x g%x",
                   (UINT32)(*(volatile UINT32 *)(UINTN)0x16000000ULL),
                   (UINT32)(*(volatile UINT32 *)(UINTN)0x16090100ULL),
                   P1, Pm2, Df, Ctl3, Hp2, Rp,
                   (UINT32)(*(volatile UINT32 *)(UINTN)0x16090C04ULL),
                   (UINT32)(*(volatile UINT32 *)(UINTN)0x16090080ULL));
      DrawText (Lg2, 8, 1500, 4, Pixel (255, 0, 0));
      CleanCache ((UINTN)mFrameBuffer + 1500 * mPitch, (UINTN)40 * mPitch);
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
    AsciiSPrint (Line, sizeof (Line), "EBS %u S%x %a", (UINT32)mEbsCalls, (UINT32)Status,
                 (mWlLayout != NULL) ? mWlLayout->Name : "?");
    DrawText (Line, 8, 1000, 4, Pixel (255, 255, 255));
    CleanCache ((UINTN)mFrameBuffer + 1000 * mPitch,
                (UINTN)40 * mPitch);
  }

  // Switch to winload's loader page-table world by invoking its own register
  // switch helper directly (0x440E0 first pokes a PTE through PTE_BASE, which
  // is not mapped yet; the helper itself does not).
  if ((Status == EFI_SUCCESS) && (mEbsLr != 0) && (mWlLayout != NULL)) {
    UINT64  Wl  = mWlBase;
    UINT64  CtxD = Wl + mWlLayout->CtxDOff;
    UINT64  T0g = *(volatile UINT64 *)(UINTN)(CtxD + 56);
    UINT64  T1g = *(volatile UINT64 *)(UINTN)(CtxD + 64);
    UINT64  Tcr = 0;
    UINT64  Sct = 0;
    if ((T0g != 0) && (T1g != 0)) {
      UINT64  P;
      CHAR8   Lc[96];
      // The loaded winload differs from our offline copy; find its switch
      // literals by value instead of by fixed offset.
      for (P = Wl + 0x280000; P < Wl + 0x340000; P += 8) {
        UINT64  V = *(volatile UINT64 *)(UINTN)P;
        if (V == 0x15B5513511ULL) {
          Tcr = V;
        } else if (V == 0x30D0595DULL) {
          Sct = V;
        }
      }
      AsciiSPrint (Lc, sizeof (Lc), "SWC %lx %lx T%lx S%lx", T0g, T1g, Tcr, Sct);
      DrawText (Lc, 8, 780, 3, Pixel (0, 255, 255));
      CleanCache ((UINTN)mFrameBuffer + 840 * mPitch, (UINTN)30 * mPitch);
            // Dump the two loader contexts (TTBR0/TTBR1/TCR/MAIR at +56/+64/+72/+80)
      AsciiSPrint (Lc, sizeof (Lc), "CT %lx %lx %lx %lx",
                   *(volatile UINT64 *)(UINTN)(CtxD - 0x60 + 56),
                   *(volatile UINT64 *)(UINTN)(CtxD - 0x60 + 64),
                   *(volatile UINT64 *)(UINTN)(CtxD - 0x60 + 72),
                   *(volatile UINT64 *)(UINTN)(CtxD - 0x60 + 80));
      DrawText (Lc, 8, 840, 3, Pixel (0, 255, 0));
      CleanCache ((UINTN)mFrameBuffer + 780 * mPitch, (UINTN)30 * mPitch);
      {
        // Dump non-zero level-0 entries of both page-table roots.
        UINT64  Roots[2];
        UINT32  Ri;
        UINT32  Yy = 600;
        Roots[0] = *(volatile UINT64 *)(UINTN)(CtxD + 56) & ~0xFFFULL;
        Roots[1] = *(volatile UINT64 *)(UINTN)(CtxD + 64) & ~0xFFFULL;
        for (Ri = 0; Ri < 2; Ri++) {
          UINT32  Ei;
          UINT32  Shown = 0;
          CHAR8   Lr3[96];
          UINTN   Pos = 0;
          if (Roots[Ri] == 0) {
            continue;
          }
          Pos = AsciiSPrint (Lr3, sizeof (Lr3), "R%u %lx:", Ri, Roots[Ri]);
          for (Ei = 0; (Ei < 512) && (Shown < 4); Ei++) {
            UINT64  Ev = *(volatile UINT64 *)(UINTN)(Roots[Ri] + Ei * 8);
            if (Ev != 0) {
              if (Pos < sizeof (Lr3) - 24) {
                Pos += AsciiSPrint (Lr3 + Pos, sizeof (Lr3) - Pos, " %x=%lx", Ei, Ev);
              }
              Shown++;
            }
          }
          DrawText (Lr3, 8, Yy, 3, Pixel (0, 255, 255));
          CleanCache ((UINTN)mFrameBuffer + Yy * mPitch, (UINTN)30 * mPitch);
          Yy += 30;
        }
        {
          // Firmware TTBR0 tree: check the loader-VA L0 slot 0x1F0.
          UINT64  FwRoot;
          CHAR8   Lf2[96];
          __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (FwRoot));
          FwRoot &= ~0xFFFULL;
          AsciiSPrint (Lf2, sizeof (Lf2), "FW %lx 1F0=%lx 1ED=%lx 1EF=%lx",
                       FwRoot,
                       *(volatile UINT64 *)(UINTN)(FwRoot + 0x1F0 * 8),
                       *(volatile UINT64 *)(UINTN)(FwRoot + 0x1ED * 8),
                       *(volatile UINT64 *)(UINTN)(FwRoot + 0x1EF * 8));
          DrawText (Lf2, 8, Yy, 3, Pixel (255, 255, 0));
          CleanCache ((UINTN)mFrameBuffer + Yy * mPitch, (UINTN)30 * mPitch);
        }
      }
      {
        UINT64  D0  = *(volatile UINT64 *)(UINTN)(CtxD + 56);
        UINT64  D1  = *(volatile UINT64 *)(UINTN)(CtxD + 64);
        UINT64  Dt  = *(volatile UINT64 *)(UINTN)(CtxD + 72);
        UINT64  Dm  = *(volatile UINT64 *)(UINTN)(CtxD + 80);
        UINT64  Ds  = *(volatile UINT64 *)(UINTN)(CtxD + 8);
        UINT64  LdVa = *(volatile UINT64 *)(UINTN)(CtxD + 0x308);
        UINT64  Pb0, Pb1, Pb2, Pb3;
        Pb0 = ProbeD (D0, D1, Dt, Ds, Dm, (UINT64)(UINTN)mFrameBuffer);
        Pb1 = ProbeD (D0, D1, Dt, Ds, Dm, (UINT64)(UINTN)&mSwCap);
        Pb2 = ProbeD (D0, D1, Dt, Ds, Dm, LdVa);
        Pb3 = ProbeD (D0, D1, Dt, Ds, Dm, Wl);
        AsciiSPrint (Lc, sizeof (Lc), "PD %u%u%u%u L%lx", (UINT32)(Pb0 & 1),
                     (UINT32)(Pb1 & 1), (UINT32)(Pb2 & 1), (UINT32)(Pb3 & 1), LdVa);
        DrawText (Lc, 8, 1020, 3, Pixel (255, 0, 255));
        CleanCache ((UINTN)mFrameBuffer + 1020 * mPitch, (UINTN)30 * mPitch);
        AsciiSPrint (Lc, sizeof (Lc), "PP %lx %lx %lx", Pb0 >> 12, Pb1 >> 12, Pb2 >> 12);
        DrawText (Lc, 8, 1050, 3, Pixel (255, 0, 255));
        CleanCache ((UINTN)mFrameBuffer + 1050 * mPitch, (UINTN)30 * mPitch);
      }
    }
  }

  // Final step of the EBS hook (after ALL drawing): switch ourselves into
  // winload's loader context D. The framebuffer is not mapped in that world,
  // so nothing may draw after this point.
  if ((Status == EFI_SUCCESS) && (mEbsLr != 0) && (mWlLayout != NULL)) {
    UINT64  CtxD2 = mWlBase + mWlLayout->CtxDOff;
    UINT64  D0  = *(volatile UINT64 *)(UINTN)(CtxD2 + 56);
    UINT64  D1  = *(volatile UINT64 *)(UINTN)(CtxD2 + 64);
    UINT64  Dt  = *(volatile UINT64 *)(UINTN)(CtxD2 + 72);
    UINT64  Dm  = *(volatile UINT64 *)(UINTN)(CtxD2 + 80);
    UINT64  Ds  = *(volatile UINT64 *)(UINTN)(CtxD2 + 8);
    if ((D0 != 0) && (D1 != 0) && (Dt != 0)) {
      LocalSwitch (D0, D1, Dt, Ds, Dm);
    }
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
  UINT64  X20;
  UINT64  X19;
  UINT64  Ttbr1;
  UINT32  Prev0 = 0;
  UINT32  Prev1 = 0;
  __asm__ __volatile__ ("mov %0, x23" : "=r" (X23));
  __asm__ __volatile__ ("mov %0, x22" : "=r" (X22));
  __asm__ __volatile__ ("mov %0, x21" : "=r" (X21));
  __asm__ __volatile__ ("mov %0, x20" : "=r" (X20));
  __asm__ __volatile__ ("mov %0, x19" : "=r" (X19));
  __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (Ttbr1));
  __asm__ __volatile__ ("mrs %0, esr_el1"  : "=r" (Esr));
  __asm__ __volatile__ ("mrs %0, elr_el1"  : "=r" (Elr));
  __asm__ __volatile__ ("mrs %0, far_el1"  : "=r" (Far));
  __asm__ __volatile__ ("mrs %0, spsr_el1" : "=r" (Spsr));

  {
    UINT64  CurT1 = 0, CurTcr = 0;
    __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (CurT1));
    __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (CurTcr));
    if ((mFwMm[3] != 0) && ((CurT1 != mFwMm[1]) || (CurTcr != mFwMm[2]))) {
      LocalSwitch (mFwMm[0], mFwMm[1], mFwMm[2], mFwMm[3], mFwMm[4]);
    }
  }
  PaintRect (0, 1580, mWidth, 980, 160, 0, 0);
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
  // High (kernel/loader VA) ELR is only mapped in the interrupted page-table
  // world; after switching back to firmware TTBR1=0 it would fault again.
  if (Elr >= 0xFFFF000000000000ULL) {
    mFaultPdb[0] = 0;
    mFaultTds = 0;
    mFaultCk = 0;
    AsciiSPrint (Line, sizeof (Line), "FA high %lx", Elr);
    DrawText (Line, 8, 1800, 4, Pixel (255, 255, 0));
  } else {
    ProbeFaultImage (Elr, 8, 1800);
  }
  {
    CHAR8  L2[128];
    UINT32 Insn = 0;
    UINTN  J;
    if ((Elr < 0xFFFF000000000000ULL) && ((Elr & 0xFFF) <= 0xFFC)) {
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
    AsciiSPrint (L2, sizeof (L2), "R23 %lx R22 %lx R21 %lx R20 %lx R19 %lx", X23, X22, X21, X20, X19);
    DrawText (L2, 8, 1950, 3, Pixel (255, 255, 255));
    if ((Elr < 0xFFFF000000000000ULL) && ((Elr & 0xFFF) > 0xF)) {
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
    if ((mWlLayout != NULL) && (mWlBase != 0)) {
      UINT64  Wl = mWlBase;
      UINT64  G  = (mWlLayout->BootOptOff != 0) ?
                   (Wl + mWlLayout->BootOptOff) : 0;
      if (G != 0) {
        AsciiSPrint (L2, sizeof (L2), "G0 %lx %lx G1 %lx %lx",
                     *(volatile UINT64 *)(UINTN)(G + 0x00),
                     *(volatile UINT64 *)(UINTN)(G + 0x08),
                     *(volatile UINT64 *)(UINTN)(G + 0x10),
                     *(volatile UINT64 *)(UINTN)(G + 0x18));
        DrawText (L2, 8, 2100, 4, Pixel (255, 255, 0));
        AsciiSPrint (L2, sizeof (L2), "G2 %lx %lx G3 %lx %lx",
                     *(volatile UINT64 *)(UINTN)(G + 0x20),
                     *(volatile UINT64 *)(UINTN)(G + 0x28),
                     *(volatile UINT64 *)(UINTN)(G + 0x30),
                     *(volatile UINT64 *)(UINTN)(G + 0x38));
        DrawText (L2, 8, 2130, 4, Pixel (255, 255, 0));
        AsciiSPrint (L2, sizeof (L2), "G4 %lx %lx G5 %lx %lx",
                     *(volatile UINT64 *)(UINTN)(G + 0x40),
                     *(volatile UINT64 *)(UINTN)(G + 0x48),
                     *(volatile UINT64 *)(UINTN)(G + 0x50),
                     *(volatile UINT64 *)(UINTN)(G + 0x58));
        DrawText (L2, 8, 2160, 4, Pixel (255, 255, 0));
      }
      AsciiSPrint (L2, sizeof (L2), "PB f%x w%x x%x o%lx",
                   mProbeFlag, mProbeWord, mProbeWord2, mProbeStubOff);
      DrawText (L2, 8, 2190, 4, Pixel (0, 255, 255));
      AsciiSPrint (L2, sizeof (L2), "F6 %lx %lx F7 %lx S %lx",
                   (G != 0) ? *(volatile UINT64 *)(UINTN)(G + 0x60) : 0,
                   (G != 0) ? *(volatile UINT64 *)(UINTN)(G + 0x68) : 0,
                   *(volatile UINT64 *)(UINTN)(Wl + mWlLayout->F7Off),
                   *(volatile UINT64 *)(UINTN)(Wl + mWlLayout->StkOff));
      DrawText (L2, 8, 2500, 3, Pixel (255, 255, 0));
      {
        UINT64  T0 = 0, Tcr = 0, Sctlr = 0;
        __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (T0));
        __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (Tcr));
        __asm__ __volatile__ ("mrs %0, sctlr_el1" : "=r" (Sctlr));
        AsciiSPrint (L2, sizeof (L2), "MM T0 %lx TCR %lx SCTLR %lx", T0, Tcr, Sctlr);
        DrawText (L2, 8, 2220, 4, Pixel (0, 255, 255));
      }
      AsciiSPrint (L2, sizeof (L2), "CB %lx %lx", mCapTt[0], mCapTt[1]);
      DrawText (L2, 8, 2250, 4, Pixel (255, 128, 0));
      {
        UINT32  Mi;
        for (Mi = 0; (Mi < mMmLogN) && (Mi < 8); Mi++) {
          AsciiSPrint (L2, sizeof (L2), "L%u %x %x ts%u/%u e%u",
                       Mi, (UINT32)mMmLogT0[Mi], (UINT32)mMmLogT1[Mi],
                       (UINT32)(mMmLogTcr[Mi] & 0x3F),
                       (UINT32)((mMmLogTcr[Mi] >> 16) & 0x3F),
                       (UINT32)((mMmLogTcr[Mi] >> 23) & 1));
          DrawText (L2, 8, 2280 + Mi * 28, 3, Pixel (128, 255, 128));
        }
      }
    }
  }
  CleanCache ((UINTN)mFrameBuffer + 1580 * mPitch, (UINTN)1000 * mPitch);

  for (;;) {
    __asm__ __volatile__ ("wfi");
  }
}

STATIC UINT64  mSamples[8] __attribute__((unused));
STATIC UINTN   mSampleCount __attribute__((unused));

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

__attribute__((unused)) VOID
MojitoStage (
  UINT32  N
  )
{
  CHAR8  L[32];
  if ((mFrameBuffer == 0) || (mPitch == 0)) {
    return;
  }
  AsciiSPrint (L, sizeof (L), "ST %u", N);
  DrawText (L, 1400, 2020, 4, Pixel (255, 0, 255));
  CleanCache ((UINTN)mFrameBuffer + 2020 * mPitch, (UINTN)40 * mPitch);
}

STATIC
VOID
__attribute__ ((unused)) 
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
  MojitoStage (10);
  Wak = *(volatile UINT32 *)(UINTN)(GicrRd + 0x14);
  *(volatile UINT32 *)(UINTN)(GicrRd + 0x14) = Wak & ~2U;
  {
    UINTN Wg = 0;
    while ((*(volatile UINT32 *)(UINTN)(GicrRd + 0x14) & 4U) != 0) {
      if (++Wg > 200000) {
        break;
      }
    }
  }
  MojitoStage (11);
  __asm__ __volatile__ ("msr icc_pmr_el1, %0" :: "r" ((UINT64)0xF0));
  __asm__ __volatile__ ("msr icc_igrpen1_el1, %0" :: "r" ((UINT64)1));

  *(volatile UINT32 *)(UINTN)(Gicr + 0x100)       = (1U << 30);
  *(volatile UINT8  *)(UINTN)(Gicr + 0x400 + 14)  = 0x00;

  __asm__ __volatile__ ("mrs %0, cntfrq_el0" : "=r" (Freq));
  if (Freq == 0) {
    Freq = 19200000;
  }
  Ticks = (Freq / 100) * Seconds100;
  if (Ticks > (Freq / 2)) {
    Ticks = Freq / 2;
  }
  __asm__ __volatile__ ("msr cntp_tval_el0, %0" :: "r" (Ticks));
  __asm__ __volatile__ ("msr cntp_ctl_el0, %0"  :: "r" ((UINT64)1));
  MojitoStage (12);
}

__attribute__ ((used, noinline))
VOID
IrqHandler (
  VOID
  )
{
  UINT64  Iar;
  __asm__ __volatile__ ("mrs %0, icc_iar1_el1" : "=r" (Iar));
  if ((Iar & 0xFFFFFF) < 1020) {
    __asm__ __volatile__ ("msr icc_eoir1_el1, %0" :: "r" (Iar));
  }
}

STATIC __attribute__((naked, used)) UINT64
CallSvamFw (
  UINT64 a0, UINT64 a1, UINT64 a2, UINT64 a3, SVAM_CALL_CTX *Ctx
  )
{
  __asm__ __volatile__ (
    "stp x19, x20, [x4, #0x40]\n"
    "stp x21, x22, [x4, #0x50]\n"
    "stp x23, x24, [x4, #0x60]\n"
    "stp x25, x26, [x4, #0x70]\n"
    "stp x27, x28, [x4, #0x80]\n"
    "stp x29, x30, [x4, #0x90]\n"
    "mov x19, x0\n"
    "mov x20, x1\n"
    "mov x21, x2\n"
    "mov x22, x3\n"
    "mov x23, x4\n"
    "mrs x9, ttbr0_el1\n"
    "str x9, [x23, #0xA0]\n"
    "mrs x9, ttbr1_el1\n"
    "str x9, [x23, #0xA8]\n"
    "mrs x9, tcr_el1\n"
    "str x9, [x23, #0xB0]\n"
    "mrs x9, sctlr_el1\n"
    "str x9, [x23, #0xB8]\n"
    "mrs x9, mair_el1\n"
    "str x9, [x23, #0xC0]\n"
    "mrs x9, daif\n"
    "str x9, [x23, #0xC8]\n"
    "mov x9, sp\n"
    "str x9, [x23, #0xD0]\n"
    "ldr x9, [x23, #0x30]\n"
    "mov sp, x9\n"
    "msr daifset, #2\n"
    "mrs x9, sctlr_el1\n"
    "mov x10, #0x1005\n"
    "bic x9, x9, x10\n"
    "and x9, x9, #0xfffffffffffffff8\n"
    "and x9, x9, #0xfffffffffffffffe\n"
    "and x9, x9, #0xffffffffffffefff\n"
    "and x9, x9, #0xfffffffffffffffb\n"
    "msr sctlr_el1, x9\n"
    "dsb sy\n"
    "isb\n"
    "ldr x9, [x23, #0x08]\n"
    "msr ttbr0_el1, x9\n"
    "isb\n"
    "ldr x9, [x23, #0x10]\n"
    "msr ttbr1_el1, x9\n"
    "isb\n"
    "ldr x9, [x23, #0x28]\n"
    "msr mair_el1, x9\n"
    "isb\n"
    "ldr x9, [x23, #0x18]\n"
    "msr tcr_el1, x9\n"
    "isb\n"
    "tlbi vmalle1\n"
    "dsb sy\n"
    "isb\n"
    "ldr x9, [x23, #0x20]\n"
    "msr sctlr_el1, x9\n"
    "dsb sy\n"
    "isb\n"
    "ldr x9, [x23, #0xD8]\n"
    "cbz x9, 9f\n"
    "mov w0, #1\n"
    "blr x9\n"
    "9:\n"
    "ldr x9, [x23, #0x00]\n"
    "mov x0, x19\n"
    "mov x1, x20\n"
    "mov x2, x21\n"
    "mov x3, x22\n"
    "blr x9\n"
    "mov x19, x0\n"
    "ldr x9, [x23, #0xD8]\n"
    "cbz x9, 8f\n"
    "mov w0, #2\n"
    "blr x9\n"
    "8:\n"
    "msr daifset, #2\n"
    "mrs x9, sctlr_el1\n"
    "mov x10, #0x1005\n"
    "bic x9, x9, x10\n"
    "and x9, x9, #0xfffffffffffffff8\n"
    "and x9, x9, #0xfffffffffffffffe\n"
    "and x9, x9, #0xffffffffffffefff\n"
    "and x9, x9, #0xfffffffffffffffb\n"
    "msr sctlr_el1, x9\n"
    "dsb sy\n"
    "isb\n"
    "ldr x9, [x23, #0xA0]\n"
    "msr ttbr0_el1, x9\n"
    "isb\n"
    "ldr x9, [x23, #0xA8]\n"
    "msr ttbr1_el1, x9\n"
    "isb\n"
    "ldr x9, [x23, #0xC0]\n"
    "msr mair_el1, x9\n"
    "isb\n"
    "ldr x9, [x23, #0xB0]\n"
    "msr tcr_el1, x9\n"
    "isb\n"
    "tlbi vmalle1\n"
    "dsb sy\n"
    "isb\n"
    "ldr x9, [x23, #0xB8]\n"
    "msr sctlr_el1, x9\n"
    "dsb sy\n"
    "isb\n"
    "ldr x9, [x23, #0xD0]\n"
    "mov sp, x9\n"
    "ldr x9, [x23, #0xC8]\n"
    "msr daif, x9\n"
    "mov x0, x19\n"
    "ldp x19, x20, [x23, #0x40]\n"
    "ldp x21, x22, [x23, #0x50]\n"
    "ldr x24, [x23, #0x68]\n"
    "ldp x25, x26, [x23, #0x70]\n"
    "ldp x27, x28, [x23, #0x80]\n"
    "ldp x29, x30, [x23, #0x90]\n"
    "ldr x23, [x23, #0x60]\n"
    "ret\n"
    );
}

// Switch TTBR0/TTBR1/TCR/SCTLR ourselves (same sequence as the loader's own
// helper).  Args: x0 = TTBR0, x1 = TTBR1, x2 = TCR, x3 = SCTLR.
__attribute__((naked, used)) VOID
LocalSwitch (
  UINT64  Ttbr0,
  UINT64  Ttbr1,
  UINT64  Tcr,
  UINT64  Sctlr,
  UINT64  Mair
  )
{
  __asm__ __volatile__ (
    "msr daifset, #2\n"
    "mrs x5, sctlr_el1\n"
    "mov x6, #0x1005\n"
    "bic x5, x5, x6\n"
    "and x5, x5, #0xfffffffffffffff8\n"
    "and x5, x5, #0xfffffffffffffffe\n"
    "and x5, x5, #0xffffffffffffefff\n"
    "and x5, x5, #0xfffffffffffffffb\n"
    "msr sctlr_el1, x5\n"
    "dsb sy\n"
    "isb\n"
    "msr ttbr0_el1, x0\n"
    "isb\n"
    "msr ttbr1_el1, x1\n"
    "isb\n"
    "msr mair_el1, x4\n"
    "isb\n"
    "msr tcr_el1, x2\n"
    "isb\n"
    "tlbi vmalle1\n"
    "dsb sy\n"
    "isb\n"
    "msr sctlr_el1, x3\n"
    "dsb sy\n"
    "isb\n"
    "ret\n"
    );
}

STATIC __attribute__((unused)) UINT64 AtS1E1 (UINT64 Va) {
  UINT64 Par;
  __asm__ __volatile__ ("at s1e1r, %1\n isb\n mrs %0, par_el1" : "=r"(Par) : "r"(Va));
  return Par;
}

STATIC UINT64 FindImageBase (UINT64 Lr) {
  UINT64  P;
  for (P = Lr & ~0xFFFULL; P > 0x100000ULL; P -= 0x1000) {
    if (*(volatile UINT16 *)(UINTN)P == 0x5A4D) {
      UINT32  Lf = *(volatile UINT32 *)(UINTN)(P + 0x3C);
      UINT32  SoI;
      if ((Lf < 0x40) || (Lf > 0x1000)) {
        continue;
      }
      if (*(volatile UINT32 *)(UINTN)(P + Lf) != 0x00004550U) {
        continue;
      }
      SoI = *(volatile UINT32 *)(UINTN)(P + Lf + 24 + 56);
      if ((SoI < 0x20000) || (SoI > 0x800000)) {
        continue;
      }
      if ((Lr >= P) && (Lr < P + SoI)) {
        return P;
      }
    }
    if (Lr - P > 0x800000ULL) {
      break;
    }
  }
  return 0;
}


// Register-only page-table probe: switch to (t0,t1,tcr,sct,mair), run
// AT S1E1R on x5, switch back to the saved firmware context, return PAR.
__attribute__((naked, used)) UINT64
ProbeD (
  UINT64  T0, UINT64 T1, UINT64 Tcr, UINT64 Sct, UINT64 Mair, UINT64 Va
  )
{
  __asm__ __volatile__ (
    "mrs x9,  ttbr0_el1\n"
    "mrs x10, ttbr1_el1\n"
    "mrs x11, tcr_el1\n"
    "mrs x12, mair_el1\n"
    "mrs x13, sctlr_el1\n"
    "stp x19, x20, [sp, #-48]!\n"
    "stp x21, x22, [sp, #16]\n"
    "str x23, [sp, #32]\n"
    "mov x19, x0\n"
    "mov x20, x1\n"
    "mov x21, x2\n"
    "mov x22, x3\n"
    "mov x23, x4\n"
    "mrs x14, sctlr_el1\n"
    "mov x15, #0x1005\n"
    "bic x14, x14, x15\n"
    "and x14, x14, #0xfffffffffffffff8\n"
    "and x14, x14, #0xfffffffffffffffe\n"
    "and x14, x14, #0xffffffffffffefff\n"
    "and x14, x14, #0xfffffffffffffffb\n"
    "msr sctlr_el1, x14\n"
    "dsb sy\n"
    "isb\n"
    "msr ttbr0_el1, x19\n"
    "isb\n"
    "msr ttbr1_el1, x20\n"
    "isb\n"
    "msr mair_el1, x23\n"
    "isb\n"
    "msr tcr_el1, x21\n"
    "isb\n"
    "tlbi vmalle1\n"
    "dsb sy\n"
    "isb\n"
    "msr sctlr_el1, x22\n"
    "dsb sy\n"
    "isb\n"
    "at s1e1r, x5\n"
    "isb\n"
    "mrs x16, par_el1\n"
    "mrs x14, sctlr_el1\n"
    "mov x15, #0x1005\n"
    "bic x14, x14, x15\n"
    "and x14, x14, #0xfffffffffffffff8\n"
    "and x14, x14, #0xfffffffffffffffe\n"
    "and x14, x14, #0xffffffffffffefff\n"
    "and x14, x14, #0xfffffffffffffffb\n"
    "msr sctlr_el1, x14\n"
    "dsb sy\n"
    "isb\n"
    "msr ttbr0_el1, x9\n"
    "isb\n"
    "msr ttbr1_el1, x10\n"
    "isb\n"
    "msr mair_el1, x12\n"
    "isb\n"
    "msr tcr_el1, x11\n"
    "isb\n"
    "tlbi vmalle1\n"
    "dsb sy\n"
    "isb\n"
    "msr sctlr_el1, x13\n"
    "dsb sy\n"
    "isb\n"
    "mov x0, x16\n"
    "ldp x21, x22, [sp, #16]\n"
    "ldr x23, [sp, #32]\n"
    "ldp x19, x20, [sp], #48\n"
    "ret\n"
    );
}

STATIC VOID TryInstallSwitchTrap (UINT64 Lr) {
  UINT64  Base, Site, Pad, P, Ret, Data, D;
  UINT32  Lfanew, SoI;
  UINT32  *T;
  UINTN   N = 0;
  INT64   Bdisp;
  WL_LAYOUT  *Lay = NULL;
  WL_LAYOUT  *Trials[3];
  UINTN   Ti;

  if (mSwPatched) {
    return;
  }
  Base = FindImageBase (Lr);
  if (Base == 0) {
    return;
  }
  Trials[0] = &mLayoutOld;
  Trials[1] = &mLayoutNew;
  Trials[2] = &mLayoutNew10248;
  for (Ti = 0; Ti < 3; Ti++) {
    UINT64  TrySite = Base + Trials[Ti]->PreSwitchRva;
    if (*(volatile UINT32 *)(UINTN)TrySite == Trials[Ti]->PreSwitchWord) {
      Lay = Trials[Ti];
      break;
    }
  }
  if (Lay == NULL) {
    return;
  }
  Site = Base + Lay->PreSwitchRva;
  Lfanew = *(volatile UINT32 *)(UINTN)(Base + 0x3C);
  if ((Lfanew < 0x40) || (Lfanew > 0x1000)) {
    return;
  }
  SoI = *(volatile UINT32 *)(UINTN)(Base + Lfanew + 24 + 56);
  if ((SoI < 0x20000) || (SoI > 0x800000)) {
    return;
  }
  Pad = 0;
  for (P = Base + 0x2000; P + 0x80 < Base + SoI; P += 16) {
    UINTN  I;
    for (I = 0; I < 0x80; I++) {
      if (*(volatile UINT8 *)(UINTN)(P + I) != 0) {
        break;
      }
    }
    if (I == 0x80) {
      Pad = P;
      break;
    }
  }
  if (Pad == 0) {
    return;
  }
  Ret  = Base + Lay->PreSwitchRva + 4;
  Data = (UINT64)(UINTN)mSwCap;
  T = (UINT32 *)(UINTN)Pad;
  T[N++] = 0xA9BC53F3U;                       // stp x19, x20, [sp, #-64]!
  T[N++] = 0xA9015BF5U;                       // stp x21, x22, [sp, #16]
  T[N++] = 0xD5382013U;                       // mrs x19, ttbr0_el1
  T[N++] = 0xD5382034U;                       // mrs x20, ttbr1_el1
  T[N++] = 0xD5382055U;                       // mrs x21, tcr_el1
  T[N++] = 0xD538A216U;                       // mrs x22, mair_el1
  Bdisp = ((INT64)(Base + Lay->SwitchFnRva) - (INT64)(Pad + N * 4)) >> 2;
  T[N++] = 0x94000000U | ((UINT32)Bdisp & 0x3FFFFFFU);   // bl context switch helper
  T[N++] = EncMovz (9, (UINT32)(Data & 0xFFFF), 0);
  T[N++] = EncMovk (9, (UINT32)((Data >> 16) & 0xFFFF), 1);
  T[N++] = EncMovk (9, (UINT32)((Data >> 32) & 0xFFFF), 2);
  T[N++] = EncMovk (9, (UINT32)((Data >> 48) & 0xFFFF), 3);
  T[N++] = 0xF9000133U;                       // str x19, [x9]
  T[N++] = 0xF9000534U;                       // str x20, [x9, #8]
  T[N++] = 0xF9000935U;                       // str x21, [x9, #16]
  T[N++] = 0xF9000D36U;                       // str x22, [x9, #24]
  T[N++] = 0x5280002AU;                       // mov w10, #1
  T[N++] = 0xB900212AU;                       // str w10, [x9, #32]
  T[N++] = 0xA9415BF5U;                       // ldp x21, x22, [sp, #16]
  T[N++] = 0xA8C453F3U;                       // ldp x19, x20, [sp], #64
  T[N++] = EncMovz (16, (UINT32)(Ret & 0xFFFF), 0);
  T[N++] = EncMovk (16, (UINT32)((Ret >> 16) & 0xFFFF), 1);
  T[N++] = EncMovk (16, (UINT32)((Ret >> 32) & 0xFFFF), 2);
  T[N++] = EncMovk (16, (UINT32)((Ret >> 48) & 0xFFFF), 3);
  T[N++] = 0xD61F0200U;                       // br x16
  CleanCache (Pad, N * 4);
  InvalidateInstructionCacheRange ((VOID *)(UINTN)Pad, N * 4);
  D = (UINT64)((INT64)Pad - (INT64)Site) >> 2;
  *(volatile UINT32 *)(UINTN)Site = 0x14000000U | ((UINT32)D & 0x3FFFFFFU);
  CleanCache (Site, 4);
  InvalidateInstructionCacheRange ((VOID *)(UINTN)Site, 4);
  mSwitchBase = Base;
  mSwPatched = 1;
}

STATIC VOID LogMmSnapshot (VOID) {
  UINT64  T0, T1, Tcr;

  __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (T0));
  __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (T1));
  __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (Tcr));
  if ((mApN == 0) || (mApT0[mApN - 1] != T0) || (mApT1[mApN - 1] != T1) ||
      (mApTcr[mApN - 1] != Tcr)) {
    if (mApN < 8) {
      mApT0[mApN]  = T0;
      mApT1[mApN]  = T1;
      mApTcr[mApN] = Tcr;
      mApN++;
    }
  }
}

STATIC
EFI_STATUS
EFIAPI
HookAllocatePages (
  IN EFI_ALLOCATE_TYPE     Type,
  IN EFI_MEMORY_TYPE       MemoryType,
  IN UINTN                 Pages,
  IN OUT EFI_PHYSICAL_ADDRESS  *Memory
  )
{
  TryInstallSwitchTrap ((UINT64)(UINTN)__builtin_return_address (0));
  LogMmSnapshot ();
  if (mOriginalAllocatePages == NULL) {
    return EFI_UNSUPPORTED;
  }
  return mOriginalAllocatePages (Type, MemoryType, Pages, Memory);
}

STATIC EFI_GET_MEMORY_MAP mOriginalGetMemoryMap;

STATIC
EFI_STATUS
EFIAPI
HookGetMemoryMap (
  IN OUT UINTN                  *MemoryMapSize,
  IN OUT EFI_MEMORY_DESCRIPTOR  *MemoryMap,
  OUT    UINTN                  *MapKey,
  IN OUT UINTN                  *DescriptorSize,
  OUT    UINT32                 *DescriptorVersion
  )
{
  LogMmSnapshot ();
  if (mOriginalGetMemoryMap == NULL) {
    return EFI_UNSUPPORTED;
  }
  return mOriginalGetMemoryMap (MemoryMapSize, MemoryMap, MapKey,
                                DescriptorSize, DescriptorVersion);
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
  UINT64  StackTop = (UINT64)(UINTN)(mExcStack + sizeof (mExcStack));
  UINT32  Code[10];
  UINTN   Pull;
  UINTN   Si;
  UINT32  *Slots[4];

  __asm__ __volatile__ ("mrs %0, vbar_el1" : "=r" (Vbar));
  if (Vbar == 0) {
    return;
  }

  // Switch to our own driver stack first: a fault after winload's 0x1080
  // trampoline runs on the loader-VA stack S (0xFFFFF8xx...), which is
  // unmapped once the handler switches back to the firmware world.
  Code[0] = 0xD2800000U | ((UINT32)(StackTop & 0xFFFF) << 5) | 17;
  Code[1] = 0xF2A00000U | ((UINT32)((StackTop >> 16) & 0xFFFF) << 5) | 17;
  Code[2] = 0xF2C00000U | ((UINT32)((StackTop >> 32) & 0xFFFF) << 5) | 17;
  Code[3] = 0xF2E00000U | ((UINT32)((StackTop >> 48) & 0xFFFF) << 5) | 17;
  Code[4] = 0x9100023FU;    // mov sp, x17
  Code[5] = 0xD2800000U | ((UINT32)(Handler & 0xFFFF) << 5) | 16;
  Code[6] = 0xF2A00000U | ((UINT32)((Handler >> 16) & 0xFFFF) << 5) | 16;
  Code[7] = 0xF2C00000U | ((UINT32)((Handler >> 32) & 0xFFFF) << 5) | 16;
  Code[8] = 0xF2E00000U | ((UINT32)((Handler >> 48) & 0xFFFF) << 5) | 16;
  Code[9] = 0xD61F0200U;    // br x16

  // Cover both SP0 and SPx sync/SError vectors: ntoskrnl switches to
  // SP_EL0 (spsel=0) at 0x14050919c before our checkpoints.
  Slots[0] = (UINT32 *)(UINTN)(Vbar + 0x000);
  Slots[1] = (UINT32 *)(UINTN)(Vbar + 0x180);
  Slots[2] = (UINT32 *)(UINTN)(Vbar + 0x200);
  Slots[3] = (UINT32 *)(UINTN)(Vbar + 0x380);
  mVbar = Vbar;
  for (Si = 0; Si < 4; Si++) {
    for (Pull = 0; Pull < 10; Pull++) {
      Slots[Si][Pull] = Code[Pull];
    }
    CleanCache ((UINTN)Slots[Si], 64);
    InvalidateInstructionCacheRange ((VOID *)(UINTN)Slots[Si], 64);
  }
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
  {
    UINT64  T0, T1, Tcr;
    __asm__ __volatile__ ("mrs %0, ttbr0_el1" : "=r" (T0));
    __asm__ __volatile__ ("mrs %0, ttbr1_el1" : "=r" (T1));
    __asm__ __volatile__ ("mrs %0, tcr_el1"   : "=r" (Tcr));
    mMmLogTcr[0] = Tcr;
    mMmLogT0[0]  = T0;
    mMmLogT1[0]  = T1;
    mMmLogN      = 1;
    mMmLogCount  = 1;
    mMmLastTcr   = Tcr;
    mMmLastT0    = T0;
    mMmLastT1    = T1;
  }
  mTextGuard = *(volatile UINT32 *)(UINTN)(UINT64)(UINTN)DrawText;
  mIrqGuard  = *(volatile UINT32 *)(UINTN)(UINT64)(UINTN)IrqEntry;
  CopyMem (mIrqEntryBackup, (VOID *)(UINTN)IrqEntry, sizeof (mIrqEntryBackup));

  mOriginalStartImage = gBS->StartImage;
  mOriginalAllocatePages = gBS->AllocatePages;
  if (mOriginalAllocatePages != NULL) {
    gBS->AllocatePages = HookAllocatePages;
    gBS->Hdr.CRC32 = 0;
    gBS->CalculateCrc32 ((UINT8 *)gBS, sizeof (EFI_BOOT_SERVICES), &gBS->Hdr.CRC32);
  }
  mOriginalGetMemoryMap = gBS->GetMemoryMap;
  if (mOriginalGetMemoryMap != NULL) {
    gBS->GetMemoryMap = HookGetMemoryMap;
    gBS->Hdr.CRC32 = 0;
    gBS->CalculateCrc32 ((UINT8 *)gBS, sizeof (EFI_BOOT_SERVICES), &gBS->Hdr.CRC32);
  }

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

  {
    EFI_EVENT  MmTimer;
    mMmEvtStatus = (UINT64)(UINTN)gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, MmLogNotify, NULL, &MmTimer);
    if (!EFI_ERROR ((EFI_STATUS)mMmEvtStatus)) {
      mMmSetStatus = (UINT64)(UINTN)gBS->SetTimer (MmTimer, TimerPeriodic, (UINT64)10 * 1000 * 10);   // 10 ms
    }
  }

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