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
        }

    }
}
