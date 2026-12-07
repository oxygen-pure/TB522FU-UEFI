// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Library/DeviceBootManagerLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/DebugLib.h>
#include <Protocol/GraphicsOutput.h>

VOID PrintBootHandoff (VOID);
VOID MojitoFoundationProbe (VOID);
EFI_STATUS EFIAPI PianoStartKeys (CONST VOID *Fdt);
STATIC EFI_EVENT mReturnToAndroidEvent;

STATIC VOID *HandoffDtb (VOID)
{
  CONST volatile UINT64 *Record = (CONST volatile UINT64 *)(UINTN)0xA7FFF000;
  if (Record[0] != 0x534E554546494448ULL) { return NULL; }
  return (VOID *)(UINTN)Record[1];
}

STATIC VOID MojitoKeyProbe (VOID)
{
  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *Input = NULL;
  VOID *Fdt = HandoffDtb ();
  EFI_STATUS Status;

  if (Fdt == NULL) {
    DEBUG ((DEBUG_WARN, "MOJITO_KEYS_NO_DTB\n"));
    return;
  }
  Status = PianoStartKeys (Fdt);
  DEBUG ((DEBUG_WARN, "MOJITO_KEYS_START %r\n", Status));
  if (EFI_ERROR (Status)) { return; }
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiSimpleTextInputExProtocolGuid, NULL, (VOID **)&Input)) || Input == NULL) {
    DEBUG ((DEBUG_WARN, "MOJITO_KEYS_NO_PROTOCOL\n"));
    return;
  }
  DEBUG ((DEBUG_WARN, "MOJITO_KEYS_POLL_BEGIN 30s\n"));
  UINTN Count = 0;
  UINT16 LastScan = 0;
  CHAR16 LastUni = 0;
  for (UINTN Index = 0; Index < 1500; ++Index) {
    EFI_KEY_DATA KeyData;
    if (!EFI_ERROR (Input->ReadKeyStrokeEx (Input, &KeyData))) {
      ++Count;
      LastScan = KeyData.Key.ScanCode;
      LastUni  = KeyData.Key.UnicodeChar;
      DEBUG ((DEBUG_WARN, "MOJITO_KEY scan=0x%x uni=0x%x state=0x%x\n",
              KeyData.Key.ScanCode, KeyData.Key.UnicodeChar, KeyData.KeyState.KeyShiftState));
    }
    if ((Index % 500) == 499) {
      DEBUG ((DEBUG_WARN, "MOJITO_KEYS_TICK t=%us count=%u last=0x%x\n",
              (UINT32)((Index + 1) / 50), (UINT32)Count, (UINT32)LastScan));
    }
    gBS->Stall (20000);
  }
  DEBUG ((DEBUG_WARN, "MOJITO_KEYS_SUMMARY count=%u last_scan=0x%x last_uni=0x%x\n",
          (UINT32)Count, (UINT32)LastScan, (UINT32)LastUni));
  DEBUG ((DEBUG_WARN, "MOJITO_KEYS_POLL_END\n"));
}

STATIC VOID DrawGeometryBorder (IN EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop)
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Magenta = { 0xFF, 0x00, 0xFF, 0 };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Cyan    = { 0xFF, 0xFF, 0x00, 0 };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Green   = { 0x00, 0xFF, 0x00, 0 };
  UINT32 Width  = Gop->Mode->Info->HorizontalResolution;
  UINT32 Height = Gop->Mode->Info->VerticalResolution;
  UINT32 Band   = 8;
  UINT32 Box    = 160;

  if (Width < 64 || Height < 64) { return; }

  // Edge bands must sit exactly on the physical panel edges.
  Gop->Blt (Gop, &Magenta, EfiBltVideoFill, 0, 0, 0, 0, Width, Band, 0);
  Gop->Blt (Gop, &Magenta, EfiBltVideoFill, 0, 0, 0, Height - Band, Width, Band, 0);
  Gop->Blt (Gop, &Cyan, EfiBltVideoFill, 0, 0, 0, 0, Band, Height, 0);
  Gop->Blt (Gop, &Cyan, EfiBltVideoFill, 0, 0, Width - Band, 0, Band, Height, 0);

  // Corner square: visible only if the scanned height really reaches the last row.
  if (Width > Box + 2 * Band && Height > Box + 2 * Band) {
    Gop->Blt (Gop, &Green, EfiBltVideoFill, 0, 0,
      Width - Box - Band, Height - Box - Band, Box, Box, 0);
  }
}

STATIC VOID EFIAPI ReturnToAndroid (IN EFI_EVENT Event, IN VOID *Context)
{
  DEBUG ((DEBUG_WARN, "PIANO_STAGE0_RETURN_TO_ANDROID\n"));
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}

EFI_HANDLE EFIAPI DeviceBootManagerBeforeConsole (
  OUT EFI_DEVICE_PATH_PROTOCOL **DevicePath,
  OUT BDS_CONSOLE_CONNECT_ENTRY **PlatformConsoles)
{
  if (DevicePath != NULL) { *DevicePath = NULL; }
  if (PlatformConsoles != NULL) { *PlatformConsoles = NULL; }
  return NULL;
}

EFI_DEVICE_PATH_PROTOCOL **EFIAPI DeviceBootManagerAfterConsole (VOID)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
  EFI_STATUS Status;
  UINT64 CurrentEl;

  DEBUG ((DEBUG_WARN, "SUNUEFI_RAMLOG_BEGIN\n"));
  __asm__ volatile ("mrs %0, CurrentEL" : "=r" (CurrentEl));
  Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  Print (L"\r\nSunUEFI: Lenovo Y900 13 / TB522FU / mojito / SM8750P\r\n");
  Print (L"Stage 0 diagnostic: DXE and console reached, EL%u\r\n", (UINT32)(CurrentEl >> 2));
  Print (L"Internal storage and USB mass-storage drivers are excluded.\r\n");
  Print (L"Linux and Windows PE boot are not implemented in this image.\r\n");
  if (!EFI_ERROR (Status) && Gop != NULL && Gop->Mode != NULL && Gop->Mode->Info != NULL) {
    Print (L"GOP %ux%u, stride %u, framebuffer 0x%lx\r\n",
      Gop->Mode->Info->HorizontalResolution, Gop->Mode->Info->VerticalResolution,
      Gop->Mode->Info->PixelsPerScanLine, Gop->Mode->FrameBufferBase);
    DEBUG ((DEBUG_WARN, "SUNUEFI_GOP %ux%u stride=%u fb=0x%lx\n",
      Gop->Mode->Info->HorizontalResolution, Gop->Mode->Info->VerticalResolution,
      Gop->Mode->Info->PixelsPerScanLine, Gop->Mode->FrameBufferBase));
  }
  // This cannot recover a hang that happens before the console callback.
  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK,
                           ReturnToAndroid, NULL, &mReturnToAndroidEvent);
  if (!EFI_ERROR (Status)) {
    Status = gBS->SetTimer (mReturnToAndroidEvent, TimerRelative, 45ULL * 10000000ULL);
    if (!EFI_ERROR (Status)) {
      Print (L"Automatic cold reboot requested in 45 seconds.\r\n");
    } else {
      gBS->CloseEvent (mReturnToAndroidEvent);
      mReturnToAndroidEvent = NULL;
    }
  }
  PrintBootHandoff ();
  if (Gop != NULL && Gop->Mode != NULL && Gop->Mode->Info != NULL) {
    Print (L"Edge test: magenta top/bottom, cyan left/right, green square bottom-right.\r\n");
    DrawGeometryBorder (Gop);
  }
  // Bring up the captured Lenovo Foundation set last, after every diagnostic
  // marker is on screen; a clock/display side effect is then attributable.
  MojitoFoundationProbe ();
  MojitoKeyProbe ();
  DEBUG ((DEBUG_WARN, "PIANO_STAGE0_CONSOLE_READY EL%u\n", (UINT32)(CurrentEl >> 2)));
  return NULL;
}

EFI_DEVICE_PATH_PROTOCOL **EFIAPI DeviceBootManagerOnDemandConInConnect (VOID) { return NULL; }
VOID EFIAPI DeviceBootManagerProcessBootCompletion (OUT EFI_BOOT_MANAGER_LOAD_OPTION *BootOption) { }
EFI_STATUS EFIAPI DeviceBootManagerPriorityBoot (IN OUT EFI_BOOT_MANAGER_LOAD_OPTION *BootOption) { return EFI_NOT_FOUND; }
VOID EFIAPI DeviceBootManagerUnableToBoot (VOID) { }
VOID EFIAPI DeviceBootManagerBdsEntry (VOID) { }
