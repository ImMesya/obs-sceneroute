"""Populate a freshly initialized OBS 33.0.3 portable test installation."""
import argparse
import configparser
import json
from pathlib import Path
import subprocess
import uuid


def ffmpeg(*args):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *map(str, args)], check=True)


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2), encoding="utf-8")


def input_source(name, kind, settings):
    return {
        "prev_ver": 553648131, "name": name, "uuid": str(uuid.uuid4()),
        "id": kind, "versioned_id": kind, "settings": settings,
        "mixers": 255, "sync": 0, "flags": 0, "volume": 1.0, "balance": 0.5,
        "enabled": True, "muted": False, "monitoring_enabled": False,
    }


def items(*placements):
    return [
        {"name": source["name"], "source_uuid": source["uuid"], "visible": True,
         "id": index, "pos": {"x": x, "y": y}, "scale": {"x": 1, "y": 1},
         "align": 5, "bounds_type": 0, "rot": 0}
        for index, (source, x, y) in enumerate(placements, 1)
    ]


def media(path):
    return {"is_local_file": True, "local_file": path.as_posix(), "looping": True,
            "restart_on_activate": False, "close_when_inactive": False, "hw_decode": False}


def fixture(obs):
    obs = obs.resolve()
    if not (obs / "portable_mode.txt").is_file():
        raise ValueError("This fixture requires an isolated directory with portable_mode.txt.")
    config = obs / "config" / "obs-studio"
    base = config / "basic"
    original_profile = base / "profiles" / "Untitled" / "basic.ini"
    original_scene = base / "scenes" / "Untitled.json"
    if not (original_profile.is_file() and original_scene.is_file()):
        raise ValueError("Start and close a clean portable OBS once before creating the fixture.")
    assets = obs / "fixtures"
    assets.mkdir(exist_ok=True)
    game_file = assets / "game.mp4"
    if not game_file.exists():
        ffmpeg("-f", "lavfi", "-i", "testsrc2=s=640x360:r=30",
               "-f", "lavfi", "-i", "sine=f=440:r=48000", "-t", "8",
               "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", game_file)
    for name, hz in (("mic", 880), ("donation", 1320)):
        path = assets / f"{name}.wav"
        if not path.exists():
            ffmpeg("-f", "lavfi", "-i", f"sine=f={hz}:r=48000", "-t", "8", path)

    data = json.loads(original_scene.read_text(encoding="utf-8"))
    for name in list(data):
        if name.startswith(("DesktopAudioDevice", "AuxAudioDevice")):
            del data[name]
    main = data["sources"][0]
    main["name"] = "Program"
    game = input_source("SceneRoute Game", "ffmpeg_source", media(game_file))
    mic = input_source("Mic 880 Hz", "ffmpeg_source", media(assets / "mic.wav"))
    donate = input_source("Donation 1320 Hz", "ffmpeg_source", media(assets / "donation.wav"))
    overlay = input_source("Donatik test rectangle", "color_source_v3",
                           {"width": 86, "height": 64, "color": 4294902015})
    qr = input_source("QR test rectangle", "color_source_v3",
                      {"width": 64, "height": 64, "color": 4294967295})
    record_mark = input_source("Recording-only test rectangle", "color_source_v3",
                               {"width": 64, "height": 48, "color": 4278223103})
    stream = input_source("Stream", "scene", {"id_counter": 5, "custom_size": False,
                           "items": items((game, 0, 0), (overlay, 476, 12), (qr, 572, 12),
                                          (donate, 0, 0), (record_mark, 16, 12))})
    stream["canvas_uuid"] = main["canvas_uuid"]
    main["settings"].update(id_counter=2, items=items((mic, 0, 0), (stream, 0, 0)))
    data.update(name="SceneRoute QA", sources=[game, mic, donate, overlay, qr, record_mark, stream, main],
                scene_order=[{"name": "Program"}, {"name": "Stream"}],
                current_scene="Program", current_program_scene="Program")
    data["modules"]["SceneRoute"] = {"version": 1, "routes": [
        {"uuid": game["uuid"], "record_video": True, "recording_tracks": 1, "stream_audio": True},
        {"uuid": mic["uuid"], "recording_tracks": 2, "stream_audio": True},
        {"uuid": donate["uuid"], "recording_tracks": 0, "stream_audio": True, "monitor": True},
        {"uuid": record_mark["uuid"], "record_video": True, "stream_video": False},
    ]}
    write_json(base / "scenes" / "SceneRoute QA.json", data)

    for name, format_id, encoder, cqp in (
            ("SceneRoute MKV", "mkv", "obs_nvenc_h264_tex", 20),
            ("SceneRoute Hybrid", "hybrid_mp4", "obs_nvenc_hevc_tex", 26)):
        folder = base / "profiles" / name
        folder.mkdir(exist_ok=True)
        dest = obs / "captures" / name
        dest.mkdir(parents=True, exist_ok=True)
        profile = configparser.ConfigParser(interpolation=None)
        profile.optionxform = str
        profile.read(original_profile, encoding="utf-8-sig")
        profile["General"]["Name"] = name
        profile["Output"]["Mode"] = "Advanced"
        profile["Output"]["FilenameFormatting"] = "SceneRoute %CCYY-%MM-%DD %hh-%mm-%ss"
        profile["AdvOut"].update(RecFormat2=format_id, RecEncoder=encoder, RecFilePath=dest.as_posix(),
                                  RecTracks="3", RecAudioEncoder="ffmpeg_aac", AudioEncoder="ffmpeg_aac")
        profile["Video"].update(BaseCX="640", BaseCY="360", OutputCX="640", OutputCY="360")
        with (folder / "basic.ini").open("w", encoding="utf-8") as handle:
            profile.write(handle, space_around_delimiters=False)
        write_json(folder / "recordEncoder.json", {"rate_control": "CQP", "cqp": cqp, "preset": "p5"})
        write_json(folder / "streamEncoder.json", {"bitrate": 1600, "rate_control": "CBR", "preset": "veryfast"})
        write_json(folder / "service.json", {"type": "rtmp_custom", "settings": {
            "server": "rtmp://127.0.0.1:19349/live", "key": "fixture", "use_auth": False}})
    # Preserve the portable instance's randomly generated WebSocket credentials.
    ws_path = config / "plugin_config" / "obs-websocket" / "config.json"
    ws = json.loads(ws_path.read_text(encoding="utf-8"))
    ws.update(server_port=4459, server_enabled=True)
    write_json(ws_path, ws)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("obs", type=Path)
    fixture(parser.parse_args().obs)
