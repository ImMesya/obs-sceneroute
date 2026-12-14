# SceneRoute test report

## Version 0.2.2

The minimum supported version is OBS Studio 33.0.0 on Windows x64. Official portable builds were tested in separate directories with synthetic sources and a local RTMP receiver.

| OBS Studio | SceneRoute result |
| --- | --- |
| 29.0.0 | The plugin failed to load. Required libobs, OBS Frontend API, and Qt symbols are unavailable in this release. |
| 32.2.2 | The plugin failed to load. The libobs imports `obs_source_get_monitoring_enabled` and `obs_source_set_monitoring_enabled` are unavailable in this release. |
| 33.0.x | The plugin loaded and passed stock-button and output tests on all four releases. |

On each supported release, the stock buttons started recording and streaming in both orders. FFmpeg verified clean H.264/MKV and HEVC/Hybrid MP4 recordings with two separate audio tracks. The local RTMP stream retained both widgets and the mixed audio. The tests also verified finalization on a profile change and on OBS shutdown during recording. [OBS 33.0 audio monitoring API changes](https://obsproject.com/blog/obs-studio-33-0-release-notes)

## Version 0.2.0

On OBS Studio 33.0.3, the SceneRoute dock was used to select separate scenes for recording and for the start of the stream. Selecting the recording scene enabled a child video source that had been excluded from recording. Both scene selections persisted after a restart.

Recording started from a third OBS scene and continued to use the selected recording scene while a local stream ran. The standard streaming button switched the OBS program to the selected stream scene before transmission. The recording marker appeared in all 41 checked recording frames. The QR and alert fixtures were absent from those frames and appeared in all 25 checked RTMP frames from the start of the stream. The recording marker was absent from the RTMP output. Two test tones remained on separate recording tracks, and the stream received its own scene audio. OBS exited with code 0.

The recording used **NVENC H.264 at CBR 3,200 kbps with preset `p4`** from the active profile. Earlier VBR, CQP, and HEVC/Hybrid MP4 tests are detailed below.

## Version 0.1.0

The tests ran on December 14, 2026, on Windows x64 with a GeForce RTX 3080, MSVC 2026, and Qt 6.11.1. OBS Studio 33.0.3 ran from the official ZIP in a separate portable directory, with dedicated profiles, a scene collection, and synthetic media. [Tested OBS release](https://github.com/obsproject/obs-studio/releases/tag/33.0.3)

### Recording controls and outputs

- **Native recording button.** Two start/stop cycles each produced one MKV. The button returned to **Start Recording** after stopping. NVENC used CQP 20 for the first file and CQP 51 for the next file after changing the setting in OBS. FFmpeg verified clean video in both recordings.
- **Button adapter.** SceneRoute connects to the `RecordButtonClicked()` Qt signal and disconnects its standard connection to the OBS main window. This was tested by clicking the original OBS 33.0.3 button. [OBS source](https://github.com/obsproject/obs-studio/blob/33.0.3/frontend/widgets/OBSBasic.cpp#L162-L177)
- **Streaming first.** The standard buttons started a local RTMP stream and an MKV recording. Stopping recording left the stream running.
- **Recording first.** Stopping the stream left the clean recording running until the recording button was pressed.
- **Encoder settings and invalid profiles.** NVENC applied VBR 3,500 kbps, a maximum of 5,000 kbps, and preset `p4` from a separate profile. With OBS in Simple mode, pressing the recording button showed an error and produced no file.

### Video, audio, and monitoring

- **Nested scene.** Gameplay, an alert fixture, a QR fixture, and a recording marker were placed inside the `Stream` scene. FFmpeg decoded 55 sampled RTMP frames and 112 frames across five clean recordings. The alert and QR fixtures appeared in every sampled stream frame and zero sampled recording frames. The recording marker appeared in every sampled recording frame and zero sampled stream frames.
- **Audio separation.** Recording track 1 carried 440 Hz and track 2 carried 880 Hz. The 1,320 Hz alert tone peaked below −96 dBFS in the measured band on both recording tracks. The RTMP mix contained all three tones at approximately −15 dBFS. A separate WASAPI measurement found the 1,320 Hz tone at approximately −18 dBFS on the monitoring device.

### Profiles, shutdown, and packaging

- **Profile changes and QR regression.** Switching from NVENC H.264/MKV to HEVC/Hybrid MP4 and back to MKV passed. Switching profiles during an active recording finalized the previous file. Files created after the profile changes passed the same frame and audio track checks.
- **Shutdown regression.** OBS was closed during an active recording. It exited with code 0, the MKV decoded with its audio tracks intact, and the portable installation produced no new crash report.
- **Dock persistence and restoration.** Clearing the QR fixture's **Stream** checkbox saved its route by UUID and persisted after a restart. The restore command removed SceneRoute's filters and restored the original OBS routes while retaining SceneRoute's assignments.
- **ZIP installation and automatic recording.** The script from the extracted ZIP uninstalled and reinstalled the plugin in portable OBS. The installed DLL matched the build DLL by SHA-256. After reinstallation, the standard streaming button started RTMP. With automatic recording enabled in OBS, starting a stream created no recording file and the saved automatic-recording setting was preserved.
- **Steam compatibility check.** The installed Steam copies of `obs64.exe`, `obs.dll`, and `obs-frontend-api.dll` matched the tested portable release by SHA-256. This Steam check covered matching binaries and the shared plugin path. Runtime tests used portable OBS. [OBS 33.0.3 Windows plugin loader](https://github.com/obsproject/obs-studio/blob/33.0.3/frontend/plugin-manager/PluginModuleLoader_Windows.cpp#L100-L128)

These tests used synthetic video and audio in place of gameplay and live alerts. OBS output files were examined for codec, container, frame content, and audio track content. The tested media configuration was 640×360 at 30 FPS with 48 kHz stereo audio.

## Reproduce the tests

Use a separate, clean OBS 33.0.3 portable installation at `.lab\obs`. Create a `portable_mode.txt` marker in its root, start and close it once to create the default `Untitled` profile and collection, and install SceneRoute in that copy. Close all OBS instances before running the fixture. The scripts use Python 3.12, FFmpeg, FFprobe, and the Python packages `pywinauto`, `websocket-client`, and `numpy`. FFmpeg receives the test stream on `127.0.0.1:19349`.

```powershell
py -3.12 scripts\lab_fixture.py .lab\obs
py -3.12 scripts\lab_run.py .lab\obs .lab\qa-rtmp
$files = Get-ChildItem .lab\obs\captures -Recurse -File
py -3.12 scripts\verify_fixture.py --record-marker @($files.FullName)
$streams = Get-ChildItem .lab\qa-rtmp -Filter '*.flv'
py -3.12 scripts\verify_fixture.py --record-marker --mode stream @($streams.FullName)
```

See the [README](README.md) for installation and removal instructions.
