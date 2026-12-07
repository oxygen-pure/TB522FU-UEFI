// SPDX-License-Identifier: BSD-2-Clause-Patent
// Minimal mojito Foundation bring-up probe: manually start the captured
// Lenovo DXE drivers in their original DEPEX order. Diagnostic only.
#include <Uefi.h>
#include <PiDxe.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DxeServicesLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include "FoundationProbeTable.h"

STATIC EFI_HANDLE mLoaded[ARRAY_SIZE (mFoundationImages)];
STATIC BOOLEAN    mAttempted;

STATIC
BOOLEAN
Ready (
  IN CONST UINT8  *Expression,
  IN UINTN         Length
  )
{
  BOOLEAN Stack[64];
  UINTN   Count  = 0;
  UINTN   Offset = 0;

  if (Length == 0) {
    return TRUE;
  }
  while (Offset < Length) {
    UINT8 Op = Expression[Offset++];
    if (Op == 2) {
      EFI_GUID  Guid;
      VOID      *Interface = NULL;
      if (Offset + 16 > Length || Count == 64) {
        return FALSE;
      }
      CopyMem (&Guid, Expression + Offset, 16);
      Offset += 16;
      Stack[Count++] = !EFI_ERROR (gBS->LocateProtocol (&Guid, NULL, &Interface));
    } else if (Op == 6 || Op == 7) {
      if (Count == 64) {
        return FALSE;
      }
      Stack[Count++] = (Op == 6);
    } else if (Op == 3 || Op == 4) {
      BOOLEAN Right;
      if (Count < 2) {
        return FALSE;
      }
      Right = Stack[--Count];
      Stack[Count - 1] = (Op == 3) ? (Stack[Count - 1] && Right) : (Stack[Count - 1] || Right);
    } else if (Op == 5) {
      if (Count < 1) {
        return FALSE;
      }
      Stack[Count - 1] = !Stack[Count - 1];
    } else if (Op == 8) {
      return (Count == 1) && Stack[0];
    } else {
      return FALSE;
    }
  }
  return FALSE;
}

VOID
MojitoFoundationProbe (
  VOID
  )
{
  BOOLEAN Attempted[ARRAY_SIZE (mFoundationImages)] = { FALSE };

  if (mAttempted) {
    return;
  }
  mAttempted = TRUE;
  DEBUG ((DEBUG_WARN, "MOJITO_FOUNDATION_BEGIN\n"));

  for (UINTN Pass = 0; Pass < ARRAY_SIZE (mFoundationImages); ++Pass) {
    BOOLEAN Progress = FALSE;
    for (UINTN Index = 0; Index < ARRAY_SIZE (mFoundationImages); ++Index) {
      CONST MOJITO_NATIVE_IMAGE  *Image = &mFoundationImages[Index];
      VOID                       *Source = NULL;
      UINTN                      Bytes   = 0;
      EFI_HANDLE                 Handle  = NULL;
      EFI_STATUS                 Status;

      if (Attempted[Index] || !Ready (Image->Depex, Image->DepexBytes)) {
        continue;
      }

      // QcomScmiDxe's original DEPEX omits its ChipInfo consumer; starting it
      // early makes its entry fail with "Unable to locate ChipInfoProtocol".
      if (AsciiStrCmp (Image->Name, "QcomScmiDxe") == 0) {
        EFI_GUID  ChipInfo = { 0xB0760469, 0x970C, 0x487A,
                               { 0xA4, 0xB5, 0x28, 0xDB, 0x7B, 0x45, 0xCE, 0xF1 } };
        VOID      *Interface = NULL;
        if (EFI_ERROR (gBS->LocateProtocol (&ChipInfo, NULL, &Interface))) {
          continue;
        }
      }

      Attempted[Index] = TRUE;
      Progress         = TRUE;

      Status = GetSectionFromAnyFv ((EFI_GUID *)&Image->Guid, EFI_SECTION_PE32, 0, &Source, &Bytes);
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "MOJITO_NATIVE_SECTION %a %r\n", Image->Name, Status));
        continue;
      }
      Status = gBS->LoadImage (FALSE, gImageHandle, NULL, Source, Bytes, &Handle);
      FreePool (Source);
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "MOJITO_NATIVE_LOAD %a %r\n", Image->Name, Status));
        continue;
      }
      DEBUG ((DEBUG_WARN, "MOJITO_NATIVE_START %a\n", Image->Name));
      Status = gBS->StartImage (Handle, NULL, NULL);
      DEBUG ((DEBUG_WARN, "MOJITO_NATIVE_RESULT %a %r\n", Image->Name, Status));
      if (EFI_ERROR (Status)) {
        gBS->UnloadImage (Handle);
      } else {
        mLoaded[Index] = Handle;
      }
    }
    if (!Progress) {
      break;
    }
  }

  for (UINTN Index = 0; Index < ARRAY_SIZE (mFoundationImages); ++Index) {
    if (!Attempted[Index]) {
      DEBUG ((DEBUG_WARN, "MOJITO_NATIVE_DEPEX_WAIT %a\n", mFoundationImages[Index].Name));
    }
  }
  DEBUG ((DEBUG_WARN, "MOJITO_FOUNDATION_END\n"));
}
