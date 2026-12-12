#!/usr/bin/python3
# Print the mojito-sensors gyroscope, accelerometer and step count.

import gi

gi.require_version("Gio", "2.0")
from gi.repository import Gio, GLib

SERVICE = "org.mojito.Sensors"
PATH = "/org/mojito/Sensors"
IFACE = "org.mojito.Sensors"

connection = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
props = [
    "HasGyroscope",
    "GyroscopeX",
    "GyroscopeY",
    "GyroscopeZ",
    "HasAccelerometer",
    "AccelerometerX",
    "AccelerometerY",
    "AccelerometerZ",
    "StepCount",
]
for prop in props:
    try:
        result = connection.call_sync(
            SERVICE,
            PATH,
            "org.freedesktop.DBus.Properties",
            "Get",
            GLib.Variant("(ss)", (IFACE, prop)),
            None,
            Gio.DBusCallFlags.NONE,
            -1,
            None,
        )
        value = result.unpack()[0]
        print(f"{prop} = {value}")
    except Exception as exc:
        print(f"{prop}: {exc}")
