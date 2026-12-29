# Windows PowerShell. The default action is read-only. No time jumps or service restarts.
[CmdletBinding(SupportsShouldProcess)]
param([ValidateSet('Check','Hourly','Restore','Automatic','Manual')][string]$Mode='Check')
$ErrorActionPreference='Stop'
$base='HKLM:\SYSTEM\CurrentControlSet\Services\W32Time'
$key="$base\TimeProviders\NtpClient"
$field='SpecialPollInterval'
$service=Get-Service -Name W32Time
$client=Get-ItemProperty -LiteralPath $key
$parameters=Get-ItemProperty -LiteralPath "$base\Parameters"
$config=Get-ItemProperty -LiteralPath "$base\Config"
$old=[int]$client.$field
$busy=@(Get-Process | Where-Object { $_.ProcessName -match '^(PPro8|PProApi|Imbalance.*|autotrade_.*)$' })
$admin=([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
$timeTool=Join-Path ([Environment]::SystemDirectory) 'w32tm.exe'
Write-Output "W32Time=$($service.Status) Start=$($service.StartType) IntervalSeconds=$old Elevated=$admin"
if($busy.Count){Write-Output ('Running: '+(($busy.ProcessName | Sort-Object -Unique) -join ', '))}
if($Mode -eq 'Check'){
    if($service.StartType -ne 'Automatic'){
        Write-Warning "Windows Time is $($service.StartType). Check it after reboot; automatic startup is not configured."
    }
    if($service.Status -ne 'Running'){
        Write-Warning "Windows Time is $($service.Status). Verify synchronization before arming. No change made."
        return
    }
    & $timeTool /query /status
    if($LASTEXITCODE){throw 'Windows Time status unavailable.'}
    return
}
if($Mode -in 'Hourly','Restore' -and $service.Status -ne 'Running'){
    throw "Windows Time is $($service.Status). Start W32Time and verify synchronization before changing the interval. No change."
}
if($busy.Count){throw 'Trading software running. No change. Close trading applications outside trading hours first.'}
if(!$admin){throw 'Administrator privileges required. No change.'}
if($Mode -in 'Automatic','Manual'){
    if($service.StartType -notin 'Manual','Automatic' -or (Test-Path -LiteralPath 'HKLM:\SOFTWARE\Policies\Microsoft\W32Time')){
        throw 'Unexpected Windows Time startup configuration or policy. No change.'
    }
    if($service.StartType -eq $Mode){Write-Output 'Already configured.';return}
    if($PSCmdlet.ShouldProcess('W32Time',"Change startup type to $Mode")){
        Set-Service -Name W32Time -StartupType $Mode
        if((Get-Service -Name W32Time).StartType -ne $Mode){throw 'Cannot verify Windows Time startup type.'}
        Write-Output "StartupType=$Mode. Service not started or restarted. Verify synchronization after reboot."
    }
    return
}
# Reversible only for the reviewed standalone 32768-second configuration.
$target=if($Mode -eq 'Hourly'){3600}else{32768}
if($old -eq $target){Write-Output 'Already configured.';return}
if($old -notin 32768,3600 -or $client.Enabled -ne 1 -or
   $parameters.Type -ne 'NTP' -or $parameters.NtpServer -ne 'time.windows.com,0x9' -or
   (Test-Path -LiteralPath 'HKLM:\SOFTWARE\Policies\Microsoft\W32Time') -or
   $config.MinPollInterval -ne 10 -or $config.MaxPollInterval -ne 15 -or $config.HoldPeriod -ne 5){
    throw 'Unexpected clock configuration or policy. No change.'
}
if(!$PSCmdlet.ShouldProcess("Windows Time $field","Change $old to $target seconds")){return}
function Set-VerifiedClockInterval([int]$seconds){
    Set-ItemProperty -LiteralPath $key -Name $field -Value $seconds -Type DWord
    & $timeTool /config /update
    if($LASTEXITCODE -or (Get-ItemPropertyValue -LiteralPath $key -Name $field) -ne $seconds){
        throw 'Interval update or verification failed.'
    }
}
try {
    Set-VerifiedClockInterval $target
} catch {
    try { Set-VerifiedClockInterval $old }
    catch {throw "Clock update and rollback failed. Verify $field manually. Original: $old seconds."}
    throw 'Update failed. Original interval restored.'
}
Write-Output "IntervalSeconds=$target. No forced resync. Verify actual offsets after synchronization."
