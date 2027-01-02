/** @file
  Piano processor namespace, with processor IDs matching the MADT.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

DefinitionBlock ("Dsdt.aml", "DSDT", 2, "SUNUEF", "PIANO", 1)
{
    Scope (\_SB)
    {
        Device (C000)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0)
        }

        Device (C001)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 1)
        }

        Device (C002)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 2)
        }

        Device (C003)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 3)
        }

        Device (C004)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 4)
        }

        Device (C005)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 5)
        }

        Device (C006)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 6)
        }

        Device (C007)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 7)
        }
        Device (UFS0)
        {
            Name (_HID, "MJT8750")
            Name (_UID, 0)
            Name (_CCA, 1)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01D84000, 0x00031000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                    { 297 }
            })
        }

        Device (TCH0)
        {
            Name (_HID, "MJT3653")
            Name (_UID, 0)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0F130000, 0x00004000)
                Memory32Fixed (ReadWrite, 0x0F1A1000, 0x00002000)
            })
        }

        Device (KEY0)
        {
            Name (_HID, "MJT4B59")
            Name (_UID, 0)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            // SPMI arbiter v7 observer windows used by mojito_keys
            // (ARB_CORE / ARB_CFG / ARB_OBS; read-only observer).
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0C400000, 0x00003000)
                Memory32Fixed (ReadWrite, 0x0C42D000, 0x00001000)
                Memory32Fixed (ReadWrite, 0x0C440000, 0x00008000)
            })
        }

        // Battery device for the Windows ADSP pmic_glink battery miniport.
        Device (BAT0)
        {
            Name (_HID, "MJTB0001")
            Name (_UID, 0)
            Name (_CCA, 0)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // Adreno 830 GPU0 (HMRG0830). Static ACPI device; the Windows qcom_gpu
        // KMD authenticates the stock ZAP via PAS/PIL before starting the GPU.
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

        // Bluetooth HCI GENI high-speed UART (QUP2 SE6 / uart14) for WCN7861.
        // Our nxbt driver binds HMRB7861 and maps the SE window from _CRS;
        // the Erhai qcom_bt.sys reference expects the same node.
        Device (BTHU)
        {
            Name (_HID, "HMRB7861")
            Name (_UID, 0)
            Name (_CCA, 1)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00898000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                    { 0x000001ED }
            })
        }

        // APPS SMMU-500 (Windows qcom_smmu.sys binds HMRI8750; fixed 0x15000000 aperture)
        Device (MMU0)
        {
            Name (_HID, "HMRI8750")
            Name (_UID, 0)
            Name (_CCA, 1)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x15000000, 0x00100000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                    { 0x00000061 }
            })
        }

        // USB Type-C port container shared by the URS host/function children.
        Device (UUPC)
        {
            Name (_HID, EisaId ("PNP0A05"))
            Name (_UID, "Mojito USB _UPC Container")
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Name (UPCC, Package (0x04)
            {
                0xFF,
                0x09,
                Zero,
                Zero
            })
        }

        // USB Type-C connector manager device. The Windows UcmUcsiCx client
        // driver (mojito_ucsi.sys) binds to this HID and exposes the ADSP
        // pmic_glink UCSI PPM to the inbox Windows UCSI/UCM stack.
        Device (UCSI)
        {
            Name (_HID, "MJTUC001")
            Name (_UID, Zero)
            Name (_S0W, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Device (CON0)
            {
                Name (_ADR, Zero)
                Method (_STA, 0, NotSerialized) { Return (0x0F) }
                Method (_UPC, 0, NotSerialized) { Return (\_SB.UUPC.UPCC) }
                Name (_PLD, Package (0x01)
                {
                    ToPLD (
                        PLD_Revision           = 0x2,
                        PLD_IgnoreColor        = 0x1,
                        PLD_UserVisible        = 0x1,
                        PLD_Panel              = "LEFT",
                        PLD_VerticalPosition   = "CENTER",
                        PLD_HorizontalPosition = "CENTER",
                        PLD_Shape              = "OVAL",
                        PLD_GroupToken         = 0x1,
                        PLD_GroupPosition      = 0x1)
                })
            }
        }

        // Dual-role Synopsys DWC3 controller: urssynopsys + ufxsynopsys.
        // Child USB0 is the xHCI host role (PNP0D10 via ufxsynopsys host?),
        // child UFN0 is the USB function role (GenericUsbFn).
        Device (URS0)
        {
            Name (_HID, "QCOM0C8B")
            Name (_CID, Package (0x02) { "PNP0CA1", "QCOMFFE1" })
            Name (_UID, Zero)
            Name (_CCA, One)
            Name (_PLD, Package (0x01)
            {
                ToPLD (
                    PLD_Revision           = 0x2,
                    PLD_IgnoreColor        = 0x1,
                    PLD_UserVisible        = 0x1,
                    PLD_Panel              = "LEFT",
                    PLD_VerticalPosition   = "CENTER",
                    PLD_HorizontalPosition = "CENTER",
                    PLD_Shape              = "OVAL",
                    PLD_GroupToken         = 0x1,
                    PLD_GroupPosition      = 0x1)
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0A600000, 0x00100000)
            })

            Device (USB0)
            {
                Name (_ADR, Zero)
                Name (_S0W, 0x03)
                Method (_STA, 0, NotSerialized) { Return (0x0F) }
                Method (_UPC, 0, NotSerialized) { Return (\_SB.UUPC.UPCC) }
                Name (_PLD, Package (0x01)
                {
                    ToPLD (
                        PLD_Revision           = 0x2,
                        PLD_IgnoreColor        = 0x1,
                        PLD_UserVisible        = 0x1,
                        PLD_Panel              = "LEFT",
                        PLD_VerticalPosition   = "CENTER",
                        PLD_HorizontalPosition = "CENTER",
                        PLD_Shape              = "OVAL",
                        PLD_GroupToken         = 0x1,
                        PLD_GroupPosition      = 0x1)
                })
                Name (_CRS, ResourceTemplate ()
                {
                    Interrupt (ResourceConsumer, Level, ActiveHigh, Shared)
                        { 0x000000A5 }
                    Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake)
                        { 0x000000A2 }
                    Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake)
                        { 0x0000031A }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, SharedAndWake)
                        { 0x00000318 }
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, SharedAndWake)
                        { 0x00000317 }
                })
                Method (_DSM, 4, Serialized)
                {
                    If (LEqual (Arg0, ToUUID ("ce2ee385-00e6-48cb-9f05-2edb927c4899")))
                    {
                        Switch (ToInteger (Arg2))
                        {
                            Case (Zero)
                            {
                                If (LEqual (ToInteger (Arg1), Zero)) { Return (Buffer (One) { 0x1D }) }
                                Return (Buffer (One) { 0x01 })
                            }
                            Case (0x02) { Return (Zero) }
                            Case (0x03) { Return (Zero) }
                            Case (0x04) { Return (0x02) }
                        }
                    }
                    Return (Buffer (One) { 0x00 })
                }
            }

            Device (UFN0)
            {
                Name (_ADR, One)
                Name (_S0W, 0x03)
                Method (_STA, 0, NotSerialized) { Return (0x0F) }
                Method (_UPC, 0, NotSerialized) { Return (\_SB.UUPC.UPCC) }
                Name (_PLD, Package (0x01)
                {
                    ToPLD (
                        PLD_Revision           = 0x2,
                        PLD_IgnoreColor        = 0x1,
                        PLD_UserVisible        = 0x1,
                        PLD_Panel              = "LEFT",
                        PLD_VerticalPosition   = "CENTER",
                        PLD_HorizontalPosition = "CENTER",
                        PLD_Shape              = "OVAL",
                        PLD_GroupToken         = 0x1,
                        PLD_GroupPosition      = 0x1)
                })
                Name (_CRS, ResourceTemplate ()
                {
                    Interrupt (ResourceConsumer, Level, ActiveHigh, Shared)
                        { 0x000000A5 }
                    Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake)
                        { 0x000000A2 }
                })
                Method (_DSM, 4, Serialized)
                {
                    If (LEqual (Arg0, ToUUID ("fe56cfeb-49d5-4378-a8a2-2978dbe54ad2")))
                    {
                        Switch (ToInteger (Arg2))
                        {
                            Case (Zero)
                            {
                                If (LEqual (ToInteger (Arg1), Zero)) { Return (Buffer (One) { 0x03 }) }
                                Return (Buffer (One) { 0x01 })
                            }
                            Case (One) { Return (0x20) }
                        }
                    }
                    ElseIf (LEqual (Arg0, ToUUID ("18de299f-9476-4fc9-b43b-8aeb713ed751")))
                    {
                        Switch (ToInteger (Arg2))
                        {
                            Case (Zero)
                            {
                                If (LEqual (ToInteger (Arg1), Zero)) { Return (Buffer (One) { 0x03 }) }
                                Return (Buffer (One) { 0x01 })
                            }
                            Case (One) { Return (0x39) }
                        }
                    }
                    ElseIf (LEqual (Arg0, ToUUID ("732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511")))
                    {
                        Switch (ToInteger (Arg2))
                        {
                            Case (Zero)
                            {
                                If (LEqual (ToInteger (Arg1), Zero)) { Return (Buffer (One) { 0x03 }) }
                                Return (Buffer (One) { 0x01 })
                            }
                            Case (0x09) { Return (0x02) }
                        }
                    }
                    Return (Buffer (One) { 0x00 })
                }
            }
        }

    }
}
