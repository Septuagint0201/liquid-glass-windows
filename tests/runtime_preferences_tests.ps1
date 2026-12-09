[CmdletBinding()]
param([Parameter(Mandatory)][string]$RuntimeDirectory)
$ErrorActionPreference='Stop'
$runtime=Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime'
. (Join-Path $runtime 'settings.ps1')
$directory=Join-Path ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../out/verify'))) ('preferences-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($directory) | Out-Null
$preferencesPath=Join-Path $directory 'settings.json'; $statePath=Join-Path $directory 'session.json'
$checks=0
function Assert-PreferenceCheck($condition,$message){if(!$condition){throw $message}; $script:checks++}
function Assert-Rejected([scriptblock]$action){$rejected=$false; try{& $action | Out-Null}catch{$rejected=$true}; Assert-PreferenceCheck $rejected 'Invalid preferences/command accepted'}
$value=Read-LgPreferences $preferencesPath
Assert-PreferenceCheck ($value.framesPerSecond -eq 30 -and $value.sessionSeconds -eq 3600 -and !(Test-Path $preferencesPath)) 'Read must return inert defaults without writing'
$value.framesPerSecond=60; $value.sessionSeconds=14400
Write-LgPreferences $preferencesPath $value
Assert-PreferenceCheck ((Read-LgPreferences $preferencesPath).framesPerSecond -eq 60) 'Saved preference not restored'
$hash=(Get-FileHash $preferencesPath).Hash
foreach($invalid in @(
    [pscustomobject]@{schema=2;framesPerSecond=60;sessionSeconds=60},
    [pscustomobject]@{schema=1;framesPerSecond=90;sessionSeconds=60},
    [pscustomobject]@{schema=1;framesPerSecond=60;sessionSeconds=0},
    [pscustomobject]@{schema=1;framesPerSecond=60;sessionSeconds=14401},
    [pscustomobject]@{schema=1;framesPerSecond='60';sessionSeconds=60},
    [pscustomobject]@{schema=1;framesPerSecond=60;sessionSeconds=60;captureConsent=$true}
)) {Assert-Rejected {Write-LgPreferences $preferencesPath $invalid}; Assert-PreferenceCheck ((Get-FileHash $preferencesPath).Hash -eq $hash) 'Invalid write changed prior settings'}
& (Join-Path $runtime 'control.ps1') -Action save -SettingsPath $preferencesPath -StatePath $statePath -FramesPerSecond 30 -Seconds 60 | Out-Null
Assert-PreferenceCheck ((Read-LgPreferences $preferencesPath).framesPerSecond -eq 30) 'Control save failed'
Assert-Rejected {& (Join-Path $runtime 'control.ps1') -Action enable -RuntimeDirectory $RuntimeDirectory -SettingsPath $preferencesPath -StatePath $statePath}
$hostHash=(Get-FileHash (Join-Path $RuntimeDirectory 'session_host.exe')).Hash
[pscustomobject]@{schema=1;session=[guid]::NewGuid().ToString('D');controller_pid=$PID;controller_start=[datetime]::UtcNow.AddDays(-10).ToString('o');host_sha256=$hostHash} | ConvertTo-Json | Set-Content $statePath
Assert-Rejected {& (Join-Path $runtime 'control.ps1') -Action stop -RuntimeDirectory $RuntimeDirectory -SettingsPath $preferencesPath -StatePath $statePath}
Set-Content $preferencesPath '{broken'
Assert-Rejected {Read-LgPreferences $preferencesPath}
Assert-PreferenceCheck ((Get-Content -Raw $preferencesPath).Trim() -eq '{broken') 'Corrupt settings were silently replaced'
Assert-PreferenceCheck (@(Get-ChildItem $directory -Filter '*.tmp').Count -eq 0) 'Atomic writer left temporary files'
"PASS runtime_preferences checks=$checks native_connections=0 evidence=$directory"
