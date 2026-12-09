# Read-only OutputDebugString listener (DBWIN protocol) for runtime fault reasons.
# Records only lines starting with "LiquidGlass" from the given Explorer PID.
# Fails if another debug-string listener already owns the DBWIN buffer.
[CmdletBinding()]
param([Parameter(Mandatory)][int]$ProcessId,[Parameter(Mandatory)][string]$OutputPath,[ValidateRange(10,14400)][int]$Seconds=600)
$ErrorActionPreference='Stop'
if(![IO.Path]::IsPathFullyQualified($OutputPath)){throw 'OutputPath must be absolute'}
Add-Type -TypeDefinition @'
using System;using System.IO;using System.Text;using System.Threading;using System.Runtime.InteropServices;
public static class LgDbwin {
  [DllImport("kernel32",SetLastError=true,CharSet=CharSet.Unicode)] static extern IntPtr CreateEventW(IntPtr a,bool manual,bool initial,string name);
  [DllImport("kernel32",SetLastError=true,CharSet=CharSet.Unicode)] static extern IntPtr CreateFileMappingW(IntPtr file,IntPtr a,uint protect,uint hi,uint lo,string name);
  [DllImport("kernel32",SetLastError=true)] static extern IntPtr MapViewOfFile(IntPtr map,uint access,uint hi,uint lo,UIntPtr size);
  [DllImport("kernel32")] static extern bool UnmapViewOfFile(IntPtr view);
  [DllImport("kernel32")] static extern bool SetEvent(IntPtr e);
  [DllImport("kernel32")] static extern uint WaitForSingleObject(IntPtr h,uint ms);
  [DllImport("kernel32")] static extern bool CloseHandle(IntPtr h);
  public static int Listen(int pid,string path,int seconds){
    IntPtr ready=CreateEventW(IntPtr.Zero,false,false,"DBWIN_BUFFER_READY");
    if(Marshal.GetLastWin32Error()==183){CloseHandle(ready);throw new InvalidOperationException("Another debug-string listener is active");}
    IntPtr data=CreateEventW(IntPtr.Zero,false,false,"DBWIN_DATA_READY");
    IntPtr map=CreateFileMappingW(new IntPtr(-1),IntPtr.Zero,4,0,4096,"DBWIN_BUFFER");
    IntPtr view=MapViewOfFile(map,4,0,0,new UIntPtr(4096));
    if(ready==IntPtr.Zero||data==IntPtr.Zero||map==IntPtr.Zero||view==IntPtr.Zero) throw new InvalidOperationException("DBWIN setup failed");
    int count=0; var end=DateTime.UtcNow.AddSeconds(seconds);
    try{
      SetEvent(ready);
      while(DateTime.UtcNow<end){
        if(WaitForSingleObject(data,500)!=0) continue;
        int from=Marshal.ReadInt32(view);
        var bytes=new byte[4092]; Marshal.Copy(view+4,bytes,0,4092);
        int n=Array.IndexOf(bytes,(byte)0); if(n<0)n=bytes.Length;
        string text=Encoding.Default.GetString(bytes,0,n);
        SetEvent(ready);
        if(from==pid && text.StartsWith("LiquidGlass")){
          File.AppendAllText(path,DateTime.UtcNow.ToString("o")+" "+text.TrimEnd()+Environment.NewLine,new UTF8Encoding(false)); count++;
        }
      }
    } finally { UnmapViewOfFile(view);CloseHandle(map);CloseHandle(data);CloseHandle(ready); }
    return count;
  }
}
'@
$n=[LgDbwin]::Listen($ProcessId,$OutputPath,$Seconds)
Write-Output "fault_listener lines=$n"
