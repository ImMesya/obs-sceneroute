# SceneRoute for OBS Studio on Windows x64

Requires **OBS Studio 33.0.0 or later**.

## Install from this ZIP

1. Close OBS. Back up your OBS profiles and scene collections before using SceneRoute in an existing collection.
2. Extract the ZIP. For standard or Steam OBS, copy the entire `sceneroute` folder into `%ProgramData%\obs-studio\plugins`. For portable OBS, copy it into `plugins` in the selected OBS root and launch OBS in portable mode.
3. Open OBS and select **Docks → SceneRoute**.

You can also run the following PowerShell commands from the extracted ZIP. Installing to `ProgramData` requires write access. For a portable copy, replace `D:\OBS-portable` with its root folder.

```powershell
.\Manage-SceneRoute.ps1 -Action Install
.\Manage-SceneRoute.ps1 -Action Install -PortableRoot 'D:\OBS-portable'
```

## Uninstall

Stop streaming and recording. In each collection that used SceneRoute, select **Tools → SceneRoute — Restore OBS routing in this collection**. Close OBS and remove the `sceneroute` folder from the location where you installed it.

See the [project documentation](https://github.com/ImMesya/obs-sceneroute#readme) for supported OBS output settings and routing instructions. See [GitHub Releases](https://github.com/ImMesya/obs-sceneroute/releases) for downloads and release notes.
