[CmdletBinding()]
param(
    [string]$StageDirectory = '',
    [string]$OutputDirectory = '',
    [string]$ReleaseTag = ''
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = Split-Path -Parent $PSScriptRoot
$lab = Join-Path $root '.lab'
if (-not $StageDirectory) { $StageDirectory = Join-Path $root 'stage' }
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $root 'dist' }
$StageDirectory = [IO.Path]::GetFullPath($StageDirectory)
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)

$cmake = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw
$versionMatch = [regex]::Match($cmake, '(?m)^project\(SceneRoute\s+VERSION\s+(\d+\.\d+\.\d+)\s')
if (-not $versionMatch.Success) { throw 'Cannot read the SceneRoute version from CMakeLists.txt.' }
$version = $versionMatch.Groups[1].Value
if ($ReleaseTag -and $ReleaseTag -cne "v$version") {
    throw "Tag $ReleaseTag does not match the SceneRoute version v$version in CMakeLists.txt."
}

$runtimeFiles = @(
    'sceneroute/sceneroute.dll', 'sceneroute/data/manifest.json'
    Get-ChildItem -LiteralPath (Join-Path $root 'data/locale') -File -Filter '*.ini' | Sort-Object Name | ForEach-Object {
        "sceneroute/data/locale/$($_.Name)"
    }
)
foreach ($file in $runtimeFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $StageDirectory $file) -PathType Leaf)) {
        throw "Missing staged file: $file. Run scripts/build.ps1 before packaging."
    }
}
$manifest = Get-Content -LiteralPath (Join-Path $StageDirectory 'sceneroute/data/manifest.json') -Raw | ConvertFrom-Json
if ($manifest.version -cne $version) {
    throw "Staged manifest version $($manifest.version) does not match v$version. Rebuild before packaging."
}
$obsMin = $manifest.obs_version_min
if ($obsMin -cnotmatch '^\d+\.\d+\.\d+$' -or $manifest.obs_version_max) {
    throw 'Staged manifest has obsolete or invalid OBS compatibility metadata. Rebuild before packaging.'
}

function Get-InstallerCompiler {
    $compilerDir = Join-Path $lab 'inno-setup-7.1.1'
    $compiler = Join-Path $compilerDir 'ISCC.exe'
    if (Test-Path -LiteralPath $compiler -PathType Leaf) { return $compiler }

    $file = Join-Path $lab 'innosetup-7.1.1-x64.exe'
    $sha256 = '8a5a6711c3766a6e5fb74f280ba0e3551e719ce94538d901fdbd1f8f9920b3f0'
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
        curl.exe --fail --location --retry 2 --output $file `
            'https://github.com/jrsoftware/issrc/releases/download/is-7_1_1/innosetup-7.1.1-x64.exe'
    }
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $sha256) {
        throw "Invalid SHA-256 for $file."
    }

    $setup = Start-Process -FilePath $file -ArgumentList @(
        '/PORTABLE=1', '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/DIR=`"$compilerDir`""
    ) -WindowStyle Hidden -Wait -PassThru
    if ($setup.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $compiler -PathType Leaf)) {
        throw "Inno Setup compiler installation failed with exit code $($setup.ExitCode)."
    }
    return $compiler
}

New-Item -ItemType Directory -Force -Path $lab, $OutputDirectory | Out-Null
$iscc = Get-InstallerCompiler
$baseName = "SceneRoute-$version-OBS$obsMin-plus-Windows-x64"
$files = @("$baseName-Setup.exe", "$baseName.zip", "SHA256SUMS-$version.txt")
$workspace = Join-Path $lab ('release-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $workspace | Out-Null
$payload = Join-Path $workspace 'payload'
$packages = Join-Path $workspace 'packages'
New-Item -ItemType Directory -Path $payload, $packages | Out-Null

try {
    foreach ($file in $runtimeFiles) {
        $destination = Join-Path $payload $file
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destination) | Out-Null
        Copy-Item -LiteralPath (Join-Path $StageDirectory $file) -Destination $destination
    }
    Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination $payload
    Copy-Item -LiteralPath (Join-Path $root 'packaging/README.md') -Destination $payload
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Manage-SceneRoute.ps1') -Destination $payload

    & $iscc "/DAppVersion=$version" "/DMinObsVersion=$obsMin" `
        "/DPackageRoot=$payload" "/O$packages" "/F$baseName-Setup" `
        (Join-Path $root 'packaging/SceneRoute.iss')
    $installer = Join-Path $packages $files[0]
    if (-not (Test-Path -LiteralPath $installer -PathType Leaf)) {
        throw "Inno Setup did not create $installer."
    }

    $archive = Join-Path $packages $files[1]
    [IO.Compression.ZipFile]::CreateFromDirectory($payload, $archive)

    $checksums = foreach ($name in $files[0..1]) {
        $hash = Get-FileHash -LiteralPath (Join-Path $packages $name) -Algorithm SHA256
        '{0}  {1}' -f $hash.Hash.ToLowerInvariant(), $name
    }
    [IO.File]::WriteAllText((Join-Path $packages $files[2]), ($checksums -join "`n") + "`n", [Text.Encoding]::ASCII)

    foreach ($name in $files) {
        Move-Item -LiteralPath (Join-Path $packages $name) -Destination (Join-Path $OutputDirectory $name) -Force
        Write-Output (Join-Path $OutputDirectory $name)
    }
} finally {
    $resolved = (Resolve-Path -LiteralPath $workspace).Path
    $labRoot = (Resolve-Path -LiteralPath $lab).Path
    if ((Split-Path -Parent $resolved) -eq $labRoot -and
        (Split-Path -Leaf $resolved) -match '^release-[a-f0-9]{32}$' -and
        -not ((Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
