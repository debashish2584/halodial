#!/usr/bin/env python3
"""
HaloDial Cross-Platform Now-Playing + Master Volume Bridge
==========================================================
Works identically on Windows, macOS, and Linux.

Auto-detects the HaloDial CDC serial port (USB VID:PID 303A:4007, legacy 303A:4005) and sends
1-line JSON updates whenever the active track, play state, or volume changes:
  {"title":"...","artist":"...","playing":true,"vol":64,"muted":false}

Dependencies:
  pip install pyserial
  Optional (Windows exact volume): pip install pycaw comtypes
  Optional (Linux):   playerctl + pactl (or wpctl)
  Optional (macOS):   brew install nowplaying-cli
"""

from __future__ import annotations

import json
import platform
import shutil
import subprocess
import sys
import time
from typing import Any

import serial
import serial.tools.list_ports

HALODIAL_VID = 0x303A
HALODIAL_PIDS = {0x4007, 0x4005}  # 4007 = CDC+HID+MSC, 4005 = legacy CDC+HID
HALODIAL_SERIAL = "HD0001"
POLL_INTERVAL_S = 1.0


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


# ---------------- Windows (GSMTC + optional pycaw) ----------------
_WIN_MEDIA_PS = r"""
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager, Windows.Media.Control, ContentType=WindowsRuntime]
$asTask = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
})[0]
function Await($op, $t) { $task = $asTask.MakeGenericMethod($t).Invoke($null, @($op)); $task.Wait(1500) | Out-Null; $task.Result }
$mgr = Await ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager]::RequestAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager])
$sess = $mgr.GetCurrentSession()
if (-not $sess) { '{}' ; exit }
$props = Await ($sess.TryGetMediaPropertiesAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties])
$info = $sess.GetPlaybackInfo()
@{
  title   = [string]$props.Title
  artist  = [string]$props.Artist
  playing = ($info.PlaybackStatus.ToString() -eq 'Playing')
} | ConvertTo-Json -Compress
"""


def get_media_windows() -> dict[str, Any]:
    out = _run(["powershell", "-NoProfile", "-Command", _WIN_MEDIA_PS], timeout=3.5)
    data: dict[str, Any] = {}
    if out:
        try:
            data = json.loads(out)
        except json.JSONDecodeError:
            data = {}
    try:
        from ctypes import POINTER, cast
        from comtypes import CLSCTX_ALL
        from pycaw.pycaw import AudioUtilities, IAudioEndpointVolume

        dev = AudioUtilities.GetSpeakers()
        try:
            vol = dev.EndpointVolume
        except AttributeError:
            iface = dev.Activate(IAudioEndpointVolume._iid_, CLSCTX_ALL, None)
            vol = cast(iface, POINTER(IAudioEndpointVolume))
        data["vol"] = int(round(vol.GetMasterVolumeLevelScalar() * 100))
        data["muted"] = bool(vol.GetMute())
    except Exception:
        pass
    return data


# ---------------- macOS (nowplaying-cli / osascript) ----------------
def get_media_macos() -> dict[str, Any]:
    data: dict[str, Any] = {}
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


# ---------------- Linux (playerctl + pactl/wpctl) ----------------
def get_media_linux() -> dict[str, Any]:
    data: dict[str, Any] = {}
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


def poll_media() -> dict[str, Any]:
    sysname = platform.system()
    if sysname == "Windows":
        return get_media_windows()
    if sysname == "Darwin":
        return get_media_macos()
    return get_media_linux()


def main() -> None:
    print(f"HaloDial Media Bridge starting on {platform.system()}...")
    last_payload = ""
    ser: serial.Serial | None = None

    while True:
        try:
            if ser is None or not ser.is_open:
                port = sys.argv[1] if len(sys.argv) > 1 else find_halodial_port()
                if not port:
                    time.sleep(2.0)
                    continue
                ser = serial.Serial(port, 115200, timeout=1)
                print(f"Connected to HaloDial on {port}")
                last_payload = ""

            data = poll_media()
            if data:
                payload = json.dumps(data, separators=(",", ":"))
                if payload != last_payload:
                    ser.write((payload + "\n").encode("utf-8"))
                    print(f"-> {payload}")
                    last_payload = payload

            time.sleep(POLL_INTERVAL_S)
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


if __name__ == "__main__":
    main()
