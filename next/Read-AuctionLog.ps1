param([string]$Path)
# Offline only. Never query the gateway or include account, URL, body or free-form detail fields.
$ErrorActionPreference = 'Stop'
function Read-AuctionEvidence([IO.FileInfo]$File) {
    $stream = [IO.File]::Open($File.FullName,'Open','Read','ReadWrite')
    $reader = [IO.StreamReader]::new($stream,[Text.Encoding]::UTF8)
    $totals = @{}
    $last = @{}
    $opening = @{}
    $requests = @{}
    $eastern = [TimeZoneInfo]::FindSystemTimeZoneById('Eastern Standard Time')
    $previous = $bad = $gaps = $rows = 0
    $first = $end = ''
    $review = $false
    $sampledOther = $false
    Write-Output "=== $($File.Name) ==="
    try {
        while ($null -ne ($line = $reader.ReadLine())) {
            ++$rows
            try {
                $r = ConvertFrom-Json -InputObject $line -ErrorAction Stop
                if (!$r.event -or !$r.seq -or $r.utc -notmatch '^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z$') { throw 'invalid row' }
                $seq = [long]$r.seq
                $eventName = [string]$r.event
                if ($eventName -notmatch '^[a-z_]{1,64}$') { throw 'invalid event' }
                if ($seq -ne $previous+1) { ++$gaps; $requests.Clear() }
                if ($eventName -eq 'run_started') { $requests.Clear() }
                $previous = $seq
                if ($rows -eq 1) { $first = $eventName }
                $end = $eventName
                $key = $eventName
                $count = 1
                if ($eventName -eq 'candidates_skipped') {
                    $key = 'candidate_skipped'
                    $count = [int]$r.count
                    if ($count -lt 1 -or $count -gt 128) { throw 'invalid group' }
                }
                if ($eventName -eq 'board_status' -and $r.detail -like 'ERROR:*') { $key += ':error' }
                if ($r.reason -match '^[a-z_]{1,80}$') { $key += ':' + $r.reason }
                if ($r.result -match '^[a-z_]{1,80}$') { $key += ':' + $r.result }
                if ($eventName -eq 'board_status' -and $r.detail -match '^ERROR: UDP (\d{1,5}) bind failed \((\d{1,6})\)\.(?: PID (\d{1,10}))?') {
                    Write-Output "$($r.utc) UDP bind failed: port=$($Matches[1]) code=$($Matches[2]) pid=$($Matches[3]); receiver did not start."
                }
                if ($eventName -eq 'board_connect' -and $r.udp_port -match '^\d{1,5}$') {
                    $requested = if ($r.requested_markets) { " / $($r.requested_markets)" } else { '' }
                    Write-Output "$($r.utc) Board connection requested: UDP $($r.udp_port)$requested"
                }
                $totals[$key] += $count
                if ($eventName -eq 'board_health') {
                    $utc = [DateTimeOffset]::Parse($r.utc,[Globalization.CultureInfo]::InvariantCulture)
                    $et = [TimeZoneInfo]::ConvertTime($utc,$eastern)
                    if ($et.Hour -eq 9 -and $et.Minute -ge 25 -and $et.Minute -lt 30) {
                        $date = $et.ToString('yyyy-MM-dd')
                        if (!$opening.ContainsKey($date)) {
                            $opening[$date] = @{samples=0; running=0; fresh=0; visible=0; peak=0}
                        }
                        $s = $opening[$date]
                        ++$s.samples
                        if ($r.running -eq 'true') {
                            ++$s.running
                            if ($null -ne $r.recent_markets) {
                                if ([int]$r.recent_markets -gt 0) { ++$s.fresh }
                            } elseif ([int]$r.symbols -gt [int]$r.stale_or_unknown) { ++$s.fresh }
                            if ([int]$r.visible -gt 0) { ++$s.visible }
                            $s.peak = [Math]::Max($s.peak,[int]$r.visible)
                        }
                    }
                }
                if ($eventName -in 'board_health','board_rx','feed_health','selection') {
                    $fields = switch ($eventName) {
                        board_rx { 'udp_port','packets','last_packet_age_ms','usable','not_imbalance','unsupported_market','malformed','invalid_time','future','late','ignored','last_time_delta_ms','last_issue','final','accepted_ahead','min_delta_ms','max_delta_ms','stamp_whole','stamp_fractional' }
                        board_health { 'source','running','auto_state','symbols','visible','stale_or_unknown','malformed','last_update_age_ms','filters_match' }
                        feed_health { 'packets','supported_records','invalid_records','last_packet_age_ms','last_usable_age_ms','backlog','accepted_ahead','min_delta_ms','max_delta_ms','stamp_whole','stamp_fractional' }
                        selection { 'session','rows','prior_session_excluded','blacklist_excluded','freshness_excluded','symbol_filter_excluded','value_filter_excluded','below_top_n','ranked' }
                    }
                    if ($eventName -in 'board_rx','feed_health' -and $null -ne $r.message_imbalance_mixed) {
                        if ($eventName -eq 'feed_health') {
                            $fields += 'not_imbalance'
                            $sampledOther = [long]$r.not_imbalance -gt 3
                        }
                        $fields += 'message_imbalance_mixed','mmid_records','source_nyse','source_nasdaq','source_nsdq','source_unknown','source_conflict'
                        if ($null -ne $r.source_amex) { $fields += 'source_amex' }
                        if ($null -ne $r.source_nyse_am) { $fields += 'source_nyse_am' }
                        if ($null -ne $r.unknown_suppressed) { $fields += 'unknown_suppressed' }
                        if ($null -ne $r.source_arca) {
                            $fields += 'source_arca','plus_display','plus_rejected','invalid_symbol','invalid_side','invalid_price','invalid_volume'
                            $fields += 'am_invalid_symbol','am_invalid_side','am_invalid_price','am_invalid_volume'
                            $fields += 'usable_nq','usable_ny','usable_am','view_only','nq_observed_seconds','nq_gap_seconds'
                            if ($eventName -eq 'board_rx') { $fields += 'requested_markets','setup' }
                        }
                        if ($null -ne $r.unknown_source_kind) { $fields += 'unknown_source_kind','unknown_ny','unknown_nq','unknown_am' }
                    }
                    if ($eventName -eq 'board_health' -and $null -ne $r.list_count) {
                        $fields += 'board_mode','market_filter','top_n','snapshot_rows','snapshot_nq','snapshot_ny','snapshot_am','matched_before_top','list_count','list_top'
                        if ($null -ne $r.reception) {
                            $fields += 'reception','setup','recent_markets','selected_markets','latest_nq_ms','latest_ny_ms','latest_am_ms'
                            $fields += 'snapshot_view_only','source_arca','nq_observed_seconds','nq_gap_seconds','coverage'
                        }
                    }
                    if ($eventName -eq 'selection' -and $r.window_id -cin 'open1','open2','close1','close2') {
                        $fields += 'window_id'
                    }
                    $last[$eventName] = "$($r.utc) $eventName " + (($fields | ForEach-Object { "$_=$($r.$_)" }) -join ' ')
                }
                if ($eventName -eq 'board_disconnect') {
                    Write-Output "$($r.utc) PProAPI identity lost. Board stopped. Connect again."
                }
                # Show the operation, never the query string or reply. A request
                # is recorded before the first-byte guard, not proof of a send.
                $operation = ''
                $duration = $null
                if ($eventName -in 'gateway_request','gateway_reply','gateway_transport' -and
                    $r.target -cmatch '^/(ExecuteOrder|GetOrderNumber|GetOrderState)\?') {
                    $operation = $Matches[1]
                }
                if ($r.attempt -cmatch '^[1-9][0-9]{0,18}$' -and $r.symbol -cmatch '^[A-Z0-9.+^-]{1,64}$') {
                    # Entry results can be logged after an exit on the same attempt.
                    if ($eventName -eq 'gateway_request' -and $operation -eq 'ExecuteOrder' -and $r.leg -cin 'entry','exit') {
                        $id = "$($r.attempt):$($r.leg):$($r.symbol)"
                        if (!$requests.ContainsKey($id)) {
                            $requests[$id] = [DateTimeOffset]::Parse($r.utc,[Globalization.CultureInfo]::InvariantCulture)
                        }
                    } elseif ($eventName -in 'order_result','auction_exit_result') {
                        $leg = if ($eventName -eq 'order_result') { 'entry' } else { 'exit' }
                        $id = "$($r.attempt):$($leg):$($r.symbol)"
                        if ($requests.ContainsKey($id)) {
                            $finish = [DateTimeOffset]::Parse($r.utc,[Globalization.CultureInfo]::InvariantCulture)
                            $delta = ($finish - $requests[$id]).TotalMilliseconds
                            $requests.Remove($id)
                            if ($delta -ge 0) { $duration = [long]$delta }
                        }
                    }
                }
                if ($eventName -in 'run_started','board_started','clock_sample','clock_recheck','clock_warning','clock_retry','clock_recheck_blocked','startup_blocked','arm_blocked','armed','window_started','dispatch_blocked','gateway_not_sent','order_result','auction_exit_result','position_review_required','run_stopped','run_ended','run_error','feed_error','board_ended' -or
                    $eventName -in 'effective_plan','entry_route_check','direct_enable','live_day_started','arm_confirmed','ledger_review_blocked','ledger_review_confirmed','gateway_check_failed','order_candidate' -or
                    $eventName -in 'live_scheduled','schedule_preflight','schedule_templates_verified','schedule_ended','elapsed_open_skipped','elapsed_windows_skipped','entry_skip_summary','rejection_lookup_failed' -or
                    $eventName -in 'entry_fills','entry_status','tracking_read_failed','passive_read_retry','entry_rejection_pending','entry_rejected','fill_limit_reached','limit_cancel_attempt','limit_cancel_reply','limit_cancel_terminal','cancel_unverified','auction_exit_attempt' -or
                    $operation -eq 'ExecuteOrder' -or ($eventName -eq 'gateway_reply' -and $operation)) {
                    $fields = @('release','server','server_minus_local_ms','seconds_to_window','session','attempt','leg','symbol','sent_bytes','transport','status','definitely_unsent','first_byte_block','reason','loop_reason','result','pending_exits','attempt_cap_reached','exit_code')
                    if ($eventName -eq 'effective_plan') { $fields += 'entry_cushion_rule','track_entry_fills','max_cushion_pct','later_exit_class' }
                    if ($eventName -in 'effective_plan','window_started','order_candidate','order_result','entry_status','auction_exit_attempt','auction_exit_result') {
                        $fields += 'window_id','strategy','entry_order_type'
                    }
                    $fields += switch ($eventName) {
                        effective_plan { 'market_filter','combined_filter','entry_route','template_source','side_filter','window_start_sec_et','window_end_sec_et','shares','opening_cap','closing_cap','max_gross_usd','fill_usd','fill_shares','fill_symbols','top_n','auction_exit_type','auction_exit_mode','auction_exit_source','first_exit_class','market_cutoff_et','limit_cutoff_et','exit_reserve_sec','max_entry_price_1e8','cushion_pct','cushion_abs','fresh_top','budget_top','rerank','entry_margin_ms' }
                        live_scheduled { 'click_day_et','trading_day_et','first_start_et','first_entry_end_et','prepare_sec' }
                        schedule_preflight { 'trading_day_et' }
                        schedule_templates_verified { 'client_start_changed' }
                        schedule_ended { 'trading_day_et' }
                        elapsed_open_skipped { 'trading_day_et' }
                        elapsed_windows_skipped { 'trading_day_et','count','next_window' }
                        entry_skip_summary { 'unit','budget','near_expiry','quote_stale','stale_unsent_subset','unsent_after_claim','rank_changed','rank_busy','quote_replaced' }
                        live_day_started { 'trading_day_et','retained_claims','held_claims' }
                        entry_fills { 'gross_usd','shares','symbols' }
                        entry_status { 'state','shares','ordered','gross_usd' }
                        entry_rejected { 'remaining_usd' }
                        limit_cancel_terminal { 'state' }
                        cancel_unverified { 'state' }
                        limit_cancel_reply { 'framed' }
                        auction_exit_attempt { 'venue','type','shares','limit','decision_et_ms','cutoff_et' }
                        run_stopped { 'fill_cap_reached','remaining_usd','monitor_active','passive_review' }
                        entry_route_check { 'market_filter','entry_route','template_source','template_issue','blocked_market' }
                        startup_blocked { 'market_filter','entry_route','template_source','template_stage','template_issue','ledger_day_et','unresolved_count','current_sec_et','entry_end_sec_et','window_end_sec_et' }
                        passive_read_retry { 'detail' }
                        tracking_read_failed { 'detail' }
                        entry_rejection_pending { 'remaining_usd' }
                        order_candidate { 'venue','entry_route','side','shares','limit','rank','quote_age_at_scan_ms' }
                        gateway_reply { 'framed','call_us','elapsed_ms' }
                        order_result { 'dispatch_us','gateway_us','post_reply_us','pre_table_us','table_us','number_reads','state_reads','lookup_pauses','lookup_pause_us','flow_us','stale_unsent','remaining_usd','unsent_reason' }
                        position_review_required { 'confirmed_shares','detail' }
                    }
                    $parts = foreach ($field in $fields) {
                        # Never echo arbitrary text from a modified or legacy log.
                        if ($field -in 'window_id','next_window') {
                            if ($r.$field -cin 'open1','open2','close1','close2') { "$field=$($r.$field)" }
                            continue
                        }
                        if ($field -eq 'count') {
                            if ("$($r.count)" -cmatch '\A[1-3]\z') { "skipped_windows=$($r.count)" }
                            continue
                        }
                        if ($field -eq 'strategy') {
                            if ("$($r.strategy)" -cmatch '\A([1-9]|[1-5][0-9]|6[0-4])\z') { "strategy=$($r.strategy)" }
                            continue
                        }
                        if ($field -eq 'entry_order_type') {
                            if ($r.entry_order_type -cin 'Limit DAY','Limit IOC') { "entry_order_type=$($r.entry_order_type)" }
                            continue
                        }
                        if ($field -eq 'later_exit_class') {
                            if ("$($r.later_exit_class)" -cmatch '\A[0-9]{1,10}\z') { "later_exit_class=$($r.later_exit_class)" }
                            continue
                        }
                        if ($field -eq 'detail') {
                            if ($r.detail -cin 'transactions_unavailable','state_unavailable','passive_tracking_off','passive_timeout',
                                'tracking_connect','tracking_listener','tracking_peer','tracking_environment','tracking_identity',
                                'report_source','report_shadow','report_root','trader_mismatch','tracking_ticket','report_region',
                                'nested_transaction','row_not_transaction','request_conflict','price_field_format','order_number_format',
                                'owned_order','owned_account_currency','owned_time','owned_shares','owned_price','owned_position',
                                'fill_history_regression','state_fill_conflict','fill_time_conflict','report_clock',
                                'state_invalid','state_not_verified','fill_missing') {
                                "detail=$($r.detail)"
                            }
                            continue
                        }
                        if ($field -eq 'unsent_reason') {
                            if ($r.unsent_reason -cin 'rank_changed','rank_busy','quote_stale','quote_replaced') { "unsent_reason=$($r.unsent_reason)" }
                            continue
                        }
                        if (!$field) { continue }
                        if ($eventName -eq 'entry_rejected' -and $field -eq 'reason') {
                            # Never echo arbitrary report text, even from an edited log.
                            $why = [string]$r.reason
                            if ($why.Length -le 128 -and (
                                $why -cmatch '\APriceRange - AGGRESSIVE( / order \$[0-9.]{1,18})?( / ref \$[0-9.]{1,18})?( / limit [0-9.]{1,18}%)?\z' -or
                                $why -cmatch '\A(InfoCode [0-9]{1,6}|Reason unavailable) / see PPro8 Blotter\z' -or
                                $why -cin 'PriceRange','Buying Power','Short Sale Restriction','Short Locate','Invalid Price','Invalid Tick','Insufficient Funds','Market Closed','Not Authorized','Not Shortable')) {
                                "reason=$why"
                            }
                            continue
                        }
                        if ($eventName -eq 'entry_status' -and $field -eq 'status') {
                            if ($r.status -cin 'Rejected','Cancelled','Part cancelled','Filled','Awaiting terminal','Part filled','Working') { "status=$($r.status)" }
                            continue
                        }
                        if (($field -in 'market_filter','combined_filter','auction_exit_type' -and
                                "$($r.$field)" -cmatch '^[A-Z]+(\+[A-Z]+){1,3}$') -or
                            ($field -in 'market_cutoff_et','limit_cutoff_et','cutoff_et','first_start_et','first_entry_end_et' -and
                                "$($r.$field)" -match '^\d\d:\d\d:\d\d$')) {
                            "$field=$($r.$field)"
                        } elseif ("$($r.$field)" -match '^[a-zA-Z0-9._/^-]{1,100}$') { "$field=$($r.$field)" }
                    }
                    if ($operation) { $parts = @($parts) + "operation=$operation" }
                    if ($null -ne $duration) { $parts = @($parts) + "request_to_result_ms=$duration" }
                    Write-Output "$($r.utc) #$seq $eventName $($parts -join ' ')"
                    if ($eventName -eq 'live_day_started' -and $r.held_claims -match '^[1-9][0-9]*$') {
                        Write-Output "Earlier orders may still fill outside this run's fill limits and automatic cancels. Do not resend."
                    }
                    if ($eventName -eq 'effective_plan' -and $r.fill_shares -match '^[1-9][0-9]{0,17}$' -and
                        $r.shares -match '^[1-9][0-9]{0,17}$' -and [long]$r.fill_shares -lt [long]$r.shares) {
                        Write-Output 'Fill share limit is below entry shares. One fill can exceed the limit. Orders are not resized.'
                    }
                    if ($eventName -in 'order_result','auction_exit_result' -and $r.result -eq 'unknown') {
                        # Only fixed labels. An unconfirmed number is not necessarily a timeout.
                        $label = if ($r.detail -cmatch '^Order lookup timed out[.;]') { 'Order lookup timed out' }
                            elseif ($r.detail -cmatch '^Order number unconfirmed[.;]') { 'Order number unconfirmed' }
                            elseif ($r.detail -cmatch '^Order state unconfirmed[.;]') { 'Order state unconfirmed' }
                            elseif ($r.detail -cmatch '^No confirmed request receipt[.;]') { 'No confirmed request receipt' }
                            else { 'Order result unknown' }
                        Write-Output "$label. Stop and preserve the original gateway replies locally. Do not resend."
                    }
                    if ($eventName -eq 'startup_blocked') {
                        if ($r.reason -ceq 'ledger_unresolved' -or ($r.reason -ceq 'ledger_unavailable_or_unresolved' -and
                            $r.detail -ceq 'Unresolved order or cancel requires reconciliation and account review')) {
                            Write-Output 'Not armed: unresolved order or cancel. Check PPro8 orders, fills and positions. Open Ledger review. Do not resend.'
                        } elseif ($r.reason -ceq 'ledger_unavailable') {
                            Write-Output 'Not armed: ledger unavailable. Check other instances and file access. Do not delete the ledger.'
                        } elseif ($r.reason -ceq 'window_ended') {
                            Write-Output 'Not armed: entry window ended (seconds from midnight ET).'
                        } elseif ($r.reason -ceq 'clock_or_window_unavailable') {
                            Write-Output 'Not armed: check clock, trading day and selected ET window.'
                        }
                    }
                    if ($eventName -eq 'startup_blocked' -and $r.reason -in 'automatic_templates_unavailable','automatic_templates_or_session_changed') {
                        if ($r.detail -cmatch '^No unique configured Limit IOC buy/short pair for (NASDAQ|NYSE)\. Buy=([0-9]{1,8}) Sell->Short=([0-9]{1,8})\.$') {
                            Write-Output "Template check: $($Matches[1]) Buy=$($Matches[2]) Sell->Short=$($Matches[3]); exactly one of each required."
                            Write-Output 'Historical IOC record. CHECK_ENTRY_TEMPLATES.cmd checks DAY only, not IOC.'
                        } elseif ($r.detail -cmatch '^No verified (NASDAQ|NYSE) market in the saved NCSA profile\.$') {
                            Write-Output "Template check: cannot verify $($Matches[1]) in the saved profile."
                        } elseif ($r.detail -ceq 'Unsupported Keyboard Setup profile') {
                            Write-Output 'Template check: unsupported Keyboard Setup profile.'
                        }
                    }
                }
                if ($eventName -in 'position_review_required','fill_limit_reached','limit_cancel_attempt','cancel_unverified' -or $r.result -in 'unknown','storage_error' -or [int]$r.pending_exits -gt 0) { $review = $true }
            } catch { ++$bad; $requests.Clear() }
        }
    } finally { $reader.Dispose() }
    foreach ($key in ($last.Keys | Sort-Object)) { Write-Output "Latest: $($last[$key])" }
    if ($sampledOther) {
        Write-Output 'Only the first 3 non-imbalance events are logged individually. Use feed_health not_imbalance for the cumulative count.'
    }
    foreach ($date in ($opening.Keys | Sort-Object)) {
        $s = $opening[$date]
        Write-Output "$date 09:25-09:30 ET: samples=$($s.samples) running=$($s.running) with_fresh_symbols=$($s.fresh) with_visible_rows=$($s.visible) peak_visible=$($s.peak)"
    }
    Write-Output ('Counts: ' + (($totals.Keys | Sort-Object | ForEach-Object { "$_=$($totals[$_])" }) -join ' '))
    Write-Output "Lines=$rows unreadable=$bad sequence_discontinuities=$gaps"
    if ($first -eq 'board_started') {
        Write-Output 'Board only: see the separate auto_live file for strategy decisions.'
    } elseif ($first -eq 'run_started') {
        if (!$totals['armed']) {
            Write-Output 'No armed event recorded.'
            if ($totals['direct_enable']) { Write-Output 'Enable live was requested, but no armed event was recorded.' }
            if ($totals['arm_confirmed']) { Write-Output 'User confirmation alone does not mean the strategy was armed.' }
        }
        elseif (!$totals['window_started']) { Write-Output 'No trading window start recorded.' }
        elseif (!$totals['feed_update']) { Write-Output 'No feed update recorded. Check packet counts and ignored reasons.' }
        elseif (!$totals['order_candidate']) { Write-Output 'No order candidate recorded. Check selection and skip counts.' }
    }
    if ($bad -or $gaps -or !(($first -eq 'run_started' -and $end -eq 'run_ended') -or
                             ($first -eq 'board_started' -and $end -eq 'board_ended'))) {
        Write-Output 'INCOMPLETE OR ACTIVE: inspect the original log. Missing records do not prove no orders.'
    }
    if ($review) { Write-Output 'REVIEW: check PPro8 orders, fills and positions now. Do not resend.' }
}
if ($Path) {
    $files = @(Get-Item -LiteralPath $Path)
} else {
    $folder = Join-Path $PSScriptRoot 'Live\logs'
    $files = @(if (Test-Path -LiteralPath $folder) {
        Get-ChildItem -LiteralPath $folder -File -Filter '*.jsonl' |
            Where-Object { $_.Name -match '^(board|auto_live)_' -and $_.LastWriteTime -ge [DateTime]::Today } |
            Sort-Object LastWriteTime
    })
}
if (!$files.Count) { Write-Output 'No board or auto logs modified today here. Check the running EXE directory.' }
foreach ($file in $files) { Read-AuctionEvidence $file }
Write-Output 'UTC timestamps. Board data is not authorization. A candidate or request is not proof of sending. Acceptance is not a fill.'
