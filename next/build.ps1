$ErrorActionPreference = 'Stop'
$vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC'
$msvc = Get-ChildItem $vc -Directory | Select-Object -First 1 -ExpandProperty Name
$msvcRoot = Join-Path $vc $msvc
$sdk = 'C:\Program Files (x86)\Windows Kits\10'
$sdkVer = (Get-ChildItem (Join-Path $sdk 'Include') -Directory | Select-Object -First 1).Name
$env:PATH = "$msvcRoot\bin\Hostx64\x64;$sdk\bin\$sdkVer\x64;" + $env:PATH
$env:INCLUDE = "$msvcRoot\include;$sdk\Include\$sdkVer\ucrt;$sdk\Include\$sdkVer\shared;$sdk\Include\$sdkVer\um;$sdk\Include\$sdkVer\winrt"
$env:LIB = "$msvcRoot\lib\x64;$sdk\Lib\$sdkVer\ucrt\x64;$sdk\Lib\$sdkVer\um\x64"
Set-Location $PSScriptRoot
$cl = "$msvcRoot\bin\Hostx64\x64\cl.exe"
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 preview.cpp /Fe:ImbalancePreview.exe /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& "$sdk\bin\$sdkVer\x64\rc.exe" /nologo /d CATALOG_VIEW /fo catalog.res imbalance.rc
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 catalog_browser.cpp catalog.res /Fe:ImbalanceCatalog.exe /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 ledger_review.cpp /Fe:ImbalanceLedgerReview.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$sha=[Security.Cryptography.SHA256]::Create()
try {
    $bytes=[IO.File]::ReadAllBytes((Resolve-Path .\ImbalanceCatalog.exe))
    [IO.File]::WriteAllBytes((Join-Path $PSScriptRoot 'catalog.sha256'), $sha.ComputeHash($bytes))
    $bytes=[IO.File]::ReadAllBytes((Resolve-Path .\ImbalanceLedgerReview.exe))
    [IO.File]::WriteAllBytes((Join-Path $PSScriptRoot 'ledger_review.sha256'), $sha.ComputeHash($bytes))
} finally { $sha.Dispose() }
& "$sdk\bin\$sdkVer\x64\rc.exe" /nologo /fo imbalance.res imbalance.rc
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI preview.cpp auto_live_ui.cpp auto_live.cpp imbalance.res /Fe:ImbalanceNextLive.exe /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\Test-LiveBuild.ps1 -Executable .\ImbalanceNextLive.exe
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI /DIMBALANCE_OFFLINE_EXIT_UI test_clock_panel.cpp auto_live_ui.cpp auto_live.cpp /Fe:test_clock_panel.exe /link /MANIFEST:EMBED /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_clock_panel.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI /DIMBALANCE_OFFLINE_EXIT_UI test_focus.cpp auto_live_ui.cpp auto_live.cpp /Fe:test_focus.exe /link /MANIFEST:EMBED /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_focus.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_catalog_view.cpp /Fe:test_catalog_view.exe /link /MANIFEST:EMBED /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_catalog_view.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_connect_dialog.cpp /Fe:test_connect_dialog.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_connect_dialog.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI test_live_day.cpp /Fe:test_live_day.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_live_day.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI test_entry_methods.cpp /Fe:test_entry_methods.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_entry_methods.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_fill_totals.cpp /Fe:test_fill_totals.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_fill_totals.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_market.cpp /Fe:test_market.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_market.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_feed.cpp /Fe:test_feed.exe /link /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_feed.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_simulation.cpp /Fe:test_simulation.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_simulation.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_preview_config.cpp /Fe:test_preview_config.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_preview_config.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_trading_ledger.cpp /Fe:test_trading_ledger.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_trading_ledger.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_paper_demo.cpp /Fe:test_paper_demo.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_paper_demo.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_offline_feed.cpp /Fe:test_offline_feed.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_offline_feed.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_feed_health.cpp /Fe:test_feed_health.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_feed_health.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_paper_workspace.cpp /Fe:test_paper_workspace.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_paper_workspace.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_preview_workflow.cpp /Fe:test_preview_workflow.exe /link /MANIFEST:EMBED /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_preview_workflow.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI /DIMBALANCE_OFFLINE_EXIT_UI test_preview_workflow.cpp auto_live_ui.cpp auto_live.cpp /Fe:test_live_workflow.exe /link /MANIFEST:EMBED /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_live_workflow.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 feed_audit.cpp /Fe:ImbalanceFeedAudit.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_order_acceptance.cpp /Fe:test_order_acceptance.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_order_acceptance.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 live_check.cpp /Fe:ImbalanceLiveCheck.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_live_check.ps1
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_board_feed.cpp /Fe:test_board_feed.exe /link /MANIFEST:EMBED /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_board_feed.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI /DIMBALANCE_OFFLINE_EXIT_UI test_board_feed.cpp auto_live_ui.cpp auto_live.cpp /Fe:test_live_board_feed.exe /link /MANIFEST:EMBED /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_live_board_feed.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_live_order_test.cpp /Fe:test_live_order_test.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_live_order_test.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_ledger_review.cpp /Fe:test_ledger_review.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_ledger_review.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_trading_desk.cpp /Fe:test_trading_desk.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_trading_desk.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DAUTO_LIVE_REDIRECT auto_live_ui.cpp /Fe:ImbalanceAutoLive.exe /link /SUBSYSTEM:WINDOWS
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_auto_live.cpp /Fe:test_auto_live.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_auto_live.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\probe_ppro_templates.ps1 -SelfTest
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_auto_exits.cpp /Fe:test_auto_exits.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_auto_exits.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_exit_setup.cpp /Fe:test_exit_setup.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_exit_setup.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_auto_live_ui.cpp /Fe:test_auto_live_ui.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_auto_live_ui.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 strategy_replay.cpp /Fe:ImbalanceStrategyReplay.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_strategy_replay.ps1
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_flow_socket.cpp /Fe:test_flow_socket.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_isolated_flow.ps1
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_next_v2.cpp /Fe:test_next_v2.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_next_v2.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI test_day_guard.cpp /Fe:test_day_guard.exe /link /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_day_guard.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI test_day_guard_real_replies.cpp /Fe:test_day_guard_real_replies.exe /link /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_day_guard_real_replies.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 /DIMBALANCE_LIVE_ENTRY /DIMBALANCE_AUTO_GUI test_reply_wire.cpp /Fe:test_reply_wire.exe /link /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_reply_wire.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $cl /nologo /W4 /WX /O2 /MT /EHsc /std:c++17 /utf-8 test_position_reports.cpp /Fe:test_position_reports.exe /link /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& .\test_position_reports.exe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host 'BUILD OK'
