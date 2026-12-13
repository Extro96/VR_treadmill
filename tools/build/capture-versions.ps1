param(
    [string]$ToolsRoot = "",
    [string]$GitExecutable = "git",
    [switch]$FirmwareOnly
)

$ErrorActionPreference = "Stop"
$repo_root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$sdk_pin = Import-PowerShellDataFile -LiteralPath "$PSScriptRoot/esp-idf-6.1.1.psd1"

function Confirm-ToolVersion
{
    param([string]$Executable, [string[]]$Arguments, [string]$Expected)

    $version_output = & $Executable @Arguments
    if (($LASTEXITCODE -ne 0) -or ($version_output -notcontains $Expected))
    {
        throw "Expected '$Expected' from $Executable. Observed: $version_output"
    }
    Write-Output $Expected
}

# Configure this process from the installed SDK and pinned tool directories.
# The EIM PowerShell profile can change the IDE selection, so do not source it.
if (!$env:IDF_PATH) { $env:IDF_PATH = 'C:/esp/v6.1.1/esp-idf' }
if (!$env:IDF_TOOLS_PATH) { $env:IDF_TOOLS_PATH = 'C:/Espressif/tools' }
if (!$env:IDF_PYTHON_ENV_PATH)
{
    $env:IDF_PYTHON_ENV_PATH = Join-Path $env:IDF_TOOLS_PATH 'python/v6.1.1/venv'
}

$sdk_directories = foreach ($relative_path in $sdk_pin.ToolDirectories)
{
    $directory = Join-Path $env:IDF_TOOLS_PATH $relative_path
    if (!(Test-Path -LiteralPath $directory -PathType Container))
    {
        throw "Pinned SDK tool directory missing: $directory. Set IDF_TOOLS_PATH to the ESP-IDF v6.1.1 tool cache."
    }
    $directory
}
$env:Path = ($sdk_directories + $env:Path) -join [IO.Path]::PathSeparator

$idf_python = Join-Path $env:IDF_PYTHON_ENV_PATH "Scripts/python.exe"
$idf_script = Join-Path $env:IDF_PATH "tools/idf.py"
foreach ($tool in @($idf_python, $idf_script))
{
    if (!(Test-Path -LiteralPath $tool -PathType Leaf))
    {
        throw "SDK tool missing: $tool. Check IDF_PATH and IDF_PYTHON_ENV_PATH."
    }
}

Confirm-ToolVersion $GitExecutable @("-C", $env:IDF_PATH, "rev-parse", "HEAD") $sdk_pin.SdkCommit
Confirm-ToolVersion $idf_python @($idf_script, "--version") $sdk_pin.SdkVersion
Confirm-ToolVersion $idf_python @("--version") $sdk_pin.PythonVersion
Confirm-ToolVersion "cmake.exe" @("--version") $sdk_pin.CMakeVersion
Confirm-ToolVersion "ninja.exe" @("--version") $sdk_pin.NinjaVersion
Confirm-ToolVersion "xtensa-esp-elf-gcc.exe" @("--version") $sdk_pin.GccVersion

if ($FirmwareOnly)
{
    return
}

$work_root = if ($ToolsRoot -eq "") { Join-Path $repo_root "work" } else { $ToolsRoot }
$llvm_bin = Join-Path $work_root "tools/llvm-mingw-20240619-ucrt-x86_64/bin"
& (Join-Path $work_root "idf-tools/tools/cmake/3.30.2/bin/cmake.exe") --version
if ($LASTEXITCODE -ne 0) { throw "Cannot resolve the host CMake version." }
& (Join-Path $work_root "idf-tools/tools/ninja/1.12.1/ninja.exe") --version
if ($LASTEXITCODE -ne 0) { throw "Cannot resolve the host Ninja version." }
& (Join-Path $llvm_bin "clang.exe") --version
if ($LASTEXITCODE -ne 0) { throw "Cannot resolve the host Clang version." }
& (Join-Path $llvm_bin "clang-format.exe") --version
if ($LASTEXITCODE -ne 0) { throw "Cannot resolve the host clang-format version." }
& $idf_python -m pip --disable-pip-version-check list --format=freeze
if ($LASTEXITCODE -ne 0) { throw "Cannot list SDK Python packages." }
