param(
    [string]$BuildDir = "",
    [string]$ArtefactsDir = "",
    [string]$Version = "",
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path

if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $BuildDir = Join-Path $RepoRoot "build"
}
if ([string]::IsNullOrWhiteSpace($ArtefactsDir)) {
    $ArtefactsDir = Join-Path $BuildDir "YT2MP3_artefacts\Release"
}
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $RepoRoot "dist"
}
if ([string]::IsNullOrWhiteSpace($Version)) {
    $cmakeContent = Get-Content (Join-Path $RepoRoot "CMakeLists.txt") -Raw
    if ($cmakeContent -match 'project\(YT2MP3\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
        $Version = $Matches[1]
    } else {
        $Version = "1.0.0"
    }
}

$Vst3Bundle = Join-Path $ArtefactsDir "VST3\YT2MP3.vst3"
$ExePath = Join-Path $ArtefactsDir "Standalone\YT2MP3.exe"
if (-not (Test-Path $Vst3Bundle)) {
    throw "Missing Windows VST3 bundle at: $Vst3Bundle"
}
if (-not (Test-Path $ExePath)) {
    throw "Missing Windows Standalone binary at: $ExePath"
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$ResolvedOutDir = (Resolve-Path $OutDir).Path
$ResolvedArtefactsDir = (Resolve-Path $ArtefactsDir).Path

# 1. Build Portable ZIP
$PortableZip = Join-Path $ResolvedOutDir "YT2MP3-$Version-Windows-x64-Portable.zip"
$StageDir = Join-Path ([System.IO.Path]::GetTempPath()) ("yt2mp3_win_stage_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $StageDir | Out-Null

try {
    $PortableRoot = Join-Path $StageDir "YT2MP3-$Version-Windows-x64"
    New-Item -ItemType Directory -Force -Path $PortableRoot | Out-Null

    Copy-Item -Recurse -Force $Vst3Bundle (Join-Path $PortableRoot "YT2MP3.vst3")
    Copy-Item -Force $ExePath (Join-Path $PortableRoot "YT2MP3.exe")
    if (Test-Path (Join-Path $RepoRoot "README.md")) {
        Copy-Item -Force (Join-Path $RepoRoot "README.md") (Join-Path $PortableRoot "README.md")
    }
    if (Test-Path (Join-Path $RepoRoot "LICENSE")) {
        Copy-Item -Force (Join-Path $RepoRoot "LICENSE") (Join-Path $PortableRoot "LICENSE")
    }
    if (Test-Path (Join-Path $RepoRoot "THIRD_PARTY_NOTICES.md")) {
        Copy-Item -Force (Join-Path $RepoRoot "THIRD_PARTY_NOTICES.md") (Join-Path $PortableRoot "THIRD_PARTY_NOTICES.md")
    }

    $InstallNote = @"
YT2MP3 v$Version (Windows x64 Portable)
=======================================

1. Copy "YT2MP3.vst3" to:
   C:\Program Files\Common Files\VST3\YT2MP3.vst3

2. Optionally run "YT2MP3.exe" directly as a Standalone app.

3. Install runtime tools (yt-dlp and ffmpeg) in PATH or configure them in YT2MP3 Settings:
   winget install yt-dlp.yt-dlp Gyan.FFmpeg
"@
    Set-Content -Path (Join-Path $PortableRoot "INSTALL_WINDOWS.txt") -Value $InstallNote -Encoding UTF8

    if (Test-Path $PortableZip) {
        Remove-Item -Force $PortableZip
    }
    Compress-Archive -Path (Join-Path $PortableRoot "*") -DestinationPath $PortableZip -CompressionLevel Optimal
    Write-Host "Created portable archive: $PortableZip"

    # 2. Build Inno Setup Installer (.exe)
    $IsccCandidates = @(
        (Get-Command "ISCC.exe" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -ErrorAction SilentlyContinue),
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "${env:ProgramFiles}\Inno Setup 6\ISCC.exe",
        "C:\ProgramData\chocolatey\bin\ISCC.exe"
    ) | Where-Object { -not [string]::IsNullOrWhiteSpace($_) -and (Test-Path $_) }

    $IsccExe = $IsccCandidates | Select-Object -First 1
    if (-not $IsccExe) {
        throw "Inno Setup 6 (ISCC.exe) not found. Install via 'choco install innosetup' or Inno Setup 6 installer."
    }

    $IssPath = Join-Path $ScriptDir "YT2MP3.iss"
    & $IsccExe `
        "/DMyAppVersion=$Version" `
        "/DArtefactsDir=$ResolvedArtefactsDir" `
        "/DRepoRoot=$RepoRoot" `
        "/DOutDir=$ResolvedOutDir" `
        $IssPath

    if ($LASTEXITCODE -ne 0) {
        throw "ISCC.exe failed with exit code $LASTEXITCODE"
    }

    $SetupExe = Join-Path $ResolvedOutDir "YT2MP3-$Version-Windows-x64-Setup.exe"
    if (-not (Test-Path $SetupExe)) {
        throw "Expected installer was not produced: $SetupExe"
    }
    Write-Host "Created Windows installer: $SetupExe"
}
finally {
    if (Test-Path $StageDir) {
        Remove-Item -Recurse -Force $StageDir -ErrorAction SilentlyContinue
    }
}
