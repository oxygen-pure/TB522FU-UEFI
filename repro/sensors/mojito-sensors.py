#!/usr/bin/python3
# mojito-sensors: expose the SSC gyroscope and a simple pedometer over D-Bus.
#
# The SSC provides gyroscope and accelerometer.  iio-sensor-proxy 3.9 has no
# gyroscope/step-counter interface, so this daemon fills that gap.  The step
# count is a local peak detector on the accelerometer, not the vendor QTI
# pedometer algorithm; it is intended as a working Linux integration.

import math
import os
import signal
import sys
import time

import gi

gi.require_version("SSC", "2")
gi.require_version("Gio", "2.0")
from gi.repository import Gio, GLib, SSC

INTERFACE = "org.mojito.Sensors"
OBJECT_PATH = "/org/mojito/Sensors"
STATE_FILE = "/var/lib/mojito/steps"

XML = """
<node>
  <interface name="org.mojito.Sensors">
    <property name="HasGyroscope" type="b" access="read"/>
    <property name="GyroscopeX" type="d" access="read"/>
    <property name="GyroscopeY" type="d" access="read"/>
    <property name="GyroscopeZ" type="d" access="read"/>
    <property name="HasAccelerometer" type="b" access="read"/>
    <property name="AccelerometerX" type="d" access="read"/>
    <property name="AccelerometerY" type="d" access="read"/>
    <property name="AccelerometerZ" type="d" access="read"/>
    <property name="StepCount" type="t" access="read"/>
    <signal name="GyroscopeChanged">
      <arg name="x" type="d"/>
      <arg name="y" type="d"/>
      <arg name="z" type="d"/>
    </signal>
    <signal name="StepCountChanged">
      <arg name="steps" type="t"/>
    </signal>
  </interface>
</node>
"""


class MojitoSensors:
    def __init__(self, connection):
        self.connection = connection
        self.gx = self.gy = self.gz = 0.0
        self.ax = self.ay = self.az = 0.0
        self.steps = self.load_steps()
        self.gravity = 9.80665
        self.armed = True
        self.last_step = 0.0
        self.started = time.monotonic()

        self.gyro = SSC.SensorGyroscope.new_sync(None)
        if self.gyro is None:
            raise RuntimeError("no SSC gyroscope")
        self.accel = SSC.SensorAccelerometer.new_sync(None)
        if self.accel is None:
            raise RuntimeError("no SSC accelerometer")

        self.gyro.connect("measurement", self.on_gyro)
        self.accel.connect("measurement", self.on_accel)
        self.gyro.open_sync(None)
        self.accel.open_sync(None)
        print("mojito-sensors: gyro and accel opened", flush=True)

    def load_steps(self):
        try:
            with open(STATE_FILE, "r", encoding="ascii") as f:
                return max(0, int(f.read().strip()))
        except (OSError, ValueError):
            return 0

    def save_steps(self):
        try:
            os.makedirs(os.path.dirname(STATE_FILE), exist_ok=True)
            tmp = STATE_FILE + ".tmp"
            with open(tmp, "w", encoding="ascii") as f:
                f.write(str(self.steps))
            os.replace(tmp, STATE_FILE)
        except OSError as exc:
            print(f"mojito-sensors: cannot save steps: {exc}", file=sys.stderr, flush=True)

    def emit_properties(self, values):
        params = GLib.Variant(
            "(sa{sv}as)", (INTERFACE, {k: GLib.Variant(v, val) for k, (v, val) in values.items()}, [])
        )
        self.connection.emit_signal(
            None, OBJECT_PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged", params
        )

    def on_gyro(self, sensor, x, y, z):
        self.gx, self.gy, self.gz = float(x), float(y), float(z)
        self.emit_properties(
            {
                "GyroscopeX": ("d", self.gx),
                "GyroscopeY": ("d", self.gy),
                "GyroscopeZ": ("d", self.gz),
            }
        )
        self.connection.emit_signal(
            None, OBJECT_PATH, INTERFACE, "GyroscopeChanged", GLib.Variant("(ddd)", (self.gx, self.gy, self.gz))
        )

    def on_accel(self, sensor, x, y, z):
        self.ax, self.ay, self.az = float(x), float(y), float(z)
        mag = math.sqrt(self.ax * self.ax + self.ay * self.ay + self.az * self.az)
        self.gravity = 0.9 * self.gravity + 0.1 * mag
        dyn = mag - self.gravity
        now = time.monotonic()
        # Do not count the settling period or the first samples.
        if now - self.started < 1.0:
            return
        if dyn < 0.30:
            self.armed = True
        elif dyn > 1.20 and self.armed and now - self.last_step > 0.30:
            self.steps += 1
            self.last_step = now
            self.armed = False
            self.save_steps()
            self.emit_properties({"StepCount": ("t", self.steps)})
            self.connection.emit_signal(
                None, OBJECT_PATH, INTERFACE, "StepCountChanged", GLib.Variant("(t)", (self.steps,))
            )

    def get_property(self, connection, sender, path, iface, prop):
        values = {
            "HasGyroscope": ("b", True),
            "GyroscopeX": ("d", self.gx),
            "GyroscopeY": ("d", self.gy),
            "GyroscopeZ": ("d", self.gz),
            "HasAccelerometer": ("b", True),
            "AccelerometerX": ("d", self.ax),
            "AccelerometerY": ("d", self.ay),
            "AccelerometerZ": ("d", self.az),
            "StepCount": ("t", self.steps),
        }
        item = values.get(prop)
        if item is None:
            return None
        return GLib.Variant(item[0], item[1])

    def close(self):
        for sensor in (self.gyro, self.accel):
            try:
                sensor.close_sync(None)
            except Exception:
                pass


def main():
    connection = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
    node = Gio.DBusNodeInfo.new_for_xml(XML)
    iface = node.interfaces[0]
    sensors = MojitoSensors(connection)
    connection.register_object(OBJECT_PATH, iface, None, sensors.get_property, None)
    Gio.bus_own_name_on_connection(
        connection, INTERFACE, Gio.BusNameOwnerFlags.NONE, None, None
    )
    loop = GLib.MainLoop()

    def quit_handler(signum, frame):
        loop.quit()

    signal.signal(signal.SIGTERM, quit_handler)
    signal.signal(signal.SIGINT, quit_handler)
    try:
        loop.run()
    finally:
        sensors.close()


if __name__ == "__main__":
    main()
