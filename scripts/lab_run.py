"""Drive the stock OBS controls and a local RTMP receiver in the isolated QA installation."""
import argparse
import base64
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import time
import uuid

from pywinauto import Desktop
import websocket
import win32con
import win32gui


def wait_for(function, timeout=20):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        result = function()
        if result:
            return result
        time.sleep(0.25)
    raise RuntimeError(f"Timed out after {timeout}s")


class OBS:
    def __init__(self, root):
        self.root = root
        self.ws = None
        binary = root / "bin" / "64bit" / "obs64.exe"
        self.process = subprocess.Popen(
            [str(binary), "--portable", "--multi", "--disable-shutdown-check",
             "--disable-missing-files-check", "--verbose",
             "--profile", "SceneRoute MKV", "--collection", "SceneRoute QA"], cwd=binary.parent
        )
        self.window = wait_for(lambda: next((w for w in Desktop(backend="uia").windows()
                                           if w.process_id() == self.process.pid
                                           and w.window_text().startswith("OBS 33.0.3")), None))
        print(self.window.window_text(), flush=True)
        controls = {b.element_info.automation_id.rsplit(".", 1)[-1]: b
                    for b in self.window.descendants(control_type="Button") if b.element_info.automation_id}
        self.stream = controls["streamButton"]
        self.record = controls["recordButton"]

    def call(self, request, **data):
        if not self.ws:
            path = self.root / "config" / "obs-studio" / "plugin_config" / "obs-websocket" / "config.json"
            config = json.loads(path.read_text(encoding="utf-8"))
            self.ws = websocket.create_connection(f"ws://127.0.0.1:{config['server_port']}", timeout=8)
            hello = json.loads(self.ws.recv())["d"]
            identify = {"rpcVersion": 1}
            if "authentication" in hello:
                auth = hello["authentication"]
                secret = base64.b64encode(sha256((config["server_password"] + auth["salt"]).encode()).digest())
                identify["authentication"] = base64.b64encode(sha256(secret + auth["challenge"].encode()).digest()).decode()
            self.ws.send(json.dumps({"op": 1, "d": identify}))
            assert json.loads(self.ws.recv())["op"] == 2
        request_id = str(uuid.uuid4())
        self.ws.send(json.dumps({"op": 6, "d": {"requestType": request, "requestId": request_id,
                                               "requestData": data}}))
        while True:
            response = json.loads(self.ws.recv())
            if response["op"] == 7 and response["d"]["requestId"] == request_id:
                assert response["d"]["requestStatus"]["result"], response["d"]["requestStatus"]
                return response["d"].get("responseData")

    def expect(self, button, expected):
        try:
            wait_for(lambda: button.window_text() == expected, 12)
        except RuntimeError as exc:
            dialogs = [w.window_text() for w in self.window.descendants(control_type="Window")]
            raise RuntimeError(f"Expected {expected!r}, got {button.window_text()!r}. Dialogs: {dialogs}") from exc
        print(expected, flush=True)

    def close(self):
        if self.ws:
            self.ws.close()
            self.ws = None
        win32gui.PostMessage(self.window.handle, win32con.WM_CLOSE, 0, 0)
        assert self.process.wait(timeout=25) == 0

    def choose_profile(self, name):
        self.call("SetCurrentProfile", profileName=name)
        wait_for(lambda: f"Profile: {name} - " in self.window.window_text())
        print(self.window.window_text(), flush=True)


def receiver(output):
    with output.with_suffix(".log").open("wb") as log:
        process = subprocess.Popen(["ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning",
                                    "-listen", "1", "-i", "rtmp://127.0.0.1:19349/live/fixture",
                                    "-c", "copy", str(output)], stderr=log)
    time.sleep(0.8)
    return process


def one_file(directory, before, extension):
    files = set(directory.glob(f"*{extension}")) - before
    assert len(files) == 1, files
    path = files.pop()
    assert path.stat().st_size > 0
    print(path, flush=True)


def run(root, results):
    if not (root / "portable_mode.txt").is_file() or not (root / "fixtures" / "game.mp4").is_file():
        raise ValueError("Use the isolated portable fixture from lab_fixture.py.")
    results.mkdir(parents=True, exist_ok=True)
    obs = OBS(root)
    mkv = root / "captures" / "SceneRoute MKV"
    hybrid = root / "captures" / "SceneRoute Hybrid"
    try:
        for stream_first in (True, False):
            before = set(mkv.glob("*.mkv"))
            first, second = (obs.stream, obs.record) if stream_first else (obs.record, obs.stream)
            first_name, second_name = ("Streaming", "Recording") if stream_first else ("Recording", "Streaming")
            sink = receiver(results / ("stream-first.flv" if stream_first else "record-first.flv"))
            try:
                first.invoke()
                obs.expect(first, f"Stop {first_name}")
                second.invoke()
                obs.expect(second, f"Stop {second_name}")
                time.sleep(5)
                second.invoke()
                obs.expect(second, f"Start {second_name}")
                obs.expect(first, f"Stop {first_name}")
                time.sleep(2)
                first.invoke()
                obs.expect(first, f"Start {first_name}")
                sink.wait(timeout=15)
                one_file(mkv, before, ".mkv")
            finally:
                if sink.poll() is None:
                    sink.terminate()
                    sink.wait(timeout=10)

        obs.choose_profile("SceneRoute Hybrid")
        before = set(hybrid.glob("*.mp4"))
        obs.record.invoke()
        obs.expect(obs.record, "Stop Recording")
        time.sleep(5)
        obs.record.invoke()
        obs.expect(obs.record, "Start Recording")
        one_file(hybrid, before, ".mp4")

        before = set(hybrid.glob("*.mp4"))
        obs.record.invoke()
        obs.expect(obs.record, "Stop Recording")
        time.sleep(4)
        obs.choose_profile("SceneRoute MKV")
        obs.expect(obs.record, "Start Recording")
        one_file(hybrid, before, ".mp4")

        before = set(mkv.glob("*.mkv"))
        obs.record.invoke()
        obs.expect(obs.record, "Stop Recording")
        time.sleep(5)
        obs.close()
        one_file(mkv, before, ".mkv")
        print("OBS exited with status 0 while recording", flush=True)
    finally:
        if obs.process.poll() is None:
            print(f"Portable OBS still running with PID {obs.process.pid}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("obs", type=Path)
    parser.add_argument("results", type=Path)
    args = parser.parse_args()
    run(args.obs.resolve(), args.results.resolve())
