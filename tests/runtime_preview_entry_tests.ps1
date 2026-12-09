[CmdletBinding()]
param([Parameter(Mandatory)][string]$RuntimeDirectory)
$ErrorActionPreference='Stop'
$runtime=Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime'
$directory=Join-Path ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../out/verify'))) ('preview-entry-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($directory) | Out-Null
# Exercise the actual entry/settings scripts with an inert runner recording the
# launch boundary. This test never loads a DLL or connects to Explorer.
Copy-Item (Join-Path $runtime 'control.ps1'),(Join-Path $runtime 'settings.ps1') $directory
$entry=Join-Path $directory 'control.ps1'
$preferencesPath=Join-Path $directory 'preferences.json'
$statePath=Join-Path $directory 'session.json'
$recordPath=Join-Path $directory 'launch.json'
@'
[CmdletBinding()]
param([string]$RuntimeDirectory,[switch]$Run,[int]$Seconds,[int]$FramesPerSecond,
      [string]$SessionStatePath,[switch]$ExclusiveDiagnosticsOwner,
      [switch]$DualDisplayExperiment,[switch]$RequireSteadyProgress,
      [switch]$AutoHideExperiment,
      [switch]$AllowWholeTaskbarCaptureExclusion,[switch]$AllowNativeBackgroundReplacement)
[ordered]@{runtime=$RuntimeDirectory;run=[bool]$Run;seconds=$Seconds;fps=$FramesPerSecond;
    state=$SessionStatePath;exclusive=[bool]$ExclusiveDiagnosticsOwner;
    dual=[bool]$DualDisplayExperiment;steady=[bool]$RequireSteadyProgress;auto_hide=[bool]$AutoHideExperiment;
    exclusion=[bool]$AllowWholeTaskbarCaptureExclusion;
    replacement=[bool]$AllowNativeBackgroundReplacement} |
    ConvertTo-Json | Set-Content (Join-Path $PSScriptRoot 'launch.json')
'@ | Set-Content (Join-Path $directory 'run.ps1')
$checks=0
function Assert-Entry($condition,[string]$message){if(!$condition){throw $message}; $script:checks++}
function Assert-BoundRejected([scriptblock]$action){
    $before=if(Test-Path $recordPath){(Get-FileHash $recordPath).Hash}else{$null}
    $rejected=$false
    try {& $action | Out-Null} catch {
        if($_.Exception.Message -notlike '*duration of 30..120 seconds*'){throw}
        $rejected=$true
    }
    Assert-Entry $rejected 'Invalid dual duration accepted'
    $after=if(Test-Path $recordPath){(Get-FileHash $recordPath).Hash}else{$null}
    Assert-Entry ($before -eq $after) 'Rejected start reached runner'
}
$common=@{RuntimeDirectory=$RuntimeDirectory;SettingsPath=$preferencesPath;StatePath=$statePath}
$consent=@{ExclusiveDiagnosticsOwner=$true;AllowWholeTaskbarCaptureExclusion=$true;AllowNativeBackgroundReplacement=$true}
Assert-BoundRejected {& $entry @common @consent -Action start -DualDisplayExperiment}
Assert-Entry (!(Test-Path $preferencesPath) -and !(Test-Path $statePath)) 'Rejected defaults created persisted state'
foreach($duration in @(15,121,3600,14400)){
    & $entry @common -Action save -Seconds $duration -FramesPerSecond 60 | Out-Null
    Assert-BoundRejected {& $entry @common @consent -Action start -DualDisplayExperiment}
}
foreach($duration in @(30,120)){
    & $entry @common -Action save -Seconds $duration -FramesPerSecond 60 | Out-Null
    $hash=(Get-FileHash $preferencesPath).Hash
    & $entry @common @consent -Action start -DualDisplayExperiment
    $record=Get-Content -Raw $recordPath | ConvertFrom-Json
    Assert-Entry ($record.run -and $record.dual -and $record.steady) 'Dual preview lacks required progress witness'
    Assert-Entry ($record.seconds -eq $duration -and $record.fps -eq 60) 'Saved settings not used'
    Assert-Entry ($record.runtime -eq $RuntimeDirectory -and $record.state -eq $statePath) 'Explicit paths changed'
    Assert-Entry ($record.exclusive -and $record.exclusion -and $record.replacement) 'Explicit consent flags lost'
    Assert-Entry ((Get-FileHash $preferencesPath).Hash -eq $hash) 'Start modified saved preferences'
}
# Saved consent cannot carry into the next invocation, nor can start overrides
# mutate the saved 60 fps / 120-second preferences or persist experiment scope.
& $entry @common -Action start -DualDisplayExperiment -Seconds 60 -FramesPerSecond 30
$record=Get-Content -Raw $recordPath | ConvertFrom-Json
Assert-Entry (!$record.exclusive -and !$record.exclusion -and !$record.replacement) 'Consent carried between invocations'
Assert-Entry ($record.seconds -eq 60 -and $record.fps -eq 30) 'Session override not forwarded'
$saved=Get-Content -Raw $preferencesPath | ConvertFrom-Json
Assert-Entry ($saved.sessionSeconds -eq 120 -and $saved.framesPerSecond -eq 60) 'Overrides persisted'
Assert-Entry (($saved.PSObject.Properties.Name | Sort-Object) -join ',' -eq 'framesPerSecond,schema,sessionSeconds') 'Experiment or consent persisted'
& $entry @common -Action start
$record=Get-Content -Raw $recordPath | ConvertFrom-Json
Assert-Entry (!$record.dual -and !$record.steady -and $record.seconds -eq 120) 'Default start inherited experiment scope'
Assert-Entry (!(Test-Path $statePath)) 'Inert runner created live state'
& $entry @common @consent -Action start -AutoHideExperiment -Seconds 60
$record=Get-Content -Raw $recordPath | ConvertFrom-Json
Assert-Entry ($record.auto_hide -and !$record.dual -and !$record.steady -and $record.seconds -eq 60) 'Auto-hide preview scope not forwarded'
$rejected=$false
try {& $entry @common -Action start -AutoHideExperiment -Seconds 121}catch{$rejected=$_.Exception.Message -like '*at most 120*'}
Assert-Entry $rejected 'Unbounded auto-hide entry accepted'
$rejected=$false
try {& $entry @common -Action start -AutoHideExperiment -DualDisplayExperiment}catch{$rejected=$_.Exception.Message -like '*one display only*'}
Assert-Entry $rejected 'Mixed auto-hide/dual scope accepted'
& $entry @common -Action start
$record=Get-Content -Raw $recordPath | ConvertFrom-Json
Assert-Entry (!$record.auto_hide) 'Auto-hide scope persisted between launches'
"PASS runtime_preview_entry checks=$checks native_connections=0 evidence=$directory"
