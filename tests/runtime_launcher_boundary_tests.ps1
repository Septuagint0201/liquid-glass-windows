$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$source=Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime'
$evidence=Join-Path ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../out/verify'))) ('launcher-boundary-'+[guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($evidence)
$script:checks=0
function Check([bool]$Condition,[string]$Message){if(!$Condition){throw $Message};$script:checks++}
function New-Fixture([string]$Name){
    $base=Join-Path $evidence $Name
    $runtime=Join-Path $base 'mods/liquid-glass-taskbar/runtime'
    $canary=Join-Path $base 'mods/liquid-glass-taskbar/experiments/native-canary'
    $artifacts=Join-Path $base 'artifacts'
    foreach($directory in @($runtime,$canary,$artifacts)){[void][IO.Directory]::CreateDirectory($directory)}
    foreach($file in @('validate-stage.ps1','run.ps1','refresh_policy.ps1','host_continuity.ps1','credit_profile_report.ps1','stability_report.ps1','toggle_witness.ps1')){
        Copy-Item -LiteralPath (Join-Path $source $file) -Destination (Join-Path $runtime $file)
    }
    # Never executable: inventory is an explicit earlier tripwire. Hashing and
    # file admission use these inert artifacts only.
    foreach($file in @('taskbar_runtime.dll','session_host.exe')){[IO.File]::WriteAllText((Join-Path $artifacts $file),'inert launcher fixture')}
    [pscustomobject]@{Base=$base;Runtime=$runtime;Canary=$canary;Artifacts=$artifacts}
}
function Default-Build {
    [pscustomobject]@{channel_version=10;high_refresh=$false;credit_live=$false;credit_native=$false;
        profile=$false;dual_display=$false;auto_hide=$false;latest_capture=$false;pending_frame=$false;
        dispatch_interval_ms=4;rendering_event=$true;owned_only=$false;credit_shadow_schema=0;credit_profile_schema=0}
}
$stage=New-Fixture 'stage'
@'
function Get-LgTaskbarShellProcess {
    [IO.File]::WriteAllText((Join-Path $PSScriptRoot 'inventory-called'),'reached')
    throw 'MOCK_NATIVE_INVENTORY_BOUNDARY'
}
'@ | Set-Content -LiteralPath (Join-Path $stage.Runtime '../taskbar_shell.ps1')
$manifest=Join-Path $stage.Artifacts 'build.json'
$entry=Join-Path $stage.Runtime 'validate-stage.ps1'
$inventory=Join-Path $stage.Runtime '../inventory-called'
$consent=@{Run=$true;AllowExplorerRestart=$true;ExclusiveDiagnosticsOwner=$true;
    AllowWholeTaskbarCaptureExclusion=$true;AllowNativeBackgroundReplacement=$true}
foreach($version in @(4,5,6,7,8,9)){
    $build=Default-Build;$build.channel_version=$version;$build.high_refresh=$true
    if($version -eq 8){$build.credit_live=$true;$build.owned_only=$true}
    if($version -eq 9){$build.credit_native=$true}
    $build | ConvertTo-Json | Set-Content -LiteralPath $manifest
    foreach($phase in @('controls','restarts','soak')){
        $caught='';try{& $entry -RuntimeDirectory $stage.Artifacts -Phase $phase @consent | Out-Null}catch{$caught=$_.Exception.Message}
        Check ($caught.Length -gt 0 -and $caught -notmatch 'MOCK_NATIVE') "Unsupported channel $version reached native inventory"
        Check (!(Test-Path -LiteralPath $inventory)) "Unsupported channel $version crossed the preflight boundary"
    }
}
foreach($flag in @('dual_display','auto_hide','latest_capture','pending_frame')){
    $build=Default-Build;$build.$flag=$true;$build | ConvertTo-Json | Set-Content -LiteralPath $manifest
    $caught='';try{& $entry -RuntimeDirectory $stage.Artifacts -Phase restarts @consent | Out-Null}catch{$caught=$_.Exception.Message}
    Check ($caught -like '*default runtime policy*' -and !(Test-Path -LiteralPath $inventory)) "Experimental $flag disrupted admission"
}
$build=Default-Build;$build.PSObject.Properties.Remove('latest_capture');$build | ConvertTo-Json | Set-Content -LiteralPath $manifest
$caught='';try{& $entry -RuntimeDirectory $stage.Artifacts @consent | Out-Null}catch{$caught=$_.Exception.Message}
Check ($caught -like '*default runtime policy*' -and !(Test-Path -LiteralPath $inventory)) 'Missing policy witness admitted'
$build=Default-Build;$build.latest_capture='false';$build | ConvertTo-Json | Set-Content -LiteralPath $manifest
$caught='';try{& $entry -RuntimeDirectory $stage.Artifacts @consent | Out-Null}catch{$caught=$_.Exception.Message}
Check ($caught -like '*default runtime policy*' -and !(Test-Path -LiteralPath $inventory)) 'Text policy flag admitted'
[IO.File]::Delete($manifest)
$caught='';try{& $entry -RuntimeDirectory $stage.Artifacts @consent | Out-Null}catch{$caught=$_.Exception.Message}
Check ($caught -like '*requires a runtime build manifest*' -and !(Test-Path -LiteralPath $inventory)) 'Missing manifest reached inventory'
foreach($profile in @($false,$true)){
    $build=Default-Build;$build.profile=$profile;$build | ConvertTo-Json | Set-Content -LiteralPath $manifest
    foreach($phase in @('controls','restarts','soak')){
        $plan=(& $entry -RuntimeDirectory $stage.Artifacts -Phase $phase) | ConvertFrom-Json
        Check ($plan.phase -eq $phase -and !$plan.run -and $plan.frames_per_second -eq 60) 'Default/Profile dry plan rejected'
    }
}
Check (!(Test-Path -LiteralPath $inventory)) 'Dry plan performed native inventory'

function Invoke-MetadataFixture([string]$Name,[bool]$FailMetadata){
    $fixture=New-Fixture $Name
    Default-Build | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $fixture.Artifacts 'build.json')
    # The preflight and the connection lease are the runtime's own since 2026-12-03 (preflight.ps1, connection-lease.ps1).
    $audit=Join-Path $fixture.Runtime 'evidence';[void][IO.Directory]::CreateDirectory($audit)
    [pscustomobject]@{known_consumer_count=0;shell_pid=314;shell_start='2026-10-04T00:00:00Z'} |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $audit 'admission.json')
    @'
param([switch]$AdmissionProbe)
if($AdmissionProbe){throw 'MOCK_PROBE_PREFLIGHT_REFUSED'}
'Evidence: '+(Join-Path $PSScriptRoot 'evidence')
'@ | Set-Content -LiteralPath (Join-Path $fixture.Runtime 'preflight.ps1')
    @'
$leaseEvidence=$PSScriptRoot
function Enter-LgDiagnosticsConnection {
    param([string]$Identity)
    [IO.File]::WriteAllText((Join-Path $leaseEvidence 'lease-entered'),$Identity)
    [pscustomobject]@{Begun=$false}
}
function Start-LgDiagnosticsConnection { param($Lease); throw 'MOCK_CONNECTION_START_FAILURE' }
function Remove-LgStaleDiagnosticsMarkers { }
function Exit-LgDiagnosticsConnection { param($Lease); [IO.File]::WriteAllText((Join-Path $leaseEvidence 'lease-exited'),'disposed') }
'@ | Set-Content -LiteralPath (Join-Path $fixture.Runtime 'connection-lease.ps1')
    # Override only this invocation's process discovery. Neither a real helper
    # nor Explorer may be started or stopped, even if a regression crosses a gate.
    function Get-Process { param($Id); [pscustomobject]@{Id=314;SessionId=1;StartTime=[datetime]'2026-10-04T00:00:00Z';Modules=@()} }
    function Start-Process { throw 'MOCK_NATIVE_PROCESS_BOUNDARY' }
    function Stop-Process { throw 'MOCK_NATIVE_PROCESS_BOUNDARY' }
    if($FailMetadata){[void][IO.Directory]::CreateDirectory((Join-Path $audit 'runtime.json'))}
    $caught=''
    try{& (Join-Path $fixture.Runtime 'run.ps1') -RuntimeDirectory $fixture.Artifacts -Run -ExclusiveDiagnosticsOwner -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement | Out-Null}
    catch{$caught=$_.Exception.Message}
    $entered=Test-Path -LiteralPath (Join-Path $fixture.Runtime 'lease-entered')
    $exited=Test-Path -LiteralPath (Join-Path $fixture.Runtime 'lease-exited')
    if($FailMetadata){
        Check ($caught.Length -gt 0 -and $caught -notmatch 'MOCK_') 'Metadata error was not injected before connection'
        Check (!$entered -and !$exited) 'Metadata failure acquired an unfinalized lease'
    }else{
        Check ($caught -eq 'MOCK_CONNECTION_START_FAILURE') "Wrong connection failure: $caught"
        Check ($entered -and $exited) 'Acquired lease was not released after start failure'
    }
}
Invoke-MetadataFixture 'metadata-fault' $true
Invoke-MetadataFixture 'connection-fault' $false
"PASS runtime launcher boundaries: $script:checks checks native_connections=0 desktop_mutations=0 evidence=$evidence"
