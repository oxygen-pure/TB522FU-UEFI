/** @file
  Minimal ACPI presence probe for mojito bring-up.

  Prints every EFI configuration table GUID, the RSDP/XSDT contents when an
  ACPI table is present, and whether the ACPI Table Protocol was installed.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Library/UefiApplicationEntryPoint.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Protocol/AcpiTable.h>
#include <Guid/Acpi.h>

STATIC VOID DumpGuid(IN EFI_GUID *Guid)
{
  Print(L"%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        Guid->Data1, Guid->Data2, Guid->Data3,
        Guid->Data4[0], Guid->Data4[1], Guid->Data4[2], Guid->Data4[3],
        Guid->Data4[4], Guid->Data4[5], Guid->Data4[6], Guid->Data4[7]);
}

STATIC VOID DumpXsdt(IN VOID *Rsdp)
{
  UINT8 *p = Rsdp;
  UINT8 Revision = p[15];
  UINT64 Xsdt = 0;
  UINT32 Length;
  UINT32 Count, i;
  UINT64 Entry;

  Print(L"AcpiProbe: RSDP rev=%u OEM=%.6a\n", Revision, p + 9);
  if (Revision >= 2) {
    CopyMem(&Xsdt, p + 24, sizeof(Xsdt));
  } else {
    UINT32 rsdt;
    CopyMem(&rsdt, p + 16, sizeof(rsdt));
    Xsdt = rsdt;
  }
  Print(L"AcpiProbe: XSDT/RSDT=%lx\n", Xsdt);
  if (Xsdt == 0) return;
  CopyMem(&Length, (VOID *)(UINTN)Xsdt + 4, sizeof(Length));
  Count = (Length - 36) / 8;
  if (Count > 24) Count = 24;
  Print(L"AcpiProbe: tables=%u len=%u\n", Count, Length);
  for (i = 0; i < Count; i++) {
    CopyMem(&Entry, (VOID *)(UINTN)(Xsdt + 36 + i * 8), sizeof(Entry));
    if (Entry == 0) continue;
    Print(L"AcpiProbe:  [%u] %.4a @ %lx\n", i, (CHAR8 *)(UINTN)Entry, Entry);
  }
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_CONFIGURATION_TABLE *Table = SystemTable->ConfigurationTable;
  UINTN Count = SystemTable->NumberOfTableEntries;
  UINTN i;
  VOID *Acpi20 = NULL;
  VOID *Acpi10 = NULL;
  EFI_ACPI_TABLE_PROTOCOL *AcpiProtocol = NULL;
  EFI_STATUS Status;

  gST->ConOut->ClearScreen (gST->ConOut);
  Print(L"AcpiProbe: config tables=%u\n", Count);
  for (i = 0; i < Count; i++) {
    Print(L"AcpiProbe: CT[%u] ", i);
    DumpGuid (&Table[i].VendorGuid);
    Print(L" @ %lx\n", Table[i].VendorTable);
    if (CompareGuid (&Table[i].VendorGuid, &gEfiAcpi20TableGuid)) Acpi20 = Table[i].VendorTable;
    if (CompareGuid (&Table[i].VendorGuid, &gEfiAcpi10TableGuid)) Acpi10 = Table[i].VendorTable;
  }
  Print(L"AcpiProbe: ACPI20=%lx ACPI10=%lx\n", Acpi20, Acpi10);
  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&AcpiProtocol);
  Print(L"AcpiProbe: AcpiTableProtocol=%r %lx\n", Status, AcpiProtocol);
  if (Acpi20 != NULL) DumpXsdt (Acpi20);
  else if (Acpi10 != NULL) DumpXsdt (Acpi10);
  else Print(L"AcpiProbe: no ACPI configuration table\n");
  Print(L"AcpiProbe: done; press any key\n");
  gST->ConIn->Reset (gST->ConIn, FALSE);
  {
    EFI_INPUT_KEY Key;
    gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &i);
    gST->ConIn->ReadKeyStroke (gST->ConIn, &Key);
  }
  return EFI_SUCCESS;
}
