[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('Install','Uninstall')]
    [string]$Action,
    [string]$PortableRoot,
    [string]$PackageRoot = $PSScriptRoot
)

$ErrorActionPreference = 'Stop'
if (Get-Process -Name obs64 -ErrorAction SilentlyContinue) {
    throw 'Close OBS Studio before installing or uninstalling SceneRoute.'
}

if ($PortableRoot) {
    $root = (Resolve-Path -LiteralPath $PortableRoot).Path
    $exe = Get-Item -LiteralPath (Join-Path $root 'bin/64bit/obs64.exe')
    $plugins = Join-Path $root 'plugins'
} else {
    $programData = [Environment]::GetFolderPath([Environment+SpecialFolder]::CommonApplicationData)
    $plugins = Join-Path $programData 'obs-studio/plugins'
}

$target = [IO.Path]::GetFullPath((Join-Path $plugins 'sceneroute'))
if ((Test-Path -LiteralPath $plugins) -and
    ((Get-Item -LiteralPath $plugins).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
    throw 'The OBS plugins directory is a symlink or junction.'
}
if ($Action -eq 'Install') {
    $source = Join-Path (Resolve-Path -LiteralPath $PackageRoot).Path 'sceneroute'
    $dll = Join-Path $source 'sceneroute.dll'
    $locale = Join-Path $source 'data/locale/en-US.ini'
    $manifestPath = Join-Path $source 'data/manifest.json'
    if (-not (Test-Path -LiteralPath $dll -PathType Leaf) -or
        -not (Test-Path -LiteralPath $locale -PathType Leaf) -or
        -not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw 'SceneRoute package files are missing. Run this script from the extracted release archive.'
    }
    if ($PortableRoot) {
        $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
        $obsMin = [version]$manifest.obs_version_min
        $versionText = $exe.VersionInfo.ProductVersion
        [version]$obsVersion = $null
        if (-not [version]::TryParse($versionText, [ref]$obsVersion) -or $obsVersion -lt $obsMin) {
            throw "SceneRoute requires OBS Studio $obsMin or later for Windows x64. Found $versionText."
        }
    }
    New-Item -ItemType Directory -Path $plugins -Force | Out-Null
    if (Test-Path -LiteralPath $target) {
        $existing = Get-Item -LiteralPath $target
        if ($existing.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "The SceneRoute directory is a symlink or junction. Remove that link before installing."
        }
    }
    Copy-Item -LiteralPath $source -Destination $plugins -Recurse -Force
    Write-Output "Installed SceneRoute to $target"
} elseif (Test-Path -LiteralPath $target -PathType Container) {
    $existing = Get-Item -LiteralPath $target
    $resolved = (Resolve-Path -LiteralPath $target).Path
    if ($resolved -ne $target -or $existing.Name -ne 'sceneroute' -or
        ($existing.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'The SceneRoute directory does not resolve to the expected installation path.'
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
    Write-Output "Uninstalled SceneRoute from $resolved"
} else {
    Write-Output "SceneRoute was not installed at $target"
}
