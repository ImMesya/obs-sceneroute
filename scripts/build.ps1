[CmdletBinding()]
param(
    [string]$BuildDirectory = '',
    [string]$StageDirectory = '',
    [switch]$Prototype
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = Split-Path -Parent $PSScriptRoot
$lab = Join-Path $root '.lab'
$source = Join-Path $lab 'obs-src'
$obs = Join-Path $lab 'obs'
$qt = Join-Path $lab 'qt6'
$imports = Join-Path $lab 'imports'
$tagCommit = 'f2aa9ce69caa7239ef26660b5889de4f53d9880e'
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $root 'build' }
if (-not $StageDirectory) { $StageDirectory = Join-Path $root 'stage' }

function Invoke-Tool {
    param([string]$Executable, [string[]]$Arguments)
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Executable exited with code $LASTEXITCODE" }
}

function Expand-VerifiedArchive {
    param([string]$Url, [string]$Filename, [string]$Sha256, [string]$Destination, [string]$ExpectedFile)
    if (Test-Path -LiteralPath (Join-Path $Destination $ExpectedFile)) { return }
    $archive = Join-Path $lab $Filename
    if (-not (Test-Path -LiteralPath $archive)) {
        Invoke-Tool 'curl.exe' @('--fail', '--location', '--retry', '2', '--output', $archive, $Url)
    }
    if ((Get-FileHash -LiteralPath $archive).Hash -ne $Sha256) { throw "Invalid SHA-256 for $archive" }
    Expand-Archive -LiteralPath $archive -DestinationPath $Destination -Force
    if (-not (Test-Path -LiteralPath (Join-Path $Destination $ExpectedFile))) { throw "Incomplete archive $archive" }
}

New-Item -ItemType Directory -Force -Path $lab,$imports | Out-Null
if (-not (Test-Path -LiteralPath (Join-Path $source '.git'))) {
    Invoke-Tool 'git' @('clone', '--depth', '1', '--branch', '33.0.3',
        'https://github.com/obsproject/obs-studio.git', $source)
}
if ((& git -C $source rev-parse HEAD) -ne $tagCommit) { throw 'Unexpected OBS source commit' }
Expand-VerifiedArchive -Url 'https://github.com/obsproject/obs-studio/releases/download/33.0.3/OBS-Studio-33.0.3-Windows-x64.zip' `
    -Filename 'obs33.zip' -Sha256 '18a68c325adbda6f6082d5281021a8d1e35a6432842800618e8690b71925c107' `
    -Destination $obs -ExpectedFile 'bin/64bit/obs.dll'
Expand-VerifiedArchive -Url 'https://github.com/obsproject/obs-deps/releases/download/2026-10-23/windows-deps-qt6-2026-10-23-x64.zip' `
    -Filename 'qt6.zip' -Sha256 '78cd7a138464bb6edcdd3b85fcd63a5a7c69e369629963f3bc395bab74fb3f47' `
    -Destination $qt -ExpectedFile 'lib/cmake/Qt6/Qt6Config.cmake'

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -version '[18.0,19.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio 2026 with the MSVC C++ workload is required.' }
$vcVersion = (Get-Content (Join-Path $vs 'VC/Auxiliary/Build/Microsoft.VCToolsVersion.default.txt') -Raw).Trim()
$tools = Join-Path $vs "VC/Tools/MSVC/$vcVersion/bin/Hostx64/x64"
$cmake = (Get-Command cmake.exe -ErrorAction SilentlyContinue).Source
if (-not $cmake) { $cmake = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe' }
foreach ($name in 'obs', 'obs-frontend-api') {
    $dll = Join-Path $obs "bin/64bit/$name.dll"
    $def = Join-Path $imports "$name.def"
    $importLibrary = Join-Path $imports "$name.lib"
    $exportTable = Invoke-Tool (Join-Path $tools 'dumpbin.exe') @('/nologo', '/exports', $dll)
    $symbols = @($exportTable | ForEach-Object {
        if ($_ -match '^\s+\d+\s+[A-Fa-f0-9]+\s+[A-Fa-f0-9]+\s+(\S+)') { $Matches[1] }
    })
    if ($symbols.Count -eq 0) { throw "No exports in $dll" }
    @("LIBRARY $name.dll", 'EXPORTS') + $symbols | Set-Content -LiteralPath $def -Encoding ascii
    Invoke-Tool (Join-Path $tools 'lib.exe') @('/nologo', "/def:$def", '/machine:x64', "/out:$importLibrary")
}

$prototypeFlag = if ($Prototype) { 'ON' } else { 'OFF' }
Invoke-Tool $cmake @('-S', $root, '-B', $BuildDirectory, '-G', 'Visual Studio 18 2026', '-A', 'x64',
    "-DOBS_SOURCE_DIR=$source", "-DOBS_IMPORT_DIR=$imports", "-DCMAKE_PREFIX_PATH=$qt",
    "-DSCENEROUTE_PROTOTYPE=$prototypeFlag")
Invoke-Tool $cmake @('--build', $BuildDirectory, '--config', 'Release', '--parallel')
Invoke-Tool $cmake @('--install', $BuildDirectory, '--config', 'Release', '--prefix', $StageDirectory)
