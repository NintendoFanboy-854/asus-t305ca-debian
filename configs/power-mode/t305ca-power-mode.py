#!/usr/bin/env python3
"""Dock-aware TDP controller for ASUS Transformer 3 T305CA."""

import fcntl
import glob
import os
import re
import select
import signal
import struct
import sys
import time

TARGET_DEVICE_NAME = "Asus WMI hotkeys"
RAPL_PL1_PATH = "/sys/class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw"
PL1_TABLET_UW = 6000000
PL1_DOCKED_UW = 6500000

EV_SW = 0x05
SW_TABLET_MODE = 0x01
INPUT_EVENT_STRUCT = struct.Struct("llHHi")


def _eviocgname(length: int = 256) -> int:
    return (2 << 30) | (length << 16) | (ord("E") << 8) | 0x06


def _eviocgsw(length: int = 8) -> int:
    return (2 << 30) | (length << 16) | (ord("E") << 8) | 0x1B


def _event_sort_key(path: str) -> int:
    match = re.search(r"event(\d+)$", path)
    return int(match.group(1)) if match else 999999


def find_input_device(target_name: str = TARGET_DEVICE_NAME) -> str | None:
    """Locate the /dev/input/event* node matching target_name via EVIOCGNAME."""
    ioctl_req = _eviocgname(256)
    for path in sorted(glob.glob("/dev/input/event*"), key=_event_sort_key):
        fd = -1
        try:
            fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)
            buf = bytearray(256)
            ret = fcntl.ioctl(fd, ioctl_req, buf)
            name = buf[:ret].split(b"\x00", 1)[0].decode("utf-8", errors="replace")
            if name == target_name:
                return path
        except OSError:
            continue
        finally:
            if fd >= 0:
                os.close(fd)
    return None


def query_tablet_mode(fd: int) -> bool:
    """Query current SW_TABLET_MODE bit via EVIOCGSW ioctl."""
    buf = bytearray(8)
    fcntl.ioctl(fd, _eviocgsw(8), buf)
    sw_mask = int.from_bytes(buf, "little")
    return bool(sw_mask & (1 << SW_TABLET_MODE))


def read_power_limit() -> int | None:
    """Read current RAPL MMIO PL1 limit in microwatts."""
    try:
        with open(RAPL_PL1_PATH, "r", encoding="ascii") as fp:
            return int(fp.read().strip())
    except (OSError, ValueError):
        return None


def write_power_limit(target: int, reason: str) -> bool:
    """Write RAPL MMIO PL1 limit in microwatts."""
    try:
        with open(RAPL_PL1_PATH, "w", encoding="ascii") as fp:
            fp.write(f"{target}\n")
        print(f"{reason} -> constraint_0_power_limit_uw={target}", flush=True)
        return True
    except OSError as exc:
        print(
            f"Failed to write {target} to {RAPL_PL1_PATH}: {exc}",
            file=sys.stderr,
            flush=True,
        )
        return False


def apply_power_limit(tablet_mode: bool, last_mode: bool | None) -> bool | None:
    """Apply PL1 limit on startup or SW_TABLET_MODE transition."""
    if last_mode == tablet_mode:
        return last_mode
    target = PL1_TABLET_UW if tablet_mode else PL1_DOCKED_UW
    mode_label = "PAD_MODE/tablet" if tablet_mode else "NB_MODE/docked"
    if write_power_limit(target, f"SW_TABLET_MODE={int(tablet_mode)} ({mode_label})"):
        return tablet_mode
    return last_mode


def enforce_tablet_cap(tablet_mode: bool) -> None:
    """Ensure thermald's NB_MODE PL1MAX (6.5W) does not exceed tablet cap (6.0W)."""
    if not tablet_mode:
        return
    current = read_power_limit()
    if current is not None and current > PL1_TABLET_UW:
        write_power_limit(
            PL1_TABLET_UW,
            f"Re-clamping PAD_MODE cap (observed {current} > {PL1_TABLET_UW})",
        )


def main() -> int:
    running = True

    def stop_handler(_signum: int, _frame: object) -> None:
        nonlocal running
        running = False

    signal.signal(signal.SIGTERM, stop_handler)
    signal.signal(signal.SIGINT, stop_handler)

    warned_missing = False

    while running:
        dev_path = find_input_device()
        if dev_path is None:
            if not warned_missing:
                print(
                    f"Waiting for input device {TARGET_DEVICE_NAME!r}...",
                    file=sys.stderr,
                    flush=True,
                )
                warned_missing = True
            time.sleep(2.0)
            continue

        warned_missing = False
        fd = -1
        try:
            fd = os.open(dev_path, os.O_RDONLY | os.O_NONBLOCK)
            tablet_mode = query_tablet_mode(fd)
            last_mode = apply_power_limit(tablet_mode, None)
            print(f"Listening on {dev_path} ({TARGET_DEVICE_NAME})", flush=True)

            while running:
                try:
                    readable, _, _ = select.select([fd], [], [], 5.0)
                except InterruptedError:
                    continue
                if not readable:
                    enforce_tablet_cap(tablet_mode)
                    continue

                reopen = False
                while running:
                    try:
                        data = os.read(fd, INPUT_EVENT_STRUCT.size * 64)
                    except BlockingIOError:
                        break
                    except OSError as exc:
                        print(
                            f"Input read error on {dev_path}: {exc}; reopening",
                            file=sys.stderr,
                            flush=True,
                        )
                        reopen = True
                        break

                    if not data:
                        print(f"EOF on {dev_path}; reopening", file=sys.stderr, flush=True)
                        reopen = True
                        break

                    usable = len(data) - (len(data) % INPUT_EVENT_STRUCT.size)
                    for _sec, _usec, ev_type, ev_code, ev_value in INPUT_EVENT_STRUCT.iter_unpack(
                        data[:usable]
                    ):
                        if ev_type == EV_SW and ev_code == SW_TABLET_MODE:
                            tablet_mode = bool(ev_value)
                            last_mode = apply_power_limit(tablet_mode, last_mode)

                if reopen:
                    time.sleep(1.0)
                    break
        except OSError as exc:
            print(
                f"Failed to open/query {dev_path}: {exc}; retrying",
                file=sys.stderr,
                flush=True,
            )
            time.sleep(2.0)
        finally:
            if fd >= 0:
                os.close(fd)

    return 0


if __name__ == "__main__":
    sys.exit(main())
