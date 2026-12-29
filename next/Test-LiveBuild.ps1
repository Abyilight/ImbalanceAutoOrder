param([Parameter(Mandatory=$true)][string]$Executable)
$ErrorActionPreference = 'Stop'
# Artifact check, not a broker test. Never run or arm the live executable here.
$image = (Resolve-Path -LiteralPath $Executable).Path
$directory = Split-Path -Parent $image
$bytes = [IO.File]::ReadAllBytes($image)
$ascii = [Text.Encoding]::ASCII.GetString($bytes)
if (!$ascii.Contains('loc_buy_to_cover')) {throw 'Missing ASCII marker: loc_buy_to_cover'}
if (!$ascii.Contains('other_live_copy')) {throw 'Missing ASCII marker: other_live_copy'}
$wide = [Text.Encoding]::Unicode.GetString($bytes)
foreach ($marker in '/Register','SetOutput','Enable live','Stop and exit','Minimize','Stop the live strategy and exit?','Exiting does not cancel orders or close positions.','Exiting - waiting for background tasks','direct_enable','/ExecuteOrder?',
                    '--entry-route','next-ppro-entry-day-v1','next-ppro-entry-ioc-v1','Limit DAY','NASDAQ+NYSE',
                    'Open 2','Close 2','09:25:00-09:28:00','09:28:00-09:30:00','15:50:00-15:55:00',
                    '15:55:00-16:00:00','Market default','Exits 2...','window_id',
                    'Source: saved PPro8 DAY templates.','Source: saved PPro8 IOC templates.',
                    '--open-entry','--close-entry','ARCA Buy ARCX Limit IOC','NSDQ Sell->Short NSDQ Limit IOC',
                    'EDGA Sell->Short ROUT Limit IOC','EDGX Buy ROUT Limit IOC','entry_auction_class',
                    '--max-cushion-pct','passive_timeout','passive_read_retry','unsent_after_claim','Max move %',
                    'tracking_read_failed','tracking_connect','price_field_format','lookup_pause_us',
                    '--fill-usd','--fill-shares','--fill-symbols','--open-exit','--close-exit',
                    '/CancelOrder?type=ordernumber','fill_limit_reached','auction_exit_attempt',
                    'Microsoft.Windows.Common-Controls','6.0.0.0','Show all','matched_before_top',
                    'NASDAQ+NYSE+AMEX+UNKNOWN','Select at least one market.','2.13.4-dev-R64-20261228',
                    'PC fast ','PC slow ','Sync time','Recheck','/resync','start W32Time','CHECK CLOCK',
                    'clock_skew_or_step','server_minus_local_ms','clock_unverified','startup_limit_ms',
                    'live_day_started','explicit_enable_required','NextFocusReadOnly','Next Focus  |  Read only',
                    'Last event','Est. limit','Residual','Pin row','Read only. No orders or subscriptions.',
                    'pre_table_us','pre_tables','entry_status','entry_rejected','GetBlotter','ORDER BUDGET LEFT: ','PriceRange - AGGRESSIVE',
                    'Run total ($)','Fill total ($)','Enter a positive order total in USD','Enter a positive trade total in USD',
                    'live_scheduled','schedule_preflight','scheduled_templates_changed','Scheduled once: ','Cancel schedule',
                    'schedule_templates_verified','client_start_changed','Earlier orders today are unresolved.',
                    'Same Live user and templates verified. Continuing checks.',
                    'Right-click a header','Board filters','Same as order total','ImbalanceCatalog.exe',
                    'Order limits','Trade limits','Stock ranking','Recheck before ordering',
                    'EDGX Buy ROUT Limit DAY','NSDQ Sell->Short NSDQ Limit DAY',
                    'Source: built-in PPro8 DAY preset (no key binding).',
                    'MOO+LOO','MOC+LOC','source_nyse_am','nq_gap_seconds','usable_am','source_arca','plus_display','am_invalid_price','market_cutoff_et','Auction templates','Apply choices',
                    'Entry window ended at ',' -Auction','ppro_saved_catalog','auction_probe_failed',
                    'No verified PPro8 Sell and Buy pair.','PPro8 auction templates unavailable. No order is armed.',
                    'order number was not found','Order lookup timed out','Part Cancelled','fillCount=') {
    if (!$ascii.Contains($marker) -and !$wide.Contains($marker)) {
        throw "Not a complete live build. Missing: $marker"
    }
}
foreach ($marker in 'SIOC','Limit PostMarket IOC','Limit IOC MinSize','REVIEW LIVE ','Review and arm','ledger_review_confirmed','Limit LOO','Limit LOC','LOC entry / manual exit') {
    if ($ascii.Contains($marker) -or $wide.Contains($marker)) {
        throw "Unexpected order mode in the live build: $marker"
    }
}
# MSVC can inline the schema comparison without storing the complete ASCII
# literal. Check the bundled script's schema here and the native reader in tests.
$probe=Join-Path $directory 'probe_ppro_templates.ps1'
if (!(Get-Content -LiteralPath $probe -Raw).Contains("schema='next-ppro-auction-v1'")) {throw 'Missing auction reader'}
foreach ($marker in 'Test-PresetPath','EDGX_ROUT','NSDQ_NSDQ','configured_day','configured_ioc','preset_day','preset_ioc','EntryTif','next-ppro-entry-ioc-v1') {
    if (!(Get-Content -LiteralPath $probe -Raw).Contains($marker)) {throw "Missing catalog support: $marker"}
}
$v = (Get-Item -LiteralPath $Executable).VersionInfo
$viewer=Join-Path $directory 'ImbalanceCatalog.exe'
$review=Join-Path $directory 'ImbalanceLedgerReview.exe'
# Check the exact RCDATA slots, not just the presence of either digest anywhere in the PE.
if (!('ImbalanceHelperPin' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Runtime.InteropServices;
public static class ImbalanceHelperPin {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
    static extern IntPtr LoadLibraryEx(string name, IntPtr file, uint flags);
    [DllImport("kernel32.dll")] static extern bool FreeLibrary(IntPtr module);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
    static extern IntPtr FindResource(IntPtr module, IntPtr name, IntPtr type);
    [DllImport("kernel32.dll")] static extern uint SizeofResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32.dll")] static extern IntPtr LoadResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32.dll")] static extern IntPtr LockResource(IntPtr loaded);

    public static string Read(string image, int id) {
        // LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE: no entry point or imports.
        IntPtr module = LoadLibraryEx(image, IntPtr.Zero, 0x22);
        if (module == IntPtr.Zero) throw new InvalidDataException("Cannot read PE resources");
        try {
            IntPtr resource = FindResource(module, (IntPtr)id, (IntPtr)10);
            if (resource == IntPtr.Zero || SizeofResource(module, resource) != 32)
                throw new InvalidDataException("Missing or invalid helper pin " + id);
            IntPtr data = LockResource(LoadResource(module, resource));
            if (data == IntPtr.Zero) throw new InvalidDataException("Cannot read helper pin " + id);
            byte[] digest = new byte[32];
            Marshal.Copy(data, digest, 0, digest.Length);
            return BitConverter.ToString(digest).Replace("-", "");
        } finally { FreeLibrary(module); }
    }
}
'@
}
if ([ImbalanceHelperPin]::Read($image,102) -ne (Get-FileHash -LiteralPath $viewer -Algorithm SHA256).Hash -or
    (Get-Item -LiteralPath $viewer).VersionInfo.FileVersion -ne $v.FileVersion) {
    throw 'Offline catalog does not match this live build'
}
if ([ImbalanceHelperPin]::Read($image,103) -ne (Get-FileHash -LiteralPath $review -Algorithm SHA256).Hash) {
    throw 'Ledger review does not match this live build'
}
if ($v.FileVersion -ne '2.13.4.64' -or $v.ProductVersion -ne '2.13.4-dev R64') {throw 'Wrong PE file or product version'}
Write-Output "LIVE ARTIFACT CHECK PASSED SHA256=$((Get-FileHash -LiteralPath $Executable).Hash)"
