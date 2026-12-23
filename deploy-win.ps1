<#
.SYNOPSIS
    Bundle appKeySignDemo.exe and its runtime dependencies into a standalone
    folder that runs on a Windows PC without Qt / OpenSSL / tpm2-tss installed.

.DESCRIPTION
    Windows counterpart to deploy-unix.sh (which builds a Linux .AppImage).
    Qt itself is bundled via windeployqt. OpenSSL (libcrypto) is copied by hand
    from the folder given in -DllDir.

    The TPM is reached through CNG (ncrypt.dll), which is a Windows system DLL -
    it is NOT bundled. No tpm2-tss, and no setup script is needed on the target
    PC: the TPM just has to be on in the firmware and the Windows TPM service
    running.

.PARAMETER ExePath
    Path to the built Release appKeySignDemo.exe.

.PARAMETER QtDir
    Qt kit root containing bin\windeployqt.exe (e.g. C:\Qt\6.8.3\msvc2022_64).

.PARAMETER DllDir
    Folder holding the OpenSSL DLLs (e.g. a vcpkg triplet bin dir such as
    C:\vcpkg\installed\x64-windows\bin).

.PARAMETER OutDir
    Destination folder for the deployable app. Cleaned before each run.

.PARAMETER Zip
    Also produce a zip archive of OutDir next to it.

.EXAMPLE
    .\deploy-win.ps1

.EXAMPLE
    .\deploy-win.ps1 -Zip
#>

[CmdletBinding()]
param(
    # $PSScriptRoot is not yet populated while param defaults are evaluated in
    # Windows PowerShell 5.1, so ExePath/OutDir default to $null here and are
    # resolved against $PSScriptRoot in the body below instead.
    [string]$ExePath = $null,
    [string]$QtDir   = "C:\Qt\6.8.3\msvc2022_64",
    [string]$DllDir  = "C:\vcpkg\installed\x64-windows\bin",
    [string]$OutDir  = $null,
    [switch]$Zip
)

$ErrorActionPreference = "Stop"

if (-not $ExePath) {
    # Ninja (single-config) puts the exe in build\; Visual Studio (multi-config)
    # puts it in build\Release\. Pick whichever one exists.
    $candidates = @(
        "$PSScriptRoot\build\appKeySignDemo.exe",
        "$PSScriptRoot\build\Release\appKeySignDemo.exe"
    )
    $ExePath = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $ExePath) { $ExePath = $candidates[0] }
}
if (-not $OutDir) {
    $OutDir = "$PSScriptRoot\deploy-windows\KeySignDemo"
}

function Fail($msg) {
    Write-Error $msg
    exit 1
}

function Resolve-Existing([string]$path, [string]$label) {
    if (-not (Test-Path $path)) {
        Fail "$label not found: $path"
    }
    return (Resolve-Path $path).Path
}

Write-Host "[INFO] ExePath = $ExePath"
Write-Host "[INFO] QtDir   = $QtDir"
Write-Host "[INFO] DllDir  = $DllDir"
Write-Host "[INFO] OutDir  = $OutDir"

$ExePath     = Resolve-Existing $ExePath "appKeySignDemo.exe"
$WinDeployQt = Resolve-Existing (Join-Path $QtDir "bin\windeployqt.exe") "windeployqt.exe"
$DllDir      = Resolve-Existing $DllDir "DLL dir (OpenSSL)"

$RepoRoot = Resolve-Existing "$PSScriptRoot" "Repo root"
$QmlDir   = $RepoRoot   # the QML lives next to this script

# ---------------------------------------------------------------------------
# Clean output dir
# ---------------------------------------------------------------------------
if (Test-Path $OutDir) {
    Write-Host "[INFO] Removing existing $OutDir"
    Remove-Item -Recurse -Force $OutDir
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

# ---------------------------------------------------------------------------
# App exe
# ---------------------------------------------------------------------------
Write-Host "[INFO] Copying appKeySignDemo.exe"
Copy-Item $ExePath -Destination $OutDir

# ---------------------------------------------------------------------------
# Qt: DLLs, QML modules, platform plugins, MSVC redistributable DLLs
# ---------------------------------------------------------------------------
Write-Host "[INFO] Running windeployqt"
& $WinDeployQt `
    --release `
    --compiler-runtime `
    --qmldir $QmlDir `
    (Join-Path $OutDir "appKeySignDemo.exe")
if ($LASTEXITCODE -ne 0) { Fail "windeployqt failed with exit code $LASTEXITCODE" }

# ---------------------------------------------------------------------------
# OpenSSL DLLs
#
# Copy the OpenSSL libraries the app links against. Names vary with how OpenSSL
# was built (vcpkg uses e.g. libcrypto-3-x64.dll); copy any that are present.
# ncrypt.dll is a Windows system DLL and is NOT bundled.
# ---------------------------------------------------------------------------
Write-Host "[INFO] Copying OpenSSL DLLs"
$wanted = @(
    "libcrypto-3-x64.dll", "libcrypto-3.dll", "libcrypto.dll"
)
$copied = 0
foreach ($name in $wanted) {
    $src = Join-Path $DllDir $name
    if (Test-Path $src) {
        Copy-Item $src -Destination $OutDir -Force
        $copied++
    }
}
if ($copied -eq 0) {
    Write-Warning "No OpenSSL DLL found in $DllDir - the app may not start on a clean PC."
} else {
    Write-Host "[INFO] Copied $copied OpenSSL DLL(s)"
}

# ---------------------------------------------------------------------------
# Zip (optional)
# ---------------------------------------------------------------------------
if ($Zip) {
    $ZipPath = "$OutDir-x64.zip"
    Write-Host "[INFO] Creating $ZipPath"
    if (Test-Path $ZipPath) { Remove-Item -Force $ZipPath }
    Compress-Archive -Path (Join-Path $OutDir "*") -DestinationPath $ZipPath
}

Write-Host "[INFO] Deploy complete: $OutDir"
