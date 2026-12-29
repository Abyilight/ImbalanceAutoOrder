$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ('imbalance_live_check_test_' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$exe = Join-Path $PSScriptRoot 'ImbalanceLiveCheck.exe'
$audit = Join-Path $PSScriptRoot 'ImbalanceFeedAudit.exe'
$process = $null

function Start-Capture($mode, $value, $name, $seconds = 3) {
    $output = Join-Path $root $name
    $arguments = $mode, ('"' + $value + '"'), '--seconds', $seconds, '--out', ('"' + $output + '"')
    $running = Start-Process -FilePath $exe -ArgumentList $arguments -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput (Join-Path $root ($name + '.stdout')) `
        -RedirectStandardError (Join-Path $root ($name + '.stderr'))
    # Keep the process handle so Windows PowerShell can read ExitCode after exit.
    $null = $running.Handle
    return $running
}

function Wait-Ready($running, $name, $pattern) {
    $file = Join-Path $root ($name + '.stdout')
    for ($i = 0; $i -lt 40; $i++) {
        $content = [string](Get-Content -LiteralPath $file -Raw)
        if ($content -match $pattern) { return $Matches[0] }
        if ($running.HasExited) { break }
        Start-Sleep -Milliseconds 50
    }
    throw ('Capture did not report ready: ' + $name)
}

function Assert-Exit($running, $expected) {
    if (-not $running.WaitForExit(8000)) { throw 'Timed out waiting for the capture to finish' }
    if ($running.ExitCode -ne $expected) {
        Get-ChildItem -LiteralPath $root -File -Filter '*.stderr' | ForEach-Object { Get-Content -LiteralPath $_.FullName }
        throw ('Unexpected capture exit: actual ' + $running.ExitCode + ' expected ' + $expected)
    }
}

function Invoke-Audit($reference, $candidate, $expected) {
    # Windows PowerShell wraps native stderr in ErrorRecords; test the exit code and text.
    $ErrorActionPreference = 'Continue'
    $actual = & $audit $reference $candidate 2>&1
    if ($LASTEXITCODE -ne $expected) {
        throw ("Unexpected audit exit: actual $LASTEXITCODE expected ${expected}: " + ($actual -join ' '))
    }
    return ($actual -join "`n")
}

function Test-AuctionSummary {
    $path = Join-Path $root 'synthetic.jsonl'
    $rows = @(
        @{event='run_started'}
        @{event='live_scheduled';first_start_et='09:25:00';first_entry_end_et='09:30:00'}
        @{event='schedule_preflight';trading_day_et='2026-12-18'}
        @{event='schedule_templates_verified';client_start_changed='true'}
        @{event='live_day_started';held_claims='1'}
        @{event='effective_plan';entry_margin_ms='100';rerank='true';fresh_top='true';budget_top='false';shares='100';fill_shares='50';cushion_abs='0'}
        @{event='gateway_request';attempt='1';leg='entry';target='/ExecuteOrder?private'}
        @{event='gateway_reply';attempt='1';leg='entry';target='/GetOrderNumber?private';status='400';framed='true'}
        @{event='gateway_reply';attempt='1';leg='entry';target='/GetOrderState?private';status='200';elapsed_ms='5'}
        @{event='gateway_request';attempt='1';leg='exit';target='/ExecuteOrder?private'}
        @{event='order_result';attempt='1';result='accepted'}
        @{event='auction_exit_result';attempt='1';result='unknown';detail='Order state unconfirmed. private'}
        @{event='gateway_reply';attempt='2';leg='entry';target='/GetOrderNumberOther?private'}
        @{event='order_result';attempt='2';result='unknown';detail='Order lookup timed out. private'}
        @{event='order_result';attempt='3';result='blocked';stale_unsent='true'}
        @{event='order_result';attempt='4';result='unknown';detail='Order number unconfirmed. private'}
        @{event='order_result';attempt='5';result='unknown';detail='No confirmed request receipt. private'}
        @{event='order_result';attempt='6';result='unknown';detail='private'}
        @{event='entry_skip_summary';unit='row_checks';near_expiry='17';quote_stale='5';stale_unsent_subset='1';rank_changed='6'}
        @{event='elapsed_windows_skipped';count='2';next_window='close1'}
        @{event='window_started';window_id='open1';strategy='64'}
        @{event='window_started';window_id='open2';strategy='12'}
        @{event='effective_plan';window_id='close1';strategy='2';entry_order_type='Limit DAY';later_exit_class='880'}
        @{event='order_result';window_id='close2';strategy='3';entry_order_type='Limit IOC';result='rejected'}
        @{event='effective_plan';window_id='private';strategy='private';entry_order_type='private';later_exit_class='private'}
        @{event='elapsed_windows_skipped';count='private';next_window='private'}
        @{event='rejection_lookup_failed';reason='blotter_identity'}
        @{event='run_ended'}
    )
    $start = [datetime]::new(2026,12,18,14,23,0)
    $lines = for ($i=0; $i -lt $rows.Count; ++$i) {
        $row = $rows[$i]
        $row.seq = 1+$i
        $row.utc = $start.AddMilliseconds(60*$i).ToString("yyyy-MM-dd'T'HH:mm:ss.fff'Z'",[Globalization.CultureInfo]::InvariantCulture)
        $row.symbol = 'MOCK.NQ'
        $row.user = $row.account = $row.order_number = $row.request_id = $row.body = $row.reply_sample = 'private'
        ConvertTo-Json $row -Compress
    }
    $lines | Set-Content -LiteralPath $path -Encoding ASCII
    $scriptFile = Join-Path $PSScriptRoot 'Read-AuctionLog.ps1'
    $report = (& $scriptFile -Path $path) -join [Environment]::NewLine
    foreach ($required in 'first_start_et=09:25:00','client_start_changed=true','entry_margin_ms=100','rerank=true',
            'skipped_windows=2 next_window=close1','window_id=open1 strategy=64','window_id=open2 strategy=12',
            'window_id=close1 strategy=2 entry_order_type=Limit DAY','later_exit_class=880',
            'window_id=close2 strategy=3 entry_order_type=Limit IOC','rejection_lookup_failed symbol=MOCK.NQ reason=blotter_identity',
            'Fill share limit is below','outside this run','near_expiry=17','rank_changed=6','stale_unsent=true',
            'operation=GetOrderNumber','operation=GetOrderState','Order state unconfirmed.','Order lookup timed out.',
            'Order number unconfirmed.','No confirmed request receipt.','Order result unknown.',
            'REVIEW:','unreadable=0 sequence_discontinuities=0') {
        if (!$report.Contains($required)) { throw "Missing log summary: $required" }
    }
    if ($report -match 'private|GetOrderNumberOther|request_id|order_number|reply_sample|body=|target=' -or
        $report -notmatch 'order_result .*result=accepted .*request_to_result_ms=240' -or
        $report -notmatch 'auction_exit_result .*request_to_result_ms=120' -or
        [regex]::Matches($report,'request_to_result_ms=').Count -ne 2) { throw 'Reply summary privacy or timing' }
    # Do not correlate over a broken row, a gap, or backwards wall time.
    foreach ($middle in 'not-json',$lines[8]) {
        $rows[10].seq=8
        @($lines[6],$middle,(ConvertTo-Json $rows[10] -Compress)) | Set-Content -LiteralPath $path -Encoding ASCII
        if ((& $scriptFile -Path $path) -match 'request_to_result_ms=') { throw 'Timing crossed a discontinuity' }
    }
    $rows[10].utc=$rows[0].utc
    @($lines[6],(ConvertTo-Json $rows[10] -Compress)) | Set-Content -LiteralPath $path -Encoding ASCII
    if ((& $scriptFile -Path $path) -match 'request_to_result_ms=') { throw 'Backwards time' }
    Write-Output 'R54 AUCTION LOG SUMMARY PASSED (synthetic only)'
    Write-Output 'R64 FOUR WINDOW LOG SUMMARY PASSED (synthetic only)'
}

$one = 'Message=IMBALANCE,MarketTime=09:28:59.100,Symbol=AAA.NQ,Side=B,Volume=250,Mmid=Q,AuctionPrice=10.5'
$two = 'MarketTime=09:28:59.050,Symbol=AAA.NQ,Side=S,Volume=350,Mmid=Q,AuctionPrice=10.4,Status=A'
$three = 'MarketTime=09:28:59.200,Symbol=BBB.NY,Side=B,Volume=700,Mmid=N,PairedVolume=400,Type=O'
$native = 'Message=Imbalance,' + $three.Replace('Mmid=N','Source=NYSE')

try {
    Test-AuctionSummary
    $auditRef = Join-Path $root 'audit-reference.txt'
    $auditCandidate = Join-Path $root 'audit-candidate.txt'
    Set-Content -LiteralPath $auditRef -Value $three -Encoding ASCII
    Set-Content -LiteralPath $auditCandidate -Value $native -Encoding ASCII
    if ((Invoke-Audit $auditRef $auditCandidate 0) -notmatch 'CAPTURES MATCH') {
        throw 'Source and Mmid must yield the same snapshot'
    }
    $untagged = $one -replace '^Message=IMBALANCE,', ''
    Set-Content -LiteralPath $auditRef -Value $one -Encoding ASCII
    Set-Content -LiteralPath $auditCandidate -Value $untagged -Encoding ASCII
    if ((Invoke-Audit $auditRef $auditCandidate 0) -notmatch 'CAPTURES MATCH') {
        throw 'Audit must accept normalized snapshots without Message'
    }
    $noTime = $untagged -replace '^MarketTime=[^,]+,', ''
    Set-Content -LiteralPath $auditRef -Value $noTime -Encoding ASCII
    Set-Content -LiteralPath $auditCandidate -Value $noTime -Encoding ASCII
    if ((Invoke-Audit $auditRef $auditCandidate 0) -notmatch 'CAPTURES MATCH') {
        throw 'Audit must accept snapshots without MarketTime'
    }
    Set-Content -LiteralPath $auditRef -Value $one -Encoding ASCII
    Set-Content -LiteralPath $auditCandidate -Value ($one -replace 'Message=IMBALANCE','Message=QUOTE') -Encoding ASCII
    if ((Invoke-Audit $auditRef $auditCandidate 2) -notmatch 'Candidate: .*Message must be IMBALANCE') {
        throw 'Audit did not diagnose the non-imbalance candidate'
    }
    if ((Invoke-Audit $auditCandidate $auditRef 2) -notmatch 'Reference: .*Message must be IMBALANCE') {
        throw 'Audit did not diagnose the non-imbalance reference'
    }
    foreach ($invalidTime in @('24:00:00.000','09:60:00.000','09:29:60.000','09:29:59.XYZ')) {
        $badTime = $untagged -replace '09:28:59\.100', $invalidTime
        Set-Content -LiteralPath $auditRef -Value $badTime -Encoding ASCII
        Set-Content -LiteralPath $auditCandidate -Value $badTime -Encoding ASCII
        if ((Invoke-Audit $auditRef $auditCandidate 2) -notmatch 'Reference: .*Invalid MarketTime') {
            throw "Audit did not diagnose matching invalid MarketTime: $invalidTime"
        }
    }
    $rows = 1..42 | ForEach-Object { 'Symbol=SYM{0:00}.NQ,Side=B,Volume=10,Mmid=Q' -f $_ }
    Set-Content -LiteralPath $auditRef -Value $rows -Encoding ASCII
    Set-Content -LiteralPath $auditCandidate -Value ($rows -replace 'Volume=10', 'Volume=20') -Encoding ASCII
    $report = Invoke-Audit $auditRef $auditCandidate 1
    if ($report -notmatch 'Symbols with field differences: 42' -or $report -notmatch 'SYM40\.NQ: Volume' -or
        $report -match 'SYM4[12]\.NQ: Volume' -or $report -notmatch '\.\.\. \(2 more symbols with field differences\)') {
        throw 'Audit misreported the truncated field differences'
    }
    function Assert-UpdateReport($records, $expected, $pattern) {
        $ErrorActionPreference = 'Continue'
        Set-Content -LiteralPath $auditCandidate -Value $records -Encoding ASCII
        $actual = & $audit --updates $auditRef $auditCandidate 2>&1
        if ($LASTEXITCODE -ne $expected -or ($actual -join ' ') -notmatch $pattern) {
            throw ("Unexpected update comparison: $LASTEXITCODE " + ($actual -join ' '))
        }
    }
    $prefix = 'CaptureUtc=2026-12-17T14:28:59.250Z,'
    $a = $prefix + $one
    $b = $prefix + $two
    $c = $prefix + $three
    $am = $prefix + $native.Replace('BBB.NY','CCC.AM')
    $amNormalized = $prefix + $three.Replace('BBB.NY','CCC.AM').Replace('Mmid=N','Mmid=A')
    $events = @($b,$c,$am,$a)
    Set-Content -LiteralPath $auditRef -Value $events -Encoding ASCII
    Assert-UpdateReport @($c,$b,$a,$amNormalized) 0 'UPDATE SETS MATCH'
    Assert-UpdateReport @($c,$am,$a) 1 'NASDAQ .*missing_updates=1 extra_updates=0'
    if ((Invoke-Audit $auditRef $auditCandidate 0) -notmatch 'Snapshot only') {
        throw 'The last quote matches despite the missing earlier update'
    }
    Assert-UpdateReport @($b,$c,$a) 1 'AMEX reference=1 candidate=0 missing_symbols=1'
    Assert-UpdateReport ($events + $am) 1 'AMEX .*extra_updates=1 .*duplicates=0/1'
    Assert-UpdateReport ($events -replace 'Volume=350','Volume=351') 1 'NASDAQ .*changed=1'
    Assert-UpdateReport ($events -replace '2026-12-17','2026-12-16') 2 'capture date'
    Assert-UpdateReport ($events -replace '2026-12-17','2026-13-37') 2 'capture date'
    Assert-UpdateReport ($events -replace 'MarketTime=09:28:59.050,','') 2 'invalid primary update'
    Assert-UpdateReport ($events -replace 'Source=NYSE','Source=ARCA') 2 'invalid primary update'
    Assert-UpdateReport ($events -replace 'Source=NYSE','Mmid=N') 2 'invalid primary update'
    $plus = $am.Replace('CCC.AM','CCC+A.AM')
    Set-Content -LiteralPath $auditRef -Value ($events + $plus) -Encoding ASCII
    Assert-UpdateReport ($events + $amNormalized.Replace('CCC.AM','CCC+A.AM')) 0 'AMEX .*view_only=1/1'
    Assert-UpdateReport $events 1 'AMEX .*missing_symbols=1 .*view_only=1/0'
    Set-Content -LiteralPath $auditRef -Value @($a,$c,$plus) -Encoding ASCII
    Assert-UpdateReport @($a,$c,$plus) 2 'Reference must include all three'
    $correction = $a.Replace('Volume=250','Volume=100')
    Set-Content -LiteralPath $auditRef -Value ($events + $correction) -Encoding ASCII
    Assert-UpdateReport @($b,$c,$am,$correction,$a) 1 'reordered_groups=1'
    Set-Content -LiteralPath $auditRef -Value @($b,$c,$a) -Encoding ASCII
    Assert-UpdateReport @($b,$c,$a) 2 'Reference must include all three'
    Write-Output 'THREE-MARKET UPDATE AUDIT PASSED (offline only)'
    Write-Output 'FEED AUDIT INPUT AND REPORT TESTS PASSED (offline only)'

    $process = Start-Capture '--udp' '0' 'udp'
    $ready = Wait-Ready $process 'udp' 'Listening on 127\.0\.0\.1:\d+ UDP'
    $port = [int]([regex]::Match($ready, ':(\d+) UDP').Groups[1].Value)
    if ($port -lt 1024 -or $port -eq 8080) { throw 'Invalid isolated test port' }
    $sender = [Net.Sockets.UdpClient]::new()
    try {
        $packet = [Text.Encoding]::ASCII.GetBytes("$one`n$two`n$native`n$($native.Replace('BBB.NY','BBB+.NY'))`nMessage=QUOTE,Symbol=OTHER.NQ,Side=B,Volume=1`nmalformed")
        if ($sender.Send($packet, $packet.Length, '127.0.0.1', $port) -ne $packet.Length) { throw 'Cannot send mock UDP record' }
    } finally { $sender.Dispose() }
    Assert-Exit $process 0
    $summary = Get-Content -LiteralPath (Join-Path $root 'udp\summary.txt') -Raw
    if ($summary -notmatch 'Accepted records: 3; rejected records: 2' -or
        $summary -notmatch 'backwards MarketTime: 1' -or
        $summary -notmatch 'Additional view-only records in updates.txt: 1' -or
        (Get-Content -LiteralPath (Join-Path $root 'udp\updates.txt') -Raw) -notmatch 'Symbol=BBB\+\.NY' -or
        $summary -notmatch 'Symbols held: 2 \(Q=1, N=1, A=0, other=0\)' -or
        $summary -notmatch 'FEED COVERAGE UNVERIFIED') { throw ('Unexpected UDP summary: ' + $summary) }
    $reference = Join-Path $root 'expected.txt'
    Set-Content -LiteralPath $reference -Value @($two, $three) -Encoding ASCII
    $auditOutput = & $audit $reference (Join-Path $root 'udp\candidate_snapshot.txt')
    if ($LASTEXITCODE -ne 0 -or $auditOutput -notcontains 'CAPTURES MATCH') { throw 'Captured snapshot rejected or different' }
    Set-Content -LiteralPath $reference -Value @(($two -replace 'Status=A', 'Status=B'), $three) -Encoding ASCII
    $auditOutput = & $audit $reference (Join-Path $root 'udp\candidate_snapshot.txt')
    if ($LASTEXITCODE -ne 1 -or ($auditOutput -join ' ') -notmatch 'AAA\.NQ.*Status') { throw 'Audit missed changed Status' }

    $log = Join-Path $root 'existing_imbalance.log'
    [IO.File]::WriteAllText($log, "$one`r`nSymbol=BEFORE.NQ,Side=B,Volume=", [Text.Encoding]::ASCII)
    $process = Start-Capture '--follow' $log 'follow'
    Wait-Ready $process 'follow' 'Following new complete lines' | Out-Null
    $split = [int]($three.Length / 2)
    [IO.File]::AppendAllText($log, "10,Mmid=Q`r`n" + $three.Substring(0, $split), [Text.Encoding]::ASCII)
    Start-Sleep -Milliseconds 250
    [IO.File]::AppendAllText($log, $three.Substring($split) + "`r`n$two", [Text.Encoding]::ASCII)
    Assert-Exit $process 0
    $summary = Get-Content -LiteralPath (Join-Path $root 'follow\summary.txt') -Raw
    $snapshot = Get-Content -LiteralPath (Join-Path $root 'follow\candidate_snapshot.txt') -Raw
    if ($summary -notmatch 'Accepted records: 1; rejected records: 1' -or
        $snapshot -notmatch 'Symbol=BBB.NY' -or $snapshot -match 'AAA.NQ|BEFORE.NQ') { throw 'Log framing or EOF behavior changed' }

    $process = Start-Capture '--udp' '0' 'empty' 1
    Assert-Exit $process 1
    $process = Start-Capture '--udp' '8080' 'blocked' 1
    Assert-Exit $process 2
    if (Test-Path -LiteralPath (Join-Path $root 'blocked')) { throw '8080 arguments caused side effects' }
    Write-Output 'LIVE CHECK TESTS PASSED (isolated UDP and log fixtures only)'
} finally {
    if ($process -and -not $process.HasExited) {
        $process.Kill()
        $process.WaitForExit()
    }
    # All names were generated under this test's unique absolute temp directory.
    $resolved = (Resolve-Path -LiteralPath $root).Path
    $parent = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    if (-not $resolved.StartsWith($parent, [StringComparison]::OrdinalIgnoreCase) -or
        (Split-Path -Leaf $resolved) -notmatch '^imbalance_live_check_test_[a-f0-9]{32}$') {
        throw 'Unsafe test cleanup path'
    }
    Remove-Item -LiteralPath $resolved -Recurse -ErrorAction Stop
}
