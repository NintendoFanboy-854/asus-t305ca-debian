#!/usr/bin/env python3
import signal
import subprocess
import sys
import time
import dbus
import dbus.mainloop.glib
from gi.repository import GLib

SENSOR_BUS = "net.hadess.SensorProxy"
SENSOR_PATH = "/net/hadess/SensorProxy"
SENSOR_IFACE = "net.hadess.SensorProxy"
PROPS_IFACE = "org.freedesktop.DBus.Properties"
AMIXER_BIN = "/usr/bin/amixer"

ORIENT_MAP = {
    "normal": "0",
    "right-up": "1",
    "bottom-up": "2",
    "left-up": "3",
}


def apply_orientation(orient, last_idx):
    idx = ORIENT_MAP.get(orient)
    if idx is None or idx == last_idx:
        return last_idx
    res = subprocess.run(
        [AMIXER_BIN, "-q", "-c", "0", "cset", "name=Speaker Orientation", idx],
        check=False,
        capture_output=True,
        text=True,
    )
    if res.returncode == 0:
        print(f"orientation={orient} -> Speaker Orientation index={idx}", flush=True)
        return idx
    print(f"amixer failed ({res.returncode}): {res.stderr.strip()}", file=sys.stderr, flush=True)
    return last_idx


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    proxy = None
    for _ in range(10):
        try:
            proxy = bus.get_object(SENSOR_BUS, SENSOR_PATH)
            break
        except dbus.DBusException:
            time.sleep(1)
    if proxy is None:
        print("SensorProxy unavailable", file=sys.stderr, flush=True)
        return 1

    sensor = dbus.Interface(proxy, SENSOR_IFACE)
    props = dbus.Interface(proxy, PROPS_IFACE)

    # Wait briefly if ALSA Speaker Orientation control is still initializing at boot
    for _ in range(10):
        chk = subprocess.run(
            [AMIXER_BIN, "-q", "-c", "0", "cget", "name=Speaker Orientation"],
            check=False,
            capture_output=True,
        )
        if chk.returncode == 0:
            break
        time.sleep(1)

    sensor.ClaimAccelerometer()
    last_idx = None
    loop = GLib.MainLoop()

    def stop_handler(signum, frame):
        loop.quit()

    signal.signal(signal.SIGTERM, stop_handler)
    signal.signal(signal.SIGINT, stop_handler)

    try:
        cur = str(props.Get(SENSOR_IFACE, "AccelerometerOrientation"))
        last_idx = apply_orientation(cur, last_idx)

        def on_props_changed(iface, changed, invalidated):
            nonlocal last_idx
            if iface != SENSOR_IFACE:
                return
            if "AccelerometerOrientation" in changed:
                orient = str(changed["AccelerometerOrientation"])
                last_idx = apply_orientation(orient, last_idx)

        bus.add_signal_receiver(
            on_props_changed,
            signal_name="PropertiesChanged",
            dbus_interface=PROPS_IFACE,
            bus_name=SENSOR_BUS,
            path=SENSOR_PATH,
        )
        loop.run()
    finally:
        try:
            sensor.ReleaseAccelerometer()
        except Exception:
            pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
