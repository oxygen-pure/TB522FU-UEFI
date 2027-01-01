// SPDX-License-Identifier: BSD-2-Clause-Patent
// Dynamic SSDT for SM8750 PCIe0 Peach v2 WLAN (WCN7861, 17cb:110e).
// Installed by MojitoPcieInit only after PCIe0 link-up (LTSSM L0) and
// BAR0 assignment (0x40400000); Windows qcom_smmu owns the APPS SMMU.
// The Erhai qcom_wlan driver requires all four windows: PARF, DBI, CFG0, BAR0.
DefinitionBlock ("MojitoPcieSsdt.aml", "SSDT", 2, "SUNUEF", "MOJPCI", 1)
{
    External (\_SB, DeviceObj)

    Scope (\_SB)
    {
        Device (WCN0)
        {
            Name (_HID, "HMRW7861")
            Name (_UID, 0)
            Name (_CCA, 1)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Name (_CRS, ResourceTemplate ()
            {
                // PCIe0 PARF wrapper (needs >= 0xb01 dwords, 0x3000 is the block size)
                Memory32Fixed (ReadWrite, 0x01C00000, 0x00003000)
                // DWC DBI / ELBI register window
                Memory32Fixed (ReadWrite, 0x40000000, 0x00001000)
                // Peach v2 PCIe CFG0 config space (Bus 1 Dev 0 Fn 0, 4 KiB)
                Memory32Fixed (ReadWrite, 0x40100000, 0x00001000)
                // Peach v2 BAR0 MMIO window (2 MiB, assigned by MojitoPcieInit)
                Memory32Fixed (ReadWrite, 0x40400000, 0x00200000)
                // PCIe0 root complex iMSI receiver: bank 0 output msi0
                // = DT GIC_SPI 141 -> ACPI GSIV 173 (SPI + 32).
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                    { 173 }
            })
        }
    }
}
