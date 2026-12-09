# Public primary-taskbar ownership, never process-count or launch-order guessing.
function Select-LgTaskbarShellProcess {
    param([int]$TaskbarOwnerId,[int]$SessionId,[object[]]$Candidates)
    if($TaskbarOwnerId -le 0){throw 'Primary taskbar has no process owner'}
    $matches=@($Candidates | Where-Object {$_.Id -eq $TaskbarOwnerId -and $_.SessionId -eq $SessionId -and $_.ProcessName -eq 'explorer'})
    if($matches.Count -ne 1){throw 'Primary taskbar owner is not one Explorer in the current session'}
    return $matches[0]
}
function Get-LgTaskbarShellProcess {
    if(!('LgTaskbarShell.Native' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
namespace LgTaskbarShell {
    public static class Native {
        [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern IntPtr FindWindowW(string cls,string title);
        [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window,out uint pid);
        public static uint Owner() {
            var window=FindWindowW("Shell_TrayWnd",null); uint pid;
            if(window==IntPtr.Zero || GetWindowThreadProcessId(window,out pid)==0) throw new Exception("Primary taskbar unavailable");
            return pid;
        }
    }
}
'@
    }
    $ownerId=[int][LgTaskbarShell.Native]::Owner()
    $process=Select-LgTaskbarShellProcess -TaskbarOwnerId $ownerId -SessionId (Get-Process -Id $PID).SessionId -Candidates @(Get-Process -Id $ownerId -ErrorAction Stop)
    if([int][LgTaskbarShell.Native]::Owner() -ne $ownerId -or $process.HasExited){throw 'Primary taskbar lifetime changed during discovery'}
    return $process
}
