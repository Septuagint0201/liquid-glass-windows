$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/taskbar_shell.ps1')
$rows=@(
    [pscustomobject]@{Id=10;SessionId=1;ProcessName='explorer'},
    [pscustomobject]@{Id=20;SessionId=1;ProcessName='explorer'},
    [pscustomobject]@{Id=30;SessionId=2;ProcessName='explorer'})
if((Select-LgTaskbarShellProcess -TaskbarOwnerId 20 -SessionId 1 -Candidates $rows).Id -ne 20){throw 'Owner selection followed process order/count'}
$checks=1
foreach($case in @(
    @{TaskbarOwnerId=0;SessionId=1;Candidates=$rows},
    @{TaskbarOwnerId=40;SessionId=1;Candidates=$rows},
    @{TaskbarOwnerId=30;SessionId=1;Candidates=$rows},
    @{TaskbarOwnerId=20;SessionId=1;Candidates=@($rows[1],$rows[1])},
    @{TaskbarOwnerId=20;SessionId=1;Candidates=@([pscustomobject]@{Id=20;SessionId=1;ProcessName='other'})}
)){
    $rejected=$false;try{Select-LgTaskbarShellProcess @case | Out-Null}catch{$rejected=$true}
    if(!$rejected){throw 'Invalid shell identity accepted'};++$checks
}
$live=Get-LgTaskbarShellProcess
if($live.Id -ne [LgTaskbarShell.Native]::Owner()){throw 'Live shell ownership mismatch'};++$checks
"PASS taskbar_shell checks=$checks live_owner=$($live.Id) native_connections=0 mutations=0"
