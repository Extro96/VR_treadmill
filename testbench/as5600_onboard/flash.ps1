[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string]$BuildDirectory,
    [ValidateSet('COM3')]
    [string]$Port = 'COM3',
    [switch]$Execute,
    [switch]$ConfirmSafeState
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath "$PSScriptRoot/../..").Path
$contractPath = Join-Path $root 'docs/hardware/as5600-com3.json'
$contract = Get-Content -Raw -LiteralPath $contractPath | ConvertFrom-Json
$python = 'C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe'
$runner = Join-Path $root 'tools/my_agents/scripts/firmware.py'
$build = (Resolve-Path -LiteralPath $BuildDirectory).Path
$manifest = Get-Content -Raw -LiteralPath (Join-Path $build 'build-manifest.json') | ConvertFrom-Json

if ($Execute -and -not $ConfirmSafeState) {
    throw 'Confirm that the passive bench is stationary and safe to reset with -ConfirmSafeState.'
}
if ($manifest.target -cne $contract.platform.target -or $manifest.sdk -cne 'ESP-IDF 6.1.1' -or
    $manifest.private_credentials -ne $true) {
    throw 'Select an ESP-IDF 6.1.1 build provisioned for the bench Wi-Fi network.'
}

$app = Join-Path $build 'as5600_onboard.bin'
$elf = Join-Path $build 'as5600_onboard.elf'
$table = Join-Path $build 'partition_table/partition-table.bin'
$sourceManifest = Join-Path $build 'esp-idf/main/source-manifest.txt'
$rollback = Join-Path $root 'work/calibration-v2-20261206/as5600_calibration.bin'
$expectedRollback = '2686b055798d881cad1e2a6474be21e0e88975242d7300258dd92b26280e1509'

if ((Get-FileHash -LiteralPath $app).Hash -ne $manifest.artifact_sha256 -or
    (Get-FileHash -LiteralPath $sourceManifest).Hash -ne $manifest.source_sha256 -or
    (Get-FileHash -LiteralPath (Join-Path $build 'sdkconfig')).Hash -ne $manifest.sdkconfig_sha256) {
    throw 'The build files do not match the recorded manifest.'
}
if ((Get-FileHash -LiteralPath $rollback).Hash -ne $expectedRollback) {
    throw 'The archived calibration recovery image does not match its reviewed SHA-256.'
}

$evidenceId = [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ') + '-' + [Guid]::NewGuid().ToString('N')
$run = Join-Path $root "work/as5600-flash/$evidenceId"
New-Item -ItemType Directory -Path $run | Out-Null
$workflowPath = Join-Path $run 'workflow.json'
$workflow = [ordered]@{
    schema_version = 1
    timeout_seconds = 120
    artifacts = @{ app = $app; elf = $elf; partition_table = $table }
}
$workflow | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $workflowPath -Encoding utf8

$runnerArgs = @(
    $runner, 'flash', '--contract', $contractPath, '--workflow', $workflowPath,
    '--project-root', $root, '--port', $Port, '--board-id', $contract.board.id,
    '--board-revision', $contract.board.revision, '--confirm-safe-state'
)
$plan = Join-Path $run 'plan'
& $python @runnerArgs --evidence $plan
if ($LASTEXITCODE -ne 0) { throw "The app-only plan failed. Evidence: $run" }
Get-Content -LiteralPath (Join-Path $plan 'flash-plan.json')

if ($Execute) {
    $identity = & $python -m esptool --chip esp32 --port $Port --no-stub flash-id 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0 -or $identity -notmatch 'ESP32-D0WD-V3 \(revision v3\.1\)' -or
        $identity -notmatch 'Detected flash size:\s*4MB' -or $identity -notmatch 'Device:\s*4016') {
        throw "The detected chip or flash does not match the bench contract on $Port."
    }

    $security = & $python -m espefuse --chip esp32 --port $Port summary FLASH_CRYPT_CNT ABS_DONE_0 ABS_DONE_1 UART_DOWNLOAD_DIS 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0 -or $security -notmatch '(?s)FLASH_CRYPT_CNT[^=]+?=\s*0\s' -or
        $security -notmatch '(?m)^ABS_DONE_0[^=]+?=\s*False\s' -or
        $security -notmatch '(?m)^ABS_DONE_1[^=]+?=\s*False\s' -or
        $security -notmatch '(?m)^UART_DOWNLOAD_DIS[^=]+?=\s*False\s') {
        throw "The flash encryption, secure-boot or UART state is incompatible on $Port."
    }

    $delivery = Join-Path $run 'delivery'
    & $python @runnerArgs --evidence $delivery --execute
    if ($LASTEXITCODE -ne 0) { throw "App-only flash failed. Evidence: $run" }
    Write-Output "Application programmed and verified. Evidence: $delivery"
}
