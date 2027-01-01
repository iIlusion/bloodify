"""Run on Windows with python scripts/test_windows_audio.py."""

import sys
import unittest
from unittest.mock import Mock, patch

if sys.platform == "win32":
    import windows_audio as audio


def session(pid, peak):
    control = Mock()
    control.QueryInterface.return_value = control
    control.GetProcessId.return_value = pid
    control.GetPeakValue.return_value = peak
    return control


def output(name, *sessions):
    device = Mock()
    device.GetId.return_value = name
    manager = device.Activate.return_value.QueryInterface.return_value
    items = manager.GetSessionEnumerator.return_value
    items.GetCount.return_value = len(sessions)
    items.GetSession.side_effect = sessions
    return device


@unittest.skipUnless(sys.platform == "win32", "WASAPI requires Windows")
class OutputTest(unittest.TestCase):
    def setUp(self):
        factory = patch.object(audio.AudioUtilities, "GetDeviceEnumerator")
        self.addCleanup(factory.stop)
        self.devices = factory.start().return_value

    def route(self, primary, *others):
        self.devices.GetDefaultAudioEndpoint.return_value = primary
        outputs = self.devices.EnumAudioEndpoints.return_value
        outputs.GetCount.return_value = 1 + len(others)
        outputs.Item.side_effect = (primary, *others)

    def test_default_needs_no_scan(self):
        playing = session(7, 0.25)
        self.route(output("default", playing))
        self.assertEqual(audio.session_signal(7), (playing, 0.25))
        self.devices.EnumAudioEndpoints.assert_not_called()

    def test_app_specific_output(self):
        unrelated, quiet, playing = session(9, 1), session(7, 0), session(7, 0.5)
        primary = output("default", unrelated, quiet)
        self.route(primary, output("other", playing))
        self.assertEqual(audio.session_signal(7), (playing, 0.5))
        unrelated.GetPeakValue.assert_not_called()
        primary.Activate.assert_called_once()
        self.devices.EnumAudioEndpoints.assert_called_once_with(
            audio.EDataFlow.eRender.value, audio.DEVICE_STATE.ACTIVE.value)

    def test_follows_output_change_without_hiding_silence(self):
        primary = session(7, 0.25)
        self.route(output("default", primary))
        probe = audio.ProcessMeter(7)
        self.assertEqual(probe.read(), 0.25)
        primary.GetPeakValue.return_value = 0
        self.route(output("default", primary), output("other", session(7, 0.5)))
        self.assertEqual(probe.read(), 0)
        self.assertEqual(probe.read(), 0.5)

    def test_lost_meter_is_replaced(self):
        primary = session(7, 0.25)
        self.route(output("default", primary))
        probe = audio.ProcessMeter(7)
        self.assertEqual(probe.read(), 0.25)
        primary.GetPeakValue.side_effect = audio.COMError(-2147467259, "Gone", None)
        self.route(output("other", session(7, 0.75)))
        self.assertEqual(probe.read(), 0.75)

    def test_silent_session(self):
        quiet = session(7, 0)
        self.route(output("default"), output("other", quiet))
        self.assertEqual(audio.session_signal(7), (quiet, 0.0))

    def test_no_session(self):
        self.route(output("default", session(9, 1)))
        self.assertEqual(audio.session_signal(7), (None, None))

    def test_output_and_session_can_disappear(self):
        vanished = audio.COMError(-2147467259, "Unavailable", None)
        gone = output("gone")
        gone.Activate.side_effect = vanished
        playing = session(7, 0.5)
        self.route(gone, output("other", vanished, playing))
        self.devices.GetDefaultAudioEndpoint.side_effect = vanished
        self.assertEqual(audio.session_signal(7), (playing, 0.5))


if __name__ == "__main__":
    unittest.main()
