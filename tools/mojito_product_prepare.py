#!/usr/bin/env python3
"""Build the mojitoProductPkg (mojito product-lite) from mojitoProbePkg.

One idempotent pipeline: the target package is recreated from the probe
skeleton on every run, so generated headers/stubs and DSC/FDF wiring are never
lost. Host-only; nothing touches a device.

Deviations from the piano product (documented in docs/UEFI-实验5-产品核心.md):
  * no pogo cover keyboard on mojito  -> service stubs report the owner absent
  * touchscreen is a different panel   -> touch service stub, deferred
  * no piano early-memory SEC hooks    -> cold-object consumer degrades to
    "HOB not found" and never publishes memory ownership
  * ramoops stays at mojito's 0xC2000000 in the Linux DT; the piano
    frame-buffer ramlog carveout at 0xA3500000 is NOT reused
  * SimpleFbDxe inherited display (proven at 3840x2560) instead of PianoGopDxe
  * FrameBufferSerialPortLib on-screen log instead of piano RamOnlySerialPortLib
"""
import hashlib
import json
import shutil
import struct
import sys
import uuid
from pathlib import Path

import os
YARP = Path(os.environ.get("MOJITO_ROOT", Path(__file__).resolve().parents[1]))
ROOT = Path(os.environ.get("SUNUEFI_ROOT", YARP / "sources/uefi_ref/Project-SunUEFI"))
XIAOMI = ROOT / "upstream/Mu-Silicium/Platforms/Xiaomi"
SRC = XIAOMI / "mojitoProbePkg"
DST = XIAOMI / "mojitoProductPkg"
VENDOR = ROOT / "vendor/mojito"
MU = ROOT / "upstream/Mu-Silicium"
SIMPLEINIT = ROOT / "artifacts/simpleinit/product/SimpleInit.efi"

TEXT_SUFFIXES = (".c", ".h", ".inf", ".dsc", ".dec", ".fdf", ".py", ".inc", ".md")
ORDER = ("SmemDxe", "DALSys", "ChipInfo", "PlatformInfoDxeDriver",
         "HWIODxeDriver", "ULogDxe", "CmdDbDxe", "PwrUtilsDxe",
         "RpmhDxe", "NpaDxe", "VcsDxe", "MailboxDxe", "QcomScmiDxe", "ClockDxe",
         "HALIOMMU", "DALTLMM", "Qup", "I2C")
POGO_SOURCES = {"PianoPogoReport.c", "PianoPogoInput.c", "PianoPogoI2c.c",
                "PianoGeniI2cPio.c", "PianoPogoDxe.c", "PianoPogoBoard.c",
                "PianoPogoMcu.c", "PianoPogoService.c"}
TOUCH_SOURCES = {"PianoGeniSpiGpi.c", "PianoTouchNvt.c", "PianoTouchMatrix.c",
                 "PianoTouchService.c"}
EARLY_CONSUMER_C = {
    "PianoProductBootObjects.c": "uefi/core/product/PianoProductBootObjects.c",
    "PianoColdBootObjectsContract.c":
        "uefi/handoff/early-memory/PianoColdBootObjectsContract.c",
}
EARLY_CONSUMER_H = {
    "PianoEarlyMemory.h": "uefi/handoff/early-memory/PianoEarlyMemory.h",
    "PianoColdBootObjects.h": "uefi/handoff/early-memory/PianoColdBootObjects.h",
    "PianoFactoryPanel.h": "uefi/handoff/early-memory/PianoFactoryPanel.h",
    "PianoMemoryLayout.h": "uefi/handoff/early-memory/PianoMemoryLayout.h",
    "PianoColdMemory.h": "uefi/handoff/early-memory/PianoColdMemory.h",
}
MOJITO_PRODUCT_GUID = "7A3C52E1-9B4D-4C6E-8A11-5F2D0B7C3E90"


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def guid_literal(text):
    g = uuid.UUID(text)
    return ("{0x%08X,0x%04X,0x%04X,{" % g.fields[:3]
            + ",".join("0x%02X" % b for b in g.bytes[8:]) + "}}")


def skeleton():
    if DST.exists():
        shutil.rmtree(DST)
    shutil.copytree(SRC, DST)
    for suffix in ("dsc", "dec", "fdf"):
        old = DST / f"mojitoProbe.{suffix}"
        if old.exists():
            old.rename(DST / f"mojitoProduct.{suffix}")
    for path in DST.rglob("*"):
        if path.is_file() and path.suffix in TEXT_SUFFIXES:
            text = path.read_text(errors="replace")
            if "mojitoProbe" in text:
                path.write_text(text.replace("mojitoProbe", "mojitoProduct"))
    print("skeleton:", DST)


def stage_product_support():
    """Product BDS/splash/SimpleInitBoot; piano's Stage0/RamLog libs are dropped.

    RamLogSerialPortLib is retained because the probe's frame-buffer logger is
    the only on-screen diagnostic backend validated on mojito.
    """
    shutil.rmtree(DST / "Library/Stage0BootManagerLib")
    shutil.copytree(ROOT / "uefi/components/product-support", DST, dirs_exist_ok=True)


def stage_product_core():
    import prepare_product as pp
    core = ROOT / "uefi/core"
    app = DST / "Applications/ProductCore"
    app.mkdir(parents=True, exist_ok=True)

    core_sources = [n for n in pp.SOURCE_NAMES if n not in POGO_SOURCES | TOUCH_SOURCES]
    for name in core_sources:
        matches = list(core.rglob(name))
        if not matches:
            raise SystemExit("core source missing: " + name)
        shutil.copyfile(matches[0], app / name)

    for path in core.rglob("*"):
        if path.is_file() and path.suffix in (".h", ".inc"):
            shutil.copyfile(path, app / path.name)
            nested = app / "core" / path.relative_to(core)
            nested.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, nested)

    shutil.copytree(core / "Protocol", app / "Protocol", dirs_exist_ok=True)

    component_c = []
    for component, names in pp.PRODUCT_COMPONENTS.items():
        for name in names:
            if name in POGO_SOURCES or name in TOUCH_SOURCES:
                continue  # headers still copied; the .c is stubbed below
            shutil.copyfile(ROOT / "uefi/components" / component / name, app / name)
            if name.endswith(".c"):
                component_c.append(name)

    shutil.copytree(ROOT / "uefi/components/os-boot", app / "Components/os-boot",
                    dirs_exist_ok=True)
    (app / "LateHandoff").mkdir(exist_ok=True)
    for name in ("PianoLateHandoff.c", "PianoLateHandoff.h",
                 "PianoDeviceTreeFixup.c", "PianoDeviceTreeFixup.h"):
        shutil.copyfile(ROOT / "uefi/components/product-handoff" / name,
                        app / "LateHandoff" / name)

    # Product-side early-memory consumers only; the SEC observer is not bound.
    for name, relative in EARLY_CONSUMER_C.items():
        shutil.copyfile(ROOT / relative, app / name)
    for name, relative in EARLY_CONSUMER_H.items():
        shutil.copyfile(ROOT / relative, app / name)
    # Flat DXE observation families (early-memory / guarded-read / display-rail).
    for family, rows in pp.observation_files(ROOT).items():
        for name, path in rows.items():
            shutil.copyfile(path, app / name)

    for name in ("PianoSimpleInitBootGuid.h", "PianoProductSimpleInitDigest.h",
                 "PianoChineseGlyphs.h", "NativeProbeTable.h", "PianoUsbPhyConfig.h",
                 "PianoPogoMcuFirmware.h", "PianoTouchFirmware.h"):
        stale = app / name
        if stale.exists():
            stale.unlink()

    sources = []
    sources += core_sources
    sources += component_c
    sources += ["MojitoInputAbsent.c"]
    sources += list(pp.OS_BOOT_INF_SOURCES)
    sources += list(pp.OBSERVATION_INF_SOURCES)
    sources += ["LateHandoff/" + n for n in
                ("PianoLateHandoff.c", "PianoDeviceTreeFixup.c")]
    sources += list(EARLY_CONSUMER_C)
    base_inf = pp.core_inf()
    block = base_inf.split("[Sources]\n", 1)[1].split("[Packages]", 1)[0]
    (app / "ProductCore.inf").write_text(base_inf.replace(
        block, "".join("  " + name + "\n" for name in sources), 1))
    print("staged product core:", app)
    return sources


def stage_generated_headers():
    import prepare_product as pp
    from product_payload_digest import digest_header
    app = DST / "Applications/ProductCore"

    # SimpleInit app pin: must match the app-payload.bin packed into the ramdisk.
    header, identity = digest_header(SIMPLEINIT)
    (app / "PianoProductSimpleInitDigest.h").write_text(header)
    (app / "PianoSimpleInitBootGuid.h").write_text(pp.simpleinit_boot_guid_header())

    shutil.copyfile(MU / "Mu_Basecore/MdeModulePkg/Universal/Console/"
                          "GraphicsConsoleDxe/PianoChineseGlyphs.h",
                    app / "PianoChineseGlyphs.h")
    (app / "Protocol").mkdir(exist_ok=True)
    shutil.copyfile(ROOT / "uefi/components/nv/Include/Protocol/PianoNvFile.h",
                    app / "Protocol/PianoNvFile.h")

    # USB3/DP combo QMP table from the mojito XBL config DTB (same SoC layout).
    sys.path.insert(0, str(ROOT / "tools"))
    from compose_piano_dtb import read_fdt
    nodes = read_fdt((VENDOR / "dtb/xbl-config.dtb").read_bytes())["tree"]
    tables = [props["table"] for path, props in nodes.items()
              if path.endswith("/usb0/ss_phy_cfg") and "table" in props]
    if len(tables) != 1 or len(tables[0]) % 8:
        raise SystemExit("expected one mojito XBL USB3 PHY table")
    ss_pairs = []
    for address, value in struct.iter_unpack(">II", tables[0]):
        if address == 0 and value == 0:
            break
        if address < 0x88E8000 or address >= 0x88EB000 or address % 4 or value > 255:
            raise SystemExit("XBL USB3 PHY table outside QMP registers")
        ss_pairs.append((address - 0x88E8000, value))
    if not ss_pairs:
        raise SystemExit("empty mojito XBL USB3 PHY table")
    (app / "PianoUsbPhyConfig.h").write_text(
        "// Generated from vendor/mojito/dtb/xbl-config.dtb; no per-device identity.\n"
        "STATIC CONST struct {UINT32 Offset,Value;} mPianoUsbSsPhy[]={\n"
        + "".join(f"  {{0x{offset:x},0x{value:x}}},\n" for offset, value in ss_pairs)
        + "};\n")

    # ProductCore NativeProbe table: mojito 18 native images in DEPEX order.
    manifest = json.loads((VENDOR / "manifest.json").read_text())["native"]
    missing = [n for n in ORDER if n not in manifest]
    if missing:
        raise SystemExit("manifest missing: " + ", ".join(missing))
    lines = ["// Generated by tools/mojito_product_prepare.py; do not edit.",
             "typedef struct { CONST CHAR8 *Name; EFI_GUID Guid; "
             "CONST UINT8 *Depex; UINTN DepexBytes; } NATIVE_IMAGE;"]
    for index, name in enumerate(ORDER):
        raw = (VENDOR / "native" / (name + ".depex")).read_bytes()
        if len(raw) != manifest[name]["depex_bytes"] or \
           hashlib.sha256(raw).hexdigest() != manifest[name]["depex_sha256"]:
            raise SystemExit("depex differs from manifest: " + name)
        lines.append("STATIC CONST UINT8 mDepex%d[]={%s};"
                     % (index, ",".join("0x%02X" % b for b in raw)))
    lines.append("STATIC CONST NATIVE_IMAGE mNativeImages[]={")
    for name in ORDER:
        lines.append('{"%s",%s,mDepex%d,sizeof(mDepex%d)},'
                     % (name, guid_literal(manifest[name]["file_guid"]),
                        ORDER.index(name), ORDER.index(name)))
    lines.append("};")
    (app / "NativeProbeTable.h").write_text("\n".join(lines) + "\n")

    fdf = ["# Generated by tools/mojito_product_prepare.py; do not edit."]
    for name in ORDER:
        fdf.append("FILE FREEFORM = %s {" % manifest[name]["file_guid"])
        fdf.append("  SECTION PE32 = Binaries/mojito/ProductFoundation/%s/%s.efi"
                   % (name, name))
        fdf.append("}")
    (DST / "FoundationProbe.fdf.inc").write_text("\n".join(fdf) + "\n")
    print("generated headers + native table (%d images)" % len(ORDER))
    return identity


def stage_input_absent_stub():
    """mojito has no pogo keyboard and its touch panel is not the piano NT36532.

    Both owners must report EFI_NOT_FOUND so ProductCore records them absent
    instead of failing the owner ledger.
    """
    (DST / "Applications/ProductCore/MojitoInputAbsent.c").write_text('''\
// SPDX-License-Identifier: BSD-2-Clause-Patent
// mojito has no cover keyboard; the touch panel is a different controller.
// Both service owners report absent so the product owner ledger stays exact.
#include "PianoPogoService.h"
#include "PianoTouchService.h"
#include <Library/DebugLib.h>

STATIC VOID RetireAbsent(OUT PIANO_PRODUCT_INPUT_RETIRE_REPORT *Report) {
  if (Report == NULL) { return; }
  Report->Revision = 1;
  Report->Started = FALSE;
  Report->Returned = TRUE;
  Report->Clean = TRUE;
  Report->Retained = FALSE;
  Report->ServicesLost = FALSE;
  Report->Status = EFI_NOT_FOUND;
  Report->Timer = EFI_SUCCESS;
  Report->Protocols = EFI_SUCCESS;
}

EFI_STATUS PianoPogoStart(IN CONST VOID *Fdt) {
  (VOID)Fdt;
  DEBUG((DEBUG_WARN, "SUNUEFI_POGO_ABSENT board=mojito keyboard=0\\n"));
  return EFI_NOT_FOUND;
}
VOID PianoPogoPump(VOID) {}
PIANO_POGO_KEYBOARD_STATE PianoPogoKeyboardState(VOID) {
  return PianoPogoKeyboardAbsent;
}
UINTN PianoPogoStartupStallUs(UINTN LimitUs) { return LimitUs; }
VOID PianoPogoReplay(VOID) {}
EFI_STATUS PianoPogoStop(IN VOID *Context,
                         OUT PIANO_PRODUCT_INPUT_RETIRE_REPORT *Report) {
  (VOID)Context; RetireAbsent(Report); return EFI_SUCCESS;
}

EFI_STATUS PianoTouchStart(IN CONST VOID *Fdt) {
  (VOID)Fdt;
  DEBUG((DEBUG_WARN, "SUNUEFI_TOUCH_ABSENT board=mojito controller=none\\n"));
  return EFI_NOT_FOUND;
}
VOID PianoTouchPump(VOID) {}
VOID PianoTouchReplay(VOID) {}
EFI_STATUS PianoTouchStop(IN VOID *Context,
                          OUT PIANO_PRODUCT_INPUT_RETIRE_REPORT *Report) {
  (VOID)Context; RetireAbsent(Report); return EFI_SUCCESS;
}
''')


def patch_product_payload_regions():
    """Accept the same mapped RAM regions that the mojito probe loader reads.

    The probe's Stage0 loader (proven on device in exp3..exp10) reads the
    BootShim handoff DTB only from Kernel/DXE_Heap/XBL_DT/UEFI_RESV.  ABL on
    mojito may pass x0 inside XBL_DT; ProductCore's stock list has only the
    first two, so the payload step would reject a valid DTB.  The check still
    requires a mapped RAM descriptor and the FDT header/size validation runs
    after it.  Piano semantics are unchanged outside this mojito package copy.
    """
    path = DST / "Applications/ProductCore/PianoProductPayload.c"
    text = path.read_text()
    old = ('      (!AsciiStrCmp(Map[I].Name,"Kernel") || !AsciiStrCmp(Map[I].Name,"DXE_Heap") ||\n'
           '       !AsciiStrCmp(Map[I].Name,"DXE_Heap_Upper"));')
    new = ('      (!AsciiStrCmp(Map[I].Name,"Kernel") || !AsciiStrCmp(Map[I].Name,"DXE_Heap") ||\n'
           '       !AsciiStrCmp(Map[I].Name,"DXE_Heap_Upper") ||\n'
           '       // mojito: ABL may hand the DTB inside XBL_DT/UEFI_RESV; the\n'
           '       // probe loader read exactly these mapped RAM regions on device.\n'
           '       !AsciiStrCmp(Map[I].Name,"XBL_DT") || !AsciiStrCmp(Map[I].Name,"UEFI_RESV"));')
    if text.count(old) != 1:
        raise SystemExit("unexpected ProductPayload Known() boundary")
    path.write_text(text.replace(old, new, 1))
    print("payload DTB regions: XBL_DT/UEFI_RESV accepted (mojito)")



MOJITO_RAMLOG_BASE = 0xA8200000
MOJITO_RAMLOG_CAPACITY = 0x200000 - 12


def stage_ramlog_library():
    """Route EDK2 DEBUG output into a RAM console ring the product can stage.

    The piano product logs to ramoops at 0xA3500000 (display-demura reserved on
    mojito, so unusable).  Mojito instead owns a 2 MiB window inside the
    reserved "Kernel" descriptor at 0xA8200000 (above the ABL kernel image,
    below the FDT/initrd): mapped WRITE_BACK, type EfiReservedMemoryType, so the
    DXE allocator never hands it out.  ``oem ramlog`` reads the same base via
    PIANO_USB_CONSOLE_BASE (set in the DSC BuildOptions).
    """
    folder = DST / "Library/MojitoRamLogSerialPortLib"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "MojitoRamLogSerialPortLib.inf").write_text(f"""[Defines]
  INF_VERSION = 0x00010005
  BASE_NAME = MojitoRamLogSerialPortLib
  FILE_GUID = 8E2C1D54-7A31-4C0B-9F6E-3D5B2A17C940
  MODULE_TYPE = BASE
  VERSION_STRING = 0.1
  LIBRARY_CLASS = SerialPortLib
[Sources]
  SerialPort.c
  RamLog.c
[Packages]
  MdePkg/MdePkg.dec
[LibraryClasses]
  ArmLib
  CacheMaintenanceLib
  BaseMemoryLib
""")
    (folder / "SerialPort.c").write_text('''// SPDX-License-Identifier: BSD-2-Clause-Patent
// RAM debug backend: every DEBUG line goes to the mojito ring, not the screen.
#include <Uefi.h>
#include <Library/SerialPortLib.h>
VOID MojitoRamLogWrite (CONST UINT8 *Buffer, UINTN Length);
RETURN_STATUS EFIAPI SerialPortInitialize (VOID) { return RETURN_SUCCESS; }
UINTN EFIAPI SerialPortWrite (UINT8 *Buffer, UINTN NumberOfBytes) {
  MojitoRamLogWrite (Buffer, NumberOfBytes); return NumberOfBytes;
}
UINTN EFIAPI SerialPortRead (UINT8 *Buffer, UINTN NumberOfBytes) { return 0; }
BOOLEAN EFIAPI SerialPortPoll (VOID) { return FALSE; }
RETURN_STATUS EFIAPI SerialPortSetControl (UINT32 Control) { return RETURN_UNSUPPORTED; }
RETURN_STATUS EFIAPI SerialPortGetControl (UINT32 *Control) {
  if (Control == NULL) { return RETURN_INVALID_PARAMETER; }
  *Control = 0x100; return RETURN_SUCCESS;
}
RETURN_STATUS EFIAPI SerialPortSetAttributes (UINT64 *BaudRate, UINT32 *ReceiveFifoDepth,
  UINT32 *Timeout, EFI_PARITY_TYPE *Parity, UINT8 *DataBits, EFI_STOP_BITS_TYPE *StopBits) {
  return RETURN_UNSUPPORTED;
}
''')
    (folder / "RamLog.c").write_text('''// SPDX-License-Identifier: BSD-2-Clause-Patent
// Self-initialising 2 MiB RAM console ring; layout matches the product's
// SnapshotConsole (signature 0x43474244, start, size, data[0x1FFFF4]).
#include <Uefi.h>
#include <Library/ArmLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/BaseMemoryLib.h>

#define MOJITO_RAMLOG_SIGNATURE 0x43474244U
#define MOJITO_RAMLOG_BASE      0x%08XUL
#define MOJITO_RAMLOG_CAPACITY  0x%XU

typedef struct {
  volatile UINT32 Signature;
  volatile UINT32 Start;
  volatile UINT32 Size;
  UINT8 Data[];
} MOJITO_RAM_CONSOLE;

STATIC CONST CHAR8 mSessionMarker[] = "SUNUEFI_RAMLOG_BEGIN\\n";

STATIC MOJITO_RAM_CONSOLE *Ring (VOID) {
  return (MOJITO_RAM_CONSOLE *)(UINTN)MOJITO_RAMLOG_BASE;
}

STATIC VOID EnsureRing (MOJITO_RAM_CONSOLE *R) {
  // Boot services are single-threaded except TPL events; a torn init would only
  // cost one session's early lines, so a plain idempotent init is enough.
  UINTN MarkerBytes = sizeof (mSessionMarker) - 1;
  if (R->Signature == MOJITO_RAMLOG_SIGNATURE) { return; }
  R->Signature = MOJITO_RAMLOG_SIGNATURE;
  R->Start = 0;
  R->Size = 0;
  if (MarkerBytes > MOJITO_RAMLOG_CAPACITY) { MarkerBytes = MOJITO_RAMLOG_CAPACITY; }
  CopyMem (R->Data, mSessionMarker, MarkerBytes);
  R->Size = (UINT32)MarkerBytes;
  WriteBackInvalidateDataCacheRange ((VOID *)R, 12 + (UINTN)R->Size);
}

VOID MojitoRamLogWrite (IN CONST UINT8 *Buffer, IN UINTN Length) {
  MOJITO_RAM_CONSOLE *R = Ring ();
  UINT32 Start, Size;
  UINTN First;
  BOOLEAN Interrupts;
  if (Buffer == NULL || Length == 0) { return; }
  EnsureRing (R);
  if (R->Signature != MOJITO_RAMLOG_SIGNATURE || R->Start >= MOJITO_RAMLOG_CAPACITY ||
      R->Size > MOJITO_RAMLOG_CAPACITY) { return; }
  if (Length > MOJITO_RAMLOG_CAPACITY) { Buffer += Length - MOJITO_RAMLOG_CAPACITY; Length = MOJITO_RAMLOG_CAPACITY; }
  Interrupts = ArmGetInterruptState ();
  if (Interrupts) { ArmDisableInterrupts (); }
  Start = R->Start; Size = R->Size;
  First = MIN (Length, (UINTN)(MOJITO_RAMLOG_CAPACITY - Start));
  CopyMem (R->Data + Start, Buffer, First);
  WriteBackInvalidateDataCacheRange (R->Data + Start, First);
  if (Length > First) {
    CopyMem (R->Data, Buffer + First, Length - First);
    WriteBackInvalidateDataCacheRange (R->Data, Length - First);
  }
  R->Start = (UINT32)((Start + Length) %% MOJITO_RAMLOG_CAPACITY);
  R->Size = (UINT32)MIN ((UINTN)MOJITO_RAMLOG_CAPACITY, (UINTN)Size + Length);
  WriteBackInvalidateDataCacheRange ((VOID *)R, 12);
  if (Interrupts) { ArmEnableInterrupts (); }
}
''' % (MOJITO_RAMLOG_BASE, MOJITO_RAMLOG_CAPACITY))
    print("ramlog: MojitoRamLogSerialPortLib staged")

def patch_memory_map():
    """Add the product storage/USB device windows proven by mojito's own DT.

    UFS @0x1d84000, eUSB2 PHY @0x88e3000 and QMP USB3/DP PHY @0x88e8000 are
    SoC-level (verified in /sys/firmware/fdt). Piano's ramoops carveout at
    0xA3500000 is intentionally not copied: mojito's ramoops region is
    0xC2000000/0xC0000 and belongs to the Linux reserved-memory map.
    """
    path = DST / "Library/MemoryMapLib/MemoryMapLib.c"
    text = path.read_text()
    anchor = '  {"CRYPTO0_CRYPTO",'
    if text.count(anchor) != 1:
        raise SystemExit("unexpected mojito MMIO map anchor")
    rows = ('  {"UFS_HCI", 0x1D84000, 0x3000, AddDev, 1, 0x400, 11, NS_DEVICE},\n'
            '  {"Piano_USB2_PHY", 0x88E3000, 0x1000, AddDev, 1, 0x400, 11, NS_DEVICE},\n'
            '  {"Piano_USB3_PHY", 0x88E8000, 0x3000, AddDev, 1, 0x400, 11, NS_DEVICE},\n')
    path.write_text(text.replace(anchor, rows + anchor, 1))
    print("memory map: UFS/USB windows added")


def patch_dsc(ext4_library):
    import prepare_product as pp
    path = DST / "mojitoProduct.dsc"
    text = path.read_text()
    text = text.replace("183A8587-C1F1-5FDD-8E2A-127FB6BD81A4", MOJITO_PRODUCT_GUID, 1)
    text = text.replace(
        "mojitoProductPkg/Library/Stage0BootManagerLib/Stage0BootManagerLib.inf",
        "mojitoProductPkg/Library/ProductBootManagerLib/ProductBootManagerLib.inf")
    # DEBUG output goes to the RAM ring (oem ramlog); the screen stays clean.
    text = text.replace(
        "mojitoProductPkg/Library/RamLogSerialPortLib/FrameBufferSerialPortLib.inf",
        "mojitoProductPkg/Library/MojitoRamLogSerialPortLib/MojitoRamLogSerialPortLib.inf")
    if "MojitoRamLogSerialPortLib" not in text:
        raise SystemExit("serial port library was not rewired")
    text = text.replace("# Stage 0: no persistent variables, storage, capsules or OS boot.",
                        "# Single product integration candidate; unfinished backends "
                        "reported explicitly.")
    if "PianoProductPumpLib|MdePkg" in text:
        raise SystemExit("DSC already wired; skeleton is not clean")
    ext4_library = ext4_library.replace("pianoProductPkg", "mojitoProductPkg")
    text += f'''
[LibraryClasses.common.DXE_CORE, LibraryClasses.common.DXE_DRIVER, LibraryClasses.common.UEFI_DRIVER, LibraryClasses.common.UEFI_APPLICATION]
  PianoProductPumpLib|MdePkg/Library/PianoProductPumpLib/PianoProductPumpLib.inf
[LibraryClasses.common.DXE_CORE]
  PianoProductExitLib|MdePkg/Library/PianoProductExitLib/PianoProductExitLib.inf
[LibraryClasses]
  RealTimeClockLib|mojitoProductPkg/Library/UnsupportedRealTimeClockLib/UnsupportedRealTimeClockLib.inf
  BootLogoLib|MdeModulePkg/Library/BootLogoLib/BootLogoLib.inf
[Components]
  # FAT filename collation falls back to EnglishDxe; keep the platform/UI
  # language default from blocking FAT mount.
  FatPkg/EnhancedFatDxe/Fat.inf {{
    <PcdsFixedAtBuild>
      gEfiMdePkgTokenSpaceGuid.PcdUefiVariableDefaultPlatformLang|"en-US"
  }}
  MdeModulePkg/Logo/LogoDxe.inf
  MdeModulePkg/Bus/Pci/XhciDxe/XhciDxe.inf
  MdeModulePkg/Bus/Usb/UsbMouseDxe/UsbMouseDxe.inf
  mojitoProductPkg/Applications/ProductCore/ProductCore.inf {{
    <LibraryClasses>
      NULL|{ext4_library}
      BaseCryptLib|OpensslPkg/Library/BaseCryptLib/BaseCryptLib.inf
      OpensslLib|OpensslPkg/Library/OpensslLib/OpensslLib.inf
      IntrinsicLib|CryptoPkg/Library/IntrinsicLib/IntrinsicLib.inf
      RngLib|MdePkg/Library/BaseRngLibNull/BaseRngLibNull.inf
  }}
  mojitoProductPkg/Applications/SimpleInitBoot/SimpleInitBoot.inf

[BuildOptions]
  GCC:*_CLANGPDB_AARCH64_CC_FLAGS = {' '.join('-D' + flag for flag in pp.PRODUCT_FLAGS)} -DPIANO_USB_CONSOLE_BASE=0xA8200000
'''
    path.write_text(text)
    print("DSC wired: ProductBootManagerLib + product components")


DISK_MODULES = ("MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf",
                "MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf",
                "MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf",
                "FatPkg/EnhancedFatDxe/Fat.inf")
HOST_MODULES = ("MdeModulePkg/Bus/Pci/XhciDxe/XhciDxe.inf",
                "MdeModulePkg/Bus/Usb/UsbBusDxe/UsbBusDxe.inf",
                "MdeModulePkg/Bus/Usb/UsbKbDxe/UsbKbDxe.inf",
                "MdeModulePkg/Bus/Usb/UsbMouseDxe/UsbMouseDxe.inf",
                "MdeModulePkg/Bus/Usb/UsbMassStorageDxe/UsbMassStorageDxe.inf")


def patch_fdf():
    path = DST / "mojitoProduct.fdf"
    text = path.read_text()
    text = text.replace("# Host-only stage-0 diagnostic; NOT hardware validated.",
                        "# mojito product-lite integration candidate; "
                        "INCOMPLETE_NOT_RELEASE.")
    modules = DISK_MODULES + HOST_MODULES + (
        "mojitoProductPkg/Applications/SimpleInitBoot/SimpleInitBoot.inf",
        "MdeModulePkg/Logo/LogoDxe.inf",
        "mojitoProductPkg/Applications/ProductCore/ProductCore.inf")
    anchor = "!include SiliciumPkg/Common.fdf.inc"
    if text.count(anchor) != 1:
        raise SystemExit("unexpected FDF include anchor")
    text = text.replace(anchor, "".join("  INF " + m + "\n" for m in modules) + anchor, 1)
    path.write_text(text)
    print("FDF wired: disk/usb/product modules")


def prepare_ext4_library():
    sys.path.insert(0, str(ROOT))
    from tools.firmware.prepare_ext4 import prepare as prepare_ext4
    if (DST / "Library/PianoExt4Lib").exists():
        shutil.rmtree(DST / "Library/PianoExt4Lib")
    return prepare_ext4(ROOT, DST)


def main():
    sys.path.insert(0, str(ROOT / "tools"))
    skeleton()
    stage_product_support()
    sources = stage_product_core()
    identity = stage_generated_headers()
    stage_input_absent_stub()
    patch_product_payload_regions()
    stage_ramlog_library()
    patch_memory_map()
    ext4 = prepare_ext4_library()
    patch_dsc(ext4)
    patch_fdf()
    print(json.dumps({
        "package": str(DST),
        "product_sources": len(sources),
        "simpleinit": identity,
        "fd": str(MU / "Build/mojitoProductPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd"),
    }, indent=2))


if __name__ == "__main__":
    main()
