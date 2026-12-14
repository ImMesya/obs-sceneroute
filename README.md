# SceneRoute

[![Support on Patreon](https://img.shields.io/badge/Support%20on-Patreon-181717?logo=patreon&logoColor=white)](https://www.patreon.com/c/mesya)

SceneRoute is a plugin for **OBS Studio 33.0.3 on Windows x64**. Stream your full layout while recording clean gameplay with separate audio tracks. The SceneRoute dock lets you choose which sources go to the stream, which go into the recording, and what you hear through OBS's monitoring device.

Use the usual **Start Streaming** and **Start Recording** buttons. Set the recording codec, quality, format, and folder under **Settings → Output → Recording**.

## Screenshots

### Video routing

Choose the starting scene for the stream, the scene to record, and which sources appear in each output.

![SceneRoute Video tab with separate Stream and Record checkboxes and scene selectors](docs/screenshots/video-routing.jpg)

### Audio routing

Assign each source to the stream mix, recording tracks, and headphone monitoring.

![SceneRoute Audio tab with the Stream, recording track 1 through 6, and Headphones columns](docs/screenshots/audio-routing.jpg)

## Compatibility

- **OBS Studio 33.0.3 on Windows x64**, including the Steam and portable editions. The recording button adapter targets this version.
- **Advanced** output mode with **Standard** recording, **NVIDIA NVENC H.264** or **NVIDIA NVENC HEVC**, and **MKV** or **Hybrid MP4**.
- An NVIDIA GPU with NVENC support for the selected recording codec.

## Install

Close OBS and back up `%APPDATA%\obs-studio\basic` before enabling SceneRoute in an existing scene collection. In portable OBS, back up `config\obs-studio\basic`.

### Automatic installer

For a standard or Steam installation of OBS, download the **`-Setup.exe`** file from **Releases** and run it. The installer requests administrator access and installs SceneRoute into `%ProgramData%\obs-studio\plugins\sceneroute`. Start OBS and open **Docks → SceneRoute**.

### Manual installation

1. Download the **`-Windows-x64.zip`** file from **Releases**, or [build from source](#build-from-source).
2. Extract the ZIP and copy the entire `sceneroute` folder into `%ProgramData%\obs-studio\plugins` for a standard or Steam installation. For portable OBS, copy it into the `plugins` folder in the portable OBS root. [OBS 33.0.3 plugin loader](https://github.com/obsproject/obs-studio/blob/33.0.3/frontend/plugin-manager/PluginModuleLoader_Windows.cpp)
3. Start OBS and open **Docks → SceneRoute**.

You can also run the installer script from the extracted ZIP. Installing to `ProgramData` requires write access to that folder.

```powershell
.\Manage-SceneRoute.ps1 -Action Install
.\Manage-SceneRoute.ps1 -Action Install -PortableRoot 'D:\OBS-portable'
```

## Set up a stream and a clean recording

1. In **Settings → Output**, select **Advanced**. In **Recording**, select **Standard**, a supported encoder and format, the destination folder, and your encoder settings. SceneRoute reads the active profile at the start of each recording.
2. In the **Video** tab, expand the scenes and choose **Stream** and **Record** for each source. A scene checkbox applies to its entire branch. A partial check means some sources in the branch are selected. Sources shared between scenes share their routing. OBS source visibility still applies.
3. Use **Stream scene** to pick the starting scene for the stream. You can switch scenes normally once the stream is live. **Recording scene** selects the scene for the next file. Select **Current OBS program** to follow the OBS program scene.
4. In the **Audio** tab, use **Stream** for the live mix, **1–6** for recording tracks, and **Headphones** for monitoring. Global audio inputs appear under **Global OBS audio**.
5. Use OBS's **Start Streaming** and **Start Recording** buttons. Each runs independently.

For a clean gameplay recording, send gameplay video to both outputs and route its sound to the stream and recording track 1. Send the microphone to the stream and track 2. Put the alert overlay on the stream and send the alert audio to **Stream** and **Headphones**. Leave its recording tracks empty.

Enable **Control audio via OBS** in a browser source's properties to expose its audio in the routing dock. **Headphones** uses the device under **Settings → Audio → Advanced → Monitoring Device**. Use game or application audio capture to isolate game sound. Capturing the entire playback device also captures sounds that OBS monitors to that device.

## Recording behavior

- Each recording creates one file. The file's audio track layout is set at start. Newly enabled tracks are available in the next file. An empty track selection produces one silent audio track.
- The OBS recording button and its system tray action control SceneRoute. OBS hotkeys, WebSocket recording commands, `--startrecording`, and recording commands from other plugins normally target the built-in OBS output. SceneRoute suppresses OBS's automatic recording when streaming starts.
- The clean recording preserves source order, transforms, cropping, and filters on video inputs. Scene transitions, source visibility transitions, and filters attached to scene or group containers apply to the OBS program.
- Routing is saved per scene collection using source UUIDs. Switching profiles finalizes any active SceneRoute recording.

## Uninstall

1. Stop streaming and recording. In each collection that used SceneRoute, select **Tools → SceneRoute — Restore OBS routing in this collection**. This restores the original audio routing and monitoring, removes the filters added by SceneRoute, and saves the collection. The routing choices remain available if you reinstall.
2. Close OBS. If you used the installer, uninstall **SceneRoute for OBS Studio** from **Settings → Apps → Installed apps** in Windows. For a manual installation, remove the `sceneroute` folder or run the matching command from the extracted release ZIP.

```powershell
.\Manage-SceneRoute.ps1 -Action Uninstall
.\Manage-SceneRoute.ps1 -Action Uninstall -PortableRoot 'D:\OBS-portable'
```

## Build from source

Install Git, Visual Studio 2026 with the desktop C++ workload and x64 tools, the Windows SDK 26100, and CMake with the Visual Studio 18 2026 generator.

```powershell
.\scripts\build.ps1
```

The script fetches the pinned OBS 33.0.3 source and Windows release and the Qt 6.11.1 SDK. It verifies the binary archive SHA-256 checksums and generates import libraries from the OBS DLLs. The plugin is staged in `stage\sceneroute` and uses the Qt runtime shipped with OBS. To use the installer script from the source checkout, pass `-PackageRoot .\stage`.

See the [test report](TEST-REPORT.md) for the tested configurations and reproduction steps.

## Release packages

The [release workflow](.github/workflows/release.yml) builds the plugin on a Windows runner with Visual Studio 2026. Set the version in `CMakeLists.txt` and push a matching tag such as `v0.2.1`. A successful build publishes a GitHub Release with the Windows x64 installer, the manual ZIP, and SHA-256 checksums. Running **Windows release packages** manually from **Actions** builds downloadable artifacts for testing.

After a local build, run the same packaging step to create both packages in `dist`. The script downloads a pinned Inno Setup compiler into the local `.lab` directory and verifies its SHA-256 before use.

```powershell
.\scripts\package-release.ps1
```

## Support

You can support SceneRoute on [Patreon](https://www.patreon.com/c/mesya).

## License

[GNU General Public License, version 2](LICENSE).
