# Reproducible two-process integration test. All executables, settings, logs
# and state are built/created in a NEW directory, never in the live folder.
$ErrorActionPreference = 'Stop'
$src = $PSScriptRoot
$repo = Split-Path -Parent $src
$fixtures = Join-Path $PSScriptRoot 'fixtures'
$dir = Join-Path $repo ("build\multi_locator_{0}_{1}" -f (Get-Date -Format 'yyyyMMdd_HHmmss_fff'),$PID)
New-Item -ItemType Directory -Path $dir,"$dir\a","$dir\b","$dir\logs" | Out-Null
Write-Output "Test folder: $dir"
Copy-Item -Path "$src\*.h","$src\imbalance_order.cpp","$fixtures\memory_locator.cpp","$fixtures\isolated_gateway.cpp" -Destination $dir
$vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
$build = "call `"$vc`" >nul && cl /nologo /O2 /MT /EHa /std:c++17 /utf-8 /DIMBALANCE_LOCATOR_LAYOUT_TEST imbalance_order.cpp /Fe:imbalance_order.exe /link /SUBSYSTEM:WINDOWS && " +
    'cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 memory_locator.cpp /Fe:ImbalanceLocator.exe && ' +
    'cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 isolated_gateway.cpp /Fe:isolated_gateway.exe'
Push-Location $dir
try {
    & $env:ComSpec /c $build *> build.log
    if ($LASTEXITCODE) { throw "Build failed: $dir\build.log" }
} finally { Pop-Location }

$children = [Collections.Generic.List[Diagnostics.Process]]::new()
function Start-Fixture([string]$name, [string]$work, [string]$tag, [string]$parameters) {
    $options = @{FilePath = "$dir\$name.exe"; WorkingDirectory = $work; WindowStyle = 'Hidden'
        PassThru = $true; RedirectStandardOutput = "$dir\$tag.stdout"; RedirectStandardError = "$dir\$tag.stderr"}
    if ($parameters) { $options.ArgumentList = $parameters }
    $child = Start-Process @options
    $null = $child.Handle
    $children.Add($child)
    return $child
}
function Read-Fixture([string]$file) {
    if (Test-Path -LiteralPath "$dir\$file") { Get-Content -LiteralPath "$dir\$file" }
}
function Set-TestFlag([string]$name) { Set-Content -LiteralPath "$dir\$name" -Value 'mock' -Encoding ASCII }
function Assert-Fixture([bool]$ok, [string]$label) {
    if (!$ok) { throw "FAIL: $label" }
    Write-Output "PASS: $label"
}
function Wait-Fixture([scriptblock]$condition, [string]$label) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt 15) {
        if (& $condition) { Write-Output "PASS: $label"; return }
        Start-Sleep -Milliseconds 60
    }
    throw "Timeout: $label"
}
function Start-TestEngine($locator, $number, $shares, $tag, $creation) {
    if ($port -le 0 -or $port -eq 8080 -or $port -gt 65535 -or $gateway.HasExited -or
        $locator.HasExited -or $locator.Path -ne "$dir\ImbalanceLocator.exe") { throw 'Invalid fixture' }
    $parameters = "--headless --engine-id w$number --wl-clipboard --wl-source memory --follow-pid $($locator.Id) " +
        "--follow-instance $number --follow-created $creation --gateway 127.0.0.1:$port --no-papiorder --track " +
        "--shares $shares --route SIM_$($tag)_Buy --short-route SIM_$($tag)_Sell"
    Start-Fixture imbalance_order $dir $tag $parameters
}
$one = 100000 + $PID * 3
$two = $one + 1
$gwlog = 'logs\mock_gw.log'
$logA = "logs\order_engine_w$one.log"
$logB = "logs\order_engine_w$two.log"
$oldHash = $env:IMBALANCE_TEST_LOCATOR_SHA256
try {
    $env:IMBALANCE_TEST_LOCATOR_SHA256 = (Get-FileHash "$dir\ImbalanceLocator.exe").Hash
    Set-TestFlag mock_open_orders.flag
    $gateway = Start-Fixture isolated_gateway $dir gw
    Wait-Fixture { (Read-Fixture mock.port) -match '^\d+$' } 'exclusive loopback mock is ready'
    $port = [int](Read-Fixture mock.port)
    # Both private snapshots contain QA000..009. Only the displayed rows differ.
    Set-TestFlag b\remove.flag
    Set-TestFlag b\add.flag
    $a = Start-Fixture ImbalanceLocator "$dir\a" locatorA
    $b = Start-Fixture ImbalanceLocator "$dir\b" locatorB
    Wait-Fixture { ((Read-Fixture locatorA.stdout) -match 'memory locator ready') -and
        ((Read-Fixture locatorB.stdout) -match 'ADD QA003.NY') } 'two different simulated display sets'
    $wrong = Start-TestEngine $a ($two + 1) 5 wrong 1
    Assert-Fixture ($wrong.WaitForExit(5000) -and $wrong.ExitCode -ne 0 -and
        !(Test-Path "$dir\engine_w$($two+1).pid")) 'wrong Locator creation stamp rejected before startup'
    $engineA = Start-TestEngine $a $one 7 A $a.StartTime.ToFileTimeUtc()
    $engineB = Start-TestEngine $b $two 13 B $b.StartTime.ToFileTimeUtc()
    Wait-Fixture { ((Read-Fixture $logA) -match 'TRACK QA001.NY .*state=Accepted') -and
        ((Read-Fixture $logB) -match 'TRACK QA003.NY .*state=Accepted') -and
        ((Read-Fixture $gwlog) -match ' EXEC QA000.NY ') } 'both strategies submit and track concurrently'
    $duplicate = Start-TestEngine $a ($two + 1) 5 duplicate $a.StartTime.ToFileTimeUtc()
    Assert-Fixture ($duplicate.WaitForExit(5000) -and $duplicate.ExitCode -ne 0) 'same source cannot be bound to a third engine'
    $orders = @((Read-Fixture $gwlog) -match ' EXEC ')
    Assert-Fixture ($orders.Count -eq 3 -and @($orders -match ' EXEC QA000.NY Sell ').Count -eq 1 -and
        @($orders -match ' EXEC QA001.NY Buy 7 .*SIM_A_Buy').Count -eq 1 -and
        @($orders -match ' EXEC QA003.NY Buy 13 .*SIM_B_Buy').Count -eq 1) 'different routes and sizes; overlapping symbol sent once'
    $recordA = @(Read-Fixture "fired_w$one.txt")
    $recordB = @(Read-Fixture "fired_w$two.txt")
    Assert-Fixture ($recordA -contains 'QA001.NY' -and $recordB -contains 'QA003.NY' -and
        $recordA -notcontains 'QA003.NY' -and $recordB -notcontains 'QA001.NY' -and
        (($recordA -contains 'QA000.NY') -xor ($recordB -contains 'QA000.NY'))) 'separate durable records'
    Set-TestFlag a\remove.flag
    Wait-Fixture { (Read-Fixture $logA) -match 'CANCEL QA001.NY .*Success=true' } 'only A cancels its own removed symbol'
    Set-TestFlag "autotrade_w$one.stop"
    Assert-Fixture ($engineA.WaitForExit(6000) -and $engineA.ExitCode -eq 0 -and !$engineB.HasExited) 'stopping A leaves B running'
    Set-TestFlag b\series.flag
    Wait-Fixture { @((Read-Fixture $gwlog) -match ' EXEC QA00[4-9].NY Buy 13 .*SIM_B_Buy').Count -eq 6 } 'B continues on six new signals'
    Set-TestFlag b\quit.flag
    Assert-Fixture ($b.WaitForExit(5000)) 'B source exited'
    Wait-Fixture { (Read-Fixture $logB) -match 'reason=Locator process exited' } 'B blocks instead of switching to A'
    Set-TestFlag "autotrade_w$two.stop"
    Assert-Fixture ($engineB.WaitForExit(6000) -and $engineB.ExitCode -eq 0) 'B stops gracefully'
    $log = @(Read-Fixture $gwlog)
    $rid = (($orders -match ' EXEC QA001.NY ')[0] -split 'rid=')[1]
    Assert-Fixture (@($log -match ' EXEC ').Count -eq 9 -and @($log -match ' CANCEL ').Count -eq 1 -and
        @($log -match " CANCEL order=MOCK_$rid result=accepted").Count -eq 1 -and
        !($log -match 'QA002|FLATTEN') -and !((Read-Fixture $logB) -match ' CANCEL ')) 'no cross-cancel, unfiltered entry or resend'
} finally {
    $env:IMBALANCE_TEST_LOCATOR_SHA256 = $oldHash
    foreach ($id in $one,$two,($two+1)) { if (Test-Path "$dir\engine_w$id.pid") { Set-TestFlag "autotrade_w$id.stop" } }
    foreach ($folder in 'a','b') { Set-TestFlag "$folder\quit.flag" }
    foreach ($child in $children) {
        if (!$child.HasExited -and $child.ProcessName -ne 'isolated_gateway') { $null = $child.WaitForExit(6000) }
        if (!$child.HasExited) { $child.Kill(); $null = $child.WaitForExit(3000) }
        $child.Dispose()
    }
}
