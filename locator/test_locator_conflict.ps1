# Isolated SNAP collision regression. Never deploy this build. Only the mock
# Locator's PID-specific private section is changed, not a live feed or file.
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$fixtures = Join-Path $PSScriptRoot 'fixtures'
$root = Join-Path $repo ("build\locator_conflict_" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
Write-Output "Test folder: $root"
Copy-Item -Path "$PSScriptRoot\*.h","$PSScriptRoot\imbalance_order.cpp",
    "$fixtures\memory_locator.cpp","$fixtures\isolated_gateway.cpp" -Destination $root

# The dummy strategy chooses every eligible row, with a different size from
# fixed mode. Never launch an engine containing a production registration.
$config = "$root\entry_strategy_config.h"
$source = Get-Content -LiteralPath $config -Raw -Encoding UTF8
$empty = 'inline constexpr Strategy installed{};'
if (!$source.Contains($empty)) { throw 'Expected the empty strategy registration' }
$callback = @'
inline std::vector<Pick> select_test_rows(const Snapshot& market) {
    std::vector<Pick> picks;
    for (const auto& row : market.rows)
        if (!row.already_attempted) picks.push_back({row.symbol, 13});
    return picks;
}
inline constexpr Strategy installed{"collision", 100000, select_test_rows};
'@
Set-Content -LiteralPath $config -Encoding ASCII -Value $source.Replace($empty, $callback)
@'
#pragma once
static constexpr const char* ROUTE_LABELS[] = {"SIM"};
static constexpr const char* ROUTE_NAMES_BUY[] = {"SIM_Buy"};
static constexpr const char* ROUTE_NAMES_SELL[] = {"SIM_Sell"};
static constexpr int kLocatorLimitDay = 0;
'@ | Set-Content -LiteralPath "$root\locator_order_types.h" -Encoding ASCII
$vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
$cl = 'cl /nologo /O2 /MT /std:c++17 /utf-8 '
$build = 'call "' + $vc + '" >nul && ' +
    $cl + '/EHa /DIMBALANCE_LOCATOR_LAYOUT_TEST imbalance_order.cpp /Fe:imbalance_order.exe /link /SUBSYSTEM:WINDOWS && ' +
    $cl + '/EHsc memory_locator.cpp /Fe:ImbalanceLocator.exe && ' +
    $cl + '/EHsc isolated_gateway.cpp /Fe:isolated_gateway.exe'
Push-Location -LiteralPath $root
try {
    & $env:ComSpec /d /c $build *> build.log
    if ($LASTEXITCODE) { throw "Build failed: $root\build.log" }
} finally { Pop-Location }

function Start-CollisionFixture([string]$name, [string]$parameters) {
    $options = @{FilePath = "$dir\$name.exe"; WorkingDirectory = $dir; WindowStyle = 'Hidden'
        PassThru = $true; RedirectStandardOutput = "$dir\$name.stdout"; RedirectStandardError = "$dir\$name.stderr"}
    if ($parameters) { $options.ArgumentList = $parameters }
    $proc = Start-Process @options
    $null = $proc.Handle
    $children.Add($proc)
    return $proc
}

function Wait-CollisionLog([string]$file, [string]$pattern) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt 15) {
        foreach ($proc in $children) {
            if ($proc.HasExited) { throw "Premature fixture exit in $dir while waiting for $pattern" }
        }
        if ((Get-Content -LiteralPath "$dir\$file" -ErrorAction SilentlyContinue) -match $pattern) { return }
        Start-Sleep -Milliseconds 60
    }
    throw "Timeout waiting for $pattern in $dir\$file"
}

function Set-MockSnapRow([int]$index, [string]$key, [char]$side, [long]$price) {
    $offset = $index * 0x1000
    $bytes = [Text.Encoding]::ASCII.GetBytes($key + [char]0)
    $view.WriteArray($offset, $bytes, 0, $bytes.Length)
    $view.Write($offset + 0x70, $price)
    $view.Write($offset + 0x69, [byte]$side)
}

function Test-CollisionMode([string]$mode, [string]$sizing, [int]$qty, [int]$id) {
    # Claims and fired records are exe-relative. Isolate the two runs by directory.
    $dir = Join-Path $root $mode
    New-Item -ItemType Directory -Path $dir | Out-Null
    Copy-Item -Path "$root\*.exe" -Destination $dir
    $children = [Collections.Generic.List[Diagnostics.Process]]::new()
    $mapping = $view = $engine = $null
    $oldHash = $env:IMBALANCE_TEST_LOCATOR_SHA256
    try {
        $env:IMBALANCE_TEST_LOCATOR_SHA256 = (Get-FileHash "$dir\ImbalanceLocator.exe").Hash
        Set-Content -LiteralPath "$dir\add.flag" -Value 'mock'
        $gateway = Start-CollisionFixture isolated_gateway
        $locator = Start-CollisionFixture ImbalanceLocator
        Wait-CollisionLog mock.port '^\d+$'
        Wait-CollisionLog ImbalanceLocator.stdout 'ADD QA003\.NY'
        $port = [int](Get-Content -LiteralPath "$dir\mock.port")
        $section = "IMBAL_SNAP_ISOLATED_$($locator.Id)"
        if ($port -le 0 -or $port -eq 8080 -or $port -gt 65535 -or
            $gateway.Path -ne "$dir\isolated_gateway.exe" -or $locator.Path -ne "$dir\ImbalanceLocator.exe" -or
            !((Get-Content -LiteralPath "$dir\ImbalanceLocator.stdout") -contains
                "memory locator ready pid=$($locator.Id) snapshot=$section")) { throw 'Unexpected fixture' }
        $mapping = [IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting($section)
        $view = $mapping.CreateViewAccessor()
        # Same raw key with opposite sides; two source suffixes with conflicting
        # prices. QA003.NY is a valid unrelated row; QA002.NY is not displayed.
        Set-MockSnapRow 0  QA000.NY_NYSE S 1050000000
        Set-MockSnapRow 1  QA001.NY_NYSE B 1051000000
        Set-MockSnapRow 10 QA000.NY_NYSE B 2500000000
        Set-MockSnapRow 11 QA001.NY_ALT  B 2400000000
        if ($gateway.HasExited -or $locator.HasExited) { throw 'Simulation unavailable' }
        $params = "--headless --engine-id w$id --wl-clipboard --wl-source memory --follow-pid $($locator.Id) " +
            "--follow-instance $id --follow-created $($locator.StartTime.ToFileTimeUtc()) --gateway 127.0.0.1:$port " +
            "--track --no-papiorder --window 00:00:00-23:59:59 --shares $sizing --route SIM_Buy --short-route SIM_Sell"
        $engine = Start-CollisionFixture imbalance_order $params
        $engineLog = "logs\order_engine_w$id.log"
        Wait-CollisionLog $engineLog 'TRACK QA003\.NY .*state=Filled'
        $fired = @(Get-Content -LiteralPath "$dir\fired_w$id.txt" | Select-Object -Skip 1)
        $claims = @(Get-ChildItem -LiteralPath "$dir\order_claims" -File | Where-Object { $_.Name -ne 'import-v1' })
        if ($fired.Count -ne 1 -or $fired[0] -ne 'QA003.NY' -or $claims.Count -ne 1) {
            throw "$mode reserved conflicting or undisplayed rows: $fired, claims=$($claims.Count)"
        }
        Write-Output "PASS: $mode port=$port only QA003.NY reserved and filled while both conflicts existed"

        # Remove the conflicts without changing the display list or restarting.
        # Wait for the background index refresh instead of assuming immediate recovery.
        $view.Write(10 * 0x1000, [byte]0)
        $view.Write(11 * 0x1000, [byte]0)
        Wait-CollisionLog $engineLog 'TRACK QA000\.NY .*state=Filled'
        Wait-CollisionLog $engineLog 'TRACK QA001\.NY .*state=Filled'
        Set-Content -LiteralPath "$dir\autotrade_w$id.stop" -Value 'mock'
        if (!$engine.WaitForExit(6000) -or $engine.ExitCode) { throw "$mode did not stop gracefully" }
        $orders = @((Get-Content -LiteralPath "$dir\logs\mock_gw.log") -match ' EXEC ')
        if ($orders.Count -ne 3) { throw "$mode unexpected order count: $($orders.Count)" }
        foreach ($n in 0,1,3) {
            $side = if ($n) {'Buy'} else {'Sell'}
            $expected = " EXEC QA00$n.NY $side $qty @10.5$n [SIM_$side] "
            if (@($orders | Where-Object { $_.Contains($expected) }).Count -ne 1) { throw "Expected once: $expected" }
        }
        Write-Output "PASS: $mode recovered on unique quotes; correct routes, prices, $qty shares, no duplicates"
    } finally {
        $env:IMBALANCE_TEST_LOCATOR_SHA256 = $oldHash
        if ($view) { $view.Dispose() }
        if ($mapping) { $mapping.Dispose() }
        if ($engine -and !$engine.HasExited) { Set-Content -LiteralPath "$dir\autotrade_w$id.stop" -Value 'mock' }
        Set-Content -LiteralPath "$dir\quit.flag" -Value 'mock'
        foreach ($proc in $children) {
            if (!$proc.HasExited -and $proc.ProcessName -ne 'isolated_gateway') { $null = $proc.WaitForExit(6000) }
            if (!$proc.HasExited) { $proc.Kill(); $null = $proc.WaitForExit(3000) }
            $proc.Dispose()
        }
    }
}

Test-CollisionMode fixed 7 7 (500000 + $PID * 2)
Test-CollisionMode strategy 'algo:collision:100000' 13 (500001 + $PID * 2)
