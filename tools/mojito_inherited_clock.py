#!/usr/bin/env python3
"""Derive the mojito product-staging ClockDxe with the display-preserving deferral.

Ported from SunUEFI tools/piano_inherited_clock.py after locating the equivalent
sites in the Lenovo (TB522FU) ClockDxe:
  - startup call 0xD114 (BL 0xCED0) -> MOV w0,#0  (defer CESTA/media auto-init)
  - DCD startup control 0x3FAD0 = 1 -> 0          (defer DCD dependency block)
Both regions' surrounding opcodes are identical to piano's audited bytes.

Original stays immutable in vendor/mojito/native; the derived image is written
into the build tree only.
"""
import hashlib, json, struct
from pathlib import Path

import os
ROOT = Path(os.environ.get("MOJITO_ROOT", Path(__file__).resolve().parents[1]))
SUN = Path(os.environ.get("SUNUEFI_ROOT", ROOT / "sources/uefi_ref/Project-SunUEFI"))
ORIGINAL = SUN / "vendor/mojito/native/ClockDxe.efi"
TARGET = SUN / "upstream/Mu-Silicium/Binaries/mojito/ProductFoundation/ClockDxe/ClockDxe.efi"

ORIGINAL_SHA256 = "755eef715723ed7fb3e3bcaf173e4c773d68b4ff40edccab56a0060a7323427b"
PATCH_RVA = 0xD114
ORIGINAL_INSTRUCTION = bytes.fromhex("6fffff97")  # BL 0xCED0
REPLACEMENT_INSTRUCTION = bytes.fromhex("00008052")  # MOV w0,#0
ORIGINAL_CONTEXT = bytes.fromhex("210100546fffff9760000034")
DCD_CONTROL_RVA = 0x3FAD0
DCD_CONTEXT_RVA = 0x48F4
DCD_CONTEXT = bytes.fromhex("08d14ab928070034")
DESC_FLAG_RVA = 0x3F588

AUTO_INIT_OPCODES = {
    0xCF44: "09604339", 0xCF48: "89000036", 0xCF4C: "08ffff97",
    0xCF94: "a84e4039", 0xCF98: "28021036",
}
AUTO_INIT_BRANCHES = (0xCF4C, 0xCFBC, 0xCFD4)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def branch_target(word, pc):
    if word & 0xFC000000 != 0x94000000:
        raise ValueError("Expected an ARM64 BL")
    displacement = word & 0x03FFFFFF
    if displacement & (1 << 25):
        displacement -= 1 << 26
    return pc + displacement * 4


def derive(original):
    if sha(original) != ORIGINAL_SHA256:
        raise ValueError("Original ClockDxe SHA256 pin mismatch")
    if original[PATCH_RVA - 4:PATCH_RVA + 8] != ORIGINAL_CONTEXT:
        raise ValueError("Startup call context changed")
    if original[PATCH_RVA:PATCH_RVA + 4] != ORIGINAL_INSTRUCTION:
        raise ValueError("Startup instruction changed")
    if branch_target(struct.unpack_from("<I", original, PATCH_RVA)[0], PATCH_RVA) != 0xCED0:
        raise ValueError("Startup branch no longer targets the CESTA/media pass")
    for rva, opcode in AUTO_INIT_OPCODES.items():
        if original[rva:rva + 4] != bytes.fromhex(opcode):
            raise ValueError("Auto-init opcode guard changed at 0x%x" % rva)
    for rva in AUTO_INIT_BRANCHES:
        branch_target(struct.unpack_from("<I", original, rva)[0], rva)
    if original[DCD_CONTEXT_RVA:DCD_CONTEXT_RVA + 8] != DCD_CONTEXT:
        raise ValueError("DCD startup branch context changed")
    if struct.unpack_from("<I", original, DCD_CONTROL_RVA)[0] != 1:
        raise ValueError("DCD startup control is not 1")
    if struct.unpack_from("<I", original, DESC_FLAG_RVA)[0] != 1:
        raise ValueError("Display CESTA auto-init flag changed")
    out = bytearray(original)
    out[PATCH_RVA:PATCH_RVA + 4] = REPLACEMENT_INSTRUCTION
    struct.pack_into("<I", out, DCD_CONTROL_RVA, 0)
    changed = [i for i, (a, b) in enumerate(zip(original, out)) if a != b]
    if changed != list(range(PATCH_RVA, PATCH_RVA + 4)) + [DCD_CONTROL_RVA]:
        raise ValueError("Derivation changed bytes outside the five-byte deferral")
    derived = bytes(out)
    metadata = {
        "status": "DERIVED_PRODUCT_STAGING_ONLY",
        "source": "Lenovo TB522FU uefi_a ClockDxe",
        "original_sha256": ORIGINAL_SHA256,
        "derived_sha256": sha(derived),
        "patch_rva": PATCH_RVA,
        "original_instruction": "BL 0xCED0",
        "replacement_instruction": "MOV w0,#0",
        "dcd_startup_control_rva": DCD_CONTROL_RVA,
        "display_cesta_auto_init_deferred": True,
        "dcd_startup_dependencies_deferred": True,
        "cpu_scmi_initialization_preserved": True,
        "changed_byte_count": len(changed),
        "hardware_verified": False,
    }
    return derived, metadata


def main():
    original = ORIGINAL.read_bytes()
    derived, metadata = derive(original)
    TARGET.parent.mkdir(parents=True, exist_ok=True)
    TARGET.write_bytes(derived)
    provenance = TARGET.parent / "ClockDxe.provenance.json"
    provenance.write_text(json.dumps(metadata, indent=2, sort_keys=True) + "\n")
    print("original:", ORIGINAL_SHA256)
    print("derived :", metadata["derived_sha256"], "->", TARGET)


if __name__ == "__main__":
    main()
