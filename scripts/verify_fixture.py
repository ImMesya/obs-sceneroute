"""Verify decoded captures made with the isolated SceneRoute QA fixture."""

import argparse
import json
from pathlib import Path
import subprocess
import sys

import numpy as np


WIDTH = 640
HEIGHT = 360
TONES = (440, 880, 1320)
RATE = 48000
PRESENT_DB = -36.0
ABSENT_DB = -48.0


def run(executable, *args):
    result = subprocess.run(
        [executable, *map(str, args)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False
    )
    if result.returncode:
        raise RuntimeError(result.stderr.decode(errors="replace").strip())
    return result.stdout


def decode(path, *args):
    return run("ffmpeg", "-nostdin", "-v", "error", "-i", path, *args, "pipe:1")


def check_video(path, stream, widgets, marker):
    if (stream["width"], stream["height"]) != (WIDTH, HEIGHT):
        raise ValueError(f"fixture requires {WIDTH}x{HEIGHT} video, got {stream['width']}x{stream['height']}")

    raw = decode(path, "-map", f"0:{stream['index']}", "-vf", "fps=4", "-c:v", "rawvideo",
                 "-threads", 1, "-pix_fmt", "rgb24", "-f", "rawvideo")
    frames = np.frombuffer(raw, dtype=np.uint8).reshape(-1, HEIGHT, WIDTH, 3)
    if not len(frames):
        raise ValueError("no decoded video frames at 4 fps")

    # Leave four pixels at the edges to ignore ringing and subsampling artifacts.
    qr = frames[:, 16:72, 576:632]
    donation = frames[:, 16:72, 480:558]
    qr_fraction = (qr > 225).all(axis=-1).mean(axis=(1, 2))
    pink = (donation[..., 0] > 200) & (donation[..., 1] < 55) & (donation[..., 2] > 200)
    donation_fraction = pink.mean(axis=(1, 2))

    # The game fixture has many colors outside the overlay locations in every frame.
    game_area = frames[:, 40:320:8, 24:440:8]
    game_fraction = (game_area.std(axis=(1, 2, 3)) > 30).mean()
    print(f"  {stream['codec_name']} {WIDTH}x{HEIGHT}, {len(frames)} sampled frame(s), "
          f"game visible in {game_fraction:.0%}")

    passed = game_fraction >= 0.80
    for name, coverage in (("QR/white", qr_fraction), ("Donatik/magenta", donation_fraction)):
        matches = coverage >= 0.80
        print(f"  {name}: {matches.sum()}/{len(matches)} frame(s) contain the patch, "
              f"coverage min/max {coverage.min():.1%}/{coverage.max():.1%}")
        passed &= bool(matches.all() if widgets else not matches.any())
    if marker:
        region = frames[:, 16:56, 20:76]
        orange = (region[..., 0] > 220) & (region[..., 1] > 100) & (region[..., 1] < 158) & (region[..., 2] < 45)
        matches = orange.mean(axis=(1, 2)) >= 0.80
        print(f"  Recording-only/orange: {matches.sum()}/{len(matches)} frame(s) contain the patch")
        passed &= bool(not matches.any() if widgets else matches.all())
    return passed


def tone_levels(samples):
    # Half-second Hann windows give a 2 Hz bin and bound leakage between test tones.
    size = RATE // 2
    if not len(samples):
        raise ValueError("empty decoded audio stream")
    if len(samples) < size:
        samples = np.pad(samples, (0, size - len(samples)))
    count = len(samples) // size
    windows = samples[:count * size].reshape(count, size)
    hann = np.hanning(size)
    peaks = 2 * np.abs(np.fft.rfft(windows * hann, axis=-1)) / hann.sum()
    bands = np.stack([peaks[:, tone // 2 - 2:tone // 2 + 3].max(axis=1) for tone in TONES], axis=-1)
    return 20 * np.log10(np.maximum(bands, 1e-8))


def check_audio(path, streams, expected):
    if expected is None:
        return True

    passed = len(streams) == len(expected)
    if not passed:
        print(f"  Audio track count {len(streams)}, expected {len(expected)}")

    for index, stream in enumerate(streams):
        raw = decode(path, "-map", f"0:{stream['index']}", "-vn", "-ac", 1,
                     "-ar", RATE, "-c:a", "pcm_f32le", "-f", "f32le")
        levels = tone_levels(np.frombuffer(raw, dtype="<f4"))
        median = np.median(levels, axis=0)
        maximum = np.max(levels, axis=0)
        description = ", ".join(f"{tone} Hz {typical:.1f}/{peak:.1f} dBFS"
                                for tone, typical, peak in zip(TONES, median, maximum, strict=True))
        print(f"  Audio {index + 1} ({stream['codec_name']}), median/peak: {description}")
        if index < len(expected):
            for tone, typical, peak in zip(TONES, median, maximum, strict=True):
                if tone in expected[index]:
                    passed &= bool(typical >= PRESENT_DB)
                else:
                    passed &= bool(peak <= ABSENT_DB)
    return passed


def parse_track(tones):
    if tones.lower() == "none":
        return set()
    try:
        track = {int(tone) for tone in tones.split(",")}
    except ValueError as error:
        raise argparse.ArgumentTypeError("expected comma-separated tones or 'none'") from error
    if not track.issubset(TONES):
        raise argparse.ArgumentTypeError("fixture tones are 440, 880 and 1320 Hz")
    return track


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path, nargs="+", help="media files of the same fixture mode")
    parser.add_argument("--mode", choices=("clean", "stream", "video-only"), default="clean",
                        help="clean (default) expects separated audio; stream expects both widgets and mixed audio")
    parser.add_argument("--track", action="append", type=parse_track,
                        help="override one expected audio track in container order, e.g. --track 440,880 --track 1320")
    parser.add_argument("--record-marker", action="store_true",
                        help="also verify the test marker intended for recording only")
    arguments = parser.parse_args()
    tracks = arguments.track
    if tracks is None and arguments.mode != "video-only":
        tracks = [{440}, {880}] if arguments.mode == "clean" else [set(TONES)]

    all_passed = True
    for path in arguments.capture:
        print(path, flush=True)
        try:
            probe = json.loads(run("ffprobe", "-v", "error", "-show_streams", "-show_format", "-of", "json", path))
            audio = [stream for stream in probe["streams"] if stream["codec_type"] == "audio"]
            video = [stream for stream in probe["streams"] if stream["codec_type"] == "video"]
            if len(video) != 1:
                raise ValueError(f"expected one video stream, got {len(video)}")
            print(f"  Container {probe['format']['format_name']}")
            video_passed = check_video(path, video[0], widgets=arguments.mode == "stream",
                                       marker=arguments.record_marker)
            audio_passed = check_audio(path, audio, tracks)
            passed = video_passed and audio_passed
        except (OSError, RuntimeError, ValueError, KeyError) as error:
            print(f"  {error}", file=sys.stderr)
            passed = False
        print(f"  {'PASS' if passed else 'FAIL'}")
        all_passed &= passed
    return 0 if all_passed else 1


if __name__ == "__main__":
    sys.exit(main())
