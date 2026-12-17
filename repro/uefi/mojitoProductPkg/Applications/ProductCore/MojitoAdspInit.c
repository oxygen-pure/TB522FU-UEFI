// SPDX-License-Identifier: BSD-2-Clause-Patent
// Standard Qualcomm PAS/PIL ADSP bring-up for SM8750 (mojito).
//
// Mirrors Linux qcom_q6v5_pas + qcom_mdt_loader: authenticate the split
// adsp_dtb.mdt image through PAS ID 0x24, then adsp.mdt and its bNN
// segments through PAS ID 1, into the stock SLPI carveouts. ADSP runs the
// pmic_glink charger/battery firmware. Firmware is read from the ESP
// directory \fw\adsp\ (stock Lenovo 076 modem image files); nothing is
// written to any partition.
#include "MojitoAdspInit.h"
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/EFIScm.h>
#include <Guid/FileInfo.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/ArmSmcLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include "PianoProductBootLog.h"

#define MOJITO_ADSP_DIR                 L"\\fw\\adsp\\"
#define MOJITO_ADSP_MAIN_STEM           L"adsp"
#define MOJITO_ADSP_DTB_STEM            L"adsp_dtb"
#define MOJITO_ADSP_MAIN_PAS_ID         1U
#define MOJITO_ADSP_DTB_PAS_ID          0x24U
#define MOJITO_ADSP_MAIN_CARVEOUT_BASE  0x9EE00000ULL
#define MOJITO_ADSP_MAIN_CARVEOUT_SIZE  0x5600000ULL
#define MOJITO_ADSP_DTB_CARVEOUT_BASE   0x9ED80000ULL
#define MOJITO_ADSP_DTB_CARVEOUT_SIZE   0x80000ULL
#define MOJITO_ADSP_FILE_MAX           (1024U * 1024U)
#define MOJITO_ADSP_SEGMENT_MAX        (16U * 1024U * 1024U)
#define MOJITO_ADSP_MAX_PHDRS          128U

#define QCOM_MDT_TYPE_MASK              (7U << 24)
#define QCOM_MDT_TYPE_HASH              (2U << 24)
#define QCOM_MDT_RELOCATABLE            BIT27
#define ELF32_PT_LOAD                   1U

#define SCM_PIL_SVC                     0x02U
#define SCM_PIL_PAS_INIT_IMAGE          (0x02000000U | (SCM_PIL_SVC << 8) | 0x01U)
#define SCM_PIL_PAS_MEM_SETUP           (0x02000000U | (SCM_PIL_SVC << 8) | 0x02U)
#define SCM_PIL_PAS_AUTH_AND_RESET      (0x02000000U | (SCM_PIL_SVC << 8) | 0x05U)
#define SCM_PARAM_PAS_INIT              (0x82U)
#define SCM_PARAM_PAS_MEM_SETUP         (0x03U)
#define SCM_PARAM_PAS_AUTH_RESET        (0x01U)

#define MOJITO_ADSP_DIAG_GUID \
  { 0x7A6B2C41, 0x9E1D, 0x4B7A, { 0x8C, 0x3E, 0x5D, 0x2A, 0xF1, 0x64, 0x90, 0x8B } }

#define MOJITO_ADSP_FLAG_SCM_FOUND      BIT0
#define MOJITO_ADSP_FLAG_FILES_FOUND    BIT1
#define MOJITO_ADSP_FLAG_DTB_ELF        BIT2
#define MOJITO_ADSP_FLAG_DTB_INIT       BIT3
#define MOJITO_ADSP_FLAG_DTB_SETUP      BIT4
#define MOJITO_ADSP_FLAG_DTB_SEGMENTS   BIT5
#define MOJITO_ADSP_FLAG_DTB_AUTH       BIT6
#define MOJITO_ADSP_FLAG_MAIN_ELF       BIT7
#define MOJITO_ADSP_FLAG_MAIN_INIT      BIT8
#define MOJITO_ADSP_FLAG_MAIN_SETUP     BIT9
#define MOJITO_ADSP_FLAG_MAIN_SEGMENTS  BIT10
#define MOJITO_ADSP_FLAG_MAIN_AUTH      BIT11
#define MOJITO_ADSP_FLAG_RAW_SMC        BIT12
#define MOJITO_ADSP_FLAG_SKIPPED        BIT13
#define MOJITO_ADSP_FLAG_BASE_OVERRIDE  BIT14
#define MOJITO_ADSP_FLAG_NO_MEMSETUP    BIT15
#define MOJITO_ADSP_FLAG_NO_SEGMENTS    BIT16
#define MOJITO_ADSP_FLAG_NO_AUTH        BIT17

#pragma pack (push, 1)
typedef struct {
  UINT8   e_ident[16];
  UINT16  e_type;
  UINT16  e_machine;
  UINT32  e_version;
  UINT32  e_entry;
  UINT32  e_phoff;
  UINT32  e_shoff;
  UINT32  e_flags;
  UINT16  e_ehsize;
  UINT16  e_phentsize;
  UINT16  e_phnum;
  UINT16  e_shentsize;
  UINT16  e_shnum;
  UINT16  e_shstrndx;
} ELF32_EHDR;

typedef struct {
  UINT32  p_type;
  UINT32  p_offset;
  UINT32  p_vaddr;
  UINT32  p_paddr;
  UINT32  p_filesz;
  UINT32  p_memsz;
  UINT32  p_flags;
  UINT32  p_align;
} ELF32_PHDR;
#pragma pack (pop)

STATIC_ASSERT (sizeof (ELF32_EHDR) == 52, "ELF32_EHDR layout");
STATIC_ASSERT (sizeof (ELF32_PHDR) == 32, "ELF32_PHDR layout");

typedef struct {
  UINT64  FileBytes;
  UINT64  MinAddr;
  UINT64  MaxAddr;
  UINT64  MemSize;
  UINT64  MetadataAddr;
  UINT32  MetadataBytes;
  UINT32  Segments;
  UINT32  LoadedFiles;
  UINT32  Relocatable;
  UINT64  ScmStatus[3];
  UINT64  TzResult[3];
  UINT64  RawA0[3];
  UINT64  CarveoutBase;
} MOJITO_ADSP_IMAGE_DIAG;

typedef struct {
  UINT32                   Magic;
  UINT32                   Version;
  UINT32                   Stage;
  UINT32                   Flags;
  UINT32                   ScmRevision;
  UINT32                   ScmProtocol;
  UINT32                   RawSmcUsed;
  UINT32                   Reserved;
  UINT64                   Status;
  MOJITO_ADSP_IMAGE_DIAG   Dtb;
  MOJITO_ADSP_IMAGE_DIAG   Main;
} MOJITO_ADSP_DIAG;

STATIC EFI_GUID    mMojitoAdspDiagGuid = MOJITO_ADSP_DIAG_GUID;
STATIC BOOLEAN     mAdspAttempted;
STATIC EFI_STATUS  mAdspStatus = EFI_NOT_STARTED;

STATIC
EFI_STATUS
ReadVolumeFileEx (
  IN  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs,
  IN  CONST CHAR16                     *Path,
  IN  UINTN                            MaxSize,
  OUT UINT8                            **Data,
  OUT UINTN                            *Size
  )
{
  EFI_FILE_PROTOCOL   *Root = NULL;
  EFI_FILE_PROTOCOL   *File = NULL;
  UINT8               InfoStorage[SIZE_OF_EFI_FILE_INFO + 512];
  UINTN               InfoSize = sizeof (InfoStorage);
  EFI_STATUS          Status;
  EFI_STATUS          CloseStatus;

  *Data = NULL;
  *Size = 0;
  Status = Fs->OpenVolume (Fs, &Root);
  if (EFI_ERROR (Status) || Root == NULL) {
    return Status;
  }

  Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  CloseStatus = Root->Close (Root);
  if (Status == EFI_SUCCESS) {
    Status = CloseStatus;
  }
  if (EFI_ERROR (Status) || File == NULL) {
    if (File != NULL) {
      File->Close (File);
    }
    return Status;
  }

  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, InfoStorage);
  if (Status == EFI_SUCCESS) {
    EFI_FILE_INFO *Info = (EFI_FILE_INFO *)(VOID *)InfoStorage;
    if ((Info->Attribute & EFI_FILE_DIRECTORY) != 0U ||
        Info->FileSize == 0U ||
        Info->FileSize > MaxSize) {
      Status = EFI_VOLUME_CORRUPTED;
    } else {
      *Size = (UINTN)Info->FileSize;
      *Data = AllocatePool (*Size);
      if (*Data == NULL) {
        Status = EFI_OUT_OF_RESOURCES;
      } else {
        UINTN Bytes = *Size;
        Status = File->Read (File, &Bytes, *Data);
        if (Status == EFI_SUCCESS && Bytes != *Size) {
          Status = EFI_VOLUME_CORRUPTED;
        }
        if (EFI_ERROR (Status)) {
          FreePool (*Data);
          *Data = NULL;
          *Size = 0;
        }
      }
    }
  }

  CloseStatus = File->Close (File);
  if (Status == EFI_SUCCESS) {
    Status = CloseStatus;
  }
  return Status;
}

STATIC
EFI_STATUS
FindAdspFiles (
  OUT EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  **FoundFs,
  OUT UINT8                            **MainData,
  OUT UINTN                            *MainSize,
  OUT UINT8                            **DtbData,
  OUT UINTN                            *DtbSize
  )
{
  EFI_HANDLE  *Handles = NULL;
  UINTN       Count = 0;
  EFI_STATUS  Status;

  *FoundFs = NULL;
  *MainData = NULL;
  *MainSize = 0;
  *DtbData = NULL;
  *DtbSize = 0;

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiSimpleFileSystemProtocolGuid,
                  NULL,
                  &Count,
                  &Handles
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (UINTN Index = 0; Index < Count; ++Index) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
    UINT8                           *Dtb = NULL;
    UINT8                           *Main = NULL;
    UINTN                           DtbBytes = 0;
    UINTN                           MainBytes = 0;

    if (EFI_ERROR (gBS->HandleProtocol (
                      Handles[Index],
                      &gEfiSimpleFileSystemProtocolGuid,
                      (VOID **)&Fs
                      )) || Fs == NULL) {
      continue;
    }
    if (EFI_ERROR (ReadVolumeFileEx (
                     Fs,
                     MOJITO_ADSP_DIR L"adsp_dtb.mdt",
                     MOJITO_ADSP_FILE_MAX,
                     &Dtb,
                     &DtbBytes
                     ))) {
      continue;
    }
    if (EFI_ERROR (ReadVolumeFileEx (
                     Fs,
                     MOJITO_ADSP_DIR L"adsp.mdt",
                     MOJITO_ADSP_FILE_MAX,
                     &Main,
                     &MainBytes
                     ))) {
      FreePool (Dtb);
      continue;
    }
    *FoundFs = Fs;
    *DtbData = Dtb;
    *DtbSize = DtbBytes;
    *MainData = Main;
    *MainSize = MainBytes;
    FreePool (Handles);
    return EFI_SUCCESS;
  }

  FreePool (Handles);
  return EFI_NOT_FOUND;
}

STATIC
VOID
BuildSegmentPath (
  OUT CHAR16       *Path,
  IN  UINTN        PathChars,
  IN  CONST CHAR16 *Stem,
  IN  UINTN        Index
  )
{
  UnicodeSPrint (
    Path,
    PathChars * sizeof (CHAR16),
    MOJITO_ADSP_DIR L"%s.b%02u",
    Stem,
    (UINT32)Index
    );
}

STATIC
VOID
GetPhdr (
  IN  CONST UINT8   *Mdt,
  IN  CONST ELF32_EHDR *Ehdr,
  IN  UINTN         Index,
  OUT ELF32_PHDR    *Phdr
  )
{
  CopyMem (
    Phdr,
    Mdt + Ehdr->e_phoff + Index * sizeof (ELF32_PHDR),
    sizeof (*Phdr)
    );
}

STATIC
VOID
CarveoutWrite (
  IN UINT64       Address,
  IN CONST UINT8  *Source,
  IN UINTN        Length
  )
{
  if (((Address | (UINT64)(UINTN)Source | Length) & 3U) == 0U) {
    for (UINTN Offset = 0; Offset < Length; Offset += 4U) {
      UINT32 Value;
      CopyMem (&Value, Source + Offset, sizeof (Value));
      *(volatile UINT32 *)(UINTN)(Address + Offset) = Value;
    }
  } else {
    for (UINTN Offset = 0; Offset < Length; ++Offset) {
      *(volatile UINT8 *)(UINTN)(Address + Offset) = Source[Offset];
    }
  }
  MemoryFence ();
}

STATIC
VOID
CarveoutZero (
  IN UINT64  Address,
  IN UINTN   Length
  )
{
  if (((Address | Length) & 3U) == 0U) {
    for (UINTN Offset = 0; Offset < Length; Offset += 4U) {
      *(volatile UINT32 *)(UINTN)(Address + Offset) = 0U;
    }
  } else {
    for (UINTN Offset = 0; Offset < Length; ++Offset) {
      *(volatile UINT8 *)(UINTN)(Address + Offset) = 0U;
    }
  }
  MemoryFence ();
}

STATIC
EFI_STATUS
ScmPasCall (
  IN  QCOM_SCM_PROTOCOL  *Scm,
  IN  UINT32             SmcId,
  IN  UINT32             ParamId,
  IN  UINT64             *Parameters,
  OUT UINT64             *TzResult,
  OUT UINT64             *RawA0
  )
{
  UINT64     Results[4];
  EFI_STATUS Status;

  ZeroMem (Results, sizeof (Results));
  ZeroMem (Parameters + 3, sizeof (UINT64) * 7);
  if (RawA0 != NULL) {
    *RawA0 = 0U;
  }
  if (Scm != NULL) {
    Status = Scm->ScmSipSysCall (Scm, SmcId, ParamId, Parameters, Results);
    if (TzResult != NULL) {
      *TzResult = Results[1];
    }
    if (EFI_ERROR (Status)) {
      return Status;
    }
    if (Results[1] != 0U) {
      return EFI_DEVICE_ERROR;
    }
    return EFI_SUCCESS;
  } else {
    ARM_SMC_ARGS Args;
    UINTN        Call = (UINTN)(SmcId | 0x40000000U);
    UINTN        Token = 0U;
    UINT64       A0 = 0U;
    UINT64       A1 = 0U;

    for (UINTN Retry = 0; Retry < 100000U; ++Retry) {
      ZeroMem (&Args, sizeof (Args));
      Args.Arg0 = Call;
      Args.Arg1 = ParamId;
      Args.Arg2 = (UINTN)Parameters[0];
      Args.Arg3 = (UINTN)Parameters[1];
      Args.Arg4 = (UINTN)Parameters[2];
      Args.Arg5 = (UINTN)Parameters[3];
      Args.Arg6 = Token;
      ArmCallSmc (&Args);
      A0 = Args.Arg0;
      A1 = Args.Arg1;
      if (Args.Arg0 > 0U) {
        Call = Args.Arg0;
        Token = Args.Arg6;
        continue;
      }
      break;
    }
    if (RawA0 != NULL) {
      *RawA0 = A0;
    }
    if (TzResult != NULL) {
      *TzResult = A1;
    }
    if (A0 != 0U || A1 != 0U) {
      return EFI_DEVICE_ERROR;
    }
    return EFI_SUCCESS;
  }
}

STATIC
EFI_STATUS
LoadAdspImage (
  IN  QCOM_SCM_PROTOCOL               *Scm,
  IN  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs,
  IN  CONST CHAR16                    *Stem,
  IN  UINT32                          PasId,
  IN  UINT64                          CarveoutBase,
  IN  UINT64                          CarveoutSize,
  IN  BOOLEAN                         SkipMemSetup,
  IN  BOOLEAN                         SkipSegments,
  IN  BOOLEAN                         SkipAuth,
  IN  UINT64                          SegmentLimit,
  IN  CONST UINT8                     *Mdt,
  IN  UINTN                           MdtSize,
  OUT MOJITO_ADSP_IMAGE_DIAG          *Diag,
  IN OUT UINT32                       *Flags,
  IN  UINT32                          FlagElf,
  IN  UINT32                          FlagInit,
  IN  UINT32                          FlagSetup,
  IN  UINT32                          FlagSegments,
  IN  UINT32                          FlagAuth
  )
{
  ELF32_EHDR  Ehdr;
  ELF32_PHDR  Phdr;
  ELF32_PHDR  HashPhdr;
  UINTN       HashIndex = 0;
  UINTN       HeaderSize = 0;
  UINTN       HashSize = 0;
  UINTN       MetadataSize = 0;
  UINTN       Pages = 0;
  EFI_PHYSICAL_ADDRESS MetadataAddr = 0;
  UINT64      MinAddr = MAX_UINT64;
  UINT64      MaxAddr = 0;
  UINT64      MemSize = 0;
  UINT32      Loadable = 0;
  UINT32      LoadedFiles = 0;
  BOOLEAN     Relocate = FALSE;
  UINT64      Parameters[10];
  EFI_STATUS  Status = EFI_SUCCESS;
  CHAR16      SegmentPath[96];

  Diag->FileBytes = MdtSize;
  Diag->CarveoutBase = CarveoutBase;
  if (MdtSize < sizeof (ELF32_EHDR)) {
    return EFI_COMPROMISED_DATA;
  }
  CopyMem (&Ehdr, Mdt, sizeof (Ehdr));
  if (CompareMem (Ehdr.e_ident, "\x7f" "ELF", 4) != 0 ||
      Ehdr.e_ident[4] != 1U ||
      Ehdr.e_ident[5] != 1U ||
      Ehdr.e_phentsize != sizeof (ELF32_PHDR) ||
      Ehdr.e_phnum < 2U ||
      Ehdr.e_phnum > MOJITO_ADSP_MAX_PHDRS) {
    return EFI_COMPROMISED_DATA;
  }
  if ((UINT64)Ehdr.e_phoff + (UINT64)Ehdr.e_phnum * sizeof (ELF32_PHDR) > MdtSize) {
    return EFI_COMPROMISED_DATA;
  }

  GetPhdr (Mdt, &Ehdr, 0, &Phdr);
  if (Phdr.p_type == ELF32_PT_LOAD) {
    return EFI_COMPROMISED_DATA;
  }
  HeaderSize = Phdr.p_filesz;
  if (HeaderSize < sizeof (ELF32_EHDR) || HeaderSize > MdtSize) {
    return EFI_COMPROMISED_DATA;
  }
  for (UINTN Index = 1; Index < Ehdr.e_phnum; ++Index) {
    GetPhdr (Mdt, &Ehdr, Index, &Phdr);
    if ((Phdr.p_flags & QCOM_MDT_TYPE_MASK) == QCOM_MDT_TYPE_HASH) {
      HashIndex = Index;
      HashPhdr = Phdr;
      break;
    }
  }
  if (HashIndex == 0U) {
    return EFI_COMPROMISED_DATA;
  }
  HashSize = HashPhdr.p_filesz;
  if (HashSize == 0U || HashSize > 1024U * 1024U) {
    return EFI_COMPROMISED_DATA;
  }
  if (HeaderSize + HashSize > (1024U * 1024U)) {
    return EFI_COMPROMISED_DATA;
  }
  MetadataSize = HeaderSize + HashSize;

  Loadable = 0;
  for (UINTN Index = 0; Index < Ehdr.e_phnum; ++Index) {
    GetPhdr (Mdt, &Ehdr, Index, &Phdr);
    if (Phdr.p_type != ELF32_PT_LOAD ||
        (Phdr.p_flags & QCOM_MDT_TYPE_MASK) == QCOM_MDT_TYPE_HASH ||
        Phdr.p_memsz == 0U) {
      continue;
    }
    ++Loadable;
    if ((Phdr.p_flags & QCOM_MDT_RELOCATABLE) != 0U) {
      Relocate = TRUE;
    }
    if ((UINT64)Phdr.p_paddr < MinAddr) {
      MinAddr = Phdr.p_paddr;
    }
    if ((UINT64)Phdr.p_paddr + Phdr.p_memsz > MaxAddr) {
      MaxAddr = ALIGN_VALUE ((UINT64)Phdr.p_paddr + Phdr.p_memsz, EFI_PAGE_SIZE);
    }
  }
  if (Loadable == 0U || MaxAddr <= MinAddr) {
    return EFI_COMPROMISED_DATA;
  }
  MemSize = MaxAddr - MinAddr;
  if (MemSize > CarveoutSize) {
    return EFI_BUFFER_TOO_SMALL;
  }

  Diag->MinAddr = MinAddr;
  Diag->MaxAddr = MaxAddr;
  Diag->MemSize = MemSize;
  Diag->MetadataBytes = (UINT32)MetadataSize;
  Diag->Segments = Loadable;
  Diag->Relocatable = Relocate ? 1U : 0U;
  *Flags |= FlagElf;

  Pages = (MetadataSize + EFI_PAGE_SIZE - 1U) / EFI_PAGE_SIZE;
  Status = gBS->AllocatePages (
                  AllocateAnyPages,
                  EfiReservedMemoryType,
                  Pages,
                  &MetadataAddr
                  );
  if (EFI_ERROR (Status) || MetadataAddr == 0U) {
    return EFI_OUT_OF_RESOURCES;
  }
  Diag->MetadataAddr = MetadataAddr;
  ZeroMem ((VOID *)(UINTN)MetadataAddr, Pages * EFI_PAGE_SIZE);
  CopyMem ((VOID *)(UINTN)MetadataAddr, Mdt, HeaderSize);
  if (HeaderSize + HashSize == MdtSize) {
    // Split MDT: hash segment immediately follows the ELF header and phdrs.
    CopyMem ((VOID *)(UINTN)(MetadataAddr + HeaderSize), Mdt + HeaderSize, HashSize);
  } else if ((UINT64)HashPhdr.p_offset + HashSize <= MdtSize) {
    CopyMem ((VOID *)(UINTN)(MetadataAddr + HeaderSize), Mdt + HashPhdr.p_offset, HashSize);
  } else {
    UINT8 *HashData = NULL;
    UINTN HashBytes = 0;

    BuildSegmentPath (SegmentPath, ARRAY_SIZE (SegmentPath), Stem, HashIndex);
    Status = ReadVolumeFileEx (Fs, SegmentPath, MOJITO_ADSP_SEGMENT_MAX, &HashData, &HashBytes);
    if (EFI_ERROR (Status) || HashBytes != HashSize) {
      if (HashData != NULL) {
        FreePool (HashData);
      }
      return EFI_COMPROMISED_DATA;
    }
    CopyMem ((VOID *)(UINTN)(MetadataAddr + HeaderSize), HashData, HashSize);
    FreePool (HashData);
  }
  WriteBackDataCacheRange ((VOID *)(UINTN)MetadataAddr, Pages * EFI_PAGE_SIZE);

  Parameters[0] = PasId;
  Parameters[1] = (UINT64)MetadataAddr;
  Parameters[2] = 0U;
  Status = ScmPasCall (
             Scm,
             SCM_PIL_PAS_INIT_IMAGE,
             SCM_PARAM_PAS_INIT,
             Parameters,
             &Diag->TzResult[0],
             &Diag->RawA0[0]
             );
  Diag->ScmStatus[0] = Status;
  if (EFI_ERROR (Status)) {
    return Status;
  }
  *Flags |= FlagInit;

  if (Relocate && !SkipMemSetup) {
    Parameters[0] = PasId;
    Parameters[1] = CarveoutBase;
    Parameters[2] = MemSize;
    Status = ScmPasCall (
               Scm,
               SCM_PIL_PAS_MEM_SETUP,
               SCM_PARAM_PAS_MEM_SETUP,
               Parameters,
               &Diag->TzResult[1],
               &Diag->RawA0[1]
               );
    Diag->ScmStatus[1] = Status;
    if (EFI_ERROR (Status)) {
      return Status;
    }
  } else {
    Diag->ScmStatus[1] = EFI_SUCCESS;
  }
  *Flags |= FlagSetup;
  if (SkipSegments) {
    Diag->ScmStatus[2] = EFI_SUCCESS;
    return EFI_SUCCESS;
  }

  for (UINTN Index = 0; Index < Ehdr.e_phnum; ++Index) {
    UINT64 Offset;
    UINT64 Destination;
    UINT8  *SegmentData = NULL;
    UINTN  SegmentBytes = 0;

    GetPhdr (Mdt, &Ehdr, Index, &Phdr);
    if (Phdr.p_type != ELF32_PT_LOAD ||
        (Phdr.p_flags & QCOM_MDT_TYPE_MASK) == QCOM_MDT_TYPE_HASH ||
        Phdr.p_memsz == 0U) {
      continue;
    }
    if (Phdr.p_filesz > Phdr.p_memsz) {
      return EFI_COMPROMISED_DATA;
    }
    if (Relocate) {
      if ((UINT64)Phdr.p_paddr < MinAddr) {
        return EFI_COMPROMISED_DATA;
      }
      Offset = (UINT64)Phdr.p_paddr - MinAddr;
    } else {
      if ((UINT64)Phdr.p_paddr < CarveoutBase) {
        return EFI_COMPROMISED_DATA;
      }
      Offset = (UINT64)Phdr.p_paddr - CarveoutBase;
    }
    if (Offset + Phdr.p_memsz > CarveoutSize) {
      return EFI_COMPROMISED_DATA;
    }
    Destination = CarveoutBase + Offset;
    if (SegmentLimit != 0U && Destination + Phdr.p_memsz > SegmentLimit) {
      continue;
    }

    if (Phdr.p_filesz != 0U) {
      BuildSegmentPath (SegmentPath, ARRAY_SIZE (SegmentPath), Stem, Index);
      Status = ReadVolumeFileEx (
                 Fs,
                 SegmentPath,
                 Phdr.p_filesz,
                 &SegmentData,
                 &SegmentBytes
                 );
      if (EFI_ERROR (Status) || SegmentBytes != Phdr.p_filesz) {
        if (SegmentData != NULL) {
          FreePool (SegmentData);
        }
        return EFI_COMPROMISED_DATA;
      }
      CarveoutWrite (Destination, SegmentData, SegmentBytes);
      FreePool (SegmentData);
      ++LoadedFiles;
    }
    if (Phdr.p_memsz > Phdr.p_filesz) {
      CarveoutZero (Destination + Phdr.p_filesz, Phdr.p_memsz - Phdr.p_filesz);
    }
  }
  Diag->LoadedFiles = LoadedFiles;
  *Flags |= FlagSegments;
  // Make sure every segment store is visible to TZ/ADSP even if the UEFI
  // page-table mapping of the carveout is cacheable (write-through region).
  WriteBackDataCacheRange ((VOID *)(UINTN)CarveoutBase, (UINTN)MemSize);
  if (SkipAuth) {
    Diag->ScmStatus[2] = EFI_SUCCESS;
    return EFI_SUCCESS;
  }

  Parameters[0] = PasId;
  Parameters[1] = 0U;
  Parameters[2] = 0U;
  Status = ScmPasCall (
             Scm,
             SCM_PIL_PAS_AUTH_AND_RESET,
             SCM_PARAM_PAS_AUTH_RESET,
             Parameters,
             &Diag->TzResult[2],
             &Diag->RawA0[2]
             );
  Diag->ScmStatus[2] = Status;
  if (EFI_ERROR (Status)) {
    return Status;
  }
  *Flags |= FlagAuth;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
MojitoAdspInit (
  VOID
  )
{
  MOJITO_ADSP_DIAG                Diag;
  QCOM_SCM_PROTOCOL               *Scm = NULL;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
  UINT8                           *MainData = NULL;
  UINT8                           *DtbData = NULL;
  UINTN                           MainSize = 0;
  UINTN                           DtbSize = 0;
  UINT64                          MainBase = MOJITO_ADSP_MAIN_CARVEOUT_BASE;
  EFI_STATUS                      Status;
  EFI_STATUS                      SetStatus;
  CHAR8                           Text[512];
  CHAR16                          Summary[192];

  if (mAdspAttempted) {
    return mAdspStatus;
  }
  mAdspAttempted = TRUE;

  ZeroMem (&Diag, sizeof (Diag));
  Diag.Magic   = SIGNATURE_32 ('M', 'J', 'A', 'D');
  Diag.Version = 1U;
  Diag.Stage   = 1U;
  Status       = EFI_SUCCESS;

  // Stage 1: QCOM_SCM_PROTOCOL when available; otherwise raw SIP SMC.
  Status = gBS->LocateProtocol (&gQcomScmProtocolGuid, NULL, (VOID **)&Scm);
  if (EFI_ERROR (Status) || Scm == NULL) {
    Scm = NULL;
    Diag.RawSmcUsed = 1U;
    Diag.Flags |= MOJITO_ADSP_FLAG_RAW_SMC;
  } else {
    Diag.ScmRevision = (UINT32)Scm->Revision;
    Diag.ScmProtocol = 1U;
    Diag.Flags |= MOJITO_ADSP_FLAG_SCM_FOUND;
  }

  // Stage 2: read both MDT headers from the ESP \fw\adsp directory.
  Diag.Stage = 2U;
  Status = FindAdspFiles (&Fs, &MainData, &MainSize, &DtbData, &DtbSize);
  if (EFI_ERROR (Status) || Fs == NULL || MainData == NULL || DtbData == NULL) {
    Status = EFI_NOT_FOUND;
    goto Done;
  }
  Diag.Flags |= MOJITO_ADSP_FLAG_FILES_FOUND;
  Diag.Main.CarveoutBase = MainBase;

  // Stage 3: authenticate/load adsp_dtb.mdt through PAS 0x24 first.
  Diag.Stage = 3U;
  Status = LoadAdspImage (
             Scm,
             Fs,
             MOJITO_ADSP_DTB_STEM,
             MOJITO_ADSP_DTB_PAS_ID,
             MOJITO_ADSP_DTB_CARVEOUT_BASE,
             MOJITO_ADSP_DTB_CARVEOUT_SIZE,
             FALSE,
             FALSE,
             FALSE,
             0U,
             DtbData,
             DtbSize,
             &Diag.Dtb,
             &Diag.Flags,
             MOJITO_ADSP_FLAG_DTB_ELF,
             MOJITO_ADSP_FLAG_DTB_INIT,
             MOJITO_ADSP_FLAG_DTB_SETUP,
             MOJITO_ADSP_FLAG_DTB_SEGMENTS,
             MOJITO_ADSP_FLAG_DTB_AUTH
             );
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  // Stage 4: authenticate/load adsp.mdt + split bNN segments through PAS 1.
  Diag.Stage = 4U;
  Status = LoadAdspImage (
             Scm,
             Fs,
             MOJITO_ADSP_MAIN_STEM,
             MOJITO_ADSP_MAIN_PAS_ID,
             MainBase,
             MOJITO_ADSP_MAIN_CARVEOUT_SIZE,
             FALSE,
             FALSE,
             FALSE,
             0U,
             MainData,
             MainSize,
             &Diag.Main,
             &Diag.Flags,
             MOJITO_ADSP_FLAG_MAIN_ELF,
             MOJITO_ADSP_FLAG_MAIN_INIT,
             MOJITO_ADSP_FLAG_MAIN_SETUP,
             MOJITO_ADSP_FLAG_MAIN_SEGMENTS,
             MOJITO_ADSP_FLAG_MAIN_AUTH
             );
  if (EFI_ERROR (Status)) {
    goto Done;
  }

  Diag.Stage = 5U;
  Status = EFI_SUCCESS;

Done:
  if (DtbData != NULL) {
    FreePool (DtbData);
  }
  if (MainData != NULL) {
    FreePool (MainData);
  }
  Diag.Status = Status;

  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_WARN,
      "MojitoAdspInit: failed stage=%u flags=0x%x status=%r dtb=%r/0x%lx main=%r/0x%lx raw=%u\n",
      Diag.Stage,
      Diag.Flags,
      Status,
      Diag.Dtb.ScmStatus[0],
      Diag.Dtb.TzResult[0],
      Diag.Main.ScmStatus[0],
      Diag.Main.TzResult[0],
      Diag.RawSmcUsed
      ));
  } else {
    DEBUG ((
      DEBUG_WARN,
      "MojitoAdspInit: ADSP loaded dtb=%lu/%u/%lx main=%lu/%u/%u/%lx raw=%u\n",
      Diag.Dtb.FileBytes,
      Diag.Dtb.Segments,
      Diag.Dtb.MetadataAddr,
      Diag.Main.FileBytes,
      Diag.Main.Segments,
      Diag.Main.LoadedFiles,
      Diag.Main.MetadataAddr,
      Diag.RawSmcUsed
      ));
  }

  SetStatus = gRT->SetVariable (
                    L"MojitoAdspDiag",
                    &mMojitoAdspDiagGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS |
                    EFI_VARIABLE_NON_VOLATILE,
                    sizeof (Diag),
                    &Diag
                    );
  if (EFI_ERROR (SetStatus)) {
    gRT->SetVariable (
           L"MojitoAdspDiag",
           &mMojitoAdspDiagGuid,
           EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
           sizeof (Diag),
           &Diag
           );
  }

  AsciiSPrint (
    Text,
    sizeof (Text),
    "adsp stage=%u flags=0x%x status=%r raw=%u\r\n"
    "dtb file=%lu seg=%u files=%u meta=%u addr=%lx min=%lx max=%lx size=%lx init=%r/0x%lx setup=%r/0x%lx auth=%r/0x%lx\r\n"
    "main file=%lu seg=%u files=%u meta=%u addr=%lx min=%lx max=%lx size=%lx init=%r/0x%lx setup=%r/0x%lx auth=%r/0x%lx\r\n",
    Diag.Stage,
    Diag.Flags,
    Status,
    Diag.RawSmcUsed,
    Diag.Dtb.FileBytes,
    Diag.Dtb.Segments,
    Diag.Dtb.LoadedFiles,
    Diag.Dtb.MetadataBytes,
    Diag.Dtb.MetadataAddr,
    Diag.Dtb.MinAddr,
    Diag.Dtb.MaxAddr,
    Diag.Dtb.MemSize,
    Diag.Dtb.ScmStatus[0],
    Diag.Dtb.TzResult[0],
    Diag.Dtb.ScmStatus[1],
    Diag.Dtb.TzResult[1],
    Diag.Dtb.ScmStatus[2],
    Diag.Dtb.TzResult[2],
    Diag.Main.FileBytes,
    Diag.Main.Segments,
    Diag.Main.LoadedFiles,
    Diag.Main.MetadataBytes,
    Diag.Main.MetadataAddr,
    Diag.Main.MinAddr,
    Diag.Main.MaxAddr,
    Diag.Main.MemSize,
    Diag.Main.ScmStatus[0],
    Diag.Main.TzResult[0],
    Diag.Main.ScmStatus[1],
    Diag.Main.TzResult[1],
    Diag.Main.ScmStatus[2],
    Diag.Main.TzResult[2]
    );
  UnicodeSPrint (
    Summary,
    sizeof (Summary),
    L"st %u fl %x dtb %lx main %lx init %r auth %r raw %u",
    Diag.Stage,
    Diag.Flags,
    Diag.Dtb.TzResult[0],
    Diag.Main.TzResult[0],
    Diag.Main.ScmStatus[0],
    Diag.Main.ScmStatus[2],
    Diag.RawSmcUsed
    );
  PianoProductBootLogMessage (L"ADSP / PIL init result", Summary, EFI_SUCCESS, FALSE);

  mAdspStatus = Status;
  return Status;
}