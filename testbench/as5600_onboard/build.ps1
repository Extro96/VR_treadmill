param(
    [string]$BuildDirectory = "",
    [string]$WifiLocal = ""
)
$ErrorActionPreference = "Stop"
$env:IDF_PATH = "C:\esp\v6.1.1\esp-idf"
$env:IDF_TOOLS_PATH = "C:\Espressif\tools"
$env:IDF_PYTHON_ENV_PATH = "C:\Espressif\tools\python\v6.1.1\venv"
$python = "$env:IDF_PYTHON_ENV_PATH/Scripts/python.exe"
& "$PSScriptRoot/../../tools/build/capture-versions.ps1" -FirmwareOnly
$defaults = "$PSScriptRoot/sdkconfig.defaults"
if ($WifiLocal -ne "") {
    $WifiLocal = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($WifiLocal)
    if (-not (Test-Path -LiteralPath $WifiLocal -PathType Leaf)) { throw "Private Wi-Fi defaults file is missing" }
    if ($BuildDirectory -eq "") { $BuildDirectory = Join-Path (Split-Path -Parent $WifiLocal) "build" }
    $defaults = "$defaults;$WifiLocal"
}
if ($BuildDirectory -eq "") { $BuildDirectory = "$PSScriptRoot/build" }
$BuildDirectory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDirectory)
$sdkconfig = Join-Path $BuildDirectory "sdkconfig"
& $python "$env:IDF_PATH/tools/idf.py" --no-ccache -C $PSScriptRoot -B $BuildDirectory -D IDF_TARGET=esp32 -D "SDKCONFIG=$sdkconfig" -D "SDKCONFIG_DEFAULTS=$defaults" build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$provenance = Get-Content "$BuildDirectory/esp-idf/main/provenance.h" -Raw
$manifest = [ordered]@{
    private_credentials = ($WifiLocal -ne "")
    sdk = "ESP-IDF 6.1.1"
    target = "esp32"
    source_sha256 = [regex]::Match($provenance, 'SOURCE_SHA256 "([0-9a-f]{64})"').Groups[1].Value
    sdkconfig_sha256 = (Get-FileHash $sdkconfig -Algorithm SHA256).Hash.ToLowerInvariant()
    artifact_sha256 = (Get-FileHash "$BuildDirectory/as5600_onboard.bin" -Algorithm SHA256).Hash.ToLowerInvariant()
}
$manifest | ConvertTo-Json | Set-Content "$BuildDirectory/build-manifest.json" -Encoding utf8
$manifest
