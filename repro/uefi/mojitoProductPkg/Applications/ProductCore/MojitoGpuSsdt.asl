// SPDX-License-Identifier: BSD-2-Clause-Patent
// Dynamic SSDT for the SM8750 Adreno 830 GPU (qcom_gpu.sys binds HMRG0830).
// Installed by MojitoGpuInit only after the standard UEFI PAS/PIL ZAP path
// (\\fw\\gen80000_zap.mbn, GPU PAS ID 13) authenticates and releases the GPU.
DefinitionBlock ("MojitoGpuSsdt.aml", "SSDT", 2, "SUNUEF", "MJTG80", 1)
{
    External (\_SB, DeviceObj)

    Scope (\_SB)
    {
        Device (GPU0)
        {
            Name (_HID, "HMRG0830")
            Name (_UID, 0)
            Name (_CCA, 1)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x03D00000, 0x000E0000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x0000014C }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x00000150 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x00000151 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x000002C2 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x000002C6 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x000002C7 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared) { 0x00000073 }
            })
        }
    }
}
