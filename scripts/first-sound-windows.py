"""Observe one manual Bloodify launch across active Windows audio outputs.

Start this before opening Bloodify. Includes time spent choosing a track.
No playback commands, keystrokes, track metadata or audio samples are collected.
Requires Python 3.10+, pycaw and psutil.
"""
import argparse
import json
import os
import sys
import time
from pathlib import Path

if sys.platform != "win32":
    raise SystemExit("This measurement requires Windows.")

import psutil
from comtypes import COMError
from windows_audio import ProcessMeter


def find_app(exe):
    for proc in psutil.process_iter(["name"]):
        if (proc.info["name"] or "").casefold() != exe.name.casefold():
            continue
        try:
            if Path(proc.exe()).resolve() == exe:
                return proc
        except (psutil.Error, OSError):
            continue
    return None


def observe(exe, timeout, steady_ms=0):
    if find_app(exe):
        raise SystemExit("Bloodify is already open. Close it and run the measurement again.")
    print("Ready. Open Bloodify and start playback.", file=sys.stderr, flush=True)
    end = time.monotonic() + timeout
    app = None
    while time.monotonic() < end:
        app = find_app(exe)
        if app:
            break
        time.sleep(0.1)
    if not app:
        raise SystemExit("No new Bloodify process detected.")
    # Convert the creation time to a monotonic origin once, before polling.
    created = app.create_time()
    origin = time.monotonic() - (time.time() - created)
    last_silent = None
    meter = ProcessMeter(app.pid)
    first = None
    streak = previous = None
    while time.monotonic() < end:
        if not app.is_running():
            if first is not None:
                return first
            raise SystemExit("Bloodify closed before a signal was observed.")
        peak = meter.read()
        ms = round(1000 * (time.monotonic() - origin), 1)
        audible = peak is not None and peak > 0
        if first is None and audible:
            cpu = app.cpu_times()
            first = {
                "process_to_first_observed_signal_ms": ms,
                "last_observed_silence_ms": last_silent,
                "process_cpu_ms": round((cpu.user + cpu.system) * 1000, 1),
                "working_set_mib": round(app.memory_info().rss / 2**20, 2),
            }
            if not steady_ms:
                return first
            first.update(steady_window_ms=steady_ms, process_to_steady_signal_ms=None)
        if audible:
            # A missing session or a long scheduling gap cannot prove continuous playback.
            if streak is None or ms - previous > 150:
                streak = ms
            if ms - streak >= steady_ms:
                first["process_to_steady_signal_ms"] = streak
                return first
        else:
            streak = None
        previous = ms
        if peak == 0:
            last_silent = ms
        time.sleep(0.025)
    if first is not None:
        return first
    raise SystemExit("No signal detected for Bloodify on any active output.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    default = Path(os.environ["LOCALAPPDATA"]) / "Programs/Bloodify/Bloodify.exe"
    parser.add_argument("--exe", type=Path, default=default, help="Installed or portable Bloodify.exe")
    parser.add_argument("--timeout", type=int, default=90, help="Total observation window in seconds")
    parser.add_argument("--steady-ms", type=int, default=0,
                        help="Also report when a run of positive meter readings this long began")
    args = parser.parse_args()
    if not 1 <= args.timeout <= 600:
        parser.error("Choose a timeout between 1 and 600 seconds.")
    if not 0 <= args.steady_ms < args.timeout * 1000:
        parser.error("Choose a nonnegative --steady-ms shorter than the timeout.")
    exe = args.exe.resolve()
    if not exe.is_file() or exe.name.casefold() != "bloodify.exe":
        parser.error("Could not locate Bloodify.exe. Use --exe for a portable copy.")
    try:
        result = observe(exe, args.timeout, args.steady_ms)
    except (psutil.Error, COMError, OSError, RuntimeError):
        raise SystemExit("Could not read Bloodify's process or audio session.") from None
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
