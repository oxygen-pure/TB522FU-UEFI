// SPDX-License-Identifier: BSD-2-Clause-Patent
// Standard Qualcomm PAS/PIL ZAP-shader bring-up for the SM8750 Adreno 830.
//
// Mirrors Linux adreno_zap_shader_load()/qcom_mdt_load() and the Erhai UEFI
// loader: read \fw\gen80000_zap.mbn (ELF32 Qualcomm MDT), copy the ELF header
// plus hash segment into a 4 KiB metadata buffer, issue PAS_INIT_IMAGE,
// PAS_MEM_SETUP, load the PT_LOAD segment into the GPU micro-code carveout,
// then issue PAS_AUTH_AND_RESET for GPU PAS ID 13. GPU0 is exposed to the OS
// only after AUTH_AND_RESET succeeds (dynamic SSDT, same pattern as WCN0).
#include "MojitoGpuInit.h"
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/AcpiTable.h>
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
#include "MojitoGpuSsdt.h"
#include "PianoNativeImages.h"
#include "PianoProductBootLog.h"

#define MOJITO_GPU_PAS_ID               13U
#define MOJITO_GPU_CARVEOUT_BASE        0x9B09A000ULL
#define MOJITO_GPU_CARVEOUT_SIZE        0x2000U
#define MOJITO_GPU_ZAP_PATH             L"\\fw\\gen80000_zap.mbn"
#define MOJITO_GPU_ZAP_FALLBACK_PATH    L"\\EFI\\MOJITO\\gen80000_zap.mbn"
#define MOJITO_GPU_FILE_MAX             (1024U * 1024U)

#define QCOM_MDT_TYPE_MASK              (7U << 24)
#define QCOM_MDT_TYPE_HASH              (2U << 24)
#define QCOM_MDT_RELOCATABLE            BIT27
#define ELF32_PT_LOAD                   1U

#define SCM_PIL_SVC                     0x02U
#define SCM_PIL_PAS_INIT_IMAGE          (0x02000000U | (SCM_PIL_SVC << 8) | 0x01U)
#define SCM_PIL_PAS_MEM_SETUP           (0x02000000U | (SCM_PIL_SVC << 8) | 0x02U)
#define SCM_PIL_PAS_AUTH_AND_RESET      (0x02000000U | (SCM_PIL_SVC << 8) | 0x05U)
#define SCM_PARAM_PAS_INIT              (0x82U) // 2 args: VAL, BUF_RW
#define SCM_PARAM_PAS_MEM_SETUP         (0x03U) // 3 args: VAL, VAL, VAL
#define SCM_PARAM_PAS_AUTH_RESET        (0x01U) // 1 arg: VAL

#define MOJITO_GPU_DIAG_GUID \
  { 0x5B7E3C91, 0x2D4A, 0x4F18, { 0x9C, 0x63, 0x1A, 0x8E, 0x4D, 0xF2, 0x70, 0xB5 } }

#define MOJITO_GPU_FLAG_SCM_FOUND       BIT0
#define MOJITO_GPU_FLAG_FILE_FOUND      BIT1
#define MOJITO_GPU_FLAG_ELF_VALID       BIT2
#define MOJITO_GPU_FLAG_RELOCATABLE     BIT3
#define MOJITO_GPU_FLAG_PAS_INIT_OK     BIT4
#define MOJITO_GPU_FLAG_PAS_SETUP_OK    BIT5
#define MOJITO_GPU_FLAG_SEGMENTS_OK     BIT6
#define MOJITO_GPU_FLAG_AUTH_OK         BIT7
#define MOJITO_GPU_FLAG_ACPI_OK         BIT8
#define MOJITO_GPU_FLAG_RAW_SMC         BIT9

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
  UINT32      Magic;
  UINT32      Version;
  UINT32      Stage;
  UINT32      Flags;
  UINT32      PasId;
  UINT32      ScmRevision;
  UINT64      FileBytes;
  UINT64      MetadataBytes;
  UINT32      EhdrBytes;
  UINT32      HashBytes;
  UINT64      MinAddr;
  UINT64      MaxAddr;
  UINT64      MemSize;
  UINT64      SegmentPaddr;
  UINT64      SegmentMemSz;
  UINT64      Status;
  UINT64      ScmStatus[3];
  UINT64      TzResult[3];
  UINT32      AcpiInstalled;
  UINT32      Reserved;
  UINT64      ShmBridgeLoadResult;
  UINT64      ScmLoadResult;
  UINT32      ShmBridgeAttempted;
  UINT32      ScmAttempted;
  UINT32      ShmBridgeProtocol;
  UINT32      ScmProtocol;
  UINT32      RawSmcUsed;
  UINT32      RawSmcReserved;
  UINT64      MetadataAddr;
  UINT64      RawSmcA0[3];
} MOJITO_GPU_DIAG;

STATIC_ASSERT (sizeof (MOJITO_GPU_DIAG) <= 0x200U, "MOJITO_GPU_DIAG exceeds ramoops slot");

STATIC EFI_GUID mMojitoGpuDiagGuid = MOJITO_GPU_DIAG_GUID;
STATIC BOOLEAN  mGpuAttempted;
STATIC EFI_STATUS mGpuStatus = EFI_NOT_STARTED;

STATIC
EFI_STATUS
ReadVolumeFile (
  IN  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs,
  IN  CONST CHAR16                     *Path,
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
        Info->FileSize > MOJITO_GPU_FILE_MAX) {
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
FindZapFile (
  OUT UINT8                            **Data,
  OUT UINTN                            *Size,
  OUT EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  **FoundFs
  )
{
  EFI_HANDLE                  *Handles = NULL;
  UINTN                       Count = 0;
  EFI_STATUS                  Status;
  STATIC CONST CHAR16 *Paths[] = {
    MOJITO_GPU_ZAP_PATH,
    MOJITO_GPU_ZAP_FALLBACK_PATH
  };

  *Data = NULL;
  *Size = 0;
  *FoundFs = NULL;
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
    if (EFI_ERROR (gBS->HandleProtocol (
                      Handles[Index],
                      &gEfiSimpleFileSystemProtocolGuid,
                      (VOID **)&Fs
                      )) || Fs == NULL) {
      continue;
    }
    for (UINTN PathIndex = 0; PathIndex < ARRAY_SIZE (Paths); ++PathIndex) {
      UINT8 *Buffer = NULL;
      UINTN Bytes = 0;
      EFI_STATUS ReadStatus = ReadVolumeFile (Fs, Paths[PathIndex], &Buffer, &Bytes);
      if (ReadStatus == EFI_SUCCESS && Buffer != NULL) {
        *Data = Buffer;
        *Size = Bytes;
        *FoundFs = Fs;
        FreePool (Handles);
        return EFI_SUCCESS;
      }
    }
  }

  FreePool (Handles);
  return EFI_NOT_FOUND;
}

STATIC
VOID
WriteDiagFile (
  IN EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs,
  IN CONST CHAR8                      *Text,
  IN UINTN                            Length
  )
{
  EFI_FILE_PROTOCOL *Root = NULL;
  EFI_FILE_PROTOCOL *Dir = NULL;
  EFI_FILE_PROTOCOL *File = NULL;
  EFI_STATUS        Status;
  UINT8             InfoStorage[SIZE_OF_EFI_FILE_INFO + 64];
  UINTN             InfoSize;

  if (Fs == NULL || Text == NULL || Length == 0U) {
    return;
  }
  Status = Fs->OpenVolume (Fs, &Root);
  if (EFI_ERROR (Status) || Root == NULL) {
    return;
  }
  (VOID)Dir;
  Status = Root->Open (
                  Root,
                  &File,
                  L"\\fw\\gpudiag.txt",
                  EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
                  0
                  );
  if (!EFI_ERROR (Status) && File != NULL) {
    UINTN Bytes = Length;
    Status = File->Write (File, &Bytes, (VOID *)Text);
    if (!EFI_ERROR (Status) && Bytes == Length) {
      InfoSize = sizeof (InfoStorage);
      if (!EFI_ERROR (File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, InfoStorage))) {
        EFI_FILE_INFO *Info = (EFI_FILE_INFO *)(VOID *)InfoStorage;
        Info->FileSize = Length;
        (VOID)File->SetInfo (File, &gEfiFileInfoGuid, InfoSize, InfoStorage);
      }
      (VOID)File->Flush (File);
    }
    File->Close (File);
  }
  Root->Close (Root);
}

STATIC
VOID
WriteDiagToVolumes (
  IN CONST CHAR8  *Text,
  IN UINTN        Length
  )
{
  EFI_HANDLE *Handles = NULL;
  UINTN      Count = 0;
  if (EFI_ERROR (gBS->LocateHandleBuffer (
                   ByProtocol,
                   &gEfiSimpleFileSystemProtocolGuid,
                   NULL,
                   &Count,
                   &Handles
                   ))) {
    return;
  }
  for (UINTN Index = 0; Index < Count; ++Index) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
    if (!EFI_ERROR (gBS->HandleProtocol (
                      Handles[Index],
                      &gEfiSimpleFileSystemProtocolGuid,
                      (VOID **)&Fs
                      )) && Fs != NULL) {
      WriteDiagFile (Fs, Text, Length);
    }
  }
  FreePool (Handles);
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
    // ScmDxeCompat returns the TZ syscall status in Results[1] (SMC x1 ==
    // Linux qcom_scm_res.result[0]).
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
    // Direct Qualcomm SIP SMC path, identical to Linux __scm_smc_call() and
    // ScmDxeCompat's ScmArmV8: a0 = SmcId | ARM_SMCCC_SMC_64, a1 = ParamId,
    // a2..a5 = args[0..3]. Positive a0 (1 = QCOM_SCM_INTERRUPTED) means the
    // same SMC must be reissued with a0 set to that positive value and x6
    // carrying the token returned by the interrupted call (QCOM_A6 quirk).
    for (UINTN Retry = 0; Retry < 16U; ++Retry) {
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
BOOLEAN
InstallDynamicGpuAcpi (
  VOID
  )
{
  EFI_ACPI_TABLE_PROTOCOL *AcpiTable = NULL;
  EFI_STATUS              Status;
  UINTN                   SsdtKey = 0;

  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&AcpiTable);
  if (EFI_ERROR (Status) || AcpiTable == NULL) {
    return FALSE;
  }
  Status = AcpiTable->InstallAcpiTable (
                         AcpiTable,
                         (VOID *)mMojitoGpuSsdtAml,
                         sizeof (mMojitoGpuSsdtAml),
                         &SsdtKey
                         );
  return !EFI_ERROR (Status);
}

EFI_STATUS
EFIAPI
MojitoGpuInit (
  VOID
  )
{
  MOJITO_GPU_DIAG                 Diag;
  QCOM_SCM_PROTOCOL               *Scm = NULL;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *ZapFs = NULL;
  UINT8                           *File = NULL;
  UINTN                           FileSize = 0;
  const ELF32_EHDR                *Ehdr;
  const ELF32_PHDR                *Phdrs;
  UINTN                           HeaderSize = 0;
  UINTN                           HashIndex = 0;
  UINTN                           HashSize = 0;
  UINTN                           HashOffset = 0;
  UINTN                           MetadataSize = 0;
  UINTN                           Pages = 0;
  EFI_PHYSICAL_ADDRESS            MetadataAddr = 0;
  UINT64                           MinAddr = MAX_UINT64;
  UINT64                           MaxAddr = 0;
  UINT64                           MemSize = 0;
  UINT32                           Loadable = 0;
  BOOLEAN                          Relocate = FALSE;
  UINT64                           Parameters[10];
  EFI_STATUS                       Status;
  CHAR8                            Text[384];
  CHAR16                           Summary[192];

  if (mGpuAttempted) {
    return mGpuStatus;
  }
  mGpuAttempted = TRUE;

  ZeroMem (&Diag, sizeof (Diag));
  Diag.Magic   = SIGNATURE_32 ('M', 'J', 'G', 'P');
  Diag.Version = 1U;
  Diag.PasId   = MOJITO_GPU_PAS_ID;
  Diag.Stage   = 0U;
  Status       = EFI_SUCCESS;

  // Stage 1: QCOM_SCM_PROTOCOL from the stock ShmBridgeDxeLA + ScmDxeCompat.
  Diag.Stage = 1U;
  {
    STATIC CONST EFI_GUID ShmBridgeFileGuid = {
      0x41EBB6A6, 0x2C19, 0x4C02, { 0x84, 0x1D, 0x84, 0x8C, 0xE0, 0x04, 0xA2, 0x82 }
    };
    STATIC CONST EFI_GUID ScmFileGuid = {
      0x4B4973EE, 0x401B, 0x4F36, { 0xA6, 0xA9, 0x53, 0x3D, 0xFC, 0xCD, 0xFC, 0x33 }
    };
    STATIC EFI_GUID ShmBridgeProtoGuid = {
      0x9C1EB71F, 0xDD6C, 0x4ED5, { 0x9F, 0x6A, 0x5C, 0xC0, 0xCA, 0x78, 0x9F, 0x16 }
    };
    VOID       *Proto = NULL;
    BOOLEAN    Attempted = FALSE;
    PianoNativeGetResult (&ShmBridgeFileGuid, &Diag.ShmBridgeLoadResult, &Attempted);
    Diag.ShmBridgeAttempted = Attempted ? 1U : 0U;
    PianoNativeGetResult (&ScmFileGuid, &Diag.ScmLoadResult, &Attempted);
    Diag.ScmAttempted = Attempted ? 1U : 0U;
    if (!EFI_ERROR (gBS->LocateProtocol (&ShmBridgeProtoGuid, NULL, &Proto)) && Proto != NULL) {
      Diag.ShmBridgeProtocol = 1U;
    }
    Proto = NULL;
    if (!EFI_ERROR (gBS->LocateProtocol (&gQcomScmProtocolGuid, NULL, &Proto)) && Proto != NULL) {
      Diag.ScmProtocol = 1U;
    }
  }
  Status = gBS->LocateProtocol (&gQcomScmProtocolGuid, NULL, (VOID **)&Scm);
  if (EFI_ERROR (Status) || Scm == NULL) {
    Scm = NULL;
    Diag.RawSmcUsed = 1U;
    Diag.Flags |= MOJITO_GPU_FLAG_RAW_SMC;
  } else {
    Diag.ScmRevision = (UINT32)Scm->Revision;
    Diag.Flags |= MOJITO_GPU_FLAG_SCM_FOUND;
  }

  // Stage 2: locate and read the ZAP firmware from a FAT volume.
  Diag.Stage = 2U;
  Status = FindZapFile (&File, &FileSize, &ZapFs);
  if (EFI_ERROR (Status) || File == NULL) {
    Status = EFI_NOT_FOUND;
    goto Done;
  }
  Diag.FileBytes = FileSize;
  Diag.Flags |= MOJITO_GPU_FLAG_FILE_FOUND;

  // Stage 3: validate the Qualcomm ELF32 MDT (header + program headers).
  Diag.Stage = 3U;
  if (FileSize < sizeof (ELF32_EHDR)) {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }
  Ehdr = (const ELF32_EHDR *)(VOID *)File;
  if (CompareMem (Ehdr->e_ident, "\x7f" "ELF", 4) != 0 ||
      Ehdr->e_ident[4] != 1U ||     // ELFCLASS32
      Ehdr->e_ident[5] != 1U ||     // ELFDATA2LSB
      Ehdr->e_phentsize != sizeof (ELF32_PHDR) ||
      Ehdr->e_phnum < 2U ||
      Ehdr->e_phnum > 16U) {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }
  if ((UINT64)Ehdr->e_phoff + (UINT64)Ehdr->e_phnum * sizeof (ELF32_PHDR) > FileSize) {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }
  Phdrs = (const ELF32_PHDR *)(VOID *)(File + Ehdr->e_phoff);
  if (Phdrs[0].p_type == ELF32_PT_LOAD) {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }
  HeaderSize = Phdrs[0].p_filesz;
  if (HeaderSize < sizeof (ELF32_EHDR) || HeaderSize > FileSize) {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }

  for (UINTN Index = 1; Index < Ehdr->e_phnum; ++Index) {
    if ((Phdrs[Index].p_flags & QCOM_MDT_TYPE_MASK) == QCOM_MDT_TYPE_HASH) {
      HashIndex = Index;
      break;
    }
  }
  if (HashIndex == 0U) {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }
  HashSize = Phdrs[HashIndex].p_filesz;
  if (HashSize == 0U || HashSize > FileSize) {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }
  if ((UINT64)Phdrs[HashIndex].p_offset + HashSize <= FileSize) {
    HashOffset = Phdrs[HashIndex].p_offset;
  } else if (HeaderSize + HashSize == FileSize) {
    HashOffset = HeaderSize;
  } else {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }
  MetadataSize = HeaderSize + HashSize;

  for (UINTN Index = 0; Index < Ehdr->e_phnum; ++Index) {
    const ELF32_PHDR *Phdr = &Phdrs[Index];
    if (Phdr->p_type != ELF32_PT_LOAD ||
        (Phdr->p_flags & QCOM_MDT_TYPE_MASK) == QCOM_MDT_TYPE_HASH ||
        Phdr->p_memsz == 0U) {
      continue;
    }
    ++Loadable;
    if ((Phdr->p_flags & QCOM_MDT_RELOCATABLE) != 0U) {
      Relocate = TRUE;
    }
    if ((UINT64)Phdr->p_paddr < MinAddr) {
      MinAddr = Phdr->p_paddr;
    }
    if ((UINT64)Phdr->p_paddr + Phdr->p_memsz > MaxAddr) {
      MaxAddr = ALIGN_VALUE ((UINT64)Phdr->p_paddr + Phdr->p_memsz, EFI_PAGE_SIZE);
    }
  }
  if (Loadable == 0U || MaxAddr <= MinAddr) {
    Status = EFI_COMPROMISED_DATA;
    goto Done;
  }
  MemSize = MaxAddr - MinAddr;
  if (MemSize > MOJITO_GPU_CARVEOUT_SIZE) {
    Status = EFI_BUFFER_TOO_SMALL;
    goto Done;
  }

  Diag.EhdrBytes    = (UINT32)HeaderSize;
  Diag.HashBytes    = (UINT32)HashSize;
  Diag.MetadataBytes = MetadataSize;
  Diag.MinAddr      = MinAddr;
  Diag.MaxAddr      = MaxAddr;
  Diag.MemSize      = MemSize;
  Diag.Flags |= MOJITO_GPU_FLAG_ELF_VALID;
  if (Relocate) {
    Diag.Flags |= MOJITO_GPU_FLAG_RELOCATABLE;
  }

  // Stage 4: build the contiguous ELF header + hash metadata blob.
  Diag.Stage = 4U;
  Pages = (UINTN)((MetadataSize + EFI_PAGE_SIZE - 1U) / EFI_PAGE_SIZE);
  // TZ enables memory protection for the PAS metadata blob. Reserve the page
  // and never recycle it: a freed BootServicesData page can be reused by the
  // DXE pool allocator or the OS and then fault on an XPU-protected write.
  Status = gBS->AllocatePages (
                  AllocateAnyPages,
                  EfiReservedMemoryType,
                  Pages,
                  &MetadataAddr
                  );
  if (EFI_ERROR (Status) || MetadataAddr == 0U) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Done;
  }
  Diag.MetadataAddr = MetadataAddr;
  ZeroMem ((VOID *)(UINTN)MetadataAddr, Pages * EFI_PAGE_SIZE);
  CopyMem ((VOID *)(UINTN)MetadataAddr, File, HeaderSize);
  CopyMem ((VOID *)(UINTN)(MetadataAddr + HeaderSize), File + HashOffset, HashSize);
  WriteBackDataCacheRange ((VOID *)(UINTN)MetadataAddr, Pages * EFI_PAGE_SIZE);

  // Stage 5: PAS_INIT_IMAGE (SmcId 0x02000201, ParamId 0x82).
  Diag.Stage = 5U;
  Parameters[0] = MOJITO_GPU_PAS_ID;
  Parameters[1] = (UINT64)MetadataAddr;
  Parameters[2] = 0U;
  Status = ScmPasCall (
             Scm,
             SCM_PIL_PAS_INIT_IMAGE,
             SCM_PARAM_PAS_INIT,
             Parameters,
             &Diag.TzResult[0],
             &Diag.RawSmcA0[0]
             );
  Diag.ScmStatus[0] = Status;
  if (EFI_ERROR (Status)) {
    goto Done;
  }
  Diag.Flags |= MOJITO_GPU_FLAG_PAS_INIT_OK;

  // Stage 6: PAS_MEM_SETUP (SmcId 0x02000202, ParamId 0x03) when relocatable.
  Diag.Stage = 6U;
  if (Relocate) {
    Parameters[0] = MOJITO_GPU_PAS_ID;
    Parameters[1] = MOJITO_GPU_CARVEOUT_BASE;
    Parameters[2] = MemSize;
    Status = ScmPasCall (
               Scm,
               SCM_PIL_PAS_MEM_SETUP,
               SCM_PARAM_PAS_MEM_SETUP,
               Parameters,
               &Diag.TzResult[1],
               &Diag.RawSmcA0[1]
               );
    Diag.ScmStatus[1] = Status;
    if (EFI_ERROR (Status)) {
      goto Done;
    }
  } else {
    Diag.ScmStatus[1] = EFI_SUCCESS;
  }
  Diag.Flags |= MOJITO_GPU_FLAG_PAS_SETUP_OK;

  // Stage 7: copy every loadable segment into the GPU carveout.
  Diag.Stage = 7U;
  for (UINTN Index = 0; Index < Ehdr->e_phnum; ++Index) {
    const ELF32_PHDR *Phdr = &Phdrs[Index];
    UINT64           Offset;
    UINT64           Destination;

    if (Phdr->p_type != ELF32_PT_LOAD ||
        (Phdr->p_flags & QCOM_MDT_TYPE_MASK) == QCOM_MDT_TYPE_HASH ||
        Phdr->p_memsz == 0U) {
      continue;
    }
    if (Phdr->p_filesz > Phdr->p_memsz ||
        (UINT64)Phdr->p_offset + Phdr->p_filesz > FileSize) {
      Status = EFI_COMPROMISED_DATA;
      goto Done;
    }
    if (Relocate) {
      if ((UINT64)Phdr->p_paddr < MinAddr) {
        Status = EFI_COMPROMISED_DATA;
        goto Done;
      }
      Offset = (UINT64)Phdr->p_paddr - MinAddr;
    } else {
      if ((UINT64)Phdr->p_paddr < MOJITO_GPU_CARVEOUT_BASE) {
        Status = EFI_COMPROMISED_DATA;
        goto Done;
      }
      Offset = (UINT64)Phdr->p_paddr - MOJITO_GPU_CARVEOUT_BASE;
    }
    if (Offset + Phdr->p_memsz > MOJITO_GPU_CARVEOUT_SIZE ||
        Offset + Phdr->p_memsz > MemSize) {
      Status = EFI_COMPROMISED_DATA;
      goto Done;
    }
    Destination = MOJITO_GPU_CARVEOUT_BASE + Offset;
    if (Phdr->p_filesz != 0U) {
      CarveoutWrite (Destination, File + Phdr->p_offset, Phdr->p_filesz);
    }
    if (Phdr->p_memsz > Phdr->p_filesz) {
      CarveoutZero (Destination + Phdr->p_filesz, Phdr->p_memsz - Phdr->p_filesz);
    }
    Diag.SegmentPaddr = Phdr->p_paddr;
    Diag.SegmentMemSz = Phdr->p_memsz;
  }
  Diag.Flags |= MOJITO_GPU_FLAG_SEGMENTS_OK;

  // Stage 8: PAS_AUTH_AND_RESET (SmcId 0x02000205, ParamId 0x01).
  Diag.Stage = 8U;
  Parameters[0] = MOJITO_GPU_PAS_ID;
  Parameters[1] = 0U;
  Parameters[2] = 0U;
  Status = ScmPasCall (
             Scm,
             SCM_PIL_PAS_AUTH_AND_RESET,
             SCM_PARAM_PAS_AUTH_RESET,
             Parameters,
             &Diag.TzResult[2],
             &Diag.RawSmcA0[2]
             );
  Diag.ScmStatus[2] = Status;
  if (EFI_ERROR (Status)) {
    goto Done;
  }
  Diag.Flags |= MOJITO_GPU_FLAG_AUTH_OK;

  // Stage 9: only now expose GPU0 to the OS.
  Diag.Stage = 9U;
  if (!InstallDynamicGpuAcpi ()) {
    Status = EFI_DEVICE_ERROR;
    goto Done;
  }
  Diag.AcpiInstalled = 1U;
  Diag.Flags |= MOJITO_GPU_FLAG_ACPI_OK;
  Diag.Stage = 10U;
  Status = EFI_SUCCESS;

Done:
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_WARN,
      "MojitoGpuInit: failed stage=%u flags=0x%x status=%r scm=%r/%r/%r tz=0x%lx/0x%lx/0x%lx\n",
      Diag.Stage,
      Diag.Flags,
      Status,
      Diag.ScmStatus[0],
      Diag.ScmStatus[1],
      Diag.ScmStatus[2],
      Diag.TzResult[0],
      Diag.TzResult[1],
      Diag.TzResult[2]
      ));
    DEBUG ((
      DEBUG_WARN,
      "MojitoGpuInit native: shm_att=%u shm=%r shm_proto=%u scm_att=%u scm=%r scm_proto=%u\n",
      Diag.ShmBridgeAttempted,
      Diag.ShmBridgeLoadResult,
      Diag.ShmBridgeProtocol,
      Diag.ScmAttempted,
      Diag.ScmLoadResult,
      Diag.ScmProtocol
      ));
  } else {
    DEBUG ((
      DEBUG_WARN,
      "MojitoGpuInit: ZAP loaded pas=%u file=%lu meta=%lu mem=%lx acpi=%u scmrev=0x%x\n",
      Diag.PasId,
      Diag.FileBytes,
      Diag.MetadataBytes,
      Diag.MemSize,
      Diag.AcpiInstalled,
      Diag.ScmRevision
      ));
  }
  Diag.Status = Status;
  gRT->SetVariable (
         L"MojitoGpuDiag",
         &mMojitoGpuDiagGuid,
         EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
         sizeof (Diag),
         &Diag
         );
  AsciiSPrint (
    Text,
    sizeof (Text),
    "gpu zap stage=%u flags=0x%x status=%r raw=%u a0=%lx/%lx/%lx file=%lu meta=%lu addr=%lx init=%r/0x%lx setup=%r/0x%lx auth=%r/0x%lx acpi=%u\r\n",
    Diag.Stage,
    Diag.Flags,
    Status,
    Diag.RawSmcUsed,
    Diag.RawSmcA0[0],
    Diag.RawSmcA0[1],
    Diag.RawSmcA0[2],
    Diag.FileBytes,
    Diag.MetadataBytes,
    Diag.MetadataAddr,
    Diag.ScmStatus[0],
    Diag.TzResult[0],
    Diag.ScmStatus[1],
    Diag.TzResult[1],
    Diag.ScmStatus[2],
    Diag.TzResult[2],
    Diag.AcpiInstalled
    );
  WriteDiagToVolumes (Text, AsciiStrLen (Text));
  UnicodeSPrint (
    Summary,
    sizeof (Summary),
    L"st %u fl %x a0 %x tz %lx init %r gpu %u",
    Diag.Stage,
    Diag.Flags,
    (UINT32)Diag.RawSmcA0[0],
    Diag.TzResult[0],
    Diag.ScmStatus[0],
    Diag.AcpiInstalled
    );
  (VOID)PianoProductBootLogMessage (L"GPU / ZAP init result", Summary, EFI_SUCCESS, FALSE);

  // Do not FreePages(MetadataAddr): reserved for the TZ-protected metadata.
  if (File != NULL) {
    FreePool (File);
  }
  mGpuStatus = Status;
  return Status;
}
