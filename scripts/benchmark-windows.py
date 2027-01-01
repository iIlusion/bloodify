"""Exercise Bloodify's Windows release with local audio and an isolated guest profile.

Run with Python 3.10+ and pycaw. The report has measurements, never media or file names.
"""
import argparse
import ctypes as ct
import hashlib
import io
import json
import math
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
import zipfile
from ctypes import wintypes as w
from datetime import datetime, timezone
from pathlib import Path

if sys.platform != "win32":
    raise SystemExit("The benchmark uses Windows process counters and WASAPI.")
from windows_audio import ProcessMeter

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "out" / "bench"
APP = "com.awesamarth.bloodify"
TEST = "com.awesamarth.testperf"
STATS = b"Bloodify-audio %llu %llu"
PADDING = b"Bloodify-padding %llu %llu %u"
SEEK_STATS = b"Bloodify-seeks "
ARROWS = "RRLRRRLRRR"
K = ct.WinDLL("kernel32", use_last_error=True)
U = ct.WinDLL("user32", use_last_error=True)
P = ct.WinDLL("psapi", use_last_error=True)
K.GetTickCount64.restype = ct.c_uint64
U.GetForegroundWindow.restype = w.HWND
U.GetWindowThreadProcessId.argtypes = [w.HWND, ct.POINTER(w.DWORD)]
U.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, ct.c_int]
U.GetClientRect.argtypes = [w.HWND, ct.POINTER(w.RECT)]
U.ClientToScreen.argtypes = [w.HWND, ct.POINTER(w.POINT)]
U.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
U.ShowWindowAsync.argtypes = [w.HWND, ct.c_int]
for f in (U.IsIconic, U.IsHungAppWindow, U.IsWindowVisible):
    f.argtypes = [w.HWND]
K.OpenMutexW.restype = w.HANDLE
K.OpenMutexW.argtypes = [w.DWORD, w.BOOL, w.LPCWSTR]
K.CloseHandle.argtypes = [w.HANDLE]
K.GetSystemTimes.argtypes = [ct.POINTER(ct.c_uint64)] * 3


class Memory(ct.Structure):
    # PROCESS_MEMORY_COUNTERS_EX2, available from Windows 11 22H2.
    _fields_ = [("cb", w.DWORD), ("faults", w.DWORD)] + [
        (key, ct.c_size_t) for key in
        "peak ws paged_peak paged pool_peak pool pf pf_peak commit private shared_commit".split()
    ]


class SystemMemory(ct.Structure):
    _fields_ = [("length", w.DWORD), ("load", w.DWORD)] + [
        (key, ct.c_uint64) for key in
        "total available limit remaining virtual free extended".split()
    ]


def sources(revision):
    paths = ("app", "sound", "soloist", "librespot", "visuals", "vorbis",
             "licenses", "LICENSE", "NOTICE", "package.lock", "workspace.blood")
    if revision:
        # Resolve a local commit first so an option can never become an archive argument.
        commit = subprocess.check_output([
            "git", "rev-parse", "--verify", "--end-of-options", revision + "^{commit}",
        ], cwd=ROOT, text=True).strip()
        archive = subprocess.check_output([
            "git", "archive", "--format=zip", commit, "--", *paths,
        ], cwd=ROOT)
        with zipfile.ZipFile(io.BytesIO(archive)) as z:
            for info in z.infolist():
                if not info.is_dir():
                    yield info.filename, z.read(info)
        return
    files = subprocess.check_output(["git", "ls-files", "-z", "--", *paths], cwd=ROOT)
    for rel in filter(None, files.decode().split("\0")):
        yield rel, (ROOT / rel).read_bytes()


def instrument_stage(data):
    """Log only the first and last frame time, size and count at shutdown or resize."""
    fields = b"bool shown;"
    close = b"if (s->shown) { LET_GO(g_chip.last);"
    posted = (b"s->shown = true;", b"ReleaseSRWLockExclusive(&to->lock);")
    if any(data.count(key) != 1 for key in (fields, close, *posted)):
        raise RuntimeError("Check the Direct3D presentation path in this revision.")
    data = data.replace(fields, fields + b" uint64_t probe_first, probe_last, probe_frames;")
    for done in posted:
        data = data.replace(done, done + b"""
        s->probe_last = GetTickCount64();
        if (!s->probe_frames++) s->probe_first = s->probe_last;""")
    return data.replace(close, b'if (s->probe_frames) fprintf(stderr, "\\nBloodify-stage %llu %llu %llu %u %u\\n", '
                        b's->probe_first, s->probe_last, s->probe_frames, s->w, s->h);\n    ' + close)


def stage_summary(log, hide_tick, restore_tick):
    rows = re.findall(rb"Bloodify-stage (\d+) (\d+) (\d+) (\d+) (\d+)", log)
    reports = [tuple(map(int, row)) for row in rows]
    if not reports:
        return dict(stage_frames=0)
    first = min(row[0] for row in reports)
    last = max(reports, key=lambda row: row[1])
    stats = dict(stage_frames=sum(row[2] for row in reports), stage_size=list(last[3:]))
    if hide_tick is not None:
        stats["stage_before_hide"] = first <= hide_tick
        stats["stage_after_restore"] = restore_tick is not None and last[1] > restore_tick
    return stats


def instrument_padding(data):
    """Check the shared device buffer separately from the app's own ring."""
    field = b"uint64_t started_beats;"
    before = b"uint32_t n = s->size - waits;"
    play = b"void sm_speaker_play(struct sm_speaker *s, bool on) {"
    dry = b"if (done < n && playing && !finished && read > flushed) {"
    if any(data.count(key) != 1 for key in (field, before, play, dry)):
        raise RuntimeError("Check the WASAPI fill path in this revision.")
    data = data.replace(field, field + b"\n    uint64_t checks, empty, dry_after; UINT32 least;"
                        b"\n    _Atomic unsigned starts; unsigned dry_start;")
    # A gap during warmup or between pause and exit may never show in the peak meter.
    data = data.replace(play, play + b"\n    if (on) ++s->starts;")
    data = data.replace(dry, dry + b"\n            if (!s->dry_after) { s->dry_after = read - flushed;"
                        b" s->dry_start = s->starts; }")
    # 'waits' already comes from GetCurrentPadding. Never add a device call
    # or print from the playback callback. Ignore startup and transport fades.
    return data.replace(before, b"""if (s->beats > s->started_beats + 4 && s->playing && !s->hold &&
        s->fade == 1 && s->flushed == s->dropped) {
        if (!s->checks || waits < s->least) s->least = waits;
        s->checks++;
        if (!waits) s->empty++;
    }
    """ + before)


def instrument_seeks(data):
    """Count playback orders in the disposable guest build, outside the audio thread."""
    turns = b"let turns: u64 = 0"
    dispatch = b"s.for_solo(solo, mut l.solo_nth)"
    leave = b"if !on_ {"
    if any(data.count(key) != 1 for key in (turns, dispatch, leave)):
        raise RuntimeError("Check player order dispatch before measuring seeks in this revision.")
    data = data.replace(turns, turns + b"\n    let probe_seeks: u64 = 0\n    let probe_plays: u64 = 0")
    data = data.replace(dispatch, b"""if s.guest {
            for o in s.orders {
                if o is .Seek(_) { probe_seeks += 1 }
                if o is .Play { .. } { probe_plays += 1 }
            }
        }
        """ + dispatch)
    return data.replace(leave, leave + b'\n            std.sys.Stdio.eprintln("Bloodify-seeks $probe_seeks $probe_plays")')


def build_copy(revision, scroll=False, padding=False, seek=False):
    # By default we only print existing counters at shutdown.
    ensure_free(TEST)
    with tempfile.TemporaryDirectory(dir=OUT) as temp:
        src = Path(temp)
        for rel, data in sources(revision):
            if rel == "app/bloodify/win/bloodify.c":
                if data.count(APP.encode()) != 1:
                    raise RuntimeError("Check the instance name before building the test copy.")
                data = data.replace(APP.encode(), TEST.encode())
            if seek and rel == "app/bloodify/main.blood":
                data = instrument_seeks(data)
            if scroll and rel == "app/bloodify/covers.blood":
                # Count registered images, including the transient peak before eviction.
                fields = b"pub linear struct Covers {"
                upload = b"c.rev += 1"
                if data.count(fields) != 1 or data.count(upload) != 1:
                    raise RuntimeError("Check the image cache before building the scroll probe.")
                data = data.replace(fields, fields + b" pub probe_peak: u64 = 0, pub probe_local: u64 = 0,")
                data = data.replace(upload, b'if key.url.starts_with("file:") { c.probe_local += 1 }\n'
                                    b'    c.probe_peak = std.num.max(c.probe_peak, c.all.len() + 1)\n    ' + upload)
                data += b"\npub fn Covers.probe_size(c: Covers) -> u64 { c.all.len() }\n"
            if scroll and rel == "app/bloodify/main.blood":
                # Count real uploads separately from file paths sharing an image.
                turns = b"let turns: u64 = 0"
                upload = b"let _ = r.with_window(ui.app.MAIN) { mut w => id = w.upload_image(x.pixels,"
                if data.count(turns) != 1 or data.count(upload) != 1:
                    raise RuntimeError("Check the scroll loop before counting cover uploads.")
                data = data.replace(turns, turns + b"\n    let probe_loads: u64 = 0")
                data = data.replace(upload, b'if x.want.url.starts_with("file:") { probe_loads += 1 }\n                    ' + upload)
                # Check the scroll offset on shutdown, outside all measured phases.
                leave = b"if !on_ {"
                if data.count(leave) != 1:
                    raise RuntimeError("Check the window shutdown path in this revision.")
                offset = b' std.sys.Stdio.eprintln("Bloodify-scroll ${s.off().to_u64()}")\n'
                offset += (b' std.sys.Stdio.eprintln("Bloodify-cache ${look.covers.probe_local} '
                           b'${look.covers.probe_peak} ${look.covers.probe_size()} $probe_loads")\n')
                if b"\r\n" in data:
                    offset = offset.replace(b"\n", b"\r\n")
                data = data.replace(leave, leave + offset)
            if padding and rel == "visuals/d3d/d3d.c":
                data = instrument_stage(data)
            if rel == "sound/win/speaker.c":
                joined = b"WaitForSingleObject(s->thread, INFINITE);"
                if data.count(joined) != 1:
                    raise RuntimeError("Check the audio shutdown path in this revision.")
                probe = (b'\n        fprintf(stderr, "\\n' + STATS + b'\\n", '
                         b'(unsigned long long)s->underruns, (unsigned long long)s->missing);')
                if padding:
                    data = instrument_padding(data)
                    probe += (b'\n        fprintf(stderr, "\\n' + PADDING + b'\\n", '
                              b'(unsigned long long)s->checks, (unsigned long long)s->empty, s->least);'
                              b'\n        if (s->dry_after) fprintf(stderr, "Bloodify-dry %u %llu\\n", '
                              b's->dry_start, (unsigned long long)s->dry_after);')
                data = b"#include <stdio.h>\n" + data.replace(joined, joined + probe)
            target = (src / rel).resolve()
            if not target.is_relative_to(src):
                raise RuntimeError("Unexpected source path.")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
                        "-File", "app/bloodify/build.ps1"], cwd=src, check=True,
                       stdout=sys.stdout, stderr=sys.stderr)
        name = "baseline" if revision else "Bloodify"
        dest = OUT / (name + ("-scroll" if scroll else "") + ("-padding" if padding else "")
                      + ("-seek" if seek else ""))
        ensure_free(TEST)
        shutil.copytree(src / "out/Bloodify", dest, dirs_exist_ok=True)
    return dest / "Bloodify.exe"


def ensure_free(name):
    handle = K.OpenMutexW(0x00100000, False, "Local\\" + name)
    if handle:
        K.CloseHandle(handle)
        raise RuntimeError("That copy is running. Close it first or use --build-copy.")
    if ct.get_last_error() != 2:  # ERROR_FILE_NOT_FOUND
        raise ct.WinError(ct.get_last_error())


def window(pid):
    found = []

    @ct.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def visit(hwnd, _):
        owner = w.DWORD()
        U.GetWindowThreadProcessId(hwnd, ct.byref(owner))
        if owner.value == pid and U.IsWindowVisible(hwnd):
            title = ct.create_unicode_buffer(128)
            U.GetWindowTextW(hwnd, title, len(title))
            if title.value == "Bloodify":
                found.append(hwnd)
        return True

    U.EnumWindows(visit, 0)
    return found[0] if found else None


def wait_for_controls(proc, hwnd):
    # The window can appear before it has a handler for the taskbar's Play.
    # bl_setup installs the subclass before setting the large window icon.
    send = U.SendMessageTimeoutW
    send.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM, w.UINT, w.UINT, ct.POINTER(ct.c_size_t)]
    send.restype = w.LPARAM
    end = time.perf_counter() + 15
    while proc.poll() is None and time.perf_counter() < end:
        icon = ct.c_size_t()
        if send(hwnd, 0x007F, 1, 0, 2, 180, ct.byref(icon)) and icon.value:  # WM_GETICON, ICON_BIG
            return
        time.sleep(0.012)
    raise RuntimeError("Bloodify did not finish setting up its window controls.")


def counters(handle):
    mem = Memory()
    mem.cb = ct.sizeof(mem)
    created, ended, kernel, user, cycles = [ct.c_uint64() for _ in range(5)]
    if not P.GetProcessMemoryInfo(handle, ct.byref(mem), mem.cb):
        raise ct.WinError(ct.get_last_error())
    if not K.QueryProcessCycleTime(handle, ct.byref(cycles)):
        raise ct.WinError(ct.get_last_error())
    if not K.GetProcessTimes(handle, *map(ct.byref, (created, ended, kernel, user))):
        raise ct.WinError(ct.get_last_error())
    system = SystemMemory()
    system.length = ct.sizeof(system)
    if not K.GlobalMemoryStatusEx(ct.byref(system)):
        raise ct.WinError(ct.get_last_error())
    return dict(t=time.perf_counter(), cycles=cycles.value, faults=mem.faults,
                available=system.available / 2**20, remaining=system.remaining / 2**20,
                cpu=(user.value + kernel.value) * 1e-7,
                **{k: getattr(mem, k) / 2**20 for k in ("ws", "peak", "commit", "private")})


def position(home):
    for name in ("place.json", "state.json"):
        try:
            return json.loads((home / name).read_text(encoding="utf-8")).get("at_ms", 0)
        except (OSError, ValueError):
            continue
    return 0


def seed(folder, audio, args):
    home = folder / "Bloodify"
    home.mkdir()
    tracks = folder / "tracks"
    tracks.mkdir()
    # Link only our disposable copy. NTFS supports at most 1024 names per file.
    examples = [audio, *args.examples]
    copies = {}
    uris = []
    for i in range(args.tracks):
        path = tracks / (f"Brisa-{i:04}" + audio.suffix)
        slot = (i // args.album_size) % len(examples)
        source, count = copies.get(slot, (None, 0))
        if source is None or count == 1000:
            shutil.copyfile(examples[slot], path)
            source, count = path, 0
        else:
            os.link(source, path)
        copies[slot] = source, count + 1
        uris.append("file:" + path.as_posix())
    songs = [dict(uri=u, name=f"Brisa {i}", ms=round(args.track_seconds * 1000), by="Local", album="Test")
             for i, u in enumerate(uris)]
    if args.covers:
        for song in songs:
            song["cover"] = song["uri"]
    state = dict(place="bloodify:local", guest=True, folders=[tracks.as_posix()],
                 taper=1, volume=0.14, eq_on=True, panel=True, context=uris,
                 now=uris[0], songs=songs,
                 repeat=1, place_in=0, from_name="On This PC", at_ms=0)
    state["from"] = "bloodify:local"
    state["right"] = {"now": 3, "queue": 1, "lyrics": 2}[args.panel]
    if args.acoustic:
        state.update(preset=8, eq=[-2, 2.5, 2.5, 2, 0.5, 1, 1, 2, 2.5, 2, 1])
    (home / "state.json").write_text(json.dumps(state), encoding="utf-8")
    return home


def wheel(hwnd):
    # Send input to the test window alone. Never move the system pointer.
    rect = w.RECT()
    if not U.GetClientRect(hwnd, ct.byref(rect)):
        raise ct.WinError(ct.get_last_error())
    point = w.POINT(rect.right // 2, rect.bottom // 2)
    if not U.ClientToScreen(hwnd, ct.byref(point)):
        raise ct.WinError(ct.get_last_error())
    position = ((point.y & 0xffff) << 16) | (point.x & 0xffff)
    if not U.PostMessageW(hwnd, 0x20a, (-120 & 0xffff) << 16, position):
        raise ct.WinError(ct.get_last_error())


def system_ticks():
    # On machines with up to 64 logical CPUs, kernel includes idle time on all of them.
    idle, kernel, user = ct.c_uint64(), ct.c_uint64(), ct.c_uint64()
    if not K.GetSystemTimes(ct.byref(idle), ct.byref(kernel), ct.byref(user)):
        raise ct.WinError(ct.get_last_error())
    return idle.value, kernel.value + user.value


def sample(proc, hwnd, home, phase, seconds, interval, audio=None):
    handle = w.HANDLE(proc._handle)
    initial = position(home)
    idle_start, total_start = system_ticks()
    rows = []
    while True:
        if proc.poll() is not None or U.IsHungAppWindow(hwnd):
            raise RuntimeError("The test window stopped responding during " + phase)
        row = counters(handle)
        row["minimized"] = bool(U.IsIconic(hwnd))
        row["focused"] = U.GetForegroundWindow() == hwnd
        row["signal"] = audio.read() if audio else 0
        rows.append(row)
        dt = row["t"] - rows[0]["t"]
        if dt >= seconds:
            break
        if phase == "scrolling":
            # Use the same number of notches across builds even if the time
            # spent reading process counters varies from sample to sample.
            wheel(hwnd)
            deadline = rows[0]["t"] + min(len(rows) * interval, seconds)
            time.sleep(max(0.0, deadline - time.perf_counter()))
        else:
            time.sleep(min(interval, seconds - dt))

    idle_end, total_end = system_ticks()
    total = total_end - total_start
    busy = total - (idle_end - idle_start)

    def rate(key):
        return (rows[-1][key] - rows[0][key]) / dt

    metrics = dict(phase=phase, seconds=round(dt, 3), samples=len(rows),
                   signal=sum(r["signal"] is not None and r["signal"] > 0 for r in rows),
                   missing_session=sum(r["signal"] is None for r in rows),
                   minimized=sum(r["minimized"] for r in rows),
                   focused=sum(r["focused"] for r in rows),
                   start_ms=initial, stop_ms=position(home),
                   cpu_1core_pct=round(rate("cpu") * 100, 4),
                   system_busy_pct=round(busy * 100 / total, 2) if total > 0 else None,
                   Mcycles_s=round(rate("cycles") / 1e6, 4),
                   faults_s=round(rate("faults"), 2), peak_mib=round(rows[-1]["peak"], 3),
                   min_free_ram_mib=round(min(r["available"] for r in rows), 3),
                   min_commit_headroom_mib=round(min(r["remaining"] for r in rows), 3),
                   max_interval_s=round(max(b["t"] - a["t"] for a, b in zip(rows, rows[1:])), 3))
    for key in ("ws", "private", "commit"):
        metrics[key + "_mib"] = round(statistics.median(r[key] for r in rows), 3)
    if phase == "scrolling":
        metrics["wheel_messages"] = len(rows) - 1
    print(json.dumps(metrics), flush=True)
    return metrics


def send(hwnd, action):
    if action in ("minimize", "restore"):
        U.ShowWindowAsync(hwnd, 6 if action == "minimize" else 4)
    elif action == "toggle":
        # WM_COMMAND, THBN_CLICKED, taskbar play/pause button.
        if not U.PostMessageW(hwnd, 0x111, (0x1800 << 16) + 1, 0):
            raise ct.WinError(ct.get_last_error())
    else:
        vk = {"visualizer": ord("V"), "right": 39, "left": 37}[action]
        scan = U.MapVirtualKeyW(vk, 0)
        for msg, bits in [(0x100, 0), (0x101, 3 << 30)]:
            if not U.PostMessageW(hwnd, msg, vk, bits + 1 + (scan << 16)):
                raise ct.WinError(ct.get_last_error())


def await_audio(proc):
    deadline = time.perf_counter() + 10
    audio = ProcessMeter(proc.pid)
    while time.perf_counter() < deadline and proc.poll() is None:
        if audio.read():
            return audio
        time.sleep(0.1)
    raise RuntimeError("No audio on the test process's WASAPI session.")


def jumps(proc, hwnd, audio, data):
    handle = w.HANDLE(proc._handle)
    readings = []
    # Ten five-second jumps, net +30 s. Measure the entire process here.
    for step, direction in enumerate(ARROWS, 1):
        before = counters(handle)
        send(hwnd, "right" if direction == "R" else "left")
        time.sleep(0.54)
        if proc.poll() is not None:
            raise RuntimeError(f"Player exited after seek {step}.")
        if U.IsHungAppWindow(hwnd):
            raise RuntimeError(f"Window stopped responding after seek {step}.")
        peak = audio.read()
        if not peak:
            # Preserve the failed sample and distinguish it from a lost route.
            # Take three diagnostic readings before closing a failed run.
            levels = [peak]
            for _ in range(3):
                time.sleep(0.04)
                levels.append(audio.read())
            data["seek_failure"] = dict(step=step, signal=[
                None if level is None else bool(level) for level in levels
            ])
            reason = "Missing audio session" if peak is None else "Silent sample"
            raise RuntimeError(f"{reason} after seek {step}.")
        readings.append(round((counters(handle)["cycles"] - before["cycles"]) / 1e6, 3))
        time.sleep(0.12)
    return readings


def verify_seeks(data):
    """Only interpret position drift when the expected commands and track match."""
    if data["same_track"] is None:
        raise RuntimeError("Cannot verify the track saved at exit.")
    if not data["same_track"]:
        raise RuntimeError("Track changed during the seek test. Check the queue and Ctrl+Arrow.")
    if data["seek_probe"] and (data.get("seek_orders") != len(ARROWS) or data.get("play_orders") != 1):
        raise RuntimeError("Unexpected seek or play count. Check modifier keys and playback commands.")
    data["drift_ms"] = data["last_ms"] - data["expected_ms"]
    if abs(data["drift_ms"]) > 2000:
        raise RuntimeError("Seek drift exceeds two seconds. Check track duration and the saved position.")


def pause_before_close(proc, hwnd, audio):
    # A close request can take seconds to reach the player. Stop the playback
    # clock explicitly so the saved position and our estimate have the same end.
    started = time.perf_counter()
    send(hwnd, "toggle")
    time.sleep(0.2)
    silent_since = None
    while proc.poll() is None and not U.IsHungAppWindow(hwnd):
        peak = audio.read()
        now = time.perf_counter()
        if now - started > 4:
            break
        if peak != 0:  # No session (None) is not a reading of silence.
            silent_since = None
        elif silent_since is None:
            silent_since = now
        elif now - silent_since >= 0.2:
            return round((now - started) * 1000)
        time.sleep(0.05)
    raise RuntimeError("Could not confirm the final pause after resuming.")


def run(exe, folder, args, data):
    home = seed(folder, args.audio, args)
    if args.seek:
        first = json.loads((home / "state.json").read_bytes())["now"]
    setup = subprocess.STARTUPINFO()
    setup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    setup.wShowWindow = 1 if args.foreground else 4
    start = time.perf_counter()
    diagnostics = folder / "player.log"
    with diagnostics.open("wb") as log:
        proc = subprocess.Popen([str(exe)], cwd=exe.parent, startupinfo=setup,
                                env=dict(os.environ, LOCALAPPDATA=str(folder)),
                                stdout=subprocess.DEVNULL, stderr=log)
    hwnd = None
    hide_tick = restore_tick = None
    try:
        while time.perf_counter() - start < 60 and proc.poll() is None:
            hwnd = window(proc.pid)
            if hwnd:
                break
            time.sleep(0.04)
        if not hwnd:
            raise RuntimeError("No Bloodify window in the test process.")
        rect = w.RECT()
        U.GetClientRect(hwnd, ct.byref(rect))
        data.update(window_s=round(time.perf_counter() - start, 3),
                    client=[rect.right, rect.bottom])

        def measure(name, seconds, audio=None, hidden=False):
            row = sample(proc, hwnd, home, name, seconds, args.interval, audio)
            data["phases"].append(row)
            if name == "paused" and row["signal"]:
                raise RuntimeError("Signal detected while paused.")
            if name == "paused" and row["missing_session"]:
                raise RuntimeError("Cannot confirm silence without an audio session.")
            if audio and name != "paused" and row["signal"] < 0.95 * row["samples"]:
                raise RuntimeError("Too many silent samples during " + name)
            if row["minimized"] != (row["samples"] if hidden else 0):
                raise RuntimeError("Window changed state during " + name)

        def steady(name, hidden=False):
            time.sleep(args.warm)
            measure(name, args.seconds, audio, hidden)

        warm_until = time.perf_counter() + args.warm
        wait_for_controls(proc, hwnd)
        data["controls_s"] = round(time.perf_counter() - start, 3)
        time.sleep(max(0, warm_until - time.perf_counter()))
        measure("open", args.idle)
        if args.play_minimized:
            send(hwnd, "minimize")
            time.sleep(1)
            if not U.IsIconic(hwnd):
                raise RuntimeError("Window was not minimized before playback.")
        send(hwnd, "toggle")
        started = time.perf_counter()
        audio = await_audio(proc)
        data["signal_s"] = round(time.perf_counter() - started, 3)
        if args.play_minimized:
            steady("started_minimized", hidden=True)
            send(hwnd, "restore")
            time.sleep(1)
        if args.seek:
            time.sleep(args.warm)
            data["jumps_Mcycles"] = jumps(proc, hwnd, audio, data)
        steady("playing")
        if args.scroll:
            measure("scrolling", args.seconds, audio)
        if args.visual or args.hide_stage:
            send(hwnd, "visualizer")
            steady("stage")
            if args.hide_stage:
                hide_tick = K.GetTickCount64()
                send(hwnd, "minimize")
                if args.hidden_warm:
                    time.sleep(args.hidden_warm)
                    measure("stagehidden", args.seconds, audio, hidden=True)
                else:
                    steady("stagehidden", hidden=True)
                restore_tick = K.GetTickCount64()
                send(hwnd, "restore")
                time.sleep(1)
                measure("restored", args.warm, audio)
            send(hwnd, "visualizer")
            time.sleep(args.warm)
        send(hwnd, "minimize")
        steady("minimized", hidden=True)
        send(hwnd, "restore")
        time.sleep(1)
        paused = time.perf_counter()
        send(hwnd, "toggle")
        time.sleep(1)
        if U.IsIconic(hwnd) or audio.read() != 0:
            raise RuntimeError("Restore or pause failed.")
        if args.pause_seconds:
            measure("paused", args.pause_seconds, audio)
        resumed = time.perf_counter()
        send(hwnd, "toggle")
        await_audio(proc)
        data["resumed"] = True
        if args.seek:
            after_resume = time.perf_counter() - resumed
            data["final_pause_confirmed_ms"] = pause_before_close(proc, hwnd, audio)
            data["resume_signal_ms"] = round(after_resume * 1000)
            elapsed = paused - started + after_resume
            net_ms = 5000 * (ARROWS.count("R") - ARROWS.count("L"))
            data["expected_ms"] = net_ms + round(elapsed * 1000)
    finally:
        closing = time.perf_counter()
        if hwnd and proc.poll() is None:
            U.PostMessageW(hwnd, 0x10, 0, 0)
        try:
            data["exit"] = proc.wait(timeout=12)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise
        if args.seek:
            data["close_to_exit_ms"] = round((time.perf_counter() - closing) * 1000)
        data["last_ms"] = position(home)
        if args.seek:
            try:
                saved = json.loads((home / "state.json").read_bytes())
                data["same_track"] = saved["now"] == first
                data["final_index"] = saved.get("place_in")
            except (ValueError, KeyError, TypeError, OSError):
                data["same_track"] = None
            if data["seek_probe"]:
                counts = re.search(SEEK_STATS + rb"(\d+) (\d+)", diagnostics.read_bytes())
                if counts:
                    data["seek_orders"], data["play_orders"] = map(int, counts.groups())
        if data["stage_check"]:
            data.update(stage_summary(diagnostics.read_bytes(), hide_tick, restore_tick))
        if data["padding_check"]:
            log_text = diagnostics.read_bytes()
            pads = re.findall(rb"Bloodify-padding (\d+) (\d+) (\d+)", log_text)
            data["first_gaps"] = [
                dict(play_request=int(start), after_flush_ms=round(int(frame) * 1000 / 44100, 3))
                for start, frame in re.findall(rb"Bloodify-dry (\d+) (\d+)", log_text)
            ]
            data["device_checks"] = sum(int(row[0]) for row in pads)
            data["device_empty"] = sum(int(row[1]) for row in pads)
            if data["device_checks"]:
                frames = min(int(row[2]) for row in pads if int(row[0]))
                data["min_padding_ms"] = round(frames * 1000 / 44100, 3)
        if data["scroll_check"]:
            found = re.search(rb"Bloodify-scroll (\d+)", diagnostics.read_bytes())
            data["scroll_offset"] = int(found[1]) if found else None
            cache = re.search(rb"Bloodify-cache (\d+) (\d+) (\d+)(?: (\d+))?", diagnostics.read_bytes())
            if cache:
                data["cover_entries"], data["cache_peak"], data["cache_final"] = map(int, cache.groups()[:3])
                data["cover_uploads"] = int(cache[4] or cache[1])
        if data["buffer_check"]:
            readings = re.findall(rb"Bloodify-audio (\d+) (\d+)", diagnostics.read_bytes())
            if readings:
                data["underruns"] = sum(int(entry[0]) for entry in readings)
                data["missing_frames"] = sum(int(entry[1]) for entry in readings)
    if data["padding_check"] and (not data["device_checks"] or data["device_empty"]):
        raise RuntimeError("The device queue reached zero or was never sampled during stable playback.")
    if data["stage_check"]:
        if not data["stage_frames"]:
            raise RuntimeError("The visualizer did not present a frame.")
        if args.hide_stage and not (data["stage_before_hide"] and data["stage_after_restore"]):
            raise RuntimeError("Missing frames before hiding the visualizer or after restoring it.")
    if data["scroll_check"] and not data["scroll_offset"]:
        raise RuntimeError("No final scroll offset recorded. Use a longer list with --tracks.")
    if args.covers and not data.get("cover_uploads"):
        raise RuntimeError("No local cover was uploaded. Choose a track with embedded artwork.")
    if data["exit"] != 0 or data["last_ms"] <= 0:
        raise RuntimeError("Exit or playback position check failed.")
    if data["buffer_check"] and (data.get("underruns") != 0 or data.get("missing_frames") != 0):
        raise RuntimeError("The audio buffer ran dry or its counters were missing.")
    if args.seek:
        verify_seeks(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("audio", type=Path, help="Local non-silent MP3, FLAC, WAV or M4A")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--exe", type=Path, default=ROOT / "out/Bloodify/Bloodify.exe")
    group.add_argument("--build-copy", action="store_true", help="Build with a separate instance name")
    group.add_argument("--build-at", metavar="REV", help="Build a trusted local revision as the baseline")
    parser.add_argument("--panel", choices=("now", "queue", "lyrics"), default="now")
    parser.add_argument("--tracks", type=int, default=1,
                        help="Library size, using NTFS hardlinks to temporary audio")
    parser.add_argument("--track-seconds", type=float, default=180,
                        help="Duration to use in the test library in seconds (default 180)")
    parser.add_argument("--seek", action="store_true",
                        help="Test ten arrow seeks too. Use a track long enough to avoid wrapping.")
    parser.add_argument("--acoustic", action="store_true", help="Enable the acoustic EQ preset")
    parser.add_argument("--play-minimized", action="store_true",
                        help="Start playback while minimized, measure it, then restore the window")
    parser.add_argument("--hidden-warm", type=float, help="Warmup when minimizing the visualizer")
    parser.add_argument("--seconds", type=float, default=30)
    parser.add_argument("--warm", type=float, default=12)
    parser.add_argument("--idle", type=float, default=6)
    parser.add_argument("--interval", type=float, default=0.35)
    parser.add_argument("--foreground", action="store_true")
    parser.add_argument("--probe-padding", action="store_true",
                        help="In a separate test build, measure the minimum WASAPI queue and verify visualizer frames")
    parser.add_argument("--scroll", action="store_true",
                        help="Scroll down one wheel notch per interval during a separate phase")
    parser.add_argument("--covers", action="store_true",
                        help="Use embedded artwork at each file path and check cache usage with --scroll")
    parser.add_argument("--cover-set", type=Path,
                        help="With --covers, rotate through other files of the same format in this folder")
    parser.add_argument("--album-size", type=int, default=1,
                        help="Consecutive paths per audio file when using --cover-set")
    parser.add_argument("--pause-seconds", type=float,
                        help="Also collect a silent phase while paused before resuming")
    parser.add_argument("--visual", action="store_true")
    parser.add_argument("--hide-stage", action="store_true", help="Also minimize the visualizer")
    args = parser.parse_args()
    if not args.audio.is_file() or args.audio.suffix.lower() not in (".mp3", ".flac", ".wav", ".m4a"):
        parser.error("Provide a local audio file.")
    if args.covers and not args.scroll:
        parser.error("--covers requires --scroll.")
    if args.album_size < 1 or (args.album_size > 1 and not args.cover_set):
        parser.error("Use a positive --album-size with --cover-set.")
    args.examples = []
    if args.cover_set:
        if not args.covers or not args.cover_set.is_dir():
            parser.error("Use --cover-set with --covers and a folder of test audio.")
        args.examples = [p for p in sorted(args.cover_set.iterdir()) if p.is_file()
                         and p.suffix.lower() == args.audio.suffix.lower() and not p.samefile(args.audio)]
        if not args.examples or args.tracks <= args.album_size:
            parser.error("Include at least one other file of the same format and enough paths for both.")
    if args.scroll and args.tracks < 2:
        parser.error("Use --scroll with a long list, e.g. --tracks 2048.")
    if args.tracks < 1:
        parser.error("--tracks must be positive.")
    durations = [args.seconds, args.warm, args.idle, args.interval, args.track_seconds]
    if args.pause_seconds is not None:
        durations.append(args.pause_seconds)
    if args.hidden_warm is not None:
        if not args.hide_stage:
            parser.error("--hidden-warm requires --hide-stage.")
        durations.append(args.hidden_warm)
    if not all(math.isfinite(value) and value > 0 for value in durations):
        parser.error("Timings must be finite and positive.")
    OUT.mkdir(parents=True, exist_ok=True)
    U.SetProcessDPIAware()
    building = args.build_copy or args.build_at is not None
    exe = (build_copy(args.build_at, args.scroll, args.probe_padding, args.seek) if building
           else args.exe.resolve(strict=True))
    binary = exe.read_bytes()
    names = [name for name in (APP, TEST) if name.encode("utf-16le") in binary]
    if len(names) != 1:
        parser.error("Could not identify a Bloodify executable by its instance name.")
    ensure_free(names[0])
    padding_check = PADDING in binary
    if args.probe_padding and not padding_check:
        parser.error("Use --build-copy --probe-padding or supply a copy built with that option.")
    buffer_check = STATS in binary
    seek_probe = args.seek and SEEK_STATS in binary
    if building and args.seek and not seek_probe:
        raise RuntimeError("The test build is missing the seek probe.")
    has_stage_probe = b"Bloodify-stage " in binary
    if building and args.probe_padding and not has_stage_probe:
        raise RuntimeError("The test build is missing the video probe.")
    stage_check = (args.visual or args.hide_stage) and has_stage_probe
    scroll_check = args.scroll and b"Bloodify-scroll " in binary
    if args.covers and (not scroll_check or b"Bloodify-cache " not in binary):
        parser.error("Build a fresh test copy with --build-copy --scroll --covers.")
    if building and args.scroll and not scroll_check:
        raise RuntimeError("The test build is missing the scroll probe.")
    if building and not buffer_check:
        raise RuntimeError("The test build is missing the audio probe.")
    digest = hashlib.sha256(binary).hexdigest()
    del binary
    stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S")
    report = OUT / ("metrics-" + stamp + ".json")
    data = dict(utc=stamp, exe_bytes=exe.stat().st_size, exe_sha256=digest,
                format=args.audio.suffix.lower(), panel=args.panel, acoustic=args.acoustic,
                tracks=args.tracks, seek=args.seek, seek_probe=seek_probe,
                covers=args.covers, play_minimized=args.play_minimized,
                album_size=args.album_size, cover_sources=min(len(args.examples) + 1, math.ceil(args.tracks / args.album_size)),
                visual=args.visual or args.hide_stage, hide_stage=args.hide_stage,
                buffer_check=buffer_check, padding_check=padding_check, stage_check=stage_check,
                scroll=args.scroll, scroll_check=scroll_check,
                foreground=args.foreground, pause_seconds=args.pause_seconds,
                track_seconds=args.track_seconds, seconds=args.seconds, idle=args.idle,
                warm=args.warm, hidden_warm=args.hidden_warm, interval=args.interval,
                phases=[], passed=False)
    try:
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            run(exe, Path(folder), args, data)
        data["passed"] = True
    finally:
        report.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
        print(report)


if __name__ == "__main__":
    main()
