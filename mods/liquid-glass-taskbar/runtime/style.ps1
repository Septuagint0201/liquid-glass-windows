# Glass style, style profiles and backdrop for the running taskbar (docs/m2-style-profiles-and-backdrop-2026-11-20.md).
# Finds the always-on keeper's session by itself; with no session running, profile commands work
# on the saved style, which the next session starts with.
#
#   style.ps1 show                         the style in force (or the saved one)
#   style.ps1 set tint=0.2 radius=40       change keys (as session_host --command S style)
#   style.ps1 backdrop [auto|live|still]   show, or switch the backdrop in the running session
#   style.ps1 backdrop refresh             take the still picture again now (done by itself after an unlock)
#   style.ps1 backdrop recording on|off    whether auto also keeps the still backdrop while another
#                                          application records the screen (on by default; auto always
#                                          does for a virtual display and a remote desktop session)
#   style.ps1 profile list                 built-in and saved profiles; the active one is marked
#   style.ps1 profile show NAME
#   style.ps1 profile save NAME            the current look under NAME
#   style.ps1 profile use NAME             apply NAME's look (quality and backdrop stay)
#   style.ps1 profile rename OLD NEW
#   style.ps1 profile delete NAME
#   style.ps1 surfaces                     the Explorer surfaces' switches (M5: winx, osd, snap_layouts,
#                                          snap_assist, tooltips; M5b: context_menus, explorer_tooltips, explorer_windows), and any refused
#                                          or stopped at a fault
#   style.ps1 surfaces tooltips=off        switch one (or all=on|off) in the running session; saved,
#                                          so the next session (and start at sign-in) starts so
#   style.ps1 surfaces dwm=on|off          M6: the DWM fake glass at sign-in (when installed); off also
#                                          takes it out of DWM now (a UAC prompt)
#   style.ps1 surfaces title_bars=on|off   M6: the fake glass on every title bar DWM draws (the backdrop
#                                          helper, with the DWM fake glass); off stops the helper now (UAC),
#                                          on starts it through the DWM task
#   style.ps1 surfaces explorer_windows=fake   M6 S4b: File Explorer's chrome fills give way and no
#                                          glass of ours is drawn, for the DWM adapter's fake glass
#   style.ps1 dwm                          M6 S6: the DWM fake glass's family: its switches, look, rules, install,
#                                          helper and the last sign-in lines
#   style.ps1 dwm on|off                   as surfaces dwm=on|off
#   style.ps1 dwm title_bars=on|off        as surfaces title_bars=on|off
#   style.ps1 dwm blur=4 frost=15          the fake glass's look (blur 1-29 on the title rows, frost 1-16 or off
#                                          below them): saved, and set in the adapter in DWM now (a UAC prompt)
#   style.ps1 dwm look default             the defaults again (blur 4, frost 15)
#   style.ps1 dwm except exe=notepad.exe   a rule (exe=, class= or package=): leave those windows out;
#   style.ps1 dwm take exe=msedge.exe      or give that app's windows the fake glass over their whole backdrop;
#   style.ps1 dwm remove except exe=...    the rule removed. The helper reads the rules as they change.
#   style.ps1 dwm clear-crash              allow attaching again after one DWM restart with the adapter in (UAC)
[CmdletBinding()]
param(
    [Parameter(Position=0)][ValidateSet('show','set','backdrop','profile','surfaces','dwm')][string]$Action='show',
    [Parameter(Position=1,ValueFromRemainingArguments)][string[]]$Arguments=@(),
    # The build to use; by default the keeper's, else the one start at sign-in was installed for.
    [string]$RuntimeDirectory,
    [string]$StateDirectory=(Join-Path $env:LOCALAPPDATA 'LiquidGlass/always-on')
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
function Read-LgJson([string]$path) { if(Test-Path -LiteralPath $path){ try { Get-Content -Raw -LiteralPath $path | ConvertFrom-Json } catch { $null } } }
# Readers get either the old contents or the complete new file.
function Write-LgDwmFile([string]$path,[string[]]$lines,[Text.Encoding]$encoding) {
    [IO.Directory]::CreateDirectory((Split-Path -Parent $path)) | Out-Null
    $temporary=$path+'.'+[guid]::NewGuid().ToString('N')+'.tmp'
    try {
        [IO.File]::WriteAllLines($temporary,$lines,$encoding)
        [IO.File]::Move($temporary,$path,$true)
    } finally {
        [IO.File]::Delete($temporary)
    }
}
$state=Read-LgJson (Join-Path $StateDirectory 'state.json')
$keeper=$null
if($state){
    $process=Get-Process -Id $state.keeper_pid -ErrorAction SilentlyContinue
    $same=try{ $process -and $process.StartTime -and $process.StartTime.ToUniversalTime() -eq ([datetime]$state.keeper_start).ToUniversalTime() }catch{ $false } # a reused ID may hide its start time
    if($same){ $keeper=$state }
}
if(!$RuntimeDirectory){
    if($keeper){ $RuntimeDirectory=$keeper.runtime_directory }
    elseif($consent=Read-LgJson (Join-Path $StateDirectory 'consent.json')){ $RuntimeDirectory=$consent.runtime_directory }
    else { throw 'No running keeper and no start-at-sign-in install: pass -RuntimeDirectory' }
}
$hostExe=Join-Path $RuntimeDirectory 'session_host.exe'
if(!(Test-Path -LiteralPath $hostExe)){ throw "No session_host.exe in $RuntimeDirectory" }
# The keeper's session, when it is live (session.json is left behind between sessions).
$session=$null
if($keeper -and $keeper.phase -eq 'session'){
    $value=Read-LgJson (Join-Path $StateDirectory 'session.json'); $parsed=[guid]::Empty
    if($value -and [guid]::TryParseExact([string]$value.session,'D',[ref]$parsed)){ $session=[string]$value.session }
}
function Invoke-LgHost([string[]]$arguments) { & $hostExe @arguments; if($LASTEXITCODE -ne 0){ throw "session_host failed ($LASTEXITCODE)" } }
# dwm on|off and dwm title_bars=on|off are the surfaces switches.
if($Action -eq 'dwm' -and $Arguments.Count -and !($Arguments | Where-Object { $_ -notin 'on','off' -and $_ -notmatch '^title_bars=(on|off)$' })){
    $Action='surfaces'; $Arguments=@($Arguments | ForEach-Object { if($_ -in 'on','off'){ "dwm=$_" } else { $_ } })
}
switch($Action){
    'dwm' {
        # M6 S6 (2026-12-02): the DWM fake glass's family. Its files are the user's (%LOCALAPPDATA%\LiquidGlass); what
        # changes the adapter in DWM now goes through the installed launcher, elevated (a UAC prompt).
        $lgDir=Join-Path $env:LOCALAPPDATA 'LiquidGlass'; [IO.Directory]::CreateDirectory($lgDir) | Out-Null
        $lookFile=Join-Path $lgDir 'dwm-look.txt'; $rulesFile=Join-Path $lgDir 'dwm-rules.txt'
        $dwmTask=try { Get-ScheduledTask -TaskName 'Liquid Glass DWM' -ErrorAction Stop } catch { $null }
        $installed= if($dwmTask -and $dwmTask.Actions[0].Arguments -match '-File "([^"]+)"'){ Split-Path -Parent $Matches[1] } else { $null }
        function Invoke-LgLauncher([string[]]$launcherArgs) {
            if(!$installed){ return 'not installed: saved only' }
            $launcher=Join-Path $installed 'lg_dwm_launcher.exe'
            try { $p=Start-Process $launcher -ArgumentList $launcherArgs -Verb RunAs -WindowStyle Hidden -Wait -PassThru
                  if($p.ExitCode -eq 0){ 'done in DWM' } else { "the launcher FAILED (exit $($p.ExitCode)); see C:\ProgramData\LiquidGlass\dwm\adapter.log (elevated)" } }
            catch { 'not approved: saved only (from the next sign-in)' }
        }
        $a=@($Arguments)
        if(!$a.Count){
            & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $(if($installed){$installed}else{Join-Path $PSScriptRoot '../../liquid-glass-dwm/adapter'}) 'dwm_startup.ps1') -Action status
            $ruleLines=@(if(Test-Path -LiteralPath $rulesFile){ Get-Content -LiteralPath $rulesFile | Where-Object { $_ -match '^\s*(except|take)\s' } })
            if($ruleLines.Count){ 'rules:'; $ruleLines | ForEach-Object { "  $_" } }
            'elevated details (pins, DWM restarts on record): lg_dwm_launcher status, from an elevated PowerShell'
        }
        elseif($a[0] -eq 'clear-crash'){ "clear-crash: $(Invoke-LgLauncher @('clear-crash'))" }
        elseif($a.Count -eq 2 -and $a[0] -eq 'look' -and $a[1] -eq 'default'){
            Remove-Item -LiteralPath $lookFile -ErrorAction SilentlyContinue
            "look: the defaults (blur=4 frost=15): $(Invoke-LgLauncher @('set','blur=4','frost=15'))"
        }
        elseif(!($a | Where-Object { $_ -notmatch '^(blur|frost)=' })){
            $look=[ordered]@{}; foreach($l in @(if(Test-Path -LiteralPath $lookFile){ Get-Content -LiteralPath $lookFile })){ if($l -match '^(blur|frost)=(.+)$'){ $look[$Matches[1]]=$Matches[2] } }
            foreach($x in $a){
                if($x -match '^blur=(\d+(\.\d+)?)$' -and [double]$Matches[1] -ge 1 -and [double]$Matches[1] -lt 30){ $look.blur=$Matches[1] }
                elseif($x -match '^frost=(off|\d+(\.\d+)?)$' -and ($Matches[1] -eq 'off' -or ([double]$Matches[1] -ge 1 -and [double]$Matches[1] -le 16))){ $look.frost=$Matches[1] }
                else { throw "not a look key: $x (blur=1..29, frost=1..16 or off)" }
            }
            Write-LgDwmFile $lookFile @($look.Keys | ForEach-Object { "$_=$($look[$_])" }) ([Text.Encoding]::ASCII)
            "look saved: $((Get-Content -LiteralPath $lookFile) -join ' '): $(Invoke-LgLauncher (@('set')+$a))"
        }
        elseif($a[0] -in 'except','take' -or ($a[0] -eq 'remove' -and $a.Count -ge 3 -and $a[1] -in 'except','take')){
            $remove=$a[0] -eq 'remove'; $rest= if($remove){ $a[1..($a.Count-1)] } else { $a }
            if($rest.Count -ne 2 -or $rest[1] -notmatch '^(exe|class|package)=\S'){ throw 'a rule is: except|take exe=<name.exe> | class=<window class> | package=<family name>' }
            $rule="$($rest[0]) $($rest[1])"
            $rules=@(if(Test-Path -LiteralPath $rulesFile){ Get-Content -LiteralPath $rulesFile | Where-Object { $_.Trim() -and $_.Trim() -ne $rule } })
            if(!$remove){ $rules+=$rule }
            if(!($rules | Where-Object { $_ -match '^#' })){ $rules=@('# Liquid Glass: the DWM fake glass rules (style.ps1 dwm except|take|remove). An except wins.')+$rules }
            Write-LgDwmFile $rulesFile $rules ([Text.UTF8Encoding]::new($false))
            "rule $(if($remove){'removed'}else{'added'}): $rule ($rulesFile; the running helper reads it within a second)"
            if(!$remove -and $rest[0] -eq 'take' -and $dwmTask -and !(Get-Process lg_backdrop_helper -ErrorAction SilentlyContinue)){
                try { Start-ScheduledTask -TaskName 'Liquid Glass DWM'; 'no helper was running: the task started (it starts the helper)' } catch {}
            }
        }
        else { throw "dwm takes: on|off, title_bars=on|off, blur=<n> frost=<n|off>, look default, except|take <rule>, remove except|take <rule>, clear-crash" }
    }
    'show' {
        if($session){ Invoke-LgHost @('--command',$session,'style-show'); Invoke-LgHost @('--command',$session,'backdrop') }
        else { 'no live session; saved style:'; Get-Content -LiteralPath (Join-Path $env:LOCALAPPDATA 'LiquidGlass/style.txt') -ErrorAction SilentlyContinue }
    }
    'set' {
        if(!$session){ throw 'No live session: style keys are set on a running session' }
        if(!$Arguments){ throw 'Give key=value pairs, for example: set tint=0.2' }
        Invoke-LgHost (@('--command',$session,'style')+$Arguments)
    }
    'backdrop' {
        if(!$session){ throw 'No live session: the backdrop is switched on a running session' }
        if($Arguments.Count -eq 1 -and $Arguments[0] -eq 'refresh'){ Invoke-LgHost @('--command',$session,'backdrop-refresh') }
        elseif($Arguments.Count -eq 2 -and $Arguments[0] -eq 'recording' -and $Arguments[1] -in 'on','off'){ Invoke-LgHost @('--command',$session,'backdrop',"recording-$($Arguments[1])") }
        else { Invoke-LgHost (@('--command',$session,'backdrop')+$Arguments) }
    }
    'profile' {
        if(!$Arguments){ $Arguments=@('list') }
        if($session){ Invoke-LgHost (@('--command',$session,'style-profile')+$Arguments) }
        else { Invoke-LgHost (@('--style-profile')+$Arguments) }
    }
    'surfaces' {
        # dwm=on|off (M6): the DWM fake glass's switch, kept in %LOCALAPPDATA%\LiquidGlass\dwm.txt and read by
        # its sign-in task (dwm_startup.ps1). off also takes the adapter out of DWM now (a UAC prompt); on
        # runs the task now (an adapter already in is left as it is).
        $dwmFile=Join-Path $env:LOCALAPPDATA 'LiquidGlass/dwm.txt'; $rest=@(); $dwmWant=$null
        $titleFile=Join-Path $env:LOCALAPPDATA 'LiquidGlass/dwm-title-bars.txt'; $titleWant=$null
        foreach($a in $Arguments){ if($a -match '^dwm=(on|off)$'){ $dwmWant=$Matches[1] } elseif($a -match '^title_bars=(on|off)$'){ $titleWant=$Matches[1] } else { $rest+=$a } }
        $dwmTask=try { Get-ScheduledTask -TaskName 'Liquid Glass DWM' -ErrorAction Stop } catch { $null }
        # title_bars=on|off (M6, 2026-12-02): the backdrop helper's title bars, kept in dwm-title-bars.txt and read by
        # the DWM task. off stops the running helper (elevated, a UAC prompt); on runs the task, which starts it.
        if($titleWant){
            Write-LgDwmFile $titleFile @($titleWant) ([Text.Encoding]::ASCII)
            if(!$dwmTask){ 'title_bars: saved, but the DWM fake glass is not installed' }
            elseif($titleWant -eq 'off'){
                if($dwmTask.Actions[0].Arguments -match '-File "([^"]+)"'){
                    $launcher=Join-Path (Split-Path -Parent $Matches[1]) 'lg_dwm_launcher.exe'
                    try { $p=Start-Process $launcher -ArgumentList 'stop-helper' -Verb RunAs -WindowStyle Hidden -Wait -PassThru
                          if($p.ExitCode -eq 0){ 'title_bars: off, the helper stopped (windows have their own backdrops back)' } else { "title_bars: off from the next sign-in; stopping the helper FAILED (exit $($p.ExitCode))" } }
                    catch { 'title_bars: off from the next sign-in (the stop was not approved)' }
                }
            } else { try { Start-ScheduledTask -TaskName 'Liquid Glass DWM'; 'title_bars: on, the task started (it starts the helper)' } catch { 'title_bars: on from the next sign-in' } }
        }
        if($dwmWant){
            Write-LgDwmFile $dwmFile @($dwmWant) ([Text.Encoding]::ASCII)
            if(!$dwmTask){ 'dwm: saved, but the DWM fake glass is not installed (startup.ps1 -Action install ... -AllowDwmFakeGlass -DwmDirectory <build>)' }
            elseif($dwmWant -eq 'off'){
                if($dwmTask.Actions[0].Arguments -match '-File "([^"]+)"'){
                    $launcher=Join-Path (Split-Path -Parent $Matches[1]) 'lg_dwm_launcher.exe'
                    # The launcher's exit code says whether the adapter left DWM (2026-12-02: a detach that failed was
                    # reported as done, and the adapter stayed in DWM until the sign-out).
                    try { $p=Start-Process $launcher -ArgumentList 'detach' -Verb RunAs -WindowStyle Hidden -Wait -PassThru
                          if($p.ExitCode -eq 0){ 'dwm: off, taken out of DWM' } else { "dwm: off from the next sign-in, but the detach FAILED (launcher exit $($p.ExitCode)): the adapter may still be in DWM; see C:\ProgramData\LiquidGlass\dwm\adapter.log (elevated)" } }
                    catch { 'dwm: off from the next sign-in (the detach was not approved)' }
                }
            } else { try { Start-ScheduledTask -TaskName 'Liquid Glass DWM'; 'dwm: on, the task started (if DWM drew Acrylic since it last started, the fake glass waits for the next sign-in, and title bars keep their own look until then)' } catch { 'dwm: on from the next sign-in' } }
        }
        if($rest.Count -or (!$dwmWant -and !$titleWant)){
            # Without a session: the saved switches, which the next session starts with.
            if($session){ Invoke-LgHost (@('--command',$session,'surfaces')+$rest) }
            else { Invoke-LgHost (@('--surfaces')+$rest) }
        }
        $dwmNow= if((Test-Path -LiteralPath $dwmFile) -and ((Get-Content -LiteralPath $dwmFile -Raw).Trim() -eq 'off')){ 'off' } else { 'on' }
        $titleNow= if((Test-Path -LiteralPath $titleFile) -and ((Get-Content -LiteralPath $titleFile -Raw).Trim() -eq 'off')){ 'off' } else { 'on' }
        "dwm=$dwmNow title_bars=$titleNow ($(if($dwmTask){'installed'}else{'not installed'}))"
    }
}
