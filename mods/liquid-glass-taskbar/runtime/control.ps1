[CmdletBinding()]
param(
    [ValidateSet('settings','save','preflight','start','status','disable','enable','revoke-consent','retry','stop')][string]$Action='settings',
    [string]$RuntimeDirectory,
    [string]$SettingsPath=(Join-Path $env:LOCALAPPDATA 'LiquidGlassTaskbar/settings.json'),
    [string]$StatePath=(Join-Path $env:LOCALAPPDATA 'LiquidGlassTaskbar/session.json'),
    [Nullable[int]]$FramesPerSecond,
    [Nullable[int]]$Seconds,
    [switch]$DualDisplayExperiment,
    [switch]$AutoHideExperiment,
    [switch]$ExclusiveDiagnosticsOwner,
    [switch]$AllowWholeTaskbarCaptureExclusion,
    [switch]$AllowNativeBackgroundReplacement
)
$ErrorActionPreference='Stop'
if($AutoHideExperiment -and $DualDisplayExperiment){throw 'Auto-hide pilot supports one display only'}
. (Join-Path $PSScriptRoot 'settings.ps1')
if([IO.Path]::GetFullPath($SettingsPath) -eq [IO.Path]::GetFullPath($StatePath)){throw 'Preferences and session state must use separate files'}
if($Action -in @('settings','save','start')){
    $preferences=Read-LgPreferences $SettingsPath
    if($null -ne $FramesPerSecond){$preferences.framesPerSecond=[int]$FramesPerSecond}
    if($null -ne $Seconds){$preferences.sessionSeconds=[int]$Seconds}
    Assert-LgPreferences $preferences
    if($Action -eq 'start' -and $AutoHideExperiment -and $preferences.sessionSeconds -gt 120){throw 'Auto-hide preview duration must be at most 120 seconds'}
    # Experimental scope is per invocation, never a saved preference. Check the
    # loaded duration before run.ps1 can create any admission/connection state.
    if($Action -eq 'start' -and $DualDisplayExperiment -and
       ($preferences.sessionSeconds -lt 30 -or $preferences.sessionSeconds -gt 120)){
        throw 'Dual-display preview requires a saved or explicit duration of 30..120 seconds'
    }
    if($Action -eq 'save'){Write-LgPreferences $SettingsPath $preferences}
    if($Action -ne 'start'){$preferences | ConvertTo-Json; return}
}
if($Action -eq 'preflight'){& (Join-Path $PSScriptRoot 'run.ps1'); return}
if(!$RuntimeDirectory -or ![IO.Path]::IsPathFullyQualified($RuntimeDirectory)){throw 'Specify the absolute built RuntimeDirectory'}
$hostExe=Join-Path $RuntimeDirectory 'session_host.exe'
if(!(Test-Path -LiteralPath $hostExe)){throw 'Runtime helper is missing'}
if($Action -eq 'start'){
    # The caller keeps this launcher running; a second console can issue commands.
    & (Join-Path $PSScriptRoot 'run.ps1') -RuntimeDirectory $RuntimeDirectory -Run `
        -Seconds $preferences.sessionSeconds -FramesPerSecond $preferences.framesPerSecond `
        -SessionStatePath $StatePath -ExclusiveDiagnosticsOwner:$ExclusiveDiagnosticsOwner `
        -DualDisplayExperiment:$DualDisplayExperiment -RequireSteadyProgress:$DualDisplayExperiment `
        -AutoHideExperiment:$AutoHideExperiment `
        -AllowWholeTaskbarCaptureExclusion:$AllowWholeTaskbarCaptureExclusion `
        -AllowNativeBackgroundReplacement:$AllowNativeBackgroundReplacement
    return
}
if($Action -eq 'enable' -and !$AllowWholeTaskbarCaptureExclusion){throw 'Enable requires explicit whole Taskbar capture exclusion consent'}
if(![IO.Path]::IsPathFullyQualified($StatePath) -or !(Test-Path -LiteralPath $StatePath)){throw 'No saved active session'}
if((Get-Item -LiteralPath $StatePath).Length -gt 8192){throw 'Session state exceeds size limit'}
$state=Get-Content -Raw -LiteralPath $StatePath | ConvertFrom-Json
$parsed=[guid]::Empty
if($state.schema -ne 1 -or ![guid]::TryParseExact([string]$state.session,'D',[ref]$parsed)){throw 'Invalid active session state'}
if((Get-FileHash -LiteralPath $hostExe).Hash -ne $state.host_sha256){throw 'Use the build that owns this session'}
$owner=Get-Process -Id $state.controller_pid -ErrorAction Stop
if($owner.StartTime.ToUniversalTime() -ne ([datetime]$state.controller_start).ToUniversalTime()){throw 'Session controller identity expired'}
$arguments=@('--command',$state.session,$Action)
if($Action -eq 'enable'){$arguments+='--allow-whole-taskbar-capture-exclusion'}
& $hostExe @arguments
if($LASTEXITCODE -ne 0){throw 'Runtime command failed'}
