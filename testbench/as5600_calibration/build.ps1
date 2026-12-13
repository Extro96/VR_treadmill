param([string]$BuildDirectory = "$PSScriptRoot/build")
$ErrorActionPreference = "Stop"
$env:IDF_PATH = "C:\esp\v6.1.1\esp-idf"
$env:IDF_TOOLS_PATH = "C:\Espressif\tools"
$env:IDF_PYTHON_ENV_PATH = "C:\Espressif\tools\python\v6.1.1\venv"
$python = "$env:IDF_PYTHON_ENV_PATH/Scripts/python.exe"
# Tool installation is an explicit prerequisite; this script never downloads or flashes.
& "$PSScriptRoot/../../tools/build/capture-versions.ps1" -FirmwareOnly
$BuildDirectory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDirectory)
$sdkconfig = Join-Path $BuildDirectory "sdkconfig"
& $python "$env:IDF_PATH/tools/idf.py" --no-ccache -C $PSScriptRoot -B $BuildDirectory -D IDF_TARGET=esp32 -D "SDKCONFIG=$sdkconfig" build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Get-FileHash "$BuildDirectory/as5600_calibration.bin" -Algorithm SHA256
$provenance = Get-Content "$BuildDirectory/esp-idf/main/provenance.h" -Raw
$manifest = [ordered]@{
    sdk = "ESP-IDF 6.1.1"
    target = "esp32"
    source_sha256 = [regex]::Match($provenance, 'SOURCE_SHA256 "([0-9a-f]{64})"').Groups[1].Value
    sdkconfig_sha256 = (Get-FileHash $sdkconfig -Algorithm SHA256).Hash.ToLowerInvariant()
    artifact_sha256 = (Get-FileHash "$BuildDirectory/as5600_calibration.bin" -Algorithm SHA256).Hash.ToLowerInvariant()
}
$manifest | ConvertTo-Json | Set-Content "$BuildDirectory/build-manifest.json" -Encoding utf8
