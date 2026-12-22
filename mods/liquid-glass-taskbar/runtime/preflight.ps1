# The taskbar runtime's read-only admission, before any connection (moved here on 2026-12-03 from
# experiments/native-canary/run-canary.ps1 -PreflightOnly, so that the shipped runtime needs nothing from experiments/;
# code review L3). It checks the Windows build, the taskbar's modules and any known diagnostics consumer, writes
# admission.json under out/verify/native-canary/<run> and prints "Evidence: <folder>". Nothing is loaded or changed.
#
# The Windows builds the glass is adapted to (2026-12-03): 22631 (23H2; its revision 6060 validated) and 26100 (24H2;
# checked on 26100.4349); since 2026-12-04 also 26200 (25H2) and 26300 (26H2), which run 24H2's code (checked on
# 26200.10075). Within a build, Windows updates these modules every month, so their hashes are recorded and
# compared with the validated ones, not required: a monthly update would otherwise turn the glass off. Each surface
# family checks the structure it needs as it starts, and keeps the native look (a fault) where that is not there.
# The native admission (admission.hpp) makes the same checks again inside the session host.
# -AdmissionProbe (a VM test build, marked admission-probe.txt): any Windows build, modules not required.
# 0.3.1 (2026-12-20): an Explorer that has not loaded the taskbar's modules yet (found 0) is waited for, up to
# -WaitSeconds (180), checking every 2 s. Test VMs loaded Taskbar.View.dll three to six minutes after boot, and before,
# each such session ended at once and the keeper's growing delays kept the glass off for minutes more. A stop request
# (-StopRequestPath) or an Explorer that exits ends the wait. Two copies of a module still refuse at once.
[CmdletBinding()]
param([switch]$AdmissionProbe,[string]$StopRequestPath,[ValidateRange(0,600)][int]$WaitSeconds=180)
$ErrorActionPreference='Stop'
$projectRoot=(Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$runId=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff')
$outputDir=Join-Path $projectRoot "out/verify/native-canary/$runId"
New-Item -ItemType Directory -Path $outputDir -Force | Out-Null
$supported=@{'22631'='23H2';'26100'='24H2';'26200'='25H2';'26300'='26H2'}
$validated=@{
    '22631'=@{'Taskbar.dll'='7CA03793BBBDB0DC51C698E0DCA1496604AF2D795E50302BF1E015BF453244DB'
              'Taskbar.View.dll'='92669A3D83BB8B76A67DC2BE22304A33BF42DF1A77C6AE8D66E318B52B6574F1'
              'Windows.UI.Xaml.dll'='F36F27826886D3E1EF66792A28825DB88B438494F2689E682EAFC8311476F978'}
    '26100'=@{}
}
$version=Get-ItemProperty 'HKLM:/SOFTWARE/Microsoft/Windows NT/CurrentVersion'
$build=[string]$version.CurrentBuildNumber
if(!$AdmissionProbe -and !$supported.ContainsKey($build)){ throw "Windows build $build is not one the glass is adapted to (22631, 26100, 26200, 26300); no diagnostic connection made." }
. (Join-Path $PSScriptRoot '../taskbar_shell.ps1')
$shellProcess=Get-LgTaskbarShellProcess
$originalStart=$shellProcess.StartTime
$names='Taskbar.dll','Taskbar.View.dll','Windows.UI.Xaml.dll'
$waited=[Diagnostics.Stopwatch]::StartNew()
while($true){
    $shellProcess.Refresh(); $modules=@($shellProcess.Modules)
    $missing=@($names | Where-Object { $n=$_; @($modules | Where-Object ModuleName -eq $n).Count -eq 0 })
    if($AdmissionProbe -or !$missing.Count -or $waited.Elapsed.TotalSeconds -ge $WaitSeconds -or $shellProcess.HasExited){ break }
    if($StopRequestPath -and (Test-Path -LiteralPath $StopRequestPath)){ break }
    Start-Sleep -Seconds 2
}
$waitedSeconds=[int]$waited.Elapsed.TotalSeconds
$found=[ordered]@{}
foreach($name in $names){
    $matching=@($modules | Where-Object ModuleName -eq $name)
    if($matching.Count -ne 1){
        if($AdmissionProbe){ $found[$name]="not loaded ($($matching.Count))"; continue }
        throw "The taskbar's $name is not loaded once (found $($matching.Count)$(if($waitedSeconds -ge 2){", after waiting $waitedSeconds s"})); no diagnostic connection made."
    }
    $hash=(Get-FileHash -LiteralPath $matching[0].FileName -Algorithm SHA256).Hash
    $known=$validated[$build]
    $found[$name]=[ordered]@{sha256=$hash;validated=[bool]($known -and $known.ContainsKey($name) -and $known[$name] -eq $hash)}
}
$knownConsumers=@($modules | Where-Object { $_.ModuleName -eq 'ExplorerTAP.dll' -or $_.FileName -match 'Windhawk.*Mods' })
# No DLL build/load, diagnostics connection, settings write or desktop mutation.
$admission=[ordered]@{ shell_pid=$shellProcess.Id; shell_start=$originalStart.ToUniversalTime().ToString('o');
    modules_waited_seconds=$waitedSeconds;
    os="$build.$($version.UBR)"; os_name=$(if($supported.ContainsKey($build)){$supported[$build]}else{'not adapted'}); admission_probe=[bool]$AdmissionProbe;
    modules=$found; known_consumer_count=$knownConsumers.Count;
    status=$(if ($knownConsumers.Count) { 'BLOCKED_KNOWN_CONSUMER' } else { 'NO_KNOWN_CONSUMER_NOT_EXCLUSIVITY_PROOF' });
    native_connections=0; persistent_activation_allowed=$false }
$admission | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $outputDir 'admission.json') -Encoding utf8
$admission | ConvertTo-Json -Depth 4
Write-Output "Evidence: $outputDir"
