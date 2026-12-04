#!/usr/bin/env python3
import json
import os
import signal
import sys
import time
import dbus
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

SENSOR_BUS = "net.hadess.SensorProxy"
SENSOR_PATH = "/net/hadess/SensorProxy"
SENSOR_IFACE = "net.hadess.SensorProxy"
PROPS_IFACE = "org.freedesktop.DBus.Properties"
LOGIN_IFACE = "org.freedesktop.login1.Manager"

BACKLIGHT_DIR = "/sys/class/backlight/intel_backlight"
ALS_ENABLE_PATH = "/sys/devices/platform/asus-nb-wmi/als_enable"
STATE_PATH = "/var/lib/t305ca-als-brightness.json"

DEFAULT_BASELINE = 0.55
MAX_BASELINE = 5.0
GAMMA = 1.5
MIN_PWM_FRAC = 0.08
EMA_ALPHA = 0.35
SETTLE_MS = 2500
HYSTERESIS_FRAC = 0.025
WAKE_DELAY_MS = 500

# Exact 16-point ACPI0008._ALR / DSDT OALR response curve from ASUS T305CA:
# (lux, display_percent)
OALR_CURVE = [
    (0, 20),
    (25, 20),
    (50, 40),
    (100, 50),
    (150, 65),
    (200, 80),
    (300, 100),
    (400, 125),
    (500, 155),
    (600, 195),
    (700, 240),
    (800, 295),
    (900, 360),
    (1000, 440),
    (1250, 535),
    (1500, 660),
]


def clamp(val, lo, hi):
    return max(lo, min(hi, val))


def alr_percent(lux):
    if lux <= OALR_CURVE[0][0]:
        return float(OALR_CURVE[0][1])
    if lux >= OALR_CURVE[-1][0]:
        return float(OALR_CURVE[-1][1])
    for i in range(len(OALR_CURVE) - 1):
        x0, y0 = OALR_CURVE[i]
        x1, y1 = OALR_CURVE[i + 1]
        if x0 <= lux <= x1:
            t = (lux - x0) / float(x1 - x0)
            return y0 + t * (y1 - y0)
    return 100.0


class AlsBrightnessController:
    def __init__(self):
        self.bright_path = os.path.join(BACKLIGHT_DIR, "brightness")
        self.max_path = os.path.join(BACKLIGHT_DIR, "max_brightness")
        with open(self.max_path, "r", encoding="utf-8") as f:
            self.max_brightness = int(f.read().strip())

        self.baseline = self._load_baseline()
        self.last_written_raw = None
        self.raw_lux = None
        self.ema_lux = None
        self.current_lux = None
        self.last_lux_event_ts = 0.0
        self.sleeping = False
        self.debounce_id = None
        self.wake_id = None
        self.ramp_id = None
        self.ramp_steps = []

        self.bus = dbus.SystemBus()
        self.bus.add_signal_receiver(
            self._on_properties_changed,
            signal_name="PropertiesChanged",
            dbus_interface=PROPS_IFACE,
            bus_name=SENSOR_BUS,
            path=SENSOR_PATH,
        )
        self.bus.add_signal_receiver(
            self._on_name_owner_changed,
            signal_name="NameOwnerChanged",
            dbus_interface="org.freedesktop.DBus",
            arg0=SENSOR_BUS,
        )
        self.bus.add_signal_receiver(
            self._on_prepare_for_sleep,
            signal_name="PrepareForSleep",
            dbus_interface=LOGIN_IFACE,
        )

        self._connect_sensor_proxy(initial=True)
        GLib.timeout_add_seconds(2, self._poll_manual_override)

    def _load_baseline(self):
        try:
            with open(STATE_PATH, "r", encoding="utf-8") as f:
                data = json.load(f)
            return clamp(float(data.get("baseline", DEFAULT_BASELINE)), 0.15, MAX_BASELINE)
        except Exception:
            return DEFAULT_BASELINE

    def _save_baseline(self):
        try:
            tmp = STATE_PATH + ".tmp"
            with open(tmp, "w", encoding="utf-8") as f:
                json.dump({"baseline": round(self.baseline, 4)}, f)
            os.replace(tmp, STATE_PATH)
        except Exception as e:
            print(f"warn: failed saving state: {e}", file=sys.stderr, flush=True)

    def _als_is_enabled(self):
        try:
            with open(ALS_ENABLE_PATH, "r", encoding="utf-8") as f:
                return f.read().strip() != "0"
        except FileNotFoundError:
            return True
        except Exception:
            return True

    def _read_brightness(self):
        with open(self.bright_path, "r", encoding="utf-8") as f:
            return int(f.read().strip())

    def _write_brightness(self, raw):
        raw = int(clamp(round(raw), 1, self.max_brightness))
        with open(self.bright_path, "w", encoding="utf-8") as f:
            f.write(f"{raw}\n")
        self.last_written_raw = raw

    def _override_tolerance(self):
        return max(5, int(self.max_brightness * 0.01))

    def _target_raw_for_lux(self, lux):
        perc = clamp(self.baseline * (alr_percent(lux) / 100.0), 0.0, 1.0)
        pwm_frac = clamp(perc ** GAMMA, MIN_PWM_FRAC, 1.0)
        return int(round(pwm_frac * self.max_brightness))

    def _check_manual_override(self):
        if self.sleeping or self.last_written_raw is None or self.current_lux is None:
            return False
        cur = self._read_brightness()
        if abs(cur - self.last_written_raw) > self._override_tolerance():
            cur_perc = clamp(cur / float(self.max_brightness), 0.001, 1.0) ** (1.0 / GAMMA)
            alr_frac = max(alr_percent(self.current_lux) / 100.0, 0.05)
            self.baseline = clamp(cur_perc / alr_frac, 0.15, MAX_BASELINE)
            self.last_written_raw = cur
            self._cancel_debounce()
            self._save_baseline()
            print(
                f"manual override detected: raw={cur}/{self.max_brightness} "
                f"at {self.current_lux:.1f} lux -> baseline={self.baseline:.3f}",
                flush=True,
            )
            return True
        return False

    def _poll_manual_override(self):
        try:
            self._check_manual_override()
        except Exception as e:
            print(f"warn: override poll error: {e}", file=sys.stderr, flush=True)
        return True

    def _connect_sensor_proxy(self, initial=False):
        try:
            proxy = self.bus.get_object(SENSOR_BUS, SENSOR_PATH)
            sensor = dbus.Interface(proxy, SENSOR_IFACE)
            props = dbus.Interface(proxy, PROPS_IFACE)
            sensor.ClaimLight()
            has_als = bool(props.Get(SENSOR_IFACE, "HasAmbientLight"))
            if has_als:
                lux = float(props.Get(SENSOR_IFACE, "LightLevel"))
                self.raw_lux = lux
                self.ema_lux = lux
                self.current_lux = lux
                self.last_lux_event_ts = time.monotonic()
                print(
                    f"claimed ALS: initial LightLevel={lux:.1f} lux, baseline={self.baseline:.3f}",
                    flush=True,
                )
                self._apply_lux(lux, force=initial)
        except Exception as e:
            print(f"warn: ClaimLight failed: {e}", file=sys.stderr, flush=True)

    def _on_name_owner_changed(self, name, old_owner, new_owner):
        if new_owner:
            print("iio-sensor-proxy restarted, reclaiming light sensor", flush=True)
            GLib.timeout_add(500, self._reclaim_cb)

    def _reclaim_cb(self):
        self._connect_sensor_proxy(initial=False)
        return False

    def _cancel_debounce(self):
        if self.debounce_id is not None:
            GLib.source_remove(self.debounce_id)
            self.debounce_id = None

    def _cancel_wake(self):
        if self.wake_id is not None:
            GLib.source_remove(self.wake_id)
            self.wake_id = None

    def _cancel_ramp(self):
        if self.ramp_id is not None:
            GLib.source_remove(self.ramp_id)
            self.ramp_id = None
        self.ramp_steps = []

    def _on_prepare_for_sleep(self, going_to_sleep):
        if bool(going_to_sleep):
            self.sleeping = True
            self._cancel_debounce()
            self._cancel_wake()
            self._cancel_ramp()
            print("PrepareForSleep(True): pausing ALS adjustments for S3 suspend", flush=True)
        else:
            print(
                f"PrepareForSleep(False): scheduling ALS wake resync in {WAKE_DELAY_MS} ms",
                flush=True,
            )
            self._cancel_wake()
            self.wake_id = GLib.timeout_add(WAKE_DELAY_MS, self._wake_resync_cb)

    def _wake_resync_cb(self):
        self.wake_id = None
        self.sleeping = False
        try:
            proxy = self.bus.get_object(SENSOR_BUS, SENSOR_PATH)
            sensor = dbus.Interface(proxy, SENSOR_IFACE)
            props = dbus.Interface(proxy, PROPS_IFACE)
            sensor.ClaimLight()
            has_als = bool(props.Get(SENSOR_IFACE, "HasAmbientLight"))
            if has_als:
                lux = float(props.Get(SENSOR_IFACE, "LightLevel"))
                self.raw_lux = lux
                self.ema_lux = lux
                self.current_lux = lux
                self.last_lux_event_ts = time.monotonic()
                print(
                    f"S3 wake resync: LightLevel={lux:.1f} lux, baseline={self.baseline:.3f}",
                    flush=True,
                )
                self._apply_lux(lux, force=True)
        except Exception as e:
            print(f"warn: S3 wake resync failed: {e}", file=sys.stderr, flush=True)
        return False

    def _on_properties_changed(self, interface, changed, invalidated):
        if interface != SENSOR_IFACE or "LightLevel" not in changed:
            return
        if self.sleeping:
            return
        lux = float(changed["LightLevel"])
        self.raw_lux = lux
        self.last_lux_event_ts = time.monotonic()
        if self.ema_lux is None:
            self.ema_lux = lux
        else:
            self.ema_lux = EMA_ALPHA * lux + (1.0 - EMA_ALPHA) * self.ema_lux
        self.current_lux = self.ema_lux
        if self.debounce_id is None:
            self.debounce_id = GLib.timeout_add(SETTLE_MS, self._debounced_apply)

    def _debounced_apply(self):
        if self.sleeping or self.ema_lux is None or self.raw_lux is None:
            self.debounce_id = None
            return False

        now = time.monotonic()
        if now - self.last_lux_event_ts >= (SETTLE_MS / 1000.0) * 0.8:
            self.ema_lux = EMA_ALPHA * self.raw_lux + (1.0 - EMA_ALPHA) * self.ema_lux

        tol = max(0.5, 0.02 * max(self.raw_lux, 1.0))
        converged = abs(self.ema_lux - self.raw_lux) <= tol
        if converged:
            self.ema_lux = self.raw_lux

        self.current_lux = self.ema_lux
        self._apply_lux(self.ema_lux, force=False)

        if converged:
            self.debounce_id = None
            return False
        return True

    def _apply_lux(self, lux, force=False):
        if not self._als_is_enabled():
            return
        if not force and self._check_manual_override():
            return

        cur = self._read_brightness()
        target = self._target_raw_for_lux(lux)
        diff_frac = abs(target - cur) / float(self.max_brightness)
        if not force and diff_frac < HYSTERESIS_FRAC:
            return
        if cur == target:
            self.last_written_raw = cur
            return

        self._cancel_ramp()
        steps = 20
        self.ramp_steps = [
            int(round(cur + (target - cur) * ((i + 1) / float(steps))))
            for i in range(steps)
        ]
        self.last_written_raw = cur
        perc = clamp(self.baseline * (alr_percent(lux) / 100.0), 0.0, 1.0)
        print(
            f"adjusting brightness: {lux:.1f} lux -> OALR {alr_percent(lux):.1f}% "
            f"* baseline {self.baseline:.3f} (perc={perc:.3f}, gamma={GAMMA}) "
            f"=> {cur} -> {target}/{self.max_brightness}",
            flush=True,
        )
        self.ramp_id = GLib.timeout_add(30, self._step_ramp)

    def _step_ramp(self):
        if not self.ramp_steps:
            self.ramp_id = None
            return False
        if self._check_manual_override():
            self.ramp_id = None
            self.ramp_steps = []
            return False
        nxt = self.ramp_steps.pop(0)
        self._write_brightness(nxt)
        if not self.ramp_steps:
            self.ramp_id = None
            return False
        return True


def main():
    DBusGMainLoop(set_as_default=True)
    loop = GLib.MainLoop()
    signal.signal(signal.SIGTERM, lambda *_: loop.quit())
    signal.signal(signal.SIGINT, lambda *_: loop.quit())
    AlsBrightnessController()
    loop.run()


if __name__ == "__main__":
    main()
