"""Observe one manual Bloodify launch on the default Windows audio output.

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
from pycaw.pycaw import AudioUtilities, IAudioMeterInformation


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


def meters_for(pid):
    meters = []
    for session in AudioUtilities.GetAllSessions():
        try:
            if session.ProcessId == pid:
                meters.append(session._ctl.QueryInterface(IAudioMeterInformation))
        except COMError:
            continue  # A session can end between enumerating and reading it.
    return meters


def observe(exe, timeout):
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
    refresh = 0
    meters = []
    while time.monotonic() < end:
        if not app.is_running():
            raise SystemExit("Bloodify closed before a signal was observed.")
        if time.monotonic() >= refresh:
            meters = meters_for(app.pid)
            refresh = time.monotonic() + (0.5 if meters else 0.06)
        try:
            peak = max((meter.GetPeakValue() for meter in meters), default=None)
        except COMError:
            refresh = 0
            peak = None
        ms = round(1000 * (time.monotonic() - origin), 1)
        if peak is not None and peak > 0:
            cpu = app.cpu_times()
            return {
                "process_to_first_observed_signal_ms": ms,
                "last_observed_silence_ms": last_silent,
                "process_cpu_ms": round((cpu.user + cpu.system) * 1000, 1),
                "working_set_mib": round(app.memory_info().rss / 2**20, 2),
            }
        if peak == 0:
            last_silent = ms
        time.sleep(0.025)
    raise SystemExit("No signal detected for Bloodify on the default output.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    default = Path(os.environ["LOCALAPPDATA"]) / "Programs/Bloodify/Bloodify.exe"
    parser.add_argument("--exe", type=Path, default=default, help="Installed or portable Bloodify.exe")
    parser.add_argument("--timeout", type=int, default=90, help="Total observation window in seconds")
    args = parser.parse_args()
    if not 1 <= args.timeout <= 600:
        parser.error("Choose a timeout between 1 and 600 seconds.")
    exe = args.exe.resolve()
    if not exe.is_file() or exe.name.casefold() != "bloodify.exe":
        parser.error("Could not locate Bloodify.exe. Use --exe for a portable copy.")
    try:
        result = observe(exe, args.timeout)
    except (psutil.Error, COMError, OSError, RuntimeError):
        raise SystemExit("Could not read Bloodify's process or audio session.") from None
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
