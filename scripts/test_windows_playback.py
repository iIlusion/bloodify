"""Regression tests for the Windows measurements. No app or audio device required."""
import importlib.util
import io
import sys
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import Mock, patch


def load_script(name):
    spec = importlib.util.spec_from_file_location(name, Path(__file__).with_name(name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


if sys.platform == "win32":
    sound = load_script("first-sound-windows")
    bench = load_script("benchmark-windows")


@unittest.skipUnless(sys.platform == "win32", "Windows only")
class FirstSound(unittest.TestCase):
    def measure(self, levels, steady=0, step=0.05):
        app = Mock()
        app.create_time.return_value = 100
        app.cpu_times.return_value = Mock(user=0.004, system=0.002)
        app.memory_info.return_value = Mock(rss=2**20)
        app.is_running.side_effect = [True] * len(levels) + [False]
        with (patch.object(sound, "find_app", side_effect=[None, app]),
              patch.object(sound, "ProcessMeter") as meter,
              patch.object(sound, "time") as clock, redirect_stderr(io.StringIO())):
            clock.time.return_value = 100
            clock.monotonic.return_value = 0

            def advance(_):
                clock.monotonic.return_value += step

            clock.sleep.side_effect = advance
            meter.return_value.read.side_effect = levels
            return sound.observe(None, 3, steady)

    def test_default_stops_at_first_peak(self):
        self.assertEqual(self.measure([None, 0, 1]), {
            "last_observed_silence_ms": 50, "process_to_first_observed_signal_ms": 100,
            "working_set_mib": 1, "process_cpu_ms": 6,
        })

    def test_short_peak_before_resume(self):
        for interruption in (0, None):
            result = self.measure([0, 1, 1, interruption, 1, 1, 1], 100)
            self.assertEqual(result["process_to_first_observed_signal_ms"], 50)
            self.assertEqual(result["last_observed_silence_ms"], 0)
            self.assertEqual(result["process_to_steady_signal_ms"], 200)

    def test_incomplete_or_sparse_readings(self):
        for step in (0.05, 0.25):
            result = self.measure([1, 1], 100, step)
            self.assertEqual(result["process_to_first_observed_signal_ms"], 0)
            self.assertIsNone(result["process_to_steady_signal_ms"])

    def test_closed_without_signal(self):
        with self.assertRaisesRegex(SystemExit, "closed"):
            self.measure([0, None], 100)


@unittest.skipUnless(sys.platform == "win32", "Windows only")
class SeekValidation(unittest.TestCase):
    def setUp(self):
        self.data = dict(same_track=True, seek_probe=True, seek_orders=10, play_orders=1,
                         expected_ms=120000, last_ms=119655)

    def test_expected_position_with_and_without_probe(self):
        for enabled in (True, False):
            row = dict(self.data, seek_probe=enabled)
            bench.verify_seeks(row)
            self.assertEqual(row["drift_ms"], -345)

    def test_phase_totals_keep_missing_sessions_separate(self):
        proc, meter = Mock(_handle=123), Mock()
        proc.poll.return_value = None
        meter.read.side_effect = [0, None, 0.5]
        stats = dict(cycles=0, cpu=0, faults=0, peak=1, available=2, remaining=3,
                     ws=0, private=0, commit=0)
        with (patch.object(bench, "U") as ui, patch.object(bench, "time"),
              patch.object(bench, "position", return_value=0), redirect_stdout(io.StringIO()),
              patch.object(bench, "system_ticks", side_effect=[(0, 0), (100, 200)]),
              patch.object(bench, "counters", side_effect=[dict(stats, t=t) for t in range(3)])):
            ui.IsHungAppWindow.return_value = False
            row = bench.sample(proc, 42, None, "playing", 2, 1, meter)
        self.assertEqual((row["samples"], row["signal"], row["missing_session"]), (3, 1, 1))

    def test_wrong_track_or_wrong_orders_are_not_timing_errors(self):
        for changes, message in [
            (dict(same_track=False, last_ms=79890), "Track changed"),
            (dict(same_track=None), "Cannot verify"),
            (dict(seek_orders=0, last_ms=90151), "Unexpected seek"),
            (dict(play_orders=2), "Unexpected seek"),
            (dict(seek_orders=None), "Unexpected seek"),
        ]:
            row = dict(self.data, **changes)
            with self.assertRaisesRegex(RuntimeError, message):
                bench.verify_seeks(row)
            self.assertNotIn("drift_ms", row)

    def test_valid_sequence_can_still_drift(self):
        self.data["last_ms"] += 4000
        with self.assertRaisesRegex(RuntimeError, "Seek drift"):
            bench.verify_seeks(self.data)
        self.assertEqual(self.data["drift_ms"], 3655)

    def test_post_seek_failure_keeps_initial_and_followup_readings(self):
        app = Mock(_handle=123)
        app.poll.return_value = None
        with (patch.object(bench, "U") as ui, patch.object(bench, "send"),
              patch.object(bench, "time"), patch.object(bench, "counters")):
            ui.IsHungAppWindow.return_value = False
            for first, message in [(0.0, "Silent sample"), (None, "Missing audio session")]:
                meter, row = Mock(), {}
                meter.read.side_effect = [first, 0.1, None, 0]
                with self.assertRaisesRegex(RuntimeError, message + " after seek 1"):
                    bench.jumps(app, 42, meter, row)
                self.assertEqual(row["seek_failure"], {
                    "step": 1, "signal": [None if first is None else False, True, None, False],
                })
            ui.IsHungAppWindow.return_value = True
            meter = Mock()
            with self.assertRaisesRegex(RuntimeError, "Window stopped responding after seek 1"):
                bench.jumps(app, 42, meter, {})
            app.poll.return_value = 1
            with self.assertRaisesRegex(RuntimeError, "Player exited after seek 1"):
                bench.jumps(app, 42, meter, {})
            meter.read.assert_not_called()

    def test_final_pause_needs_a_live_silent_session(self):
        app = Mock()
        app.poll.return_value = None
        meter = Mock()
        meter.read.side_effect = [0, None, 1, 0, 0, 0, 0]
        with (patch.object(bench, "U") as ui, patch.object(bench, "send") as send,
              patch.object(bench, "time") as clock):
            ui.IsHungAppWindow.return_value = False
            clock.perf_counter.side_effect = [0, .2, .3, .4, .5, .6, .69, .8]
            self.assertEqual(bench.pause_before_close(app, 42, meter), 800)
            send.assert_called_once_with(42, "toggle")
            clock.perf_counter.side_effect = [0, .2, .45, 4.1]
            meter.read.side_effect = [None, None, None]
            with self.assertRaisesRegex(RuntimeError, "final pause"):
                bench.pause_before_close(app, 42, meter)


if __name__ == "__main__":
    unittest.main()
