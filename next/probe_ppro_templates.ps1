[CmdletBinding()]
param(
    [switch]$SelfTest,
    [switch]$CheckEntry,
    [switch]$SetupGuide,
    [switch]$Pair,
    [ValidateSet('NASDAQ','NYSE','AMEX','NASDAQ+NYSE')][string]$Market,
    [ValidateSet('sell','short')][string]$SellSide,
    [ValidatePattern('^[A-Za-z0-9_-]{1,80}$')][string]$ExpectedUser,
    [uint32]$ApiPid,
    [string]$EntryRoute,
    [switch]$Auction,
    [string]$EntryTif = 'DAY'
)

$ErrorActionPreference = 'Stop'
$auctionError = 'unavailable'
trap {
    if ($Auction) {
        # The caller compares identity to its separately verified entry binding.
        # Never echo exception text, file paths or window captions on failure.
        Write-Output ('{"error":"' + $auctionError + '"}')
        exit 2
    }
    if ($CheckEntry) {
        # Never echo a raw exception: it may contain an account-specific path.
        Write-Output 'BLOCKED: cannot verify PPro8 Live, the saved layout or the session catalog. No order is armed by this check.'
        exit 2
    }
    if ($Pair) {
        # Keep Sell->Short readable by the strict native JSON reader on errors too.
        (@{error=$_.Exception.Message} | ConvertTo-Json -Compress).Replace('\u003e', '>')
        exit 2
    }
    break
}

if ($Auction -and $PSBoundParameters.Count -ne 1) { throw 'Use -Auction alone.' }
if ($PSBoundParameters.ContainsKey('EntryTif') -and !$CheckEntry -and !$Pair) {
    throw 'Use -EntryTif only with -Pair or -CheckEntry.'
}
if ($SetupGuide -and !$CheckEntry) { throw 'Use -SetupGuide only with -CheckEntry' }
if ($CheckEntry -and ($Pair -or $SelfTest -or $SellSide -or $ExpectedUser -or $ApiPid)) {
    throw 'Use -CheckEntry only with an optional market and setup guide'
}
if ($Pair -and ($SelfTest -or -not $Market -or -not $SellSide -or
    -not $ExpectedUser -or -not $ApiPid)) { throw 'Missing automatic template selection context' }
if ($Market) { $Market = $Market.ToUpperInvariant() }
if ($SellSide) { $SellSide = $SellSide.ToLowerInvariant() }

# Pinned Axiom 0.54 evidence for unbound presets, not an order-name generator.
# A class ID, literal format, market sides and both catalog links must agree.
$dayPresets = @{
    ARCA_ARCX='789'; EDGA_ROUT='966'; EDGX_ROUT='1169'; NSDQ_NSDQ='891'
}
$iocPresets = @{
    ARCA_ARCX='790'; EDGA_ROUT='967'; EDGX_ROUT='1170'; NSDQ_NSDQ='892'
}
$catalogPaths = @{
    'ARCA/ARCX'='30_12'; 'EDGA/ROUT'='4_80'; 'EDGX/ROUT'='7_80'; 'NSDQ/NSDQ'='34_61'
    'NYSE/NYSE'='117_584'; 'NYSE/NYSEAmerican(AMEX)'='117_536'; 'ARCA/PO+'='30_74'
}
$auctionPresets = @{
    NASDAQ=@{
        '880'='NSDQ %Side% NSDQ LOC %RefSide% ImbalanceOnly DAY'
        '881'='NSDQ %Side% NSDQ LOC %RefSide% Regular DAY'
        '882'='NSDQ %Side% NSDQ LOO %RefSide% ImbalanceOnly OnOpen'
        '883'='NSDQ %Side% NSDQ LOO %RefSide% Regular OnOpen'
        '886'='NSDQ %Side% NSDQ MOC DAY'
        '887'='NSDQ %Side% NSDQ MOO ImbalanceOnly OnOpen'
        '888'='NSDQ %Side% NSDQ MOO Regular OnOpen'
    }
    NYSE=@{
        '2840'='NYSE %Side% NYSE MOC Regular DAY'
        '2841'='NYSE %Side% NYSE MOO OnOpen'
        '2842'='NYSE %Side% NYSE LOO %RefSide% OnOpen'
    }
    AMEX=@{
        '794'='ARCA %Side% PO+ MOC DAY'
        '2687'='NYSE %Side% NYSEAmerican(AMEX) MOC DAY'
        '2688'='NYSE %Side% NYSEAmerican(AMEX) MOO OnOpen'
        '2689'='NYSE %Side% NYSEAmerican(AMEX) LOO %RefSide% OnOpen'
        '2690'='NYSE %Side% NYSEAmerican(AMEX) LOC %RefSide% DAY'
    }
}

# An explicit choice must never degrade to another route or market.
function Get-RouteFormat([string]$RequestedMarket, [string]$Route, [string]$Tif='DAY') {
    $singleMarket = $RequestedMarket -cin @('NASDAQ','NYSE','AMEX')
    if (!$Tif.Equals('DAY') -and !($Tif.Equals('IOC') -and $singleMarket)) {
        throw 'Only DAY or single-market IOC is supported. No alternate TIF was selected.'
    }
    if ($singleMarket -and $Route.Equals('ARCA_ARCX')) {
        return 'ARCA %Side% ARCX Limit %RefSide%'
    }
    if (($singleMarket -or $RequestedMarket.Equals('NASDAQ+NYSE')) -and $Route.Equals('EDGA_ROUT')) {
        return 'EDGA %Side% ROUT Limit %RefSide%'
    }
    if ($singleMarket -and $Route.Equals('EDGX_ROUT')) {
        return 'EDGX %Side% ROUT Limit %RefSide%'
    }
    if ($singleMarket -and $Route.Equals('NSDQ_NSDQ')) {
        return 'NSDQ %Side% NSDQ Limit %RefSide%'
    }
    throw 'Unsupported entry route for this market. No alternate route was selected.'
}
if (!$SelfTest -and !$Auction -and (!$Market -or !$EntryRoute)) { throw 'Select a market and an explicit Limit route.' }
if ($PSBoundParameters.ContainsKey('EntryRoute')) {
    if ((!$Pair -and !$CheckEntry) -or !$Market -or ($Pair -and !$SellSide.Equals('short'))) {
        throw 'Explicit entry routes require a market and either -CheckEntry or -Pair -SellSide short.'
    }
    $null = Get-RouteFormat $Market $EntryRoute $EntryTif
}

function Select-LiveProfile($Windows) {
    # MainWindowTitle can be the generic PPro8 shell. Do not choose by order,
    # foreground status, saved layout, or which candidate matches a given user.
    $selected = $null
    foreach ($window in $Windows) {
        $title = $window.Title
        $match = [regex]::Match($title, '\A([A-Za-z0-9_-]{1,80}) - Live trading - PPro8 axiom-0\.54 \[Layout: ([A-Za-z0-9_-]{1,80})\]\z')
        if (!$match.Success -and $title -notmatch '\bLive\b|PPro8\s+axiom|\[Layout:') { continue }
        if (!$match.Success -or $selected -or $window.Handle -eq [IntPtr]::Zero -or !$window.Thread) {
            throw 'Cannot identify a supported PPro8 Live profile from the current window'
        }
        $selected = [pscustomobject]@{Handle=$window.Handle; Thread=$window.Thread; Title=$title
            User=$match.Groups[1].Value; Layout=$match.Groups[2].Value}
    }
    if (!$selected) { throw 'Cannot identify a supported PPro8 Live profile from the current window' }
    return $selected
}

function Test-SameLiveProfile($Before, $After) {
    $Before.Handle -eq $After.Handle -and $Before.Thread -eq $After.Thread -and $Before.Title.Equals($After.Title)
}

function Read-KeyboardProfile([byte[]]$Bytes) {
    if ($Bytes.Length -eq 0 -or $Bytes.Length -gt 1MB) { throw 'Invalid Keyboard Setup file size' }
    $options = [Xml.XmlReaderSettings]::new()
    $options.DtdProcessing = [Xml.DtdProcessing]::Prohibit
    $options.XmlResolver = $null
    $options.MaxCharactersInDocument = 1MB
    $stream = [IO.MemoryStream]::new($Bytes, $false)
    try {
        $reader = [Xml.XmlReader]::Create($stream, $options)
        try {
            $xml = [Xml.XmlDocument]::new()
            $xml.XmlResolver = $null
            $xml.Load($reader)
        } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
    # The verified 0.54 client can save the family name, not the build number.
    # This is a file schema check, never a substitute for vendor image checks.
    $root = $xml.DocumentElement
    if (!$root.Name.Equals('KeyboardSetup') -or $root.NamespaceURI.Length -or
        $root.GetAttribute('version') -cnotmatch '\Aaxiom(?:-0\.54)?\z') {
        throw 'Unsupported Keyboard Setup profile'
    }
    return $xml
}

function Read-U16([string]$Catalog,[int]$Offset) {
    [int]$Catalog[$Offset] -bor ([int]$Catalog[$Offset+1] -shl 8)
}

function Add-CatalogLink($Links, $Names, [string]$Catalog, [int]$Start, [int]$Type) {
    # Type 10 joins market to gateway. Type 11 joins market + gateway
    # to destination; destination numbers alone are not globally unique.
    $text = $Catalog.Substring($Start,32)
    $key = $text.Split([char]0)[0]
    if ($Type -eq 10) {
        $marketId = [int]$Catalog[$Start+50]
        $gate = Read-U16 $Catalog ($Start+48)
        $scope = [string]$marketId
        $binary = "$($scope)_$gate"
        $offset = $Start+51
    } else {
        $marketId = Read-U16 $Catalog ($Start+48)
        $dest = Read-U16 $Catalog ($Start+50)
        $gate = Read-U16 $Catalog ($Start+52)
        $scope = "$($marketId)_$gate"
        $binary = "$($scope)_$dest"
        $offset = $Start+54
    }
    if (($marketId -lt 18 -or $marketId -gt 20) -and $key -cnotmatch '\A(18|19|20)_') { return }
    $end = $Catalog.IndexOf([char]0,$offset,[Math]::Min(64,$Catalog.Length-$offset))
    $name = if ($end -gt $offset) { $Catalog.Substring($offset,$end-$offset) } else { '' }
    if ($binary -ceq '20_117_536' -and $name.Equals('NYSE American (AMEX)')) { $name = 'NYSEAmerican(AMEX)' }
    $code = "$scope/$name"
    $valid = $text.Equals($binary.PadRight(32,[char]0)) -and $name -cmatch '\A[A-Za-z0-9_+./()-]+\z'
    if (!$valid -or $Links.ContainsKey($binary) -or $Names.ContainsKey($code)) {
        # Permanently disqualify collisions on either the textual or binary key
        # and on a second ID with the same name in this market/gateway scope.
        if ($Names.ContainsKey($code)) { $Links[$Names[$code]] = $null }
        $Links[$key] = $null
        $Links[$binary] = $null
    } else { $Links[$binary] = $name }
    $Names[$code] = $binary
}

function Read-EntryCatalog([string]$Catalog, [string]$ExplicitFormat, [switch]$AuctionOnly, [string]$Tif='DAY') {
    # The pinned Axiom 0.54 section is decoded as ISO-8859-1 (one character per byte).
    # Record header: 32-byte decimal key, type at +40. Market and order IDs overlap.
    $dictionary = @()
    $classes = @{}
    $links = @{}
    $names = @{}
    $bc = @{}
    $seen = @{}
    $format = [regex]::new('\G(?<route>[A-Z0-9_-]+ %Side% [A-Z0-9_-]+ Limit(?: %RefSide%)?(?: ANON)?) (?<tif>DAY|IOC)\x00')
    if ($AuctionOnly) {
        # Exact NUL-terminated template at the pinned offset; preserve placeholders.
        # Route eligibility is checked separately by the native consumer.
        $format = [regex]::new('\G(?<full>[A-Za-z0-9_+./()-]+ %Side% [A-Za-z0-9_+./()-]+ (?<kind>MOO|LOO|MOC|LOC)(?: (?:%RefSide%|[A-Za-z0-9_+./()-]+))*)\x00')
    }
    foreach ($tag in [regex]::Matches($Catalog, '[\x07\x09-\x0b]\x00{3}')) {
        $start = $tag.Index - 40
        if ($start -lt 0 -or $start + 54 -gt $Catalog.Length) { continue }
        $type = [int]$tag.Value[0]
        if ($type -eq 10 -or $type -eq 11) {
            Add-CatalogLink $links $names $Catalog $start $type
            continue
        }
        if ($start + 96 -gt $Catalog.Length) { continue }
        $key = [regex]::Match($Catalog.Substring($start,32), '\A([1-9][0-9]{0,7})\x00+\z')
        if (($ExplicitFormat -or $AuctionOnly) -and [int]$tag.Value[0] -eq 7) {
            $candidate = $format.Match($Catalog, $start+93)
            $selected = $candidate.Success -and ($AuctionOnly -or ($candidate.Groups['route'].Value.Equals($ExplicitFormat) -and
                $candidate.Groups['tif'].Value.Equals($Tif)))
            if ($selected -and !$key.Success) { throw 'Invalid entry route class key in the observed catalog' }
        }
        if (!$key.Success) { continue }
        $id = $key.Groups[1].Value
        if ([int]$tag.Value[0] -eq 9) {
            # This five-byte field is positive evidence only for Buy and
            # Sell->Short. It is never evidence of an ordinary Sell preset.
            if ($Catalog.Substring($start+77,5).Equals('BC'.PadRight(5,[char]0))) { $bc[$id] = $true }
            $dictionary += [pscustomobject]@{
                Id=$id; Region=[int]$Catalog[$start+50]; BinaryId=[int]$Catalog[$start+51]
                Code=$Catalog.Substring($start+52,4).TrimEnd([char]0)
                Label=$Catalog.Substring($start+57,39).Split([char]0)[0]
            }
            continue
        }
        if ($seen.ContainsKey($id)) { throw 'Repeated entry class ID in the observed catalog' }
        $seen[$id] = $true
        $binaryId = 0
        for ($i = 0; $i -lt 4; $i++) {
            $binaryId = $binaryId -bor (([int][char]$Catalog[$start+52+$i]) -shl (8*$i))
        }
        if ($binaryId -ne [int]$id) {
            if (($ExplicitFormat -or $AuctionOnly) -and $selected) { throw 'Mismatched entry route class ID in the observed catalog' }
            continue
        }
        $value = $format.Match($Catalog, $start+93)
        if (!$value.Success) { continue }
        if (!$AuctionOnly -and !$value.Groups['tif'].Value.Equals($Tif)) { continue }
        # Ordinary Limit IOC only. A contradictory class is not a second
        # opportunity to choose a DAY, SIOC or modified IOC template.
        if (!$AuctionOnly -and $Tif.Equals('IOC') -and $selected -and
            ([int]$Catalog[$start+56] -ne 1 -or [int]$Catalog[$start+57] -ne 0 -or
             [int]$Catalog[$start+59] -ne 3)) {
            throw 'Inconsistent Limit IOC catalog metadata.'
        }
        $gate = Read-U16 $Catalog ($start+48)
        $dest = Read-U16 $Catalog ($start+50)
        $path = "$($gate)_$dest"
        if ($AuctionOnly) {
            $full = $value.Groups['full'].Value
            if ($full.Length -gt 240 -or [regex]::Matches($full,'%RefSide%').Count -gt 1 -or
                [regex]::Matches($full,' (?:MOO|LOO|MOC|LOC)(?= |\z)').Count -ne 1) {
                throw 'Invalid auction template.'
            }
            $classes[$id] = [pscustomobject]@{Format=$full; Kind=$value.Groups['kind'].Value; Path=$path}
            continue
        }
        $classes[$id] = [pscustomobject]@{
            Route=$value.Groups['route'].Value; Tif=$value.Groups['tif'].Value
            Format=$value.Value.TrimEnd([char]0); Path=$path
        }
    }
    return @{Markets=$dictionary; Classes=$classes; Links=$links; BC=$bc}
}

function Get-EntryMarkets([Xml.XmlDocument]$Xml, $Dictionary) {
    $regions = $Xml.SelectNodes('/KeyboardSetup/Data/Regions/Region[@ID="1" or @name="NCSA"]')
    if ($regions.Count -ne 1 -or !$regions[0].GetAttribute('ID').Equals('1') -or
        !$regions[0].GetAttribute('name').Equals('NCSA') -or $regions[0].SelectNodes('./Markets').Count -ne 1) {
        throw 'Cannot verify a unique NCSA Keyboard Setup region'
    }
    $family = $Xml.DocumentElement.GetAttribute('version') -ceq 'axiom'
    $verified = @{}
    # PProAPI Markets List, rows 15-17. Match the current session and the
    # operator's saved market independently; never borrow a NYSE pair for AMEX.
    foreach ($spec in @(
        @('18','NY','NYSE','New York'),
        @('19','NQ','NASDAQ','NASDAQ'),
        @('20','AM','AMEX','AMEX')
    )) {
        $id,$code,$name,$label = $spec
        $nodes = $regions[0].SelectNodes("./Markets/Market[@name='$name' or @name='$label' or @ID='$id']")
        if ($nodes.Count -ne 1) { continue }
        $saved = $nodes[0].GetAttribute('name')
        if (!$saved.Equals($name) -and !$saved.Equals($label)) { continue }
        if (($family -or $saved -ceq 'New York' -or $name -ceq 'AMEX' -or $nodes[0].HasAttribute('ID')) -and
            !$nodes[0].GetAttribute('ID').Equals($id)) { continue }
        if ($nodes[0].SelectNodes('./SingleOrders').Count -gt 1) { continue }
        $records = @($Dictionary | Where-Object {
            $_.Id -ceq $id -or $_.BinaryId -eq [int]$id -or $_.Code -ceq $code -or $_.Label -cin @($label,$name)
        })
        if ($records.Count -ne 1 -or $records[0].Id -cne $id -or $records[0].BinaryId -ne [int]$id -or
            $records[0].Region -ne 1 -or !$records[0].Code.Equals($code) -or !$records[0].Label.Equals($label)) { continue }
        $verified[$name] = $nodes[0]
    }
    return $verified
}

function Test-PresetPath($Node, $Observed, [string]$Id, [string]$Expected) {
    # The caller already verified this node's unique NCSA market in the XML
    # and the session dictionary. Require its explicit ID for unbound classes.
    $marketId = $Node.GetAttribute('ID')
    if (!$Observed.BC.ContainsKey($marketId) -or !$Observed.Classes.ContainsKey($Id)) { return $false }
    $class = $Observed.Classes[$Id]
    if (!$class.Format.Equals($Expected)) { return $false }
    $words = $Expected.Split(' ')
    $gateway = $words[0]
    $destination = $words[2]
    $path = $catalogPaths["$gateway/$destination"]
    if (!$path -or !$class.Path.Equals($path)) { return $false }
    $gateKey = "$($marketId)_$($path.Split('_')[0])"
    $destKey = "$($marketId)_$path"
    if (!$gateway.Equals($Observed.Links[$gateKey]) -or !$destination.Equals($Observed.Links[$destKey])) { return $false }
    foreach ($other in $Observed.Classes.Keys) {
        if ($other -cne $Id -and $Observed.Classes[$other].Format.Equals($Expected)) { return $false }
    }
    return $true
}

function Get-RouteBinding($Node, $Observed, [string]$Format, [string]$Route, [bool]$AllowPreset, [string]$Tif) {
    if (!$Node) { return @{error='No verified market in the saved NCSA profile.'} }
    $classes = $Observed.Classes
    $ids = @($Classes.Keys | Where-Object { $Classes[$_].Route.Equals($Format) -and $Classes[$_].Tif.Equals($Tif) })
    $missing = "Expected one exact Limit $Tif catalog class for the selected route."
    if ($ids.Count -ne 1) { return @{error=$missing} }
    $bindingId = $ids[0]
    # All IOC routes and the two newer DAY routes require pinned class and
    # market links even for saved shortcuts. Keep legacy DAY bindings intact.
    $ioc = $Tif.Equals('IOC')
    $expectedId = if ($ioc) { $iocPresets[$Route] } else { $dayPresets[$Route] }
    $strong = $ioc -or $Route -cin @('EDGX_ROUT','NSDQ_NSDQ')
    if ((!$ioc -and $iocPresets.ContainsValue($bindingId)) -or
        ($strong -and (!$bindingId.Equals($expectedId) -or
                       !(Test-PresetPath $Node $Observed $bindingId "$Format $Tif")))) {
        return @{error=$missing}
    }
    $source = 'configured_' + $Tif.ToLowerInvariant()
    $sides = @{}
    foreach ($row in $Node.SelectNodes('./SingleOrders/SingleOrder')) {
        $id = $row.GetAttribute('orderClassId')
        if ($id -cnotmatch '\A[1-9][0-9]{0,7}\z') { $AllowPreset = $false }
        if (!$id.Equals($bindingId)) { continue }
        $side = $row.GetAttribute('side')
        if ($side -cnotmatch '\A[BSC]\z' -or !$row.GetAttribute('referenceSide').Equals('None')) {
            return @{error='The selected route requires valid saved sides and Reference Side=None.'}
        }
        $sides[$side] = $true
    }
    if (!$sides.Count -and $AllowPreset -and $bindingId.Equals($expectedId) -and
        ($strong -or (Test-PresetPath $Node $Observed $bindingId "$Format $Tif"))) {
        $source = 'preset_' + $Tif.ToLowerInvariant()
    } elseif (!$sides.B -or !$sides.C) {
        return @{error='The selected route requires saved Buy and Sell->Short on the same class.'}
    }
    $template = $Classes[$bindingId].Format.Replace(' %RefSide%', '')
    return @{route=$Route; source=$source; classPair="$bindingId/$bindingId"
        buy=$template.Replace('%Side%', 'Buy'); sell=$template.Replace('%Side%', 'Sell->Short')}
}

function Get-AuctionSnapshot([Xml.XmlDocument]$Xml, [string]$Catalog) {
    $observed = Read-EntryCatalog $Catalog -AuctionOnly
    $markets = Get-EntryMarkets $Xml $observed.Markets
    if (!$markets.Count) { throw 'No verified market.' }
    $rows = [ordered]@{}
    foreach ($name in 'NASDAQ','NYSE','AMEX') {
        if (!$markets.ContainsKey($name)) { continue }
        $sides = @{}
        $bound = @{}
        $canInspectPresets = $true
        foreach ($row in $markets[$name].SelectNodes('./SingleOrders/SingleOrder')) {
            $id = $row.GetAttribute('orderClassId')
            if ($id -cnotmatch '\A[1-9][0-9]{0,7}\z') { $canInspectPresets = $false; continue }
            $bound[$id] = $true
            if (!$observed.Classes.ContainsKey($id)) { continue }
            $side = $row.GetAttribute('side')
            $reference = $row.GetAttribute('referenceSide')
            if ($side -cnotmatch '\A[BSC]\z') { continue }
            if (!$reference.Equals('None') -and ($reference.Length -or
                $observed.Classes[$id].Format.Contains('%RefSide%'))) { continue }
            if (!$sides.ContainsKey($id)) { $sides[$id] = @{} }
            $sides[$id][$side] = $true
        }
        if ($canInspectPresets) {
            foreach ($id in $auctionPresets[$name].Keys) {
                # Even an incomplete or unusable binding blocks substitution.
                if (!$bound.ContainsKey($id) -and
                    (Test-PresetPath $markets[$name] $observed $id $auctionPresets[$name][$id])) {
                    $sides[$id] = @{B=$true; C=$true}
                }
            }
        }
        foreach ($id in ($sides.Keys | Sort-Object { [int]$_ })) {
            $saved = ''
            foreach ($side in 'B','S','C') {
                if ($sides[$id].ContainsKey($side)) { $saved += $side }
            }
            # C is Sell->Short, never proof of an ordinary S. Keep distinct IDs
            # separate even if their format and venue happen to be identical.
            $item = $observed.Classes[$id]
            $result = [ordered]@{
                market=$name; kind=$item.Kind; id=$id; format=$item.Format; sides=$saved
            }
            if (!$bound.ContainsKey($id)) { $result.Add('source','preset') }
            $rows.Add([string]$rows.Count, $result)
        }
    }
    [pscustomobject]@{Markets=@($markets.Keys | Sort-Object); Rows=$rows}
}

function ConvertTo-AuctionJson($Snapshot, [string]$User, [uint32]$ObservedApiPid, [string]$Stamp, [string]$ProfileHash) {
    if ($User -cnotmatch '\A[A-Za-z0-9_-]{1,80}\z' -or !$ObservedApiPid -or
        $Stamp -cnotmatch '\A[0-9]{4}-[0-9]{2}-[0-9]{2}_[0-9]{2}-[0-9]{2}-[0-9]{2}\z' -or
        $ProfileHash -cnotmatch '\A[0-9A-F]{64}\z') { throw 'Invalid auction identity.' }
    $result = [ordered]@{schema='next-ppro-auction-v1'; user=$User; pid=$ObservedApiPid
        generation="$Stamp/$ProfileHash"; rows=$Snapshot.Rows}
    $json = ConvertTo-Json -InputObject $result -Depth 5 -Compress
    # Include the Windows console's trailing CRLF in the native pipe limit.
    if ($json.Length -gt 4094 -or $json -cmatch '[^\x20-\x7e]|\\') { throw 'Invalid auction JSON.' }
    return $json
}

function Get-TemplateSnapshot([Xml.XmlDocument]$Xml, [string]$Catalog, [string]$RequestedMarket, [string]$RequestedRoute, [string]$Tif='DAY') {
    $explicitFormat = Get-RouteFormat $RequestedMarket $RequestedRoute $Tif
    $observed = Read-EntryCatalog $Catalog $explicitFormat -Tif $Tif
    $markets = Get-EntryMarkets $Xml $observed.Markets
    # Resolve both sides independently in each market from this one profile and catalog.
    # Never combine a Buy from one market with a Sell->Short from the other.
    $binding = $null
    foreach ($name in $RequestedMarket.Split('+')) {
        $candidate = Get-RouteBinding $markets[$name] $observed $explicitFormat $RequestedRoute ($name -ceq $RequestedMarket) $Tif
        if (!$candidate) { throw "Missing route binding for $name." }
        if ($candidate.error) {
            $binding = $candidate
            if ($name -cne $RequestedMarket) { $binding.error = "$name - $($candidate.error)" }
            break
        }
        if ($binding -and ($binding.classPair -cne $candidate.classPair -or $binding.route -cne $candidate.route -or
            $binding.source -cne $candidate.source -or $binding.buy -cne $candidate.buy -or $binding.sell -cne $candidate.sell)) {
            $binding = @{error='NASDAQ and NYSE require the same saved Limit DAY pair and catalog class.'}
            break
        }
        $binding = $candidate
    }
    [pscustomobject]@{Market=$RequestedMarket; Route=$RequestedRoute; Tif=$Tif; Markets=@($markets.Keys | Sort-Object); Binding=$binding}
}

function ConvertTo-EntryPairJson($Snapshot, [string]$User, [uint32]$ObservedApiPid, [string]$Stamp, [string]$ProfileHash) {
    foreach ($name in $Snapshot.Market.Split('+')) {
        if ($name -cnotin $Snapshot.Markets) { throw "No verified $name market in the saved NCSA profile." }
    }
    if (!$Snapshot.Binding -or $Snapshot.Binding.error) {
        throw "Cannot verify $($Snapshot.Market) $($Snapshot.Route). $($Snapshot.Binding.error)"
    }
    $result = $Snapshot.Binding.Clone()
    $result.schema = 'next-ppro-entry-' + $Snapshot.Tif.ToLowerInvariant() + '-v1'
    $result.kind = 'Limit ' + $Snapshot.Tif
    $result.market = $Snapshot.Market
    $result.side = 'short'
    $result.user = $User
    $result.pid = $ObservedApiPid
    $result.generation = "$Stamp/$ProfileHash/$($result.classPair)"
    $result.Remove('classPair')
    # Windows PowerShell escapes the arrow in Sell->Short. Literal ASCII '>'
    # is valid JSON, and the native reader deliberately accepts only ASCII.
    ($result | ConvertTo-Json -Compress).Replace('\u003e', '>')
}

if ($SelfTest) {
    function New-FixtureMarket([int]$Id, [string]$Code, [string]$Label) {
        $zero = [string][char]0
        ([string]$Id).PadRight(40,[char]0) + [char]9 + ($zero * 9) + [char]1 + [char]$Id +
            $Code.PadRight(5,[char]0) + $Label.PadRight(39,[char]0)
    }
    $nqMarket = New-FixtureMarket 19 'NQ' 'NASDAQ'
    $nyMarket = New-FixtureMarket 18 'NY' 'New York'
    $amMarket = New-FixtureMarket 20 'AM' 'AMEX'
    $fixtureMarkets = $nqMarket + $nyMarket + $amMarket
    $xmlText = '<KeyboardSetup version="axiom-0.54"><Data><Regions><Region ID="1" name="NCSA"><Markets><Market name="NASDAQ"><SingleOrders><SingleOrder side="B" referenceSide="None" orderClassId="71"/><SingleOrder side="C" referenceSide="None" orderClassId="71"/></SingleOrders></Market></Markets></Region></Regions></Data></KeyboardSetup>'
    $profile = Read-KeyboardProfile ([Text.Encoding]::ASCII.GetBytes($xmlText))
    $catalogPrefix = '71' + ([string][char]0 * 38) + [char]7 + ([string][char]0 * 11) + [char]71 + ([string][char]0 * 40)
    $arca = 'ARCA %Side% ARCX Limit %RefSide%'
    $edga = 'EDGA %Side% ROUT Limit %RefSide%'
    $day = $catalogPrefix + $arca + ' DAY' + [char]0
    $ioc = $catalogPrefix.Replace('71','72').Replace([char]71,[char]72) + $arca + ' IOC' + [char]0
    $r = (Get-TemplateSnapshot $profile ($fixtureMarkets+$day+$ioc) NASDAQ ARCA_ARCX).Binding
    if ($r.buy -cne 'ARCA Buy ARCX Limit DAY' -or $r.sell -cne 'ARCA Sell->Short ARCX Limit DAY') { throw 'DAY binding failed' }
    foreach ($bad in @($ioc,$day.Replace('DAY','IOC'),$day.Replace('ARCX','ROUT'))) {
        if (!(Get-TemplateSnapshot $profile ($fixtureMarkets+$bad) NASDAQ ARCA_ARCX).Binding.error) { throw 'Invalid DAY candidate' }
    }
    $buy = '<SingleOrder side="B" referenceSide="None" orderClassId="71"/>'
    $short = '<SingleOrder side="C" referenceSide="None" orderClassId="71"/>'
    $both = $buy + $short
    function New-FixtureProfile([string]$Nq, [string]$Ny, [string]$Am) {
        $xml = '<KeyboardSetup version="axiom"><Data><Regions><Region ID="1" name="NCSA"><Markets>' +
            '<Market ID="19" name="NASDAQ"><SingleOrders>' + $Nq + '</SingleOrders></Market>' +
            '<Market ID="18" name="New York"><SingleOrders>' + $Ny + '</SingleOrders></Market>' +
            '<Market ID="20" name="AMEX"><SingleOrders>' + $Am + '</SingleOrders></Market>' +
            '</Markets></Region></Regions></Data></KeyboardSetup>'
        Read-KeyboardProfile ([Text.Encoding]::ASCII.GetBytes($xml))
    }
    $edgaDay = $catalogPrefix + $edga + ' DAY' + [char]0
    $catalog = $fixtureMarkets + $edgaDay
    $full = New-FixtureProfile $both $both $both
    foreach ($venue in 'NASDAQ','NYSE','AMEX','NASDAQ+NYSE') {
        $snapshot = Get-TemplateSnapshot $full $catalog $venue EDGA_ROUT
        $json = ConvertTo-EntryPairJson $snapshot MOCK 123 stamp hash
        $pairData = $json | ConvertFrom-Json
        if (@($pairData.PSObject.Properties).Count -ne 11 -or $pairData.market -cne $venue -or
            $pairData.route -cne 'EDGA_ROUT' -or $pairData.generation -cne 'stamp/hash/71/71' -or
            $pairData.buy -cne 'EDGA Buy ROUT Limit DAY' -or $pairData.sell -cne 'EDGA Sell->Short ROUT Limit DAY' -or
            $json.Contains('\u')) { throw "Invalid DAY pair output for $venue" }
    }
    foreach ($bad in @((New-FixtureProfile $buy $both), (New-FixtureProfile $both $short),
                       (New-FixtureProfile $buy $short), (New-FixtureProfile $both $both.Replace('None','Bid')), $profile)) {
        $snapshot = Get-TemplateSnapshot $bad $catalog 'NASDAQ+NYSE' EDGA_ROUT
        if (!$snapshot.Binding.error) { throw 'Incomplete dual-market binding' }
        $blocked = $false
        try { $null = ConvertTo-EntryPairJson $snapshot MOCK 123 stamp hash }
        catch { $blocked = $true }
        if (!$blocked) { throw 'Partial dual-market binding emitted a pair' }
    }
    $duplicateClass = $catalogPrefix.Replace('71','72').Replace([char]71,[char]72) + $edga + ' DAY' + [char]0
    # A complete neighboring market must not authorize a missing or partial AMEX binding.
    foreach ($bad in @((New-FixtureProfile $both $both), (New-FixtureProfile $both $both $buy),
                       (New-FixtureProfile $both $both $short), (New-FixtureProfile $both $both $both.Replace('None','Bid')),
                       (Read-KeyboardProfile ([Text.Encoding]::ASCII.GetBytes($xmlText.Replace('NASDAQ','AMEX')))),
                       (Read-KeyboardProfile ([Text.Encoding]::ASCII.GetBytes($full.OuterXml.Replace('ID="20"','ID="21"')))))) {
        $snapshot = Get-TemplateSnapshot $bad $catalog AMEX EDGA_ROUT
        if (!$snapshot.Binding.error) { throw 'Unverified saved AMEX pair' }
        $blocked = $false
        try { $null = ConvertTo-EntryPairJson $snapshot MOCK 123 stamp hash }
        catch { $blocked = $true }
        if (!$blocked) { throw 'Invalid AMEX profile emitted a pair' }
    }
    foreach ($bad in @(($nqMarket+$nyMarket+$edgaDay), ($catalog+$amMarket),
                       ($catalog+$duplicateClass), $catalog.Replace('DAY','IOC'),
                       ((New-FixtureMarket 21 AM AMEX)+$edgaDay), ((New-FixtureMarket 20 NY AMEX)+$edgaDay),
                       ((New-FixtureMarket 20 AM 'New York')+$edgaDay))) {
        if (!(Get-TemplateSnapshot $full $bad AMEX EDGA_ROUT).Binding.error) { throw 'Invalid AMEX catalog' }
    }
    $mixed = New-FixtureProfile $both $both.Replace('71','72') $both.Replace('71','72')
    $mixedCatalog = $fixtureMarkets + $day + $duplicateClass
    if ((Get-TemplateSnapshot $mixed $mixedCatalog NASDAQ ARCA_ARCX).Binding.classPair -cne '71/71' -or
        (Get-TemplateSnapshot $mixed $mixedCatalog NYSE EDGA_ROUT).Binding.classPair -cne '72/72' -or
        (Get-TemplateSnapshot $mixed $mixedCatalog AMEX EDGA_ROUT).Binding.classPair -cne '72/72' -or
        !(Get-TemplateSnapshot $mixed $mixedCatalog NASDAQ EDGA_ROUT).Binding.error) {
        throw 'Per-market DAY binding crossed routes'
    }
    foreach ($bad in @(($nqMarket+$edgaDay), ($nyMarket+$edgaDay), ($catalog+$nyMarket),
                       ($catalog+$duplicateClass), $catalog.Replace('DAY','IOC'))) {
        if (!(Get-TemplateSnapshot $full $bad 'NASDAQ+NYSE' EDGA_ROUT).Binding.error) { throw 'Invalid dual-market catalog' }
    }
    $partial = New-FixtureProfile $both $buy $short
    $duplicateArca = $duplicateClass.Replace($edga,$arca)
    foreach ($venue in 'NYSE','AMEX') {
        $snapshot = Get-TemplateSnapshot $full $mixedCatalog $venue ARCA_ARCX
        $pairData = ConvertTo-EntryPairJson $snapshot MOCK 123 stamp hash | ConvertFrom-Json
        if ($pairData.market -cne $venue -or $pairData.route -cne 'ARCA_ARCX' -or
            $pairData.generation -cne 'stamp/hash/71/71' -or $pairData.buy -cne 'ARCA Buy ARCX Limit DAY' -or
            $pairData.sell -cne 'ARCA Sell->Short ARCX Limit DAY') { throw "Invalid ARCA pair for $venue" }
        if (!(Get-TemplateSnapshot $mixed $mixedCatalog $venue ARCA_ARCX).Binding.error -or
            !(Get-TemplateSnapshot $partial $mixedCatalog $venue ARCA_ARCX).Binding.error -or
            !(Get-TemplateSnapshot $full ($fixtureMarkets+$day+$duplicateArca) $venue ARCA_ARCX).Binding.error -or
            !(Get-TemplateSnapshot $full ($fixtureMarkets+$ioc) $venue ARCA_ARCX).Binding.error) {
            throw "Missing, incomplete or ambiguous ARCA binding accepted for $venue"
        }
    }
    foreach ($venue in 'NASDAQ','NYSE','AMEX','NASDAQ+NYSE') {
        foreach ($route in 'ARCA_ARCX','arca_arcx','') {
            if ($venue -cne 'NASDAQ+NYSE' -and $route -ceq 'ARCA_ARCX') { continue }
            $blocked = $false
            try { $null = Get-TemplateSnapshot $full ($fixtureMarkets+$day) $venue $route }
            catch { $blocked = $_.Exception.Message.StartsWith('Unsupported entry route') }
            if (!$blocked) { throw "Invalid route for $venue" }
        }
    }
    # Synthetic visible captions only. No EnumWindows or broker calls in the tests.
    function New-Caption([int]$Handle, [string]$Title, [int]$Thread=10) {
        [pscustomobject]@{Handle=[IntPtr]$Handle; Title=$Title; Thread=$Thread}
    }
    $title = 'TEST_1 - Live trading - PPro8 axiom-0.54 [Layout: Unit-A]'
    $shell = New-Caption 10 'PPro8'
    $live = New-Caption 11 $title
    $selected = Select-LiveProfile @($shell,$live)
    if ($selected.User -cne 'TEST_1' -or $selected.Layout -cne 'Unit-A' -or
        !(Test-SameLiveProfile $selected (Select-LiveProfile @($live,$shell)))) { throw 'Live profile selection failed' }
    foreach ($bad in @(@($shell), @($live,(New-Caption 12 $title)),
                       @($live,(New-Caption 12 $title.Replace('TEST_1','OTHER'))),
                       @($live,(New-Caption 12 $title.Replace('0.54','0.55'))),
                       @((New-Caption 12 $title.Replace('Unit-A','..'))),
                       @((New-Caption 12 ($title+[char]10))), @((New-Caption 0 $title)))) {
        $blocked = $false
        try { $null = Select-LiveProfile $bad } catch { $blocked = $true }
        if (!$blocked) { throw 'Ambiguous or unsupported Live profile accepted' }
    }
    foreach ($changed in @((New-Caption 12 $title), (New-Caption 11 $title 20),
                           (New-Caption 11 $title.Replace('Unit-A','Unit-B')))) {
        if (Test-SameLiveProfile $selected (Select-LiveProfile @($changed))) { throw 'Window change undetected' }
    }

    function New-U16([int]$Value) {
        [Text.Encoding]::GetEncoding(28591).GetString([BitConverter]::GetBytes([uint16]$Value))
    }
    function New-Class([int]$Id, [string]$Template, [int]$BinaryId=$Id, [int]$Gate=0, [int]$Dest=0) {
        $zero = [string][char]0
        $bytes = [Text.Encoding]::GetEncoding(28591).GetString([BitConverter]::GetBytes($BinaryId))
        ([string]$Id).PadRight(40,[char]0) + [char]7 + ($zero * 7) + (New-U16 $Gate) +
            (New-U16 $Dest) + $bytes + ($zero * 37) + $Template + $zero
    }
    function New-Orders([int]$Id, [string]$Sides, [string]$Reference='') {
        $text = ''
        foreach ($s in $Sides.ToCharArray()) {
            $text += '<SingleOrder orderClassId="' + $Id + '" side="' + $s + '"'
            if ($Reference) { $text += ' referenceSide="' + $Reference + '"' }
            $text += '/>'
        }
        $text
    }
    $moo = New-Class 888 'NSDQ %Side% NSDQ MOO Regular OnOpen'
    $loo = New-Class 882 'NSDQ %Side% NSDQ LOO %RefSide% ImbalanceOnly OnOpen'
    $moc = New-Class 886 'NSDQ %Side% NSDQ MOC DAY'
    $loc = New-Class 880 'NSDQ %Side% NSDQ LOC %RefSide% ImbalanceOnly DAY'
    $ny = (New-Class 2840 'NYSE %Side% NYSE MOC Regular DAY') + (New-Class 286 'ROSN %Side% RosenblattDQuoteClose MOC DAY')
    $am = (New-Class 794 'ARCA %Side% PO+ MOC DAY') + (New-Class 903 'NYSE %Side% NYSEAmerican(AMEX) LOO %RefSide% OnOpen')
    $auctionCatalog = $fixtureMarkets + $day + $moo + $loo + $moc + $loc + $ny + $am
    $nqSaved = $both + (New-Orders 888 CCBB) + (New-Orders 886 CB None) + (New-Orders 880 BC None) +
        (New-Orders 882 BC None) + (New-Orders 882 S) + (New-Orders 886 S Ask)
    $nySaved = (New-Orders 286 CB) + (New-Orders 2840 CB)
    $amSaved = (New-Orders 794 BC) + (New-Orders 903 SCBB None)
    $saved = New-FixtureProfile $nqSaved $nySaved $amSaved
    $a = Get-AuctionSnapshot $saved $auctionCatalog
    $stamp = '2026-12-17_03-04-05'
    $hash = 'A' * 64
    $encoded = ConvertTo-AuctionJson $a MOCK 123 $stamp $hash
    $decoded = $encoded | ConvertFrom-Json
    $dayPair = ConvertTo-EntryPairJson (Get-TemplateSnapshot $saved $auctionCatalog NASDAQ ARCA_ARCX) MOCK 123 $stamp $hash | ConvertFrom-Json
    if ($encoded.Length -gt 4094 -or $encoded -cmatch '[^\x20-\x7e]|\\' -or $decoded.schema -cne 'next-ppro-auction-v1' -or
        $decoded.user -cne 'MOCK' -or $decoded.pid -ne 123 -or $decoded.generation -cne "$stamp/$hash" -or
        ($decoded.generation+'/71/71') -cne $dayPair.generation -or @($decoded.PSObject.Properties).Count -ne 5 -or
        @($decoded.rows.PSObject.Properties).Count -ne 8) { throw 'Invalid auction JSON envelope' }
    $expected = @('NASDAQ LOC 880 BC','NASDAQ LOO 882 BC','NASDAQ MOC 886 BC','NASDAQ MOO 888 BC',
                  'NYSE MOC 286 BC','NYSE MOC 2840 BC','AMEX MOC 794 BC','AMEX LOO 903 BSC')
    for ($i = 0; $i -lt $expected.Count; ++$i) {
        $r = $decoded.rows.PSObject.Properties[[string]$i].Value
        if (@($r.PSObject.Properties).Count -ne 5 -or $r.id -isnot [string] -or
            "$($r.market) $($r.kind) $($r.id) $($r.sides)" -cne $expected[$i] -or
            !$auctionCatalog.Contains($r.format + [char]0)) { throw "Invalid auction class at index $i" }
    }
    $cross = New-FixtureProfile (New-Orders 888 B) (New-Orders 888 S) (New-Orders 888 C)
    $split = Get-AuctionSnapshot $cross $auctionCatalog
    if ($split.Rows.Count -ne 3 -or $split.Rows['0'].sides -cne 'B' -or $split.Rows['1'].sides -cne 'S' -or
        $split.Rows['2'].sides -cne 'C') { throw 'Combined auction sides across markets' }
    $partial = Get-AuctionSnapshot $cross ($nqMarket+$nyMarket+$moo)
    if ($partial.Rows.Count -ne 2 -or $partial.Rows['1'].market -cne 'NYSE') { throw 'Unverified auction market' }
    $invalid = New-FixtureProfile (New-Orders 882 BSC) (New-Orders 286 BSC Bid) (New-Orders 794 XYZ)
    $empty = ConvertTo-AuctionJson (Get-AuctionSnapshot $invalid $auctionCatalog) MOCK 123 $stamp $hash
    if (!$empty.Contains('"rows":{}')) { throw 'Missing references or unknown sides yielded a candidate' }
    foreach ($bad in @($moo.TrimEnd([char]0), $moo.Replace('NSDQ %Side%',' NSDQ %Side%'),
                       $moo.Replace('%Side%','Sell'), $moo.Replace('MOO','MOOX'), $moo.Replace([char]7,[char]8))) {
        if ((Get-AuctionSnapshot $cross ($fixtureMarkets+$bad)).Rows.Count) { throw 'Invalid auction record accepted' }
    }
    foreach ($bad in @(($auctionCatalog+$moo), ($auctionCatalog+$fixtureMarkets),
                       ($fixtureMarkets+(New-Class 888 'NSDQ %Side% NSDQ MOO Regular OnOpen' 889)),
                       ($fixtureMarkets+$moo.Replace('888','088')))) {
        $blocked = $false
        try { $null = Get-AuctionSnapshot $cross $bad } catch { $blocked = $true }
        if (!$blocked) { throw 'Ambiguous or mismatched auction catalog accepted' }
    }
    $many = [ordered]@{}
    for ($i = 0; $i -lt 45; ++$i) { $many.Add([string]$i,$a.Rows['0']) }
    $blocked = $false
    try { $null = ConvertTo-AuctionJson ([pscustomobject]@{Rows=$many}) MOCK 123 $stamp $hash }
    catch { $blocked = $true }
    if (!$blocked) { throw 'Oversized auction result accepted' }

    # Synthetic type 9/10/11 evidence for unbound presets. A shortcut from
    # another venue must not contribute a side to any of these classes.
    function New-Link([int]$M, [int]$G, [int]$D, [string]$Label) {
        $zero = [string][char]0
        if (!$D) {
            return "$($M)_$G".PadRight(40,[char]0) + [char]10 + ($zero * 7) +
                (New-U16 $G) + [char]$M + $Label + $zero
        }
        "$($M)_$($G)_$D".PadRight(40,[char]0) + [char]11 + ($zero * 7) +
            (New-U16 $M) + (New-U16 $D) + (New-U16 $G) + $Label + $zero
    }
    $bcNq = $nqMarket.Remove(77,2).Insert(77,'BC')
    $bcNy = $nyMarket.Remove(77,2).Insert(77,'BC')
    $bcAm = $amMarket.Remove(77,2).Insert(77,'BC')
    $bcMarkets = $bcNq + $bcNy + $bcAm
    $noKeys = New-FixtureProfile '' '' ''
    $paths = ''
    $dayClasses = ''
    function New-IocClass([int]$Id, [int]$Gate, [int]$Dest, [string]$Format) {
        $record = New-Class $Id $Format $Id $Gate $Dest
        $record.Remove(56,4).Insert(56,([string][char]1+[char]0+[char]0+[char]3))
    }
    foreach ($spec in @(
        @('ARCA_ARCX',789,30,12,'ARCA','ARCX',790), @('EDGA_ROUT',966,4,80,'EDGA','ROUT',967),
        @('EDGX_ROUT',1169,7,80,'EDGX','ROUT',1170), @('NSDQ_NSDQ',891,34,61,'NSDQ','NSDQ',892)
    )) {
        $route,$id,$g,$d,$gw,$dest,$iocId = $spec
        $template = "$gw %Side% $dest Limit %RefSide% DAY"
        $record = New-Class $id $template $id $g $d
        $immediate = New-IocClass $iocId $g $d "$gw %Side% $dest Limit %RefSide% IOC"
        $dayClasses += $record
        foreach ($venue in @(@('NASDAQ',19),@('NYSE',18),@('AMEX',20))) {
            $marketName,$m = $venue
            $links = (New-Link $m $g 0 $gw) + (New-Link $m $g $d $dest)
            $paths += $links
            $local = $bcMarkets + $links + $record
            $sample = Get-TemplateSnapshot $noKeys $local $marketName $route
            $pairData = ConvertTo-EntryPairJson $sample MOCK 123 $stamp $hash | ConvertFrom-Json
            if ($pairData.schema -cne 'next-ppro-entry-day-v1' -or $pairData.kind -cne 'Limit DAY' -or
                $pairData.generation -cne "$stamp/$hash/$id/$id" -or $pairData.source -cne 'preset_day' -or
                $pairData.route -cne $route -or $pairData.market -cne $marketName -or
                $pairData.buy -cne "$gw Buy $dest Limit DAY" -or $pairData.sell -cne "$gw Sell->Short $dest Limit DAY") {
                throw "Unbound DAY binding failed: $marketName $route"
            }
            $savedSides = New-Orders $id CB None
            $allSaved = New-FixtureProfile $savedSides $savedSides $savedSides
            if ((Get-TemplateSnapshot $allSaved $local $marketName $route).Binding.source -cne 'configured_day') {
                throw 'A preset overrode a saved binding'
            }
            # The other TIF may be configured and available at the same time.
            $iocSides = $savedSides + (New-Orders $iocId BC None)
            $bothTifs = New-FixtureProfile $iocSides $iocSides $iocSides
            $combined = $local + $immediate
            foreach ($entry in @(@($allSaved,'preset_ioc'), @($bothTifs,'configured_ioc'))) {
                $sample = Get-TemplateSnapshot $entry[0] $combined $marketName $route IOC
                $raw = ConvertTo-EntryPairJson $sample MOCK 123 $stamp $hash
                $pairData = $raw | ConvertFrom-Json
                if (@($pairData.PSObject.Properties).Count -ne 11 -or $raw.Contains('\u') -or
                    $pairData.schema -cne 'next-ppro-entry-ioc-v1' -or $pairData.kind -cne 'Limit IOC' -or
                    $pairData.generation -cne "$stamp/$hash/$iocId/$iocId" -or $pairData.source -cne $entry[1] -or
                    $pairData.route -cne $route -or $pairData.market -cne $marketName -or
                    $pairData.user -cne 'MOCK' -or $pairData.pid -ne 123 -or $pairData.side -cne 'short' -or
                    $pairData.buy -cne "$gw Buy $dest Limit IOC" -or $pairData.sell -cne "$gw Sell->Short $dest Limit IOC") {
                    throw "IOC binding failed: $marketName $route"
                }
            }
            $explicitDay = Get-TemplateSnapshot $bothTifs $combined $marketName $route DAY
            $implicitDay = Get-TemplateSnapshot $bothTifs $combined $marketName $route
            if ($explicitDay.Binding.source -cne 'configured_day' -or $implicitDay.Binding.buy -cne "$gw Buy $dest Limit DAY" -or
                $explicitDay.Binding.classPair -cne "$id/$id" -or $implicitDay.Binding.classPair -cne "$id/$id" -or
                !(Get-TemplateSnapshot $bothTifs $local $marketName $route IOC).Binding.error -or
                !(Get-TemplateSnapshot $bothTifs ($bcMarkets+$links+$immediate) $marketName $route DAY).Binding.error -or
                !(Get-TemplateSnapshot $bothTifs ($bcMarkets+$immediate) $marketName $route IOC).Binding.error) {
                throw "IOC/DAY substitution or unverified IOC path: $marketName $route"
            }
            if ($route -cin @('EDGX_ROUT','NSDQ_NSDQ')) {
                $other = New-Orders 1234 BC None
                $otherProfile = New-FixtureProfile $other $other $other
                $otherClass = $bcMarkets + $links + (New-Class 1234 $template 1234 $g $d)
                if (!(Get-TemplateSnapshot $allSaved ($bcMarkets+$record) $marketName $route).Binding.error -or
                    !(Get-TemplateSnapshot $otherProfile $otherClass $marketName $route).Binding.error) {
                    throw 'Saved EDGX or NSDQ bypassed the pinned catalog evidence'
                }
            }
        }
    }
    $gw = New-Link 19 34 0 NSDQ
    $dest = New-Link 19 34 61 NSDQ
    $nsdq = New-Class 891 'NSDQ %Side% NSDQ Limit %RefSide% DAY' 891 34 61
    $nqPreset = $bcNq+$gw+$dest+$nsdq
    foreach ($savedSides in @((New-Orders 891 B None),(New-Orders 891 C None),(New-Orders 891 BS None),
                               (New-Orders 891 BC Bid),(New-Orders 891 BC),(New-Orders 891 X None),
                               (New-Orders 891 BC None).Replace('891','0891'))) {
        $partial = New-FixtureProfile $savedSides '' ''
        if (!(Get-TemplateSnapshot $partial $nqPreset NASDAQ NSDQ_NSDQ).Binding.error) { throw 'DAY fell back from a broken shortcut' }
    }
    foreach ($bad in @(
        ($fixtureMarkets+$gw+$dest+$nsdq), $nqPreset.Replace('BC','BS'), $nqPreset.Replace('BC','CB'),
        ($bcNq.Remove(79,1).Insert(79,'S')+$gw+$dest+$nsdq),
        ($bcNq+$dest+$nsdq), ($bcNq+$gw+$nsdq), ($bcNq+$gw+$dest.TrimEnd([char]0)),
        ($nqPreset+$gw), ($nqPreset+$dest), ($nqPreset+(New-Link 19 33 0 NSDQ)),
        ($nqPreset+(New-Link 19 34 62 NSDQ)), ($bcNq+$gw+(New-Link 18 34 61 NSDQ)+$nsdq),
        ($bcNq+(New-Link 19 34 0 OTHER)+$dest+$nsdq), ($bcNq+$gw+(New-Link 19 34 61 OTHER)+$nsdq),
        $nqPreset.Replace('19_34_61','19_34_60'), $nqPreset.Replace('19_34','18_34'),
        ($bcNq+$gw+$dest+(New-Class 891 'NSDQ %Side% NSDQ Limit %RefSide% DAY' 891 34 62)),
        ($bcNq+$gw+$dest+(New-Class 892 'NSDQ %Side% NSDQ Limit %RefSide% DAY' 892 34 61)),
        ($nqPreset+(New-Class 892 'NSDQ %Side% NSDQ Limit %RefSide% DAY' 892 34 61)),
        $nqPreset.Replace(' %RefSide%',''), $nqPreset.Replace(' DAY',' IOC'))) {
        if (!(Get-TemplateSnapshot $noKeys $bad NASDAQ NSDQ_NSDQ).Binding.error) { throw 'Incomplete or ambiguous preset evidence' }
    }
    if (!(Get-TemplateSnapshot $noKeys ($bcMarkets+$paths+$dayClasses) 'NASDAQ+NYSE' EDGA_ROUT).Binding.error) {
        throw 'Unbound DAY must require a single market'
    }
    foreach ($badTif in @('SIOC','GTC','ioc','DAY ','IOC DAY','',('I'+[char]173+'OC'))) {
        $blocked = $false
        try { $null = Get-TemplateSnapshot $noKeys $nqPreset NASDAQ NSDQ_NSDQ $badTif }
        catch { $blocked = $_.Exception.Message.StartsWith('Only DAY or single-market IOC') }
        if (!$blocked) { throw 'Unsupported or malformed entry TIF accepted' }
    }
    $blocked = $false
    try { $null = Get-TemplateSnapshot $noKeys ($bcMarkets+$paths+$dayClasses) 'NASDAQ+NYSE' EDGA_ROUT IOC }
    catch { $blocked = $_.Exception.Message.StartsWith('Only DAY or single-market IOC') }
    if (!$blocked) { throw 'IOC must require a single market' }
    $iocText = 'NSDQ %Side% NSDQ Limit %RefSide% IOC'
    $immediate = New-IocClass 892 34 61 $iocText
    $iocBase = $bcMarkets + $paths + $dayClasses
    $iocCatalog = $iocBase + $immediate
    $iocSides = New-Orders 892 BC None
    $boundIoc = New-FixtureProfile $iocSides $iocSides $iocSides
    foreach ($savedSides in @((New-Orders 892 B None),(New-Orders 892 C None),(New-Orders 892 BS None),
                              (New-Orders 892 BC Bid),(New-Orders 892 BC),(New-Orders 892 X None),
                              ((New-Orders 892 B None)+(New-Orders 891 C None)),
                              ($iocSides+(New-Orders 892 B Ask)), $iocSides.Replace('892','0892'))) {
        $partial = New-FixtureProfile $savedSides $iocSides $iocSides
        if (!(Get-TemplateSnapshot $partial $iocCatalog NASDAQ NSDQ_NSDQ IOC).Binding.error) {
            throw 'IOC fell back or combined different classes, TIFs or markets'
        }
    }
    foreach ($bad in @(
        $iocCatalog.Replace('BC','BS'), ($iocCatalog+$dest), $iocCatalog.Replace('19_34_61','19_34_60'),
        ($iocBase+(New-IocClass 892 34 62 $iocText)), ($iocBase+(New-IocClass 893 34 61 $iocText)),
        ($iocCatalog+(New-IocClass 893 34 61 $iocText)), $iocCatalog.Replace(' IOC',' SIOC'),
        $iocCatalog.Replace(' IOC',' ANON IOC'), $iocCatalog.Replace(' IOC',' IOC PostOnly'),
        $iocCatalog.Replace(' %RefSide% IOC',' IOC %RefSide%'), $iocCatalog.Replace(' %RefSide% IOC',' IOC'),
        $iocCatalog.TrimEnd([char]0))) {
        if (!(Get-TemplateSnapshot $noKeys $bad NASDAQ NSDQ_NSDQ IOC).Binding.error -or
            !(Get-TemplateSnapshot $boundIoc $bad NASDAQ NSDQ_NSDQ IOC).Binding.error) {
            throw 'Unsupported IOC class or incomplete evidence'
        }
    }
    foreach ($field in @(@(56,2),@(57,13),@(59,2))) {
        $bad = $iocBase + $immediate.Remove($field[0],1).Insert($field[0],[string][char]$field[1])
        $blocked = $false
        try { $null = Get-TemplateSnapshot $boundIoc $bad NASDAQ NSDQ_NSDQ IOC }
        catch { $blocked = $_.Exception.Message.StartsWith('Inconsistent Limit IOC') }
        if (!$blocked) { throw 'Contradictory IOC metadata accepted' }
    }
    $paths += (New-Link 18 117 0 NYSE) + (New-Link 18 117 584 NYSE) + (New-Link 20 117 0 NYSE) +
        (New-Link 20 117 536 'NYSE American (AMEX)') + (New-Link 20 30 74 'PO+')
    $allPresets = $bcMarkets + $paths + $dayClasses
    foreach ($marketName in 'NASDAQ','NYSE','AMEX') {
        foreach ($id in $auctionPresets[$marketName].Keys) {
            $g,$d = if ($marketName -ceq 'NASDAQ') { 34,61 } elseif ($marketName -ceq 'NYSE') { 117,584 }
                elseif ($id -ceq '794') { 30,74 } else { 117,536 }
            $allPresets += New-Class $id $auctionPresets[$marketName][$id] $id $g $d
        }
    }
    $allSnapshot = Get-AuctionSnapshot $noKeys $allPresets
    $encoded = ConvertTo-AuctionJson $allSnapshot MOCK 123 $stamp $hash
    $decoded = $encoded | ConvertFrom-Json
    if (@($decoded.rows.PSObject.Properties).Count -ne 15) { throw 'Missing or extra built-in auction presets' }
    foreach ($r in $allSnapshot.Rows.Values) {
        if ($r.source -cne 'preset' -or $r.sides -cne 'BC' -or $r.Count -ne 6 -or
            !$r.format.Equals($auctionPresets[$r.market][$r.id]) -or ($r.market -ceq 'NYSE' -and $r.kind -ceq 'LOC')) {
            throw 'Inferred an unsupported auction preset or side'
        }
    }
    $limited = New-FixtureProfile ((New-Orders 888 B)+(New-Orders 882 BC Near)) (New-Orders 2840 SB) ''
    $mixed = Get-AuctionSnapshot $limited $allPresets
    $ordered = @($mixed.Rows.Values)
    $one = @($ordered | Where-Object { $_.id -ceq '888' })
    $two = @($ordered | Where-Object { $_.id -ceq '2840' })
    if ($ordered.Count -ne 14 -or @($ordered | Where-Object { $_.id -ceq '882' }).Count -or
        $one.Count -ne 1 -or $one[0].Count -ne 5 -or $one[0].sides -cne 'B' -or
        $two.Count -ne 1 -or $two[0].Count -ne 5 -or $two[0].sides -cne 'BS') { throw 'Auction preset replaced a saved row' }
    $wrongAlias = Get-AuctionSnapshot $noKeys ($allPresets.Replace('NYSE American (AMEX)','NYSE American(AMEX)'))
    if ($wrongAlias.Rows.Count -ne 11) { throw 'Unexpected AMEX alias accepted' }
    $wrongClass = Get-AuctionSnapshot $noKeys ($allPresets.Replace('MOO Regular OnOpen','MOO Other OnOpen'))
    if ($wrongClass.Rows.Count -ne 14) { throw 'Unexpected auction format accepted' }
    $duplicate = Get-AuctionSnapshot $noKeys ($allPresets+(New-Class 889 'NSDQ %Side% NSDQ MOO Regular OnOpen' 889 34 61))
    if ($duplicate.Rows.Count -ne 14) { throw 'Ambiguous auction route accepted' }
    Write-Output 'TEMPLATE PROBE FIXTURES PASSED (no local broker connections)'
    return
}

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class NextPproTemplateProbe {
    [StructLayout(LayoutKind.Sequential)]
    struct MemoryInfo {
        public IntPtr BaseAddress, AllocationBase;
        public uint AllocationProtect;
        public UIntPtr RegionSize;
        public uint State, Protect, Type;
    }
    [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern bool QueryFullProcessImageName(IntPtr process, uint flags, StringBuilder text, ref int size);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern IntPtr OpenFileMapping(uint access, bool inherit, string name);
    [DllImport("kernel32.dll", SetLastError=true)]
    static extern IntPtr MapViewOfFile(IntPtr file, uint access, uint high, uint low, UIntPtr size);
    [DllImport("kernel32.dll")] static extern bool UnmapViewOfFile(IntPtr address);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll")] static extern UIntPtr VirtualQuery(IntPtr address, out MemoryInfo info, UIntPtr size);
    [DllImport("kernel32.dll", ExactSpelling=true)] static extern void SetLastError(uint error);
    delegate bool EnumWindowProc(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumWindowProc callback, IntPtr data);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern int GetWindowText(IntPtr window, StringBuilder text, int size);

    public sealed class Caption {
        public IntPtr Handle;
        public uint Thread;
        public string Title;
    }

    public static Caption[] VisibleCaptions(uint pid) {
        var windows = new List<Caption>();
        bool complete = EnumWindows(delegate(IntPtr window, IntPtr ignored) {
            try {
                if (!IsWindowVisible(window)) return true;
                uint owner;
                uint thread = GetWindowThreadProcessId(window, out owner);
                if (thread == 0) return false;
                if (owner != pid) return true;
                // A cross-process caption read needs no input, focus or UI messages.
                var text = new StringBuilder(1024);
                SetLastError(0);
                int length = GetWindowText(window, text, text.Capacity);
                if ((length == 0 && Marshal.GetLastWin32Error() != 0) ||
                    length >= text.Capacity - 1 || length != text.Length ||
                    GetWindowThreadProcessId(window, out owner) != thread || owner != pid ||
                    !IsWindowVisible(window)) return false;
                windows.Add(new Caption { Handle=window, Thread=thread, Title=text.ToString() });
                return true;
            } catch { return false; } // Never throw across a native callback.
        }, IntPtr.Zero);
        if (!complete) throw new InvalidOperationException("Cannot enumerate the PPro8 windows");
        return windows.ToArray();
    }

    public static string Image(int pid) {
        var process = OpenProcess(0x1000, false, pid);
        if (process == IntPtr.Zero) throw new InvalidOperationException("Cannot inspect the PPro8 process");
        try {
            var path = new StringBuilder(32768);
            int size = path.Capacity;
            if (!QueryFullProcessImageName(process, 0, path, ref size))
                throw new InvalidOperationException("Cannot verify the PPro8 image path");
            return path.ToString();
        } finally { CloseHandle(process); }
    }

    public static string Observe(string name) {
        const uint fileMapRead = 4;
        var file = OpenFileMapping(fileMapRead, false, name);
        if (file == IntPtr.Zero) throw new InvalidOperationException("Cannot open this session's catalog read-only");
        var view = IntPtr.Zero;
        try {
            view = MapViewOfFile(file, fileMapRead, 0, 0, UIntPtr.Zero);
            if (view == IntPtr.Zero) throw new InvalidOperationException("Cannot map the catalog read-only");
            MemoryInfo info;
            if (VirtualQuery(view, out info, (UIntPtr)Marshal.SizeOf(typeof(MemoryInfo))) == UIntPtr.Zero ||
                info.AllocationBase != view || info.State != 0x1000 || info.Protect != 2)
                throw new InvalidOperationException("Unexpected catalog memory region");
            ulong size = info.RegionSize.ToUInt64();
            if (size == 0 || size > 8 * 1024 * 1024) throw new InvalidOperationException("Unexpected catalog size");
            var bytes = new byte[(int)size];
            Marshal.Copy(view, bytes, 0, bytes.Length);
            return Encoding.GetEncoding(28591).GetString(bytes);
        } finally {
            if (view != IntPtr.Zero) UnmapViewOfFile(view);
            CloseHandle(file);
        }
    }
}
'@

function Get-LiveProfile([uint32]$ClientPid) {
    try { Select-LiveProfile ([NextPproTemplateProbe]::VisibleCaptions($ClientPid)) }
    catch { throw 'Cannot identify a supported PPro8 Live profile from the current window' }
}

$auctionError = 'profile'
$session = (Get-Process -Id $PID).SessionId
$clients = @(Get-Process PPro8 -ErrorAction SilentlyContinue | Where-Object SessionId -eq $session)
if ($clients.Count -ne 1) { throw 'Expected exactly one PPro8 in this Windows session' }
$client = $clients[0]
$started = $client.StartTime

$auctionError = 'unavailable'
$install = Split-Path -Parent ([NextPproTemplateProbe]::Image($client.Id))
$expected = @{
    'PPro8.exe'  = '93678C33F275AE0F817122C0B1AED22E263EC32C9CA881ED9758486EBC8DCEA2'
    'PProApi.exe'= '6F58168F467B082D9896E362D00B0A3E7AB7575FD745A8CFC7B14EDA93DC5996'
    'CDSD.exe'   = '4D3D316014B21FB590610E136674E7254944748A5D9A9C91B064FA30EDC187DB'
}
$children = @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($client.Id)" | Where-Object SessionId -eq $session)
$api = @($children | Where-Object Name -eq 'PProApi.exe')
$catalogOwners = @($children | Where-Object Name -eq 'CDSD.exe')
if ($api.Count -ne 1 -or $catalogOwners.Count -eq 0) { throw 'Cannot identify the matching PProAPI and catalog processes' }
$observedApiPid = [uint32]$api[0].ProcessId
if ($Pair -and $observedApiPid -ne $ApiPid) { throw 'PPro8 catalog does not belong to the identified API process' }
$apiProcess = Get-Process -Id $observedApiPid
$apiStarted = $apiProcess.StartTime
foreach ($proc in @([pscustomobject]@{Name='PPro8.exe';ProcessId=$client.Id}) + $api + $catalogOwners) {
    $image = [NextPproTemplateProbe]::Image($proc.ProcessId)
    if ($image -ne (Join-Path $install $proc.Name) -or (Get-FileHash -LiteralPath $image).Hash -ne $expected[$proc.Name]) {
        throw 'Unverified vendor binary or mixed installation'
    }
}

$auctionError = 'profile'
$caption = Get-LiveProfile $client.Id
$profileUser = $caption.User
if ($Pair -and !$profileUser.Equals($ExpectedUser)) { throw 'PPro8 window account differs from the identified API account' }
$profileDir = Join-Path $install "$profileUser\Live\$($caption.Layout)"
$keyboard = Join-Path $profileDir 'KeyboardSetup.xml'
$keyboardFile = Get-Item -LiteralPath $keyboard
if ($keyboardFile.Length -eq 0 -or $keyboardFile.Length -gt 1MB) { throw 'Invalid Keyboard Setup file size' }
$profileBytes = [IO.File]::ReadAllBytes($keyboard)
$profile = Read-KeyboardProfile $profileBytes
$stream = [IO.MemoryStream]::new($profileBytes)
try { $profileHash = (Get-FileHash -InputStream $stream).Hash }
finally { $stream.Dispose() }
$stamp = $started.ToString('yyyy-MM-dd_HH-mm-ss', [Globalization.CultureInfo]::InvariantCulture)
$section = "CDSD_1_Catalog_$stamp"
$auctionError = 'unavailable'
if ($Auction) {
    $first = Get-AuctionSnapshot $profile ([NextPproTemplateProbe]::Observe($section))
    $auctionError = 'changed'
    $second = Get-AuctionSnapshot $profile ([NextPproTemplateProbe]::Observe($section))
} else {
    $first = Get-TemplateSnapshot $profile ([NextPproTemplateProbe]::Observe($section)) $Market $EntryRoute $EntryTif
    $second = Get-TemplateSnapshot $profile ([NextPproTemplateProbe]::Observe($section)) $Market $EntryRoute $EntryTif
}
$auctionError = 'changed'
$after = Get-LiveProfile $client.Id
$client.Refresh()
$apiProcess.Refresh()
if ($client.HasExited -or $apiProcess.HasExited -or $apiProcess.StartTime -ne $apiStarted -or
    $client.StartTime -ne $started -or !(Test-SameLiveProfile $caption $after) -or
    (Get-FileHash -LiteralPath $keyboard).Hash -ne $profileHash -or
    !(ConvertTo-Json -InputObject $first -Depth 5 -Compress).Equals((ConvertTo-Json -InputObject $second -Depth 5 -Compress))) {
    throw 'PPro8 profile or observed candidates changed during the read'
}
if ($Auction) {
    $auctionError = 'unavailable'
    ConvertTo-AuctionJson $first $profileUser $observedApiPid $stamp $profileHash
    return
}
if ($CheckEntry) {
    if ($first.Binding.error) { Write-Output "$Market BLOCKED - $EntryRoute. $($first.Binding.error)"; exit 3 }
    Write-Output "$Market PAIR FOUND - $EntryRoute Limit $EntryTif Buy=1 Sell->Short=1 source=$($first.Binding.source)"
    return
}
if ($Pair) {
    ConvertTo-EntryPairJson $first $profileUser $observedApiPid $stamp $profileHash
    return
}
