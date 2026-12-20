# Build VoiceType.exe with MinGW-w64 / w64devkit (g++ + windres)
param(
    [string]$ToolchainBin = ""
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

if ($ToolchainBin -and (Test-Path $ToolchainBin)) {
    $env:PATH = "$ToolchainBin;$env:PATH"
}

$gpp = Get-Command g++ -ErrorAction SilentlyContinue
$windres = Get-Command windres -ErrorAction SilentlyContinue
if (-not $gpp -or -not $windres) {
    throw "g++ / windres not found in PATH. Install w64devkit or MinGW-w64 and pass -ToolchainBin <path-to-bin>."
}

Write-Host "[1/2] Compiling resource icon (VoiceType.rc)..."
& $windres.Source VoiceType.rc -O coff -o VoiceType.res
if ($LASTEXITCODE -ne 0) { throw "windres failed with exit code $LASTEXITCODE" }

Write-Host "[2/2] Compiling VoiceType.exe (C++17, native Win32)..."
& $gpp.Source -std=c++17 -Os -s -municode -mwindows -static-libgcc -static-libstdc++ `
    VoiceType.cpp VoiceType.res -o VoiceType.exe `
    -luser32 -lgdi32 -lgdiplus -lshell32 -lwinmm -ladvapi32 -lole32 -lpsapi
if ($LASTEXITCODE -ne 0) { throw "g++ failed with exit code $LASTEXITCODE" }

Remove-Item VoiceType.res -Force -ErrorAction SilentlyContinue
Get-Item VoiceType.exe | Select-Object Name, Length, LastWriteTime
Write-Host "[Done] Built VoiceType.exe successfully."
