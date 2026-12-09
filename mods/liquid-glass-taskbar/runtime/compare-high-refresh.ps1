[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$OriginalProbe,
    [Parameter(Mandatory)][string]$OriginalRuntime,
    [Parameter(Mandatory)][Alias('CandidateProbe')][string]$PendingProbe,
    [Parameter(Mandatory)][Alias('CandidateRuntime')][string]$PendingRuntime,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [ValidateSet(60,120,240)][int]$Cap=120,
    [switch]$MessageWait,
    [switch]$FullPacingReplay,
    [switch]$CreditShadow,
    [ValidateSet('pending','credit')][string]$CandidatePolicy='pending',
    [switch]$Run
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$measure=Join-Path $PSScriptRoot 'measure-owned.ps1'
if(![IO.Path]::IsPathFullyQualified($OutputDirectory)){throw 'Use an absolute output directory'}
if($CandidatePolicy -eq 'credit' -and (!$CreditShadow -or !$FullPacingReplay -or !$MessageWait)){throw 'Credit comparison requires identical shadow observation, full replay and message-driven fixtures'}
$sequence=@('original',$CandidatePolicy,$CandidatePolicy,'original')
$plans=@()
foreach($index in 0..3){
    $candidate=$sequence[$index] -ne 'original'
    $pending=$candidate -and $CandidatePolicy -eq 'pending'
    $credit=$candidate -and $CandidatePolicy -eq 'credit'
    $argsForRun=@{
        ProbePath=$(if($candidate){$PendingProbe}else{$OriginalProbe})
        RuntimeDirectory=$(if($candidate){$PendingRuntime}else{$OriginalRuntime})
        OutputDirectory=(Join-Path $OutputDirectory "$index-$($sequence[$index])")
        HighRefreshExperiment=$true;PendingHighRefreshExperiment=$pending;Motion=$true;MessageWait=[bool]$MessageWait;FullPacingReplay=[bool]$FullPacingReplay;CreditShadow=[bool]$CreditShadow;CreditLiveExperiment=$credit;Caps=@($Cap)
    }
    # Validate every build and save its hashes before starting the first owned child.
    $plan=(& $measure @argsForRun) | ConvertFrom-Json
    $plans+=[pscustomobject]@{index=$index;policy=$sequence[$index];arguments=$argsForRun;plan=$plan}
}
$manifest=[ordered]@{scope='owned_windows_only';order=$sequence;candidate_policy=$CandidatePolicy;cap=$Cap;runs=$plans;native_connections=0}
if(!$Run){$manifest | ConvertTo-Json -Depth 12;return}
if(Test-Path -LiteralPath $OutputDirectory){throw 'Use a fresh output directory'}
[IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
$manifest | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath (Join-Path $OutputDirectory 'plan.json')
$runs=@()
try {
    foreach($entry in $plans){
        Write-Output "Starting owned comparison index=$($entry.index) policy=$($entry.policy) cap=$Cap"
        $arguments=$entry.arguments
        & $measure @arguments -Run
        $report=Get-Content -Raw -LiteralPath (Join-Path $arguments.OutputDirectory "$Cap.json") | ConvertFrom-Json
        $runs+=[pscustomobject]@{index=$entry.index;policy=$entry.policy;report=$report}
    }
    [ordered]@{collection='PASS';performance_acceptance='OPEN';runs=$runs;completed_utc=[datetime]::UtcNow.ToString('o');
        limitations=@('One ABBA sequence of small owned windows; not native taskbar qualification.',
            'Animated source is witnessed before and after; no fixed WGC delivery rate is assumed.',
            'Whole fixture CPU includes source and observers; no attributable power or scanout claim.')} |
        ConvertTo-Json -Depth 16 | Set-Content -LiteralPath (Join-Path $OutputDirectory 'result.json')
}catch {
    [ordered]@{collection='FAIL';completed_runs=$runs.Count;error=$_.Exception.Message;completed_utc=[datetime]::UtcNow.ToString('o')} |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutputDirectory 'result.json')
    throw
}
