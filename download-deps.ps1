# Download SenseVoice-Small (int8) model and sherpa-onnx Windows x64 C API runtime DLLs
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$modelDir = Join-Path $root "model"
New-Item -ItemType Directory -Force -Path $modelDir | Out-Null

function Download-File($urls, $dest) {
    if (Test-Path $dest) {
        Write-Host "[Skip] Already exists: $dest"
        return
    }
    foreach ($u in $urls) {
        Write-Host "[Download] $u -> $dest"
        & curl.exe -fL --ssl-no-revoke --connect-timeout 20 -o "$dest.part" $u
        if ($LASTEXITCODE -eq 0 -and (Test-Path "$dest.part")) {
            Move-Item -Force "$dest.part" $dest
            return
        }
        Remove-Item "$dest.part" -Force -ErrorAction SilentlyContinue
    }
    throw "Failed to download $dest from all mirrors."
}

# 1. SenseVoice-Small (int8) ONNX model (~228 MB) & tokens.txt
Download-File @(
    "https://modelscope.cn/api/v1/models/poloniumrock/SenseVoiceSmallOnnx/repo?Revision=master&FilePath=model.int8.onnx",
    "https://huggingface.co/csukuangfj/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-2024-07-17/resolve/main/model.int8.onnx"
) (Join-Path $modelDir "model.int8.onnx")

Download-File @(
    "https://modelscope.cn/api/v1/models/poloniumrock/SenseVoiceSmallOnnx/repo?Revision=master&FilePath=tokens.txt",
    "https://huggingface.co/csukuangfj/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-2024-07-17/resolve/main/tokens.txt"
) (Join-Path $modelDir "tokens.txt")

# 2. sherpa-onnx C API Windows x64 shared libraries (sherpa-onnx-c-api.dll + onnxruntime.dll)
$dll1 = Join-Path $root "sherpa-onnx-c-api.dll"
$dll2 = Join-Path $root "onnxruntime.dll"
if (-not ((Test-Path $dll1) -and (Test-Path $dll2))) {
    $ver = "1.12.23"
    $tarName = "sherpa-onnx-v$ver-win-x64-shared.tar.bz2"
    $tarPath = Join-Path $root $tarName
    Download-File @(
        "https://github.com/k2-fsa/sherpa-onnx/releases/download/v$ver/$tarName",
        "https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/v$ver/$tarName"
    ) $tarPath

    $tmpDir = Join-Path $root "_sherpa_tmp"
    New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
    & tar.exe -xjf $tarPath -C $tmpDir
    if ($LASTEXITCODE -ne 0) { throw "Failed to extract $tarPath" }

    Get-ChildItem -Path $tmpDir -Recurse -Include "sherpa-onnx-c-api.dll","onnxruntime.dll" | ForEach-Object {
        Copy-Item $_.FullName -Destination $root -Force
    }
    Remove-Item $tmpDir -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item $tarPath -Force -ErrorAction SilentlyContinue
}

Write-Host "[Done] All runtime DLLs and SenseVoice-Small int8 model files are ready."
