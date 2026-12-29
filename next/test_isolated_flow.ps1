$ErrorActionPreference = 'Stop'
$temp = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
$root = Join-Path $temp ('imbalance_isolated_flow_' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$captureExe = Join-Path $PSScriptRoot 'ImbalanceLiveCheck.exe'
$auditExe = Join-Path $PSScriptRoot 'ImbalanceFeedAudit.exe'
$replayExe = Join-Path $PSScriptRoot 'ImbalanceStrategyReplay.exe'
$socketExe = Join-Path $PSScriptRoot 'test_flow_socket.exe'
$running = $null

function Get-MockCapture($name, $rows) {
    $dir = Join-Path $root $name
    $stdout = Join-Path $root ($name + '.stdout')
    $stderr = Join-Path $root ($name + '.stderr')
    $script:running = Start-Process -FilePath $captureExe -ArgumentList '--udp', '0', '--seconds', '3', '--out', ('"' + $dir + '"') `
        -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    $null = $running.Handle
    $port = 0
    for ($retry = 0; $retry -lt 40 -and -not $running.HasExited; ++$retry) {
        if ([string](Get-Content -LiteralPath $stdout -Raw) -match 'Listening on 127\.0\.0\.1:(\d+) UDP') {
            $port = [int]$Matches[1]
            break
        }
        Start-Sleep -Milliseconds 50
    }
    if ($port -lt 1024 -or $port -eq 8080) { throw 'Missing isolated UDP receiver' }
    $sender = [Net.Sockets.UdpClient]::new()
    try {
        foreach ($row in $rows) {
            $packet = [Text.Encoding]::ASCII.GetBytes("Message=IMBALANCE,$row")
            if ($sender.Send($packet, $packet.Length, '127.0.0.1', $port) -ne $packet.Length) {
                throw 'Local fixture datagram did not send'
            }
        }
    } finally { $sender.Dispose() }
    if (-not $running.WaitForExit(8000) -or $running.ExitCode -ne 0) {
        throw ('Capture failed: ' + (Get-Content -LiteralPath $stderr -Raw))
    }
    $summary = Get-Content -LiteralPath (Join-Path $dir 'summary.txt') -Raw
    if ($summary -notmatch 'Capture UTC end: (\S+)' -or $summary -notmatch 'FEED COVERAGE UNVERIFIED') {
        throw 'Capture provenance or coverage disclaimer missing'
    }
    $null = $summary -match 'Capture UTC end: (\S+)'
    return @{ Path = (Join-Path $dir 'candidate_snapshot.txt'); Cut = $Matches[1] }
}

function Assert-Replay($exe, $cli, $exit, $pattern, $wire = @()) {
    $lines = & $exe @cli
    $code = $LASTEXITCODE
    $text = $lines -join "`n"
    $observed = @($lines | Where-Object { $_ -like 'Wire: *' } | ForEach-Object { $_.Substring(6) })
    if ($code -ne $exit -or $text -notmatch $pattern -or ($observed -join '|') -cne ($wire -join '|')) {
        throw "Unexpected replay result (code=$code, expected=$exit):`n$text"
    }
}

try {
    $older = 'MarketTime=09:29:57.000,Symbol=AAA.NQ,Side=S,Volume=900,Mmid=Q,AuctionPrice=14.00,Type=O'
    $buy = 'MarketTime=09:29:58.000,Symbol=AAA.NQ,Side=B,Volume=200,Mmid=Q,AuctionPrice=12.34,Type=O'
    $short = 'MarketTime=09:29:58.000,Symbol=BBB.NY,Side=S,Volume=450,Mmid=N,AuctionPrice=22.50,Type=O'
    $other = 'MarketTime=09:29:58.000,Symbol=CCC.NQ,Side=B,Volume=15,Mmid=Q,AuctionPrice=5.00,Type=O'
    $complete = Get-MockCapture 'complete' @($older, $buy, $short, $other)
    $dropped = Get-MockCapture 'dropped' @($older, $buy, $short)

    # Expected market snapshot is defined from the fixture, never copied from the receiver output.
    $settings = Join-Path $root 'settings.ini'
    Set-Content -LiteralPath $settings -Encoding ASCII -Value @(
        'IMBALANCE_PREVIEW_SETTINGS 1', '1 0 2 2', '"" "" "" 2 1 2',
        '"" "" "" "" "" "" "" ""', '"37" "0" "0.10" 0')
    $reference = Join-Path $root 'reference_actual_clock.txt'
    Set-Content -LiteralPath $reference -Encoding ASCII -Value @(
        @($other, $short, $buy) | ForEach-Object { 'CaptureUtc=' + $complete.Cut + ',' + $_ })
    $comparison = & $auditExe $reference $complete.Path $settings
    if ($LASTEXITCODE -ne 0 -or $comparison -notcontains 'CAPTURES MATCH') {
        throw ('UDP capture and expected market fixture differ: ' + ($comparison -join ' '))
    }
    Assert-Replay $replayExe @($complete.Path, $complete.Cut, 'open', '--reference', $reference, '--settings', $settings) 0 `
        '(?s)missing/invalid=0, future=0, stale=0.*BBB\.NY S 37 @ 22\.4 MOCK ACCEPTED.*AAA\.NQ B 37 @ 12\.44 MOCK ACCEPTED'

    # Use only synthetic snapshots with a fixed weekday clock for repeatable Eastern-window tests.
    $cut = '2026-11-25T14:29:59.000Z'
    $arrival = '2026-11-25T14:29:58.000Z'
    $expected = Join-Path $root 'reference_fixed_clock.txt'
    Set-Content -LiteralPath $expected -Encoding ASCII -Value @(
        @($other, $short, $buy) | ForEach-Object { "CaptureUtc=$arrival,$_" })
    foreach ($capture in @($complete, $dropped)) {
        $capture.FixedPath = Join-Path (Split-Path -Parent $capture.Path) 'fixed_test_clock.txt'
        Get-Content -LiteralPath $capture.Path | ForEach-Object { $_ -replace '^CaptureUtc=[^,]+', "CaptureUtc=$arrival" } |
            Set-Content -LiteralPath $capture.FixedPath -Encoding ASCII
    }
    $common = @($cut, 'open', '--reference', $expected, '--settings', $settings, '--window-et', '09:29-09:30',
        '--max-shares', '37', '--max-notional', '1500')
    $submit1 = '/ExecuteOrder?symbol=BBB.NY&limitprice=22.40000000&ordername=Mock%20Short%20Limit%20DAY&shares=37'
    $submit2 = '/ExecuteOrder?symbol=AAA.NQ&limitprice=12.44000000&ordername=Mock%20Buy%20Limit%20DAY&shares=37'
    $number1 = '/GetOrderNumber?requestid=7000001'
    $state1 = '/GetOrderState?ordernumber=MOCK____00000000M17E4C7000001'
    $number2 = '/GetOrderNumber?requestid=7000002'
    $state2 = '/GetOrderState?ordernumber=MOCK____00000000M17E4C7000002'
    $cancel1 = '/CancelOrder?type=ordernumber&ordernumber=MOCK____00000000M17E4C7000001'
    $cancel2 = '/CancelOrder?type=ordernumber&ordernumber=MOCK____00000000M17E4C7000002'

    $partial = Join-Path $root 'ledger_partial'
    Assert-Replay $socketExe (@($complete.FixedPath) + $common + @('--mock-ledger', $partial, '--mock-scenario', 'partial')) 0 `
        '(?s)Mock cancel AAA\.NQ: state=5, position=18.*Mock cancel BBB\.NY: state=5, position=-18.*records=2, review=required.*submissions=2, cancels=2' `
        @($submit1, $number1, $state1, $submit2, $number2, $state2, $state2, $cancel2, $state2, $state1, $cancel1, $state1)
    $entries = Get-Content -LiteralPath (Join-Path $partial 'mock_order_ledger.txt')
    if (@($entries | Where-Object { $_ -match '^CANCEL_FINAL .* 5$' }).Count -ne 2) {
        throw 'Partial-cancel terminal states were not durable'
    }

    $lost = Join-Path $root 'ledger_lost'
    Assert-Replay $socketExe (@($complete.FixedPath) + $common + @('--mock-ledger', $lost, '--mock-scenario', 'lost-lookup')) 1 `
        '(?s)Order number unconfirmed.*Mock lookup after reopen BBB\.NY: state=3; no resend.*submissions=1, cancels=0' `
        @($submit1, $number1, $number1, $state1)
    $entries = Get-Content -LiteralPath (Join-Path $lost 'mock_order_ledger.txt') -Raw
    if ($entries -notmatch '(?s)UNKNOWN.*RESOLVE_ACCEPT' -or $entries -match 'AAA\.NQ') {
        throw 'Truncated lookup did not persist the lock and query-only recovery'
    }

    $stopped = Join-Path $root 'ledger_stop'
    Assert-Replay $socketExe (@($complete.FixedPath) + $common + @('--mock-ledger', $stopped)) 1 `
        '(?s)BLOCKED: Mock run stopped.*records=1, review=required.*submissions=1, cancels=0' `
        @($submit1, $number1, $state1)

    $missing = Join-Path $root 'ledger_missing'
    Assert-Replay $socketExe (@($dropped.FixedPath) + $common + @('--mock-ledger', $missing)) 1 `
        '(?s)missing=1, extra=0, changed=0, ranking=equal.*BLOCKED'
    if (Test-Path -LiteralPath $missing) { throw 'Incomplete source entered the dispatch pipeline' }
    Write-Output 'ISOLATED UDP TO TCP PIPELINE PASSED (4 cases, no production endpoint)'
} finally {
    if ($running -and -not $running.HasExited) {
        $running.Kill()
        $running.WaitForExit()
    }
    $resolved = (Resolve-Path -LiteralPath $root).Path
    if (-not $resolved.StartsWith($temp, [StringComparison]::OrdinalIgnoreCase) -or
        (Split-Path -Leaf $resolved) -notmatch '^imbalance_isolated_flow_[a-f0-9]{32}$') {
        throw 'Unsafe test cleanup path'
    }
    Remove-Item -LiteralPath $resolved -Recurse -ErrorAction Stop
}
