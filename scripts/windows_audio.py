"""Read just one process's peak levels on active Windows playback devices."""

import time

from comtypes import CLSCTX_ALL, COMError
from pycaw.constants import DEVICE_STATE, EDataFlow, ERole
from pycaw.pycaw import (AudioUtilities, IAudioMeterInformation,
                         IAudioSessionControl2, IAudioSessionManager2)


def outputs():
    devices = AudioUtilities.GetDeviceEnumerator()
    render = EDataFlow.eRender.value
    default = None
    try:
        speaker = devices.GetDefaultAudioEndpoint(render, ERole.eMultimedia.value)
        default = speaker.GetId()
    except COMError:
        pass  # The default can disappear while another endpoint is active.
    else:
        yield speaker

    # Windows can route the player and this Python process differently.
    # Use IMMDevice directly to avoid loading every device's property store.
    active = devices.EnumAudioEndpoints(render, DEVICE_STATE.ACTIVE.value)
    for i in range(active.GetCount()):
        try:
            speaker = active.Item(i)
            if speaker.GetId() != default:
                yield speaker
        except COMError:
            continue


def session_signal(pid):
    """Return a live meter and peak, distinguishing silence from no session."""
    silent = None
    for device in outputs():
        try:
            manager = device.Activate(IAudioSessionManager2._iid_, CLSCTX_ALL, None)
            sessions = manager.QueryInterface(IAudioSessionManager2).GetSessionEnumerator()
            count = sessions.GetCount()
        except COMError:
            continue
        for i in range(count):
            try:
                session = sessions.GetSession(i).QueryInterface(IAudioSessionControl2)
                if session.GetProcessId() != pid:
                    continue
                meter = session.QueryInterface(IAudioMeterInformation)
                peak = meter.GetPeakValue()
            except COMError:
                continue  # A session can end between enumeration and the read.
            if peak > 0:
                return meter, peak
            silent = meter  # Another output for the same process may have audio.
    return silent, 0.0 if silent is not None else None


class ProcessMeter:
    """Keep ordinary reads cheap and rediscover the route after a silent sample."""

    def __init__(self, pid):
        self.pid = pid
        self.meter = None
        self.scan_at = 0

    def read(self):
        if self.meter is not None:
            try:
                peak = self.meter.GetPeakValue()
            except COMError:
                self.scan_at = 0
            else:
                if peak > 0:
                    self.scan_at = 0
                elif time.monotonic() >= self.scan_at:
                    # Preserve the zero in the results. Recheck the route next time.
                    self.meter = None
                return peak
        if time.monotonic() < self.scan_at:
            return None
        self.meter, peak = session_signal(self.pid)
        if not peak:
            self.scan_at = time.monotonic() + (0.25 if self.meter is not None else 0.06)
        return peak
