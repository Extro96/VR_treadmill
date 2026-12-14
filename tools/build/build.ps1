param(
    [Parameter(Mandatory = $true)][ValidateSet("firmware", "host")][string]$target,
    [string]$ToolsRoot = "",
    [string]$BuildDirectory = "",
    [ValidateSet("default", "sensor-diag", "bench_real", "bench_simulated", "network_real", "network_simulated", "hub_real", "hub_simulated")][string]$Profile = "default"
)

$ErrorActionPreference = "Stop"
$repo_root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

if ($target -eq "firmware")
{
    $symbols = @{
        "default" = ""
        "sensor-diag" = "CONFIG_BENCH_SENSOR_DIAGNOSTIC=y"
        "bench_real" = "CONFIG_BENCH_REAL=y"
        "bench_simulated" = "CONFIG_BENCH_SIMULATED=y"
        "network_real" = "CONFIG_BENCH_REAL=y"
        "network_simulated" = "CONFIG_BENCH_SIMULATED=y"
        "hub_real" = "CONFIG_BENCH_REAL=y"
        "hub_simulated" = "CONFIG_BENCH_SIMULATED=y"
    }
    $default_build = if ($Profile -eq "default") { "build-esp32-idf611" } else { "build-esp32-$Profile" }
    $build_directory = if ($BuildDirectory -eq "") { "$repo_root/work/$default_build" } else { $BuildDirectory }
    $build_directory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($build_directory)
    $sdkconfig = Join-Path $build_directory "sdkconfig"
    $defaults = @("$repo_root/firmware/sdkconfig.defaults")
    if ($Profile -ne "default")
    {
        $defaults += "$repo_root/firmware/profiles/$Profile.defaults"
    }
    $network_profile = $Profile -in @("network_real", "network_simulated")
    $hub_profile = $Profile -in @("hub_real", "hub_simulated")
    $local_wifi = "$repo_root/firmware/profiles/wifi.local.defaults"
    if ($network_profile -and (Test-Path -LiteralPath $local_wifi -PathType Leaf))
    {
        # Restrict the ignored file to credentials; never echo their values.
        foreach ($wifi_line in Get-Content -LiteralPath $local_wifi)
        {
            if ($wifi_line -notmatch '^\s*(#.*)?$' -and
                $wifi_line -notmatch '^CONFIG_BENCH_WIFI_(SSID|PASSWORD)="[^\r\n]*"$')
            {
                throw "Local Wi-Fi defaults may contain only the two credential settings and comments."
            }
        }
        $defaults += $local_wifi
    }

    function Confirm-FirmwareProfile
    {
        $config = Get-Content -LiteralPath $sdkconfig
        $enabled = @($symbols.Values | Select-Object -Unique | Where-Object { $_ -and $config -contains $_ })
        $required = @(
            "CONFIG_FREERTOS_HZ=1000",
            "CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y",
            "CONFIG_VFS_SUPPORT_IO=y",
            "CONFIG_ESP_CONSOLE_UART_DEFAULT=y",
            "CONFIG_ESP_CONSOLE_UART_BAUDRATE=115200"
        )
        if ($Profile -in @("bench_real", "bench_simulated", "network_real", "network_simulated", "hub_real", "hub_simulated"))
        {
            $required += "CONFIG_FREERTOS_NUMBER_OF_CORES=2"
        }
        if ($network_profile)
        {
            $required += @("CONFIG_BENCH_NETWORK=y", "CONFIG_LWIP_MAX_SOCKETS=4",
                "CONFIG_HTTPD_MAX_REQ_HDR_LEN=512", "CONFIG_HTTPD_MAX_URI_LEN=64",
                "CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM=4", "CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM=8",
                "CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM=8")
            if ($config -contains "CONFIG_HTTPD_QUEUE_WORK_BLOCKING=y" -or
                $config -contains "CONFIG_HTTPD_ENABLE_EVENTS=y" -or
                $config -contains "CONFIG_ESP_WIFI_NVS_ENABLED=y" -or
                $config -contains "CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y")
            {
                throw "sdkconfig enables a forbidden network profile option. Use a fresh -BuildDirectory."
            }
        }

        if ($hub_profile)
        {
            # Network work stays on core 0, away from the I2C owner on core 1.
            $required += @("CONFIG_BENCH_HUB=y", "CONFIG_LWIP_MAX_SOCKETS=10",
                "CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y", "CONFIG_ESP_WIFI_TASK_PINNED_TO_CORE_0=y",
                "CONFIG_LWIP_TCPIP_TASK_AFFINITY_CPU0=y",
                "CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024", "CONFIG_HTTPD_MAX_URI_LEN=128")
            if ($config -contains "CONFIG_ESP_WIFI_NVS_ENABLED=y")
            {
                throw "sdkconfig enables Wi-Fi NVS storage; the hub stores credentials itself. Use a fresh -BuildDirectory."
            }
        }

        if (($enabled -join "") -ne $symbols[$Profile] -or ($Profile -ne "default" -and
            (@($required | Where-Object { $_ -notin $config }).Count -ne 0 -or
             $config -contains "CONFIG_SPIRAM=y")) -or
             (!$network_profile -and $config -contains "CONFIG_BENCH_NETWORK=y") -or
             (!$hub_profile -and $config -contains "CONFIG_BENCH_HUB=y"))
        {
            throw "sdkconfig does not match firmware profile '$Profile'. Use a fresh -BuildDirectory."
        }
    }

    if (Test-Path -LiteralPath $sdkconfig)
    {
        Confirm-FirmwareProfile
    }
    $env:PYTHONDONTWRITEBYTECODE = "1"
    if (-not $env:ESP_IDF_VERSION)
    {
        # idf.py needs ESP_IDF_VERSION ("major.minor") outside the export scripts.
        $version_cmake = Get-Content -LiteralPath "$env:IDF_PATH/tools/cmake/version.cmake" -Raw
        $major = [regex]::Match($version_cmake, 'IDF_VERSION_MAJOR\s+(\d+)').Groups[1].Value
        $minor = [regex]::Match($version_cmake, 'IDF_VERSION_MINOR\s+(\d+)').Groups[1].Value
        if (-not $major -or -not $minor)
        {
            throw "Cannot read the ESP-IDF version from $env:IDF_PATH/tools/cmake/version.cmake."
        }
        $env:ESP_IDF_VERSION = "$major.$minor"
    }
    & "$PSScriptRoot/capture-versions.ps1" -FirmwareOnly
    $idf_python = Join-Path $env:IDF_PYTHON_ENV_PATH "Scripts/python.exe"
    & $idf_python "$env:IDF_PATH/tools/idf.py" --no-ccache -C "$repo_root/firmware" -B $build_directory -D "SDKCONFIG=$sdkconfig" -D "SDKCONFIG_DEFAULTS=$($defaults -join ';')" -D "IDF_TARGET=esp32" build
    if ($LASTEXITCODE -ne 0)
    {
        exit $LASTEXITCODE
    }
    Confirm-FirmwareProfile
    exit 0
}

if ($Profile -ne "default")
{
    throw "-Profile applies only to firmware."
}

$work_root = if ($ToolsRoot -eq "") { Join-Path $repo_root "work" } else { $ToolsRoot }
$idf_tools_path = Join-Path $work_root "idf-tools"
$cmake = Join-Path $idf_tools_path "tools/cmake/3.30.2/bin/cmake.exe"
$ctest = Join-Path $idf_tools_path "tools/cmake/3.30.2/bin/ctest.exe"
$clang = Join-Path $work_root "tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang.exe"
$ninja = Join-Path $idf_tools_path "tools/ninja/1.12.1/ninja.exe"
$build_directory = if ($BuildDirectory -eq "") { "$repo_root/work/build-host" } else { $BuildDirectory }

foreach ($tool in @($cmake, $ctest, $clang, $ninja))
{
    if (!(Test-Path -LiteralPath $tool -PathType Leaf))
    {
        throw "Host tool missing: $tool. Set -ToolsRoot to the host cache described in docs/build.md."
    }
}

& $cmake -S "$repo_root/tests/host" -B $build_directory -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "-DCMAKE_C_COMPILER=$clang" "-DCMAKE_MAKE_PROGRAM=$ninja"
if ($LASTEXITCODE -ne 0)
{
    exit $LASTEXITCODE
}
& $cmake --build $build_directory
if ($LASTEXITCODE -ne 0)
{
    exit $LASTEXITCODE
}
& $ctest --test-dir $build_directory --output-on-failure
exit $LASTEXITCODE
