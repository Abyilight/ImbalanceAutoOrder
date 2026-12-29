param(
    [ValidateSet('open', 'partial', 'lost-lookup')]
    [string]$Scenario = 'partial'
)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'ImbalanceStrategyReplay.exe'
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw 'ImbalanceStrategyReplay.exe is missing.' }
$root = Join-Path ([IO.Path]::GetTempPath()) ('imbalance_mock_demo_' + [guid]::NewGuid().ToString('N'))
New-Item -Path $root -ItemType Directory | Out-Null
$candidate = Join-Path $root 'candidate_snapshot.txt'
$reference = Join-Path $root 'synthetic_reference.txt'
$settings = Join-Path $root 'preview_settings.ini'
$buy = 'CaptureUtc=2026-11-25T14:29:53.000Z,Symbol=AAA.NQ,Side=B,Volume=100,Mmid=Q,AuctionPrice=12.34'
$short = 'CaptureUtc=2026-11-25T14:29:54.000Z,Symbol=BBB.NY,Side=S,Volume=250,Mmid=N,AuctionPrice=22.50'
Set-Content -LiteralPath $candidate -Encoding ASCII -Value @($buy, $short)
Set-Content -LiteralPath $reference -Encoding ASCII -Value @($short, $buy)
Set-Content -LiteralPath $settings -Encoding ASCII -Value @(
    'IMBALANCE_PREVIEW_SETTINGS 1', '1 0 2 1', '"" "" "" 2 1 2',
    '"" "" "" "" "" "" "" ""', '"37" "0" "0.10" 0')

Write-Host "Synthetic inputs and mock ledger retained at: $root"
& $exe $candidate '2026-11-25T14:29:56.000Z' open --reference $reference --settings $settings `
    --mock-ledger (Join-Path $root 'ledger') --window-et '09:29-09:30' --max-shares 37 `
    --max-notional 1500 --mock-scenario $Scenario
exit $LASTEXITCODE
