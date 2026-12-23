<#
.SYNOPSIS
    Configure and build the Key Sign demo on Windows with CMake (no Qt Creator).

.DESCRIPTION
    Windows counterpart to build.sh. Uses the Ninja generator that ships with
    Visual Studio. The Windows backend uses CNG (ncrypt), which is part of the
    Windows SDK - there is NO tpm2-tss to install. Point -QtDir / -OpenSslRoot
    at your installs; both are added to CMAKE_PREFIX_PATH.

    Run this from a "x64 Native Tools Command Prompt for VS 2022" (so cl.exe and
    ninja are on PATH), e.g.:  powershell -File .\build-win.ps1 -Run

.PARAMETER QtDir
    Qt MSVC kit root, e.g. C:\Qt\6.8.3\msvc2022_64.

.PARAMETER OpenSslRoot
    OpenSSL install/triplet root, e.g. C:\vcpkg\installed\x64-windows.

.PARAMETER Clean
    Wipe the build dir first (clean build).

.PARAMETER Run
    Launch the app after building.

.EXAMPLE
    .\build-win.ps1
.EXAMPLE
    .\build-win.ps1 -Clean -Run
#>

[CmdletBinding()]
param(
    [string]$QtDir       = "C:\Qt\6.8.3\msvc2022_64",
    [string]$OpenSslRoot = "C:\vcpkg\installed\x64-windows",
    [switch]$Clean,
    [switch]$Run
)

$ErrorActionPreference = "Stop"
$BuildDir = "$PSScriptRoot\build"

if ($Clean -and (Test-Path $BuildDir)) {
    Write-Host "[INFO] Removing $BuildDir"
    Remove-Item -Recurse -Force $BuildDir
}

# A build dir configured with a different generator (for example NMake Makefiles)
# makes CMake refuse to switch to Ninja. Wipe it so the configure can start fresh.
$Cache = Join-Path $BuildDir "CMakeCache.txt"
if (Test-Path $Cache) {
    $gen = Select-String -Path $Cache -Pattern "^CMAKE_GENERATOR:INTERNAL=(.*)$"
    if ($gen -and $gen.Matches[0].Groups[1].Value -ne "Ninja") {
        Write-Host "[INFO] Build dir uses generator '$($gen.Matches[0].Groups[1].Value)'; wiping for Ninja"
        Remove-Item -Recurse -Force $BuildDir
    }
}

$Prefix = "$QtDir;$OpenSslRoot"
Write-Host "[INFO] CMAKE_PREFIX_PATH = $Prefix"

cmake -S $PSScriptRoot -B $BuildDir -G "Ninja" `
    -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_PREFIX_PATH=$Prefix"
if ($LASTEXITCODE -ne 0) { Write-Error "cmake configure failed"; exit 1 }

cmake --build $BuildDir -j
if ($LASTEXITCODE -ne 0) { Write-Error "build failed"; exit 1 }

$Exe = Join-Path $BuildDir "appKeySignDemo.exe"
Write-Host "[INFO] Built: $Exe"

if ($Run) {
    # Make sure Qt DLLs are found when running from the build dir.
    $env:PATH = "$QtDir\bin;$env:PATH"
    & $Exe
}
