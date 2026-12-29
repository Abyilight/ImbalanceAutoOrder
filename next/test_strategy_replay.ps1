$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ('imbalance_strategy_replay_' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$exe = Join-Path $PSScriptRoot 'ImbalanceStrategyReplay.exe'
$candidate = Join-Path $root 'candidate_snapshot.txt'
$reference = Join-Path $root 'independent_mock_snapshot.txt'
$settings = Join-Path $root 'preview_settings.ini'
$cut = '2026-11-25T20:59:06.000Z'
$a = 'CaptureUtc=2026-11-25T20:59:01.000Z,Symbol=AAA.NQ,Side=B,Volume=100,Mmid=Q,AuctionPrice=12.34'
$b = 'CaptureUtc=2026-11-25T20:59:04.000Z,Symbol=BBB.NY,Side=S,Volume=250,Mmid=N,AuctionPrice=22.50'

function Invoke-Replay($arguments, $expectedCode, $pattern) {
    # Malformed input diagnostics use stderr, including unverified venues.
    $ErrorActionPreference='Continue'
    $output = & $exe @arguments 2>&1 | Out-String
    $code = $LASTEXITCODE
    if ($code -ne $expectedCode -or $output -notmatch $pattern) {
        throw ('Unexpected replay result: code=' + $code + ', expected=' + $expectedCode + "`n" + $output)
    }
    if ($expectedCode -eq 1 -and $output -match 'MOCK ACCEPTED|MOCK REJECTED') {
        throw ('Blocked replay produced orders: ' + $output)
    }
}

function Set-CaptureClock($utc) {
    $rows = @($a, $b) | ForEach-Object { $_ -replace '^CaptureUtc=[^,]+', "CaptureUtc=$utc" }
    Set-Content -LiteralPath $candidate -Encoding ASCII -Value $rows
    Set-Content -LiteralPath $reference -Encoding ASCII -Value @($rows[1], $rows[0])
}

try {
    Set-Content -LiteralPath $settings -Encoding ASCII -Value @(
        'IMBALANCE_PREVIEW_SETTINGS 1', '1 0 2 1', '"" "" "" 2 1 1',
        '"" "" "" "" "" "" "" ""', '"37" "0" "0.10" 1')
    Set-Content -LiteralPath $candidate -Encoding ASCII -Value @($a, $b)
    Set-Content -LiteralPath $reference -Encoding ASCII -Value @($b, $a)
    Invoke-Replay @($candidate, $cut, 'close', '--reference', $reference, '--settings', $settings) 0 `
        'BBB\.NY S 37 @ 22\.4 MOCK ACCEPTED'
    Invoke-Replay @($candidate, $cut, 'close', '--settings', $settings) 1 'reference is absent'

    # Replay in a fresh mock ledger using actual executable arguments and production-format protocol paths.
    Set-Content -LiteralPath $settings -Encoding ASCII -Value @(
        'IMBALANCE_PREVIEW_SETTINGS 1', '1 0 2 1', '"" "" "" 2 1 2',
        '"" "" "" "" "" "" "" ""', '"37" "0" "0.10" 1')
    $base = @($candidate, $cut, 'close', '--reference', $reference, '--settings', $settings)
    $limits = @('--window-et', '15:59-16:00', '--max-shares', '37', '--max-notional', '1500')
    $partial = Join-Path $root 'partial'
    Invoke-Replay ($base + $limits + @('--mock-ledger', $partial, '--mock-scenario', 'partial')) 0 `
        '(?s)BBB\.NY short 37 @ 22\.40000000 MOCK TRACKED.*Mock attempt cap reached.*state=5, position=-18.*review=required.*submissions=1, cancels=1'
    $partialLedger = Get-Content -LiteralPath (Join-Path $partial 'mock_order_ledger.txt') -Raw
    if ($partialLedger -notmatch '(?s)DAY 2026-11-25.*RESERVE 0 "BBB\.NY".*CANCEL_TRY.*CANCEL_FINAL.* 5') {
        throw 'Owned partial cancel was not durably recorded'
    }

    $lost = Join-Path $root 'lost'
    Invoke-Replay ($base + $limits + @('--mock-ledger', $lost, '--mock-scenario', 'lost-lookup')) 1 `
        '(?s)Order number unconfirmed.*review=required.*state=3; no resend.*submissions=1, cancels=0'
    $lostLedger = Get-Content -LiteralPath (Join-Path $lost 'mock_order_ledger.txt') -Raw
    if ($lostLedger -notmatch '(?s)UNKNOWN.*RESOLVE_ACCEPT' -or $lostLedger -match 'AAA\.NQ') {
        throw 'Uncertain order did not block the second symbol or persist its recovery'
    }
    $outside = Join-Path $root 'outside'
    Invoke-Replay ($base + @('--mock-ledger', $outside, '--window-et', '15:58-15:59',
        '--max-shares', '37', '--max-notional', '1500')) 1 'Outside the mock Eastern window'
    if (Test-Path -LiteralPath $outside) { throw 'Blocked replay created a ledger directory' }
    Invoke-Replay ($base + @('--mock-ledger', $outside, '--window-et', '15:59-16:00',
        '--max-shares', '36', '--max-notional', '1500')) 1 'maximum shares per order'
    if (Test-Path -LiteralPath $outside) { throw 'Over-share replay created a ledger directory' }
    $budget = Join-Path $root 'budget'
    Invoke-Replay ($base + @('--mock-ledger', $budget, '--window-et', '15:59-16:00',
        '--max-shares', '37', '--max-notional', '500')) 0 `
        '(?s)Skipped BBB\.NY: mock gross notional cap.*AAA\.NQ buy.*submissions=1, cancels=0'
    $multi = Join-Path $root 'multi'
    Set-CaptureClock '2026-11-25T14:29:54.000Z'
    $open = @($candidate, '2026-11-25T14:29:56.000Z', 'open', '--reference', $reference, '--settings', $settings,
        '--window-et', '09:29-09:30', '--max-shares', '37', '--max-notional', '1500')
    Invoke-Replay ($open + @('--mock-ledger', (Join-Path $root 'open_ioc'))) 0 'submissions=2, cancels=0'
    Set-Content -LiteralPath $settings -Encoding ASCII -Value @(
        'IMBALANCE_PREVIEW_SETTINGS 1', '1 0 2 1', '"" "" "" 2 1 2',
        '"" "" "" "" "" "" "" ""', '"37" "0" "0.10" 0')
    Invoke-Replay ($open + @('--mock-ledger', $multi)) 0 `
        '(?s)BBB\.NY short.*AAA\.NQ buy.*records=2, review=required.*submissions=2, cancels=0'
    Set-Content -LiteralPath $settings -Encoding ASCII -Value @(
        'IMBALANCE_PREVIEW_SETTINGS 1', '1 0 2 1', '"" "" "" 2 1 1',
        '"" "" "" "" "" "" "" ""', '"37" "0" "0.10" 1')
    Set-Content -LiteralPath $reference -Encoding ASCII -Value @($b, $a)

    # A missing row below Top N keeps the same ranking but still blocks.
    Set-Content -LiteralPath $candidate -Encoding ASCII -Value $b
    Invoke-Replay @($candidate, $cut, 'close', '--reference', $reference, '--settings', $settings) 1 `
        'missing=1, extra=0, changed=0, ranking=equal'
    Invoke-Replay ($base + $limits + @('--mock-ledger', $outside)) 1 'Independent reference is absent or differs'
    if (Test-Path -LiteralPath $outside) { throw 'Mismatched replay created a ledger directory' }

    # Age 5000 ms is accepted above; age 5001 ms is rejected on a low-ranked row.
    Set-Content -LiteralPath $candidate -Encoding ASCII -Value @(($a -replace '59:01\.000', '59:00.999'), $b)
    Invoke-Replay @($candidate, $cut, 'open', '--reference', $reference, '--settings', $settings) 1 `
        'Candidate capture times: missing/invalid=0, future=0, stale=1'
    Set-Content -LiteralPath $candidate -Encoding ASCII -Value @($a, ($b -replace '59:04\.000', '59:06.001'))
    Invoke-Replay @($candidate, $cut, 'open', '--reference', $reference) 1 'future=1'
    Set-Content -LiteralPath $candidate -Encoding ASCII -Value @(($a -replace '2026-11-25','2026-02-30'), $b)
    Invoke-Replay @($candidate, $cut, 'open', '--reference', $reference) 1 'missing/invalid=1'
    Set-Content -LiteralPath $candidate -Encoding ASCII -Value @($a, ($b -replace 'Volume=250','Volume=251'))
    Invoke-Replay @($candidate, $cut, 'open', '--reference', $reference) 1 'changed=1'

    $closing = @('close', '--reference', $reference, '--settings', $settings,
        '--max-shares', '37', '--max-notional', '1500')
    $early = Join-Path $root 'early'
    Set-CaptureClock '2026-11-27T17:59:59.000Z'
    Invoke-Replay (@($candidate, '2026-11-27T17:59:59.999Z') + $closing +
        @('--mock-ledger', $early, '--window-et', '12:59-13:00')) 0 '(?s)13:00 \(early close\).*submissions=1'
    Invoke-Replay (@($candidate, '2026-11-27T18:00:00.000Z') + $closing +
        @('--mock-ledger', $outside, '--window-et', '12:59-13:00')) 1 'Outside the mock Eastern window'
    Invoke-Replay (@($candidate, '2026-11-27T17:59:59.999Z') + $closing +
        @('--mock-ledger', $outside, '--window-et', '12:59-16:00')) 1 'conflicts with the exchange calendar'
    foreach ($case in @(
        @{ Cut = '2026-11-26T20:59:06.000Z'; Expected = 'market closed' },
        @{ Cut = '2026-11-28T20:59:06.000Z'; Expected = 'market closed' },
        @{ Cut = '2027-07-05T19:59:06.000Z'; Expected = 'market closed' },
        @{ Cut = '2029-01-02T20:59:06.000Z'; Expected = 'No verified US equities calendar' }
    )) {
        Set-CaptureClock $case.Cut
        Invoke-Replay (@($candidate, $case.Cut) + $closing +
            @('--mock-ledger', $outside, '--window-et', '15:59-16:00')) 1 $case.Expected
    }
    if (Test-Path -LiteralPath $outside) { throw 'Unverified calendar or closed window created a ledger directory' }
    $summer = Join-Path $root 'summer'
    Set-CaptureClock '2026-07-01T19:59:04.000Z'
    Invoke-Replay (@($candidate, '2026-07-01T19:59:06.000Z') + $closing +
        @('--mock-ledger', $summer, '--window-et', '15:59-16:00')) 0 '(?s)2026-07-01 09:30-16:00.*submissions=1'
    Set-Content -LiteralPath $settings -Encoding ASCII -Value @(
        'IMBALANCE_PREVIEW_SETTINGS 1', '1 0 2 2', '"" "" "AMEX" 2 1 2',
        '"" "" "" "" "" "" "" ""', '"37" "0" "0.10" 0')
    $amRows=@(
        'CaptureUtc=2026-11-25T20:59:04.000Z,Symbol=ZERO.AM,Side=B,Volume=0,Mmid=A,AuctionPrice=1.00'
        'CaptureUtc=2026-11-25T20:59:04.000Z,Symbol=OK.AM,Side=S,Volume=5,Source=NYSE,Message=Imbalance,AuctionPrice=2.00')
    foreach ($file in @($candidate,$reference)) { Set-Content -LiteralPath $file -Encoding ASCII -Value $amRows }
    Invoke-Replay $base 0 '(?s)accepted=1, rejected=0, invalid quote=1.*OK\.AM S 37'
    Invoke-Replay ($base + $limits + @('--mock-ledger',(Join-Path $root 'close_day'))) 0 '(?s)OK\.AM short 37.*submissions=1'
    $amRows[1]=$amRows[1].Replace('Source=NYSE,Message=Imbalance','Mmid=N')
    Set-Content -LiteralPath $candidate -Encoding ASCII -Value $amRows
    Invoke-Replay $base 2 'Unverified AMEX imbalance identity'
    Write-Output 'STRATEGY REPLAY AND MOCK LEDGER TESTS PASSED (OFFLINE ONLY)'
} finally {
    foreach ($file in @($candidate, $reference, $settings)) {
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file -ErrorAction Stop }
    }
    foreach ($name in @('partial', 'lost', 'budget', 'multi', 'outside', 'early', 'summer','open_ioc','close_day')) {
        $directory = Join-Path $root $name
        $ledger = Join-Path $directory 'mock_order_ledger.txt'
        if (Test-Path -LiteralPath $ledger) { Remove-Item -LiteralPath $ledger }
        if (Test-Path -LiteralPath $directory) { Remove-Item -LiteralPath $directory }
    }
    Remove-Item -LiteralPath $root -ErrorAction Stop
}
