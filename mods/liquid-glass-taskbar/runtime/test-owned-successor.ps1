[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ProbePath,
    [Parameter(Mandatory)][string]$RuntimeDirectory,
    [Parameter(Mandatory)][string]$SuccessorDll,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [switch]$Run
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
foreach($path in @($ProbePath,$RuntimeDirectory,$SuccessorDll,$OutputDirectory)) {
    if(![IO.Path]::IsPathFullyQualified($path) -or $path.Contains('"')) {throw 'Use absolute paths without quotes'}
}
$dll=Join-Path $RuntimeDirectory 'owned_runtime.dll'
$hostExe=Join-Path $RuntimeDirectory 'session_host.exe'
if([IO.Path]::GetFileName($SuccessorDll) -cne 'owned_diagnostics_A.dll') {throw 'Requires the independent owned_diagnostics_A.dll test consumer'}
foreach($path in @($ProbePath,$dll,$hostExe,$SuccessorDll)) {
    if(!(Test-Path -LiteralPath $path -PathType Leaf)) {throw "Missing owned artifact: $path"}
}
$build=Get-Content -Raw -LiteralPath (Join-Path $RuntimeDirectory 'build.json') | ConvertFrom-Json
foreach($flag in @('profile','latest_capture','pending_frame','dual_display','auto_hide','high_refresh','credit_live','credit_native')) {
    if(!$build.PSObject.Properties[$flag] -or $build.$flag -isnot [bool] -or $build.$flag) {throw 'Requires the default unprofiled owned runtime build'}
}
if($build.channel_version -ne 10) {throw 'Requires default runtime channel version 10'}
$hashes=@($ProbePath,$dll,$hostExe,$SuccessorDll | ForEach-Object {Get-FileHash -LiteralPath $_ -Algorithm SHA256 | Select-Object Path,Hash})
$plan=[ordered]@{
    scope='owned_successor_consumer';cases=@('disabled','rendered');runtime_seconds=30;preconnect_seconds=30;successor_seconds=90
    required_runtime_worker_handle='signaled';required_runtime_members_retired=1;native_connections=0
    same_host_native_restoration='NOT_ESTABLISHED';hashes=$hashes;build=$build
}
if(!$Run) {$plan | ConvertTo-Json -Depth 6;return}
if(Test-Path -LiteralPath $OutputDirectory) {throw 'Use a fresh output directory; previous failures are retained'}
[IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
$plan | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $OutputDirectory 'plan.json')
$process=$null;$completed=@()
try {
    foreach($case in @('disabled','rendered')) {
        $log=Join-Path $OutputDirectory "$case.log";$err=Join-Path $OutputDirectory "$case.err"
        $mode=if($case -eq 'rendered'){'--runtime-successor-control'}else{'--runtime-successor-disabled-control'}
        $process=Start-Process -FilePath $ProbePath -ArgumentList @($mode,('"'+$dll+'"'),('"'+$hostExe+'"'),('"'+$SuccessorDll+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $err
        $deadline=[Environment]::TickCount64+240000
        while(!$process.HasExited -and [Environment]::TickCount64 -lt $deadline) {Start-Sleep -Milliseconds 250}
        if(!$process.HasExited) {throw "Owned successor $case exceeded 240 seconds"}
        $process.WaitForExit();$exitCode=$process.ExitCode
        $text=[IO.File]::ReadAllText($log);$render=if($case -eq 'rendered'){1}else{0}
        $final="(?m)^PASS runtime_successor render=$render runtime_seconds=30 preconnect_seconds=30 successor_seconds=90 runtime_worker_signaled=1 runtime_members_retired=1 successor_worker_signaled=1 positive_mutations=4 negative_mutations=2 original_roots=2 old_callbacks_unchanged=1 native_connections=0\r?$"
        if($exitCode -ne 0 -or [regex]::Matches($text,$final).Count -ne 1) {throw "Owned successor $case failed (exit=$exitCode); see retained logs"}
        $completed+=$case
        [ordered]@{observation='PASS';case=$case;exit_code=$exitCode;native_connections=0;completed_utc=[datetime]::UtcNow.ToString('o')} |
            ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutputDirectory "$case.json")
        Write-Output "Owned successor $case PASS (150 seconds, no native connections)"
        $process.Dispose();$process=$null
    }
    [ordered]@{observation='PASS';cases=$completed;native_connections=0;same_host_native_restoration='NOT_ESTABLISHED';completed_utc=[datetime]::UtcNow.ToString('o')} |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutputDirectory 'result.json')
} catch {
    [ordered]@{observation='FAIL';completed_cases=$completed;error=$_.Exception.Message;completed_utc=[datetime]::UtcNow.ToString('o')} |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutputDirectory 'result.json')
    throw
} finally {
    # Only this exact owned child may be stopped. Its owned lease process also
    # observes target exit; no desktop process or diagnostics marker is touched.
    if($process) {if(!$process.HasExited) {$process.Kill();[void]$process.WaitForExit(5000)};$process.Dispose()}
}
