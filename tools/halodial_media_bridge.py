#!/usr/bin/env python3
"""
HaloDial Cross-Platform Now-Playing + Master Volume Bridge
==========================================================
Works identically on Windows, macOS, and Linux.

Auto-detects the HaloDial CDC serial port (USB VID:PID 303A:4007, legacy
303A:4005, or serial HD0001) and pushes 1-line JSON updates immediately
whenever master volume, mute state, or active track changes:
  {"title":"...","artist":"...","playing":true,"vol":64,"muted":false}

On Windows:
  - Volume & mute use native Core Audio push callbacks
    (IAudioEndpointVolumeCallback + IMMNotificationClient) for <5 ms sync
    and ~0% idle CPU, automatically following headphone/speaker switches.
  - Now Playing runs in a single persistent hidden PowerShell WinRT worker
    (zero repeated process spawning, zero console window flashes).

Dependencies:
  pip install pyserial
  Optional (Windows exact volume): pip install pycaw comtypes
  Optional (Linux):   playerctl + pactl (or wpctl)
  Optional (macOS):   brew install nowplaying-cli
"""

from __future__ import annotations

import atexit
import json
import os
import platform
import shutil
import subprocess
import sys
import threading
import time
from typing import Any

# Use Multi-Threaded Apartment (MTA) COM before importing comtypes/pycaw
# so Core Audio callback threads can invoke Python cleanly.
if platform.system() == "Windows":
    sys.coinit_flags = 0  # type: ignore[attr-defined]

import serial
import serial.tools.list_ports

HALODIAL_VID = 0x303A
HALODIAL_PIDS = {0x4007, 0x4005}  # 4007 = CDC+HID+MSC, 4005 = legacy CDC+HID
HALODIAL_SERIAL = "HD0001"
POLL_INTERVAL_S = 1.0

_SINGLETON_HANDLE: Any = None


def acquire_single_instance_lock() -> bool:
    """Ensure only one HaloDial Media Bridge instance runs per user session."""
    global _SINGLETON_HANDLE
    if platform.system() == "Windows":
        try:
            import ctypes

            kernel32 = ctypes.windll.kernel32
            handle = kernel32.CreateMutexW(
                None, False, "Local\\HaloDialMediaBridgeMutex"
            )
            err = kernel32.GetLastError()
            if not handle or err == 183:  # ERROR_ALREADY_EXISTS
                if handle:
                    kernel32.CloseHandle(handle)
                return False
            _SINGLETON_HANDLE = handle
            return True
        except Exception:
            return True
    else:
        try:
            import fcntl

            lock_path = os.path.join("/tmp", "halodial_media_bridge.lock")
            f = open(lock_path, "w")
            fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            f.write(str(os.getpid()))
            f.flush()
            _SINGLETON_HANDLE = f
            return True
        except OSError:
            return False
        except Exception:
            return True


def find_halodial_port() -> str | None:
    for p in serial.tools.list_ports.comports():
        if p.vid == HALODIAL_VID and (
            p.pid in HALODIAL_PIDS or p.serial_number == HALODIAL_SERIAL
        ):
            return p.device
        for field in (p.product, p.manufacturer, p.description):
            if field and "halodial" in field.lower():
                return p.device
    return None


def _run(cmd: list[str], timeout: float = 2.0) -> str:
    try:
        kwargs: dict[str, Any] = {
            "capture_output": True,
            "text": True,
            "timeout": timeout,
        }
        if platform.system() == "Windows":
            kwargs["creationflags"] = subprocess.CREATE_NO_WINDOW
        r = subprocess.run(cmd, **kwargs)
        return r.stdout.strip() if r.returncode == 0 else ""
    except Exception:
        return ""


class SharedMediaState:
    """Thread-safe merged media + volume snapshot with event-driven wakeup."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self.changed = threading.Event()
        self._state: dict[str, Any] = {
            "title": "",
            "artist": "",
            "playing": False,
        }

    def update(self, **fields: Any) -> None:
        modified = False
        with self._lock:
            for k, v in fields.items():
                if self._state.get(k) != v:
                    self._state[k] = v
                    modified = True
        if modified:
            self.changed.set()

    def snapshot(self) -> dict[str, Any]:
        with self._lock:
            return dict(self._state)


# ---------------- Windows: Persistent GSMTC worker ----------------
_WIN_MEDIA_LOOP_PS = r"""
$ErrorActionPreference = 'SilentlyContinue'
$parentPid = __PARENT_PID__
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager, Windows.Media.Control, ContentType=WindowsRuntime]
$asTask = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
})[0]
function Await($op, $t) {
    if (-not $op) { return $null }
    $task = $asTask.MakeGenericMethod($t).Invoke($null, @($op))
    if ($task.Wait(1500)) { return $task.Result }
    return $null
}
$mgr = Await ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager]::RequestAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager])
$last = ''
while ($true) {
    if ($parentPid -gt 0 -and -not (Get-Process -Id $parentPid -ErrorAction SilentlyContinue)) { break }
    $obj = @{ title = ''; artist = ''; playing = $false }
    if ($mgr) {
        $sess = $mgr.GetCurrentSession()
        if ($sess) {
            $props = Await ($sess.TryGetMediaPropertiesAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties])
            $info = $sess.GetPlaybackInfo()
            if ($props) {
                $obj.title = [string]$props.Title
                $obj.artist = [string]$props.Artist
            }
            if ($info) {
                $obj.playing = ($info.PlaybackStatus.ToString() -eq 'Playing')
            }
        }
    }
    $line = $obj | ConvertTo-Json -Compress
    if ($line -ne $last) {
        [Console]::Out.WriteLine($line)
        [Console]::Out.Flush()
        $last = $line
    }
    Start-Sleep -Milliseconds 1000
}
"""


class WindowsMediaWorker(threading.Thread):
    """Single long-lived hidden PowerShell process watching Windows GSMTC."""

    def __init__(self, state: SharedMediaState, stop_ev: threading.Event) -> None:
        super().__init__(name="win-media-worker", daemon=True)
        self._state = state
        self._stop_ev = stop_ev
        self._proc: subprocess.Popen[str] | None = None
        atexit.register(self.stop)

    def stop(self) -> None:
        proc = self._proc
        if proc and proc.poll() is None:
            try:
                proc.terminate()
            except Exception:
                pass

    def run(self) -> None:
        while not self._stop_ev.is_set():
            try:
                script = _WIN_MEDIA_LOOP_PS.replace("__PARENT_PID__", str(os.getpid()))
                self._proc = subprocess.Popen(
                    ["powershell", "-NoProfile", "-NonInteractive", "-Command", script],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.DEVNULL,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                    creationflags=subprocess.CREATE_NO_WINDOW,
                )
                assert self._proc.stdout is not None
                for raw in self._proc.stdout:
                    if self._stop_ev.is_set():
                        break
                    line = raw.strip()
                    if not line:
                        continue
                    try:
                        d = json.loads(line)
                    except json.JSONDecodeError:
                        continue
                    self._state.update(
                        title=str(d.get("title", "")),
                        artist=str(d.get("artist", "")),
                        playing=bool(d.get("playing", False)),
                    )
            except Exception:
                pass
            finally:
                self.stop()
                self._proc = None
            if not self._stop_ev.is_set():
                self._stop_ev.wait(2.0)


# ---------------- Windows: Event-driven Core Audio monitor ----------------
class WindowsAudioMonitor(threading.Thread):
    """
    Event-driven master volume & mute monitor using Windows Core Audio
    IAudioEndpointVolumeCallback + IMMNotificationClient (<5 ms push latency,
    ~0% idle CPU, automatically rebinds when default audio output changes).
    """

    def __init__(self, state: SharedMediaState, stop_ev: threading.Event) -> None:
        super().__init__(name="win-audio-monitor", daemon=True)
        self._state = state
        self._stop_ev = stop_ev
        self._rebind_ev = threading.Event()

    def _run_fallback_poller(self) -> None:
        from ctypes import POINTER, cast
        import comtypes
        from comtypes import CLSCTX_ALL
        from pycaw.pycaw import AudioUtilities, IAudioEndpointVolume

        comtypes.CoInitializeEx(comtypes.COINIT_MULTITHREADED)
        try:
            while not self._stop_ev.is_set():
                try:
                    dev = AudioUtilities.GetSpeakers()
                    try:
                        vol = dev.EndpointVolume
                    except AttributeError:
                        iface = dev.Activate(IAudioEndpointVolume._iid_, CLSCTX_ALL, None)
                        vol = cast(iface, POINTER(IAudioEndpointVolume))
                    self._state.update(
                        vol=int(round(vol.GetMasterVolumeLevelScalar() * 100)),
                        muted=bool(vol.GetMute()),
                    )
                except Exception:
                    pass
                self._stop_ev.wait(0.15)
        finally:
            comtypes.CoUninitialize()

    def run(self) -> None:
        try:
            import comtypes
            from pycaw.callbacks import AudioEndpointVolumeCallback, MMNotificationClient
            from pycaw.pycaw import AudioUtilities
        except Exception:
            try:
                self._run_fallback_poller()
            except Exception:
                pass
            return

        state = self._state
        rebind_ev = self._rebind_ev

        class _VolCallback(AudioEndpointVolumeCallback):
            def on_notify(
                self, new_volume, new_mute, event_context, channels, channel_volumes
            ):
                state.update(
                    vol=max(0, min(100, int(round(float(new_volume) * 100)))),
                    muted=bool(new_mute),
                )

        class _DevCallback(MMNotificationClient):
            def on_default_device_changed(
                self, flow, flow_id, role, role_id, default_device_id
            ):
                if flow == "eRender" and role in ("eConsole", "eMultimedia"):
                    rebind_ev.set()

        comtypes.CoInitializeEx(comtypes.COINIT_MULTITHREADED)
        enumerator = None
        dev_cb = None
        vol_iface = None
        vol_cb = None

        def _unbind_vol() -> None:
            nonlocal vol_iface, vol_cb
            if vol_iface is not None and vol_cb is not None:
                try:
                    vol_iface.UnregisterControlChangeNotify(vol_cb)
                except Exception:
                    pass
            vol_iface = None
            vol_cb = None

        def _bind_vol() -> bool:
            nonlocal vol_iface, vol_cb
            _unbind_vol()
            try:
                dev = AudioUtilities.GetSpeakers()
                if dev is None:
                    return False
                vol = dev.EndpointVolume
                cb = _VolCallback()
                vol.RegisterControlChangeNotify(cb)
                vol_iface = vol
                vol_cb = cb
                state.update(
                    vol=max(0, min(100, int(round(vol.GetMasterVolumeLevelScalar() * 100)))),
                    muted=bool(vol.GetMute()),
                )
                return True
            except Exception:
                return False

        try:
            try:
                enumerator = AudioUtilities.GetDeviceEnumerator()
                dev_cb = _DevCallback()
                enumerator.RegisterEndpointNotificationCallback(dev_cb)
            except Exception:
                enumerator = None
                dev_cb = None

            bound = _bind_vol()
            while not self._stop_ev.is_set():
                if not bound:
                    self._stop_ev.wait(2.0)
                    bound = _bind_vol()
                    continue
                if rebind_ev.wait(timeout=1.0):
                    rebind_ev.clear()
                    # Brief settle so Windows finishes switching default endpoint
                    self._stop_ev.wait(0.15)
                    bound = _bind_vol()
        finally:
            _unbind_vol()
            if enumerator is not None and dev_cb is not None:
                try:
                    enumerator.UnregisterEndpointNotificationCallback(dev_cb)
                except Exception:
                    pass
            comtypes.CoUninitialize()


# ---------------- macOS / Linux pollers ----------------
def get_media_macos() -> dict[str, Any]:
    data: dict[str, Any] = {"title": "", "artist": "", "playing": False}
    if shutil.which("nowplaying-cli"):
        title = _run(["nowplaying-cli", "get", "title"])
        artist = _run(["nowplaying-cli", "get", "artist"])
        rate = _run(["nowplaying-cli", "get", "playbackRate"])
        if title and title != "null":
            data["title"] = title
            data["artist"] = "" if artist == "null" else artist
            data["playing"] = rate not in ("", "0", "null")
    vol_out = _run(["osascript", "-e", "output volume of (get volume settings)"])
    mute_out = _run(["osascript", "-e", "output muted of (get volume settings)"])
    if vol_out.isdigit():
        data["vol"] = int(vol_out)
    if mute_out in ("true", "false"):
        data["muted"] = mute_out == "true"
    return data


def get_media_linux() -> dict[str, Any]:
    data: dict[str, Any] = {"title": "", "artist": "", "playing": False}
    if shutil.which("playerctl"):
        title = _run(["playerctl", "metadata", "title"])
        artist = _run(["playerctl", "metadata", "artist"])
        status = _run(["playerctl", "status"])
        if title:
            data["title"] = title
            data["artist"] = artist
            data["playing"] = status.lower() == "playing"
    if shutil.which("pactl"):
        v = _run(["pactl", "get-sink-volume", "@DEFAULT_SINK@"])
        m = _run(["pactl", "get-sink-mute", "@DEFAULT_SINK@"])
        for tok in v.split():
            if tok.endswith("%") and tok[:-1].isdigit():
                data["vol"] = int(tok[:-1])
                break
        if "yes" in m.lower():
            data["muted"] = True
        elif "no" in m.lower():
            data["muted"] = False
    return data


class PosixPollWorker(threading.Thread):
    def __init__(self, state: SharedMediaState, stop_ev: threading.Event) -> None:
        super().__init__(name="posix-media-worker", daemon=True)
        self._state = state
        self._stop_ev = stop_ev

    def run(self) -> None:
        is_mac = platform.system() == "Darwin"
        while not self._stop_ev.is_set():
            data = get_media_macos() if is_mac else get_media_linux()
            self._state.update(**data)
            self._stop_ev.wait(POLL_INTERVAL_S)


def main() -> None:
    if not acquire_single_instance_lock():
        print("HaloDial Media Bridge is already running — exiting duplicate instance.")
        return

    print(f"HaloDial Media Bridge starting on {platform.system()}...")
    state = SharedMediaState()
    stop_ev = threading.Event()

    if platform.system() == "Windows":
        WindowsAudioMonitor(state, stop_ev).start()
        WindowsMediaWorker(state, stop_ev).start()
    else:
        PosixPollWorker(state, stop_ev).start()

    last_payload = ""
    ser: serial.Serial | None = None

    try:
        while True:
            try:
                if ser is None or not ser.is_open:
                    port = sys.argv[1] if len(sys.argv) > 1 else find_halodial_port()
                    if not port:
                        time.sleep(2.0)
                        continue
                    ser = serial.Serial(port, 115200, timeout=1, write_timeout=1)
                    print(f"Connected to HaloDial on {port}")
                    last_payload = ""
                    state.changed.set()

                # Wake instantly on Core Audio / media push events; check port health periodically
                state.changed.wait(timeout=1.0)
                state.changed.clear()

                data = state.snapshot()
                payload = json.dumps(data, separators=(",", ":"))
                if payload != last_payload:
                    ser.write((payload + "\n").encode("utf-8"))
                    ser.flush()
                    print(f"-> {payload}")
                    last_payload = payload
            except KeyboardInterrupt:
                break
            except Exception as e:
                print(f"Disconnected ({e}), retrying...")
                if ser:
                    try:
                        ser.close()
                    except Exception:
                        pass
                    ser = None
                time.sleep(2.0)
    finally:
        stop_ev.set()
        if ser:
            try:
                ser.close()
            except Exception:
                pass


if __name__ == "__main__":
    main()
