# Build the Locator v1.9 applications and offline console sample.
$ErrorActionPreference = 'Stop'
$vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC'
$msvc = Get-ChildItem $vc -Directory | Select-Object -First 1 -ExpandProperty Name
$msvcRoot = Join-Path $vc $msvc
$sdk = 'C:\Program Files (x86)\Windows Kits\10'
$sdkVer = (Get-ChildItem (Join-Path $sdk 'Include') -Directory | Select-Object -First 1).Name

$env:PATH = "$msvcRoot\bin\Hostx64\x64;$sdk\bin\$sdkVer\x64;" + $env:PATH
$env:INCLUDE = "$msvcRoot\include;$sdk\Include\$sdkVer\ucrt;$sdk\Include\$sdkVer\shared;$sdk\Include\$sdkVer\um;$sdk\Include\$sdkVer\winrt;$sdk\Include\$sdkVer\cppwinrt"
$env:LIB = "$msvcRoot\lib\x64;$sdk\Lib\$sdkVer\ucrt\x64;$sdk\Lib\$sdkVer\um\x64"

Set-Location $PSScriptRoot
$cl = "$msvcRoot\bin\Hostx64\x64\cl.exe"

& $cl /nologo /O2 /MT /EHa /std:c++17 /utf-8 imbalance_order.cpp /Fe:imbalance_order.exe /link /SUBSYSTEM:WINDOWS
if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED (imbalance_order)"; exit 1 }
& $cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 autotrade_config.cpp /Fe:autotrade_config.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED "/MANIFESTINPUT:$PSScriptRoot\autotrade_config.manifest"
if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED (autotrade_config)"; exit 1 }
& $cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 autotrade_launcher.cpp /Fe:ImbalanceAutoOrder.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'"
if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED (autotrade_launcher)"; exit 1 }
& $cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 entry_strategy_demo.cpp /Fe:entry_strategy_demo.exe /link /SUBSYSTEM:CONSOLE
if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED (entry_strategy_demo)"; exit 1 }
Write-Host "BUILD OK"



