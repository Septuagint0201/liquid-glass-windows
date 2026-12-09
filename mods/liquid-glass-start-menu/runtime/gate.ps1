# Shell gate run (docs/validation.md). M3 S7: Start & Search, 2 hours, 100 open/close cycles each.
# M4 S8: the shell flyouts, 2 hours, 100 cycles per flow:
#   -Flows NotificationCenter,QuickSettings,Switcher
# With the keeper and the shell glass supervisor running, opens each flow in turn, holds it open,
# closes it, and spreads the cycles over the run. Each cycle records whether the window was shown
# and hidden and how fast, and the working set, private bytes and handles of the shell processes,
# Explorer and the shell glass hosts. The hosts' own logs (and, for the switcher, the taskbar's
# flyout log) give each opening's presents.
#   Start: Win; Search: Win+S; NotificationCenter: Win+N; QuickSettings: Win+A; all closed with Esc.
#   Switcher: Win held, Space, hold -SwitcherHoldMs, Space again, Win up. With two input methods
#   that goes around, so the input method ends where it began; the run stops if it does not.
# M5 S6: the Explorer surfaces, 4 hours:
#   -Flows WinX,Osd,SnapLayouts,SnapAssist,Tooltips -Minutes 240
#   WinX: Win+X, held, Esc. Osd: one volume step up and one down (down first near the top), shown
#   until it hides itself; never while muted (a volume key would unmute). SnapLayouts: Win+Z, held,
#   Esc; SnapAssist: Win+Left, held, Esc, the window put back; both only on a File Explorer window of
#   the gate's own (C:\Windows\Web, opened at the start, closed at the end) while it is in front.
#   Tooltips: the cursor over the next taskbar item of -TipPoints (no click), held -TipHoldMs, then
#   off the taskbar, and put back where it was.
#   Shown and hidden come from Explorer's windows (FindWindowEx: the OSD's is in a band EnumWindows
#   does not list); the glass at each opening is in the taskbar's flyout log.
# M5b S9: Explorer and shell surfaces, 4 hours:
#   -Flows WinX,Osd,SnapLayouts,SnapAssist,Tooltips,ContextMenu,ToolbarMenu,FeTooltips,JumpList,Banner,DesktopName -Minutes 240
#   ContextMenu: right-click the file view, held, Esc. ToolbarMenu: click Sort, View or See more, held, Esc.
#   FeTooltips: hover those same buttons in turn, held -TipHoldMs. All three pause the cursor in the
#   file view before restoring it, so Explorer sees the pointer leave the toolbar.
#   These three use the gate's own File Explorer window; -KeepFeOpen opens it for any flow set.
#   JumpList: right-click the pinned Store button while Store is closed, held, Esc if it has focus.
#   Banner: show one test notification for 2 s, then clear Windows PowerShell's notification history.
#   DesktopName: switch from desktop 1 to 2 and back, with 3.5 s for the name to hide at each switch.
# M6 S8: everything together for 12 hours, with the DWM glass in:
#   -Flows Start,Search,NotificationCenter,QuickSettings,Switcher,WinX,Osd,SnapLayouts,SnapAssist,Tooltips,ContextMenu,ToolbarMenu,FeTooltips,JumpList,Banner,DesktopName,Window -Minutes 720 -AlarmBanners
#   Window: the gate's own File Explorer window moved (the window menu's Move loop, by arrow keys),
#   resized (the Size loop from the bottom-right corner, by arrow keys), maximized (Win+Up, Win+Down)
#   and snapped (Win+Right, Snap Assist closed with Esc), then put back.
#   -AlarmBanners: the Banner flow's notification is a silent alarm, which Do Not Disturb lets through.
#   The Switcher presses Space once per input method, so it ends where it began with any number of them.
#   Every -DwmEverySec (60 s) a row goes to dwm.csv: DWM's memory and handles, its GPU and CPU time per
#   second (performance counters), the backdrop helper, and the adapter's events (Refresh exists while
#   the adapter is in; Blind is set when it sees no Acrylic pass). A new DWM process, the adapter gone
#   or Blind set count as failures. A gap of more than 45 s between rows (the PC asleep) counts as a
#   resume; the next rows show whether everything came back. The summary adds Kernel-Power's Modern
#   Standby entries (event 506) from the System log.
#   Each DWM row also reads the glass families stopped at their fault limits (style.ps1 surfaces, faulted=);
#   a family that joins them during the run is a failure (2026-12-05: Snap Assist's glass stopped at the
#   S8 gate's first Snap Assist, and the gate saw it only from its launcher at the end).
#   A new taskbar Explorer (a crash, or a restart) is a failure too, checked after each cycle and at each
#   DWM row (2026-12-05: two Explorer crashes in Snap Assist runs on the 24H2 VM passed uncounted).
#   Each row also has whether EnumWindows lists the taskbar (taskbar_listed: 1, 0, -1 with none) and how many
#   buttons UI Automation finds in it (taskbar_buttons, -1 unread); a change is noted in run.txt (the S8
#   gate's 07:44: the taskbar left both while FindWindow still found it, and the flows that need it gave up).
# Guards: no input while a full-screen window or GameViewer is in front (that cycle is skipped and
# tried again later), and none while someone else uses the PC: input that is not ours pauses the
# run until 60 s without any. Writes cycles.csv, run.txt and, at the end, summary.txt to -Out.
# A flow gives up after 12 consecutive skips of its own. The run has a time limit of 1.5 times
# -Minutes plus 10 minutes, including time spent waiting for idle.
# The runtime's glass log goes to flyout-NN.txt in -Out at 900 KB and again at gate end.
# File Explorer goes back to its starting bounds before each use and after SnapAssist, which
# needs another window to offer. Every tenth cycle of an Explorer window flow compares the screen
# before and after a redraw in memory; -NoPaintCheck skips this. Killing the gate during the check
# can leave explorer_windows off. From the repo root turn it back on with:
#   & .\mods\liquid-glass-taskbar\runtime\style.ps1 surfaces explorer_windows=on
# ContextMenu and ToolbarMenu check for hidden popup windows on a monitor 1.5 s after Esc. They
# can still take pointer input there. The CSV records left per cycle and the summary counts parks.
# For a native baseline, switch the Explorer glass families off and stop the shell glass supervisor
# before starting. -Native allows the supervisor to be absent and skips the glass paint check.
#   -Flows WinX,Osd,SnapLayouts,SnapAssist,Tooltips,ContextMenu,ToolbarMenu,FeTooltips,JumpList,Banner,DesktopName -Minutes 60 -Native
[CmdletBinding()]
param([int]$Cycles=100,[int]$Minutes=120,[int]$HoldMs=3000,[int]$SwitcherHoldMs=900,[Parameter(Mandatory)][string]$Out,
    [string[]]$Flows=@('Start','Search'), # checked below, after "a,b" is split
    [string]$TipPoints='auto',[int]$TipHoldMs=1500,[switch]$KeepFeOpen,[switch]$NoPaintCheck,[switch]$Native,
    [switch]$AlarmBanners,[int]$DwmEverySec=60)
$ErrorActionPreference='Stop'
$Flows=@($Flows | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ }) # "a,b" through pwsh -File is one string
$s9Flows=@('ContextMenu','ToolbarMenu','FeTooltips','JumpList','Banner','DesktopName')
$known=@('Start','Search','NotificationCenter','QuickSettings','Switcher','WinX','Osd','SnapLayouts','SnapAssist','Tooltips')+$s9Flows+'Window'
foreach($f in $Flows){ if($known -notcontains $f){ throw "unknown flow $f (one of $($known -join ', '))" } }
New-Item -ItemType Directory -Force $Out | Out-Null
$Out=(Resolve-Path -LiteralPath $Out).ProviderPath
$csv=Join-Path $Out 'cycles.csv'; $runLog=Join-Path $Out 'run.txt'
Add-Type -TypeDefinition @'
using System; using System.Text; using System.Runtime.InteropServices;
public static class Gate {
  [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out int v, int s);
  [StructLayout(LayoutKind.Sequential)] public struct LII { public uint cb; public uint t; }
  [DllImport("user32.dll")] static extern bool GetLastInputInfo(ref LII i);
  public static uint LastInput(){ var l=new LII(); l.cb=8; GetLastInputInfo(ref l); return l.t; }
  // GetLastInputInfo's time is GetTickCount's, which counts time asleep; .NET's Environment.TickCount does not
  // (QueryUnbiasedInterruptTime), so after a sleep the two drift apart and the idle time came out wrong.
  [DllImport("kernel32.dll")] static extern uint GetTickCount();
  public static uint IdleMs(){ return unchecked(GetTickCount()-LastInput()); }
  [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] static extern IntPtr MonitorFromWindow(IntPtr h, uint f);
  [DllImport("user32.dll")] static extern IntPtr MonitorFromRect(ref RECT r, uint f);
  [StructLayout(LayoutKind.Sequential)] struct R { public int l,t,r,b; }
  [StructLayout(LayoutKind.Sequential)] struct MI { public int cb; public R mon, work; public uint flags; }
  [DllImport("user32.dll")] static extern bool GetMonitorInfo(IntPtr m, ref MI i);
  [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out R r);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
  [DllImport("user32.dll")] static extern IntPtr GetKeyboardLayout(uint tid);
  public static uint ForegroundPid(){ uint p; GetWindowThreadProcessId(GetForegroundWindow(),out p); return p; }
  // The input method of the foreground window's thread.
  public static long Layout(){ uint p; return (long)GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(),out p)); }
  // A visible keyboard-layout switcher ("Input Flyout").
  public static bool SwitcherShown(){ var h=FindWindowW("Shell_InputSwitchTopLevelWindow",null); return h!=IntPtr.Zero && IsWindowVisible(h); }
  // A foreground window covering its whole monitor that is not the desktop, taskbar, a shell panel or Task View.
  public static string FullScreen(){ var h=GetForegroundWindow(); if(h==IntPtr.Zero) return null;
    var c=new StringBuilder(256); GetClassName(h,c,256); var cls=c.ToString();
    if(cls=="Progman"||cls=="WorkerW"||cls=="Shell_TrayWnd"||cls=="XamlExplorerHostIslandWindow"||cls=="Windows.UI.Core.CoreWindow"||cls=="Shell_InputSwitchTopLevelWindow") return null;
    R r; GetWindowRect(h,out r); var mi=new MI(); mi.cb=Marshal.SizeOf(mi); GetMonitorInfo(MonitorFromWindow(h,2),ref mi);
    return (r.l<=mi.mon.l && r.t<=mi.mon.t && r.r>=mi.mon.r && r.b>=mi.mon.b) ? cls : null; }
  // M5 S6: Explorer's surfaces, in physical pixels (per-monitor aware), shown and not cloaked.
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string c, string t);
  [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
  [DllImport("user32.dll")] static extern int GetSystemMetrics(int i);
  [StructLayout(LayoutKind.Sequential)] public struct P { public int X,Y; }
  [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(P p);
  [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint f);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out P p);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [DllImport("user32.dll")] public static extern bool RedrawWindow(IntPtr h, IntPtr rect, IntPtr region, uint flags);
  [DllImport("user32.dll")] static extern int GetWindowLongW(IntPtr h, int index);
  delegate bool EnumChildProc(IntPtr h, IntPtr data);
  [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h, EnumChildProc callback, IntPtr data);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  public static IntPtr Foreground(){ return GetForegroundWindow(); }
  public static void Aware(){ SetThreadDpiAwarenessContext(new IntPtr(-4)); }
  static bool Up(IntPtr w){ if(!IsWindowVisible(w)) return false; int c; return DwmGetWindowAttribute(w,14,out c,4)!=0 || c==0; }
  static uint Taskbar(out uint pid){ return GetWindowThreadProcessId(FindWindowW("Shell_TrayWnd",null),out pid); }
  // The taskbar's process (0: no taskbar), for the script (Taskbar above is not public).
  public static uint TaskbarPid(){ uint p; Taskbar(out p); return p; }
  // Whether EnumWindows lists the taskbar: 1, 0, or -1 with no taskbar (S8, 2026-12-05: from 07:44 FindWindow
  // found it while EnumWindows, EnumChildWindows and UI Automation did not).
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumChildProc callback, IntPtr data);
  public static int TaskbarListed(){ IntPtr bar=FindWindowW("Shell_TrayWnd",null); if(bar==IntPtr.Zero) return -1;
    bool found=false; EnumWindows((h,d)=>{ if(h==bar){ found=true; return false; } return true; },IntPtr.Zero); return found ? 1 : 0; }
  // kind: 0 Win+X menu, 1 tooltip (taskbar thread), 2 OSD, 3 Snap layouts, 4 Snap Assist.
  public static bool Shown(int kind){
    Aware(); uint pid; uint bar=Taskbar(out pid); string cls=kind<=1 ? "Xaml_WindowedPopupClass" : "XamlExplorerHostIslandWindow";
    for(IntPtr w=FindWindowExW(IntPtr.Zero,IntPtr.Zero,cls,null); w!=IntPtr.Zero; w=FindWindowExW(IntPtr.Zero,w,cls,null)){
      uint p; uint tid=GetWindowThreadProcessId(w,out p); if(p!=pid || !Up(w)) continue;
      R r; GetWindowRect(w,out r); int wd=r.r-r.l, ht=r.b-r.t;
      var mi=new MI(); mi.cb=Marshal.SizeOf(mi); GetMonitorInfo(MonitorFromWindow(w,2),ref mi);
      if(kind==0 && ht>=500 && wd<600) return true;
      if(kind==1 && tid==bar && ht<900 && wd<1600) return true; // a tooltip of several lines is taller than 200 px
      if(kind==2 && wd<600 && ht<200 && r.t>(mi.mon.t+mi.mon.b)/2) return true;
      if(kind==3 && tid!=bar && wd>=300 && wd<=900 && ht>=200 && ht<=700) return true;
      if(kind==4 && r.t==mi.work.t && r.b==mi.work.b && r.l>=mi.work.l && r.r<=mi.work.r && wd<mi.work.r-mi.work.l && wd>=300) return true;
    }
    return false; }
  // M5b S9: File Explorer popups belong to the cabinet thread; the two shell flyouts have titles.
  static bool Uncloaked(IntPtr w){ int c; return DwmGetWindowAttribute(w,14,out c,4)==0 && c==0; }
  public static int SnapCandidates(IntPtr fe){ int count=0;
    for(IntPtr w=FindWindowExW(IntPtr.Zero,IntPtr.Zero,null,null); w!=IntPtr.Zero; w=FindWindowExW(IntPtr.Zero,w,null,null)){
      if(w!=fe && IsWindowVisible(w) && !IsIconic(w) && (GetWindowLongW(w,-20)&0x80)==0 &&
         (GetWindowLongW(w,-16)&0x00C00000)==0x00C00000 && Uncloaked(w)) count++;
    }
    return count; }
  public static bool ChildRect(IntPtr fe, string cls, out RECT rect){ IntPtr child=IntPtr.Zero; var name=new StringBuilder(256);
    EnumChildWindows(fe,(w,_unused)=>{
      if(!IsWindowVisible(w) || GetClassName(w,name,name.Capacity)==0 || name.ToString()!=cls) return true;
      child=w; return false;
    },IntPtr.Zero);
    rect=new RECT(); return child!=IntPtr.Zero && GetWindowRect(child,out rect); }
  // Compare every second pixel of the locked 24-bit BGR buffers.
  public static double PaintDifference(IntPtr a, int strideA, IntPtr b, int strideB, int x, int y, int width, int height){
    var rowA=new byte[3*width]; var rowB=new byte[rowA.Length]; int changed=0, total=0;
    for(int row=y;row<y+height;row+=2){
      Marshal.Copy(IntPtr.Add(a,row*strideA+3*x),rowA,0,rowA.Length);
      Marshal.Copy(IntPtr.Add(b,row*strideB+3*x),rowB,0,rowB.Length);
      for(int col=0;col<rowA.Length;col+=6){
        total++;
        if(Math.Abs(rowA[col]-rowB[col])>24 || Math.Abs(rowA[col+1]-rowB[col+1])>24 || Math.Abs(rowA[col+2]-rowB[col+2])>24) changed++;
      }
    }
    return 100.0*changed/total; }
  public static bool PopupShown(IntPtr fe, int minHeight, int maxHeight){
    Aware(); uint p; uint thread=GetWindowThreadProcessId(fe,out p); if(thread==0) return false;
    var c=new StringBuilder(256);
    for(IntPtr w=FindWindowExW(IntPtr.Zero,IntPtr.Zero,null,null); w!=IntPtr.Zero; w=FindWindowExW(IntPtr.Zero,w,null,null)){
      uint owner; if(GetWindowThreadProcessId(w,out owner)!=thread || !IsWindowVisible(w)) continue;
      if(GetClassName(w,c,c.Capacity)==0 || !c.ToString().Contains("PopupWindowSiteBridge") || !Uncloaked(w)) continue;
      R r; if(GetWindowRect(w,out r) && r.b-r.t>=minHeight && r.b-r.t<maxHeight) return true;
    }
    return false; }
  // Hidden popups parked beyond the monitors no longer cover the screen.
  public static System.Collections.Generic.List<RECT> HiddenPopups(IntPtr fe){
    Aware(); var found=new System.Collections.Generic.List<RECT>(); uint pid;
    uint thread=GetWindowThreadProcessId(fe,out pid); if(thread==0) return found;
    const string cls="Microsoft.UI.Content.PopupWindowSiteBridge";
    for(IntPtr w=FindWindowExW(IntPtr.Zero,IntPtr.Zero,cls,null); w!=IntPtr.Zero; w=FindWindowExW(IntPtr.Zero,w,cls,null)){
      uint owner; if(GetWindowThreadProcessId(w,out owner)!=thread || owner!=pid || IsWindowVisible(w)) continue;
      RECT r; if(GetWindowRect(w,out r) && r.R>r.L && r.B>r.T && MonitorFromRect(ref r,0)!=IntPtr.Zero) found.Add(r);
    }
    return found; }
  public static uint CoreWindowPid(string title, bool exact){
    Aware(); const string cls="Windows.UI.Core.CoreWindow"; var t=new StringBuilder(256);
    for(IntPtr w=FindWindowExW(IntPtr.Zero,IntPtr.Zero,cls,null); w!=IntPtr.Zero; w=FindWindowExW(IntPtr.Zero,w,cls,null)){
      if(GetWindowText(w,t,t.Capacity)==0 || !(exact ? t.ToString()==title : t.ToString().StartsWith(title,StringComparison.Ordinal))) continue;
      R r; if(!Uncloaked(w) || !GetWindowRect(w,out r) || r.b-r.t<=8) continue;
      uint p; GetWindowThreadProcessId(w,out p); if(p==0) continue;
      try { using(var proc=System.Diagnostics.Process.GetProcessById((int)p)){ if(proc.ProcessName=="ShellExperienceHost") return p; } }
      catch(ArgumentException){} catch(InvalidOperationException){}
    }
    return 0; }
  public static IntPtr RootAt(int x, int y){ Aware(); return GetAncestor(WindowFromPoint(new P{X=x,Y=y}),2); }
  public static bool PointerOn(int x, int y, IntPtr root){ P p;
    return GetCursorPos(out p) && Math.Abs(p.X-x)<=2 && Math.Abs(p.Y-y)<=2 && RootAt(p.X,p.Y)==root; }
  public static void Click(bool right){ mouse_event(right ? 0x0008u : 0x0002u,0,0,0,UIntPtr.Zero);
    mouse_event(right ? 0x0010u : 0x0004u,0,0,0,UIntPtr.Zero); }
  public static void MoveTo(int x, int y){ Aware(); int w=GetSystemMetrics(0), h=GetSystemMetrics(1); P from; GetCursorPos(out from);
    for(int i=1;i<=6;i++){ int px=from.X+(x-from.X)*i/6, py=from.Y+(y-from.Y)*i/6;
      mouse_event(0x8001,(int)((px*65535L+w/2)/(w-1)),(int)((py*65535L+h/2)/(h-1)),0,UIntPtr.Zero); System.Threading.Thread.Sleep(12); } }
  public static System.Collections.Generic.List<IntPtr> Cabinets(){ var l=new System.Collections.Generic.List<IntPtr>(); IntPtr h=IntPtr.Zero;
    while((h=FindWindowExW(IntPtr.Zero,h,"CabinetWClass",null))!=IntPtr.Zero) if(IsWindowVisible(h)) l.Add(h); return l; }
  // M6 S8: the cursor carried in small absolute steps (a move or size loop follows it).
  public static void Glide(int x, int y, int steps, int ms){ Aware(); int w=GetSystemMetrics(0), h=GetSystemMetrics(1); P from; GetCursorPos(out from);
    for(int i=1;i<=steps;i++){ int px=from.X+(x-from.X)*i/steps, py=from.Y+(y-from.Y)*i/steps;
      mouse_event(0x8001,(int)((px*65535L+w/2)/(w-1)),(int)((py*65535L+h/2)/(h-1)),0,UIntPtr.Zero); System.Threading.Thread.Sleep(ms); } }
  [StructLayout(LayoutKind.Sequential)] struct GTI { public int cbSize; public uint flags; public IntPtr active, focus, capture, menuOwner, moveSize, caret; public R rcCaret; }
  [DllImport("user32.dll")] static extern bool GetGUIThreadInfo(uint tid, ref GTI g);
  // GUI_INMOVESIZE on the window's thread: a move or size loop is running.
  public static bool InMoveSize(IntPtr h){ uint p; uint tid=GetWindowThreadProcessId(h,out p); var g=new GTI(); g.cbSize=Marshal.SizeOf(g);
    return tid!=0 && GetGUIThreadInfo(tid,ref g) && (g.flags&2)!=0; }
  // The visible frame (DWMWA_EXTENDED_FRAME_BOUNDS), without the invisible resize borders.
  [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int a, out RECT v, int s);
  // A window brought in front from a process in the background: SetForegroundWindow alone is refused by the
  // foreground lock, so the gate's thread shares input with the foreground window's thread for the call.
  [DllImport("user32.dll")] static extern bool AttachThreadInput(uint a, uint b, bool attach);
  [DllImport("user32.dll")] static extern bool BringWindowToTop(IntPtr h);
  [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
  public static bool ToFront(IntPtr h){ uint p; uint other=GetWindowThreadProcessId(GetForegroundWindow(),out p), me=GetCurrentThreadId();
    bool joined=other!=0 && other!=me && AttachThreadInput(me,other,true);
    try { BringWindowToTop(h); SetForegroundWindow(h); } finally { if(joined) AttachThreadInput(me,other,false); }
    return GetForegroundWindow()==h; }
  public static bool Frame(IntPtr h, out RECT r){ Aware(); return DwmGetWindowAttribute(h,9,out r,Marshal.SizeOf(typeof(RECT)))==0; }
  public static RECT WorkArea(IntPtr h){ var mi=new MI(); mi.cb=Marshal.SizeOf(mi); GetMonitorInfo(MonitorFromWindow(h,2),ref mi);
    return new RECT{L=mi.work.l,T=mi.work.t,R=mi.work.r,B=mi.work.b}; }
  // An event's state without changing it: -1 absent, 0 not set, 1 set. Only for manual-reset events:
  // waiting on an auto-reset event (the adapter's Refresh) would take its signal; use EventExists.
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode)] static extern IntPtr OpenEventW(uint a, bool i, string n);
  [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
  [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
  public static bool EventExists(string name){ var h=OpenEventW(0x00100000,false,name); if(h==IntPtr.Zero) return false; CloseHandle(h); return true; }
  public static int EventState(string name){ var h=OpenEventW(0x00100000,false,name); if(h==IntPtr.Zero) return -1;
    try { return WaitForSingleObject(h,0)==0 ? 1 : 0; } finally { CloseHandle(h); } }
}
// The default render endpoint's volume and mute, read only (for the OSD flow).
[Guid("5CDF2C82-841E-4546-9722-0CF74078229A"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IGateEndpointVolume { int f(); int g(); int h(); int i(); int SetMasterVolumeLevelScalar(float l, Guid c); int j(); int GetMasterVolumeLevelScalar(out float l); int a(); int b(); int c(); int d(); int e(); int GetMute(out bool m); }
[Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IGateDevice { int Activate(ref Guid id, int ctx, IntPtr p, [MarshalAs(UnmanagedType.IUnknown)] out object o); }
[Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IGateDeviceEnumerator { int f(); int GetDefaultAudioEndpoint(int flow, int role, out IGateDevice d); }
[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] class GateDeviceEnumerator {}
public static class GateVolume {
  // Volume in percent, or -1 when muted or unreadable.
  public static double Read(){
    try { var e=(IGateDeviceEnumerator)new GateDeviceEnumerator(); IGateDevice d; if(e.GetDefaultAudioEndpoint(0,1,out d)!=0) return -1;
      var iid=typeof(IGateEndpointVolume).GUID; object o; d.Activate(ref iid,23,IntPtr.Zero,out o); var v=(IGateEndpointVolume)o;
      bool m; v.GetMute(out m); if(m) return -1; float l; v.GetMasterVolumeLevelScalar(out l); return Math.Round(l*100,1); } catch { return -1; } }
}
'@
# Each flow: its CoreWindow title (the switcher has none), its keys, and its shell glass host target.
$spec=@{
  Start=@{title='Start';keys=@(0x5B);target='start';process='StartMenuExperienceHost'}
  Search=@{title='Search';keys=@(0x5B,0x53);target='search';process='SearchHost'}
  NotificationCenter=@{title='Notification Center';keys=@(0x5B,0x4E);target='notifications';process='ShellExperienceHost'}
  QuickSettings=@{title='Quick settings';keys=@(0x5B,0x41);target='quicksettings';process='ShellExperienceHost'}
  Switcher=@{title=$null;keys=$null;target=$null;process=$null}
  # M5 S6: Explorer's own surfaces (Explorer is sampled always); kind: Gate.Shown's.
  WinX=@{kind=0;keys=@(0x5B,0x58);target=$null;process=$null}
  Tooltips=@{kind=1;target=$null;process=$null}
  Osd=@{kind=2;target=$null;process=$null}
  SnapLayouts=@{kind=3;keys=@(0x5B,0x5A);target=$null;process=$null}
  SnapAssist=@{kind=4;keys=@(0x5B,0x25);target=$null;process=$null}
  # M5b S9: popup heights in physical pixels, shell titles and the desktop name in the OSD window.
  ContextMenu=@{minHeight=150;maxHeight=[int]::MaxValue;target=$null;process=$null}
  ToolbarMenu=@{minHeight=60;maxHeight=[int]::MaxValue;target=$null;process=$null}
  FeTooltips=@{minHeight=1;maxHeight=100;target=$null;process=$null}
  JumpList=@{title='Jump List';target='jumplists';process='ShellExperienceHost'}
  Banner=@{title='New notification';target='banners';process='ShellExperienceHost'}
  DesktopName=@{kind=2;keys=@(0x5B,0x11,0x27);target=$null;process=$null}
  # M6 S8: the gate's own File Explorer window, moved, resized, maximized and snapped.
  Window=@{target=$null;process=$null}
}
$explorerFlows=@('WinX','Tooltips','Osd','SnapLayouts','SnapAssist')+$s9Flows+'Window'
# The items hovered for tooltips: -TipPoints "x,y;x,y", or auto (the default): read through UI
# Automation from the taskbar at the start and every 5 minutes, as the tray's icons come and go (the
# fixed points of S4 fell between items after the tray changed: no tooltip there, natively too).
# Auto takes the Start button, the Store's pinned button and the tray's buttons, not Show desktop
# (its hover peeks), not Search or Task View (their hovers open flyouts), not running apps' buttons
# (their hovers open window previews). Centres in physical pixels.
$tips=@(); $tipTurn=0; $tipsAt=[datetime]::MinValue
function Tip-Targets {
  if($TipPoints -ne 'auto'){ return @($TipPoints -split ';' | ForEach-Object { $a=$_ -split ','; ,@([int]$a[0],[int]$a[1]) }) }
  Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,WindowsBase -ErrorAction SilentlyContinue
  [Gate]::Aware(); $out=@()
  try {
    $root=[Windows.Automation.AutomationElement]::FromHandle([Gate]::FindWindowW('Shell_TrayWnd',$null))
    foreach($e in $root.FindAll([Windows.Automation.TreeScope]::Descendants,(New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ControlTypeProperty,[Windows.Automation.ControlType]::Button)))){
      $c=$e.Current; if($c.IsOffscreen){ continue }; $r=$c.BoundingRectangle; if($r.Width -lt 10 -or $r.Height -lt 10){ continue }
      $ok=$c.AutomationId -eq 'StartButton' -or $c.AutomationId -match 'Microsoft\.WindowsStore' -or ($c.ClassName -like 'SystemTray.*' -and $c.ClassName -ne 'SystemTray.ShowDesktopButton')
      if($ok){ $out+=,@([int]($r.X+$r.Width/2),[int]($r.Y+$r.Height/2)) } }
  } catch { Note "tooltip targets not read: $_" }
  $out }
# The taskbar's buttons as UI Automation finds them (a DWM row each), or -1 when it cannot be read.
$taskbarSeen=$null
function Taskbar-Buttons {
  Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,WindowsBase -ErrorAction SilentlyContinue
  try { $bar=[Gate]::FindWindowW('Shell_TrayWnd',$null); if($bar -eq [IntPtr]::Zero){ return -1 }
        $root=[Windows.Automation.AutomationElement]::FromHandle($bar)
        $root.FindAll([Windows.Automation.TreeScope]::Descendants,(New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ControlTypeProperty,[Windows.Automation.ControlType]::Button))).Count }
  catch { -1 } }
# Read the current centre of one File Explorer command or the pinned Store button.
$feButtons=@('Sort','View','See more'); $menuTurn=0; $feTipTurn=0
function Button-Point([IntPtr]$window,[string]$name){
  Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,WindowsBase -ErrorAction SilentlyContinue
  [Gate]::Aware(); $found=$false; $store=$name -eq 'Microsoft Store'
  try {
    $root=[Windows.Automation.AutomationElement]::FromHandle($window)
    # See more is not an AppBarButton: found by its AutomationId.
    $condition=if($store){ New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ControlTypeProperty,[Windows.Automation.ControlType]::Button) }
      elseif($name -eq 'See more'){ New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::AutomationIdProperty,'MoreButton') }
      else { New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ClassNameProperty,'AppBarButton') }
    foreach($e in $root.FindAll([Windows.Automation.TreeScope]::Descendants,$condition)){
      $c=$e.Current
      if($store){ if($c.AutomationId -notmatch 'Microsoft\.WindowsStore'){ continue } }
      elseif($c.Name -ne $name -and !($name -eq 'See more' -and $c.AutomationId -eq 'MoreButton')){ continue }
      $found=$true; $r=$c.BoundingRectangle; if($c.IsOffscreen -or $r.IsEmpty -or $r.Width -le 0 -or $r.Height -le 0){ continue }
      return @{x=[int]($r.X+$r.Width/2);y=[int]($r.Y+$r.Height/2)} }
  } catch { return @{why="$name button not read: $_"} }
  @{why=$(if($found){"$name button offscreen"}else{"$name button not found"})} }
$feButtonCache=@{}; $feButtonFailures=@{}
function Note-FeButtons {
  [Gate]::Aware()
  try {
    $root=[Windows.Automation.AutomationElement]::FromHandle($fe)
    $scope=[Windows.Automation.TreeScope]::Descendants
    $buttons=New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ClassNameProperty,'AppBarButton')
    $more=New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::AutomationIdProperty,'MoreButton')
    $names=foreach($e in $root.FindAll($scope,$buttons)){ "'$($e.Current.Name)'" }
    $count=$root.FindAll($scope,$more).Count
    Note "File Explorer AppBarButton names: $($names -join ', '); MoreButton count: $count"
  } catch { Note "File Explorer button diagnostics not read: $_" } }
# A cached centre is valid only for this window at the same bounds.
function Fe-ButtonPoint([string]$name,[switch]$Prime){
  $point=Button-Point $fe $name
  $rect=New-Object Gate+RECT; $bounds=$null
  if([Gate]::GetWindowRect($fe,[ref]$rect)){ $bounds="$($rect.L),$($rect.T),$($rect.R),$($rect.B)" }
  if(!$point.why){
    if($bounds){ $feButtonCache[$name]=@{point=$point;bounds=$bounds} }
    if($Prime){ Note "${name}: point $($point.x),$($point.y)" }
    return $point }
  if($Prime -or !$feButtonFailures[$name]){ Note "${name}: $($point.why)"; Note-FeButtons; $feButtonFailures[$name]=$true }
  $cached=$feButtonCache[$name]
  if($bounds -and $cached -and $cached.bounds -eq $bounds){ Note "${name}: cached point used ($($point.why))"; return $cached.point }
  $point }
# The current desktop's number in the signed-in user's existing list of desktop IDs.
function Desktop-Number {
  $v=Get-ItemProperty -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\VirtualDesktops' -ErrorAction SilentlyContinue
  $ids=$v.VirtualDesktopIDs; if($v.CurrentVirtualDesktop.Length -ne 16 -or $ids.Length % 16){ return }
  $current=[guid]::new([byte[]]$v.CurrentVirtualDesktop)
  for($i=0;$i -lt $ids.Length;$i+=16){ if([guid]::new([byte[]]$ids[$i..($i+15)]) -eq $current){ return ([int]($i/16)+1) } } }
# Windows PowerShell has the WinRT projection and the Start shortcut for this toast identity.
$bannerRan=$false
function Gate-Toast([int]$index=0){
  $code=@'
$ErrorActionPreference='Stop'
[void][Windows.UI.Notifications.ToastNotificationManager,Windows.UI.Notifications,ContentType=WindowsRuntime]
$app='{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\WindowsPowerShell\v1.0\powershell.exe'
'@
  if($index -eq 0){ $code+="`n"+'[Windows.UI.Notifications.ToastNotificationManager]::History.Clear($app)' }
  elseif($AlarmBanners){
    # A silent alarm with a dismiss button: Do Not Disturb lets alarms through.
    $send=@'
[void][Windows.Data.Xml.Dom.XmlDocument,Windows.Data.Xml.Dom.XmlDocument,ContentType=WindowsRuntime]
$x=New-Object Windows.Data.Xml.Dom.XmlDocument
$x.LoadXml("<toast scenario='alarm'><visual><binding template='ToastGeneric'><text>Liquid Glass gate</text><text>A test notification; it is cleared in a moment.</text></binding></visual><audio silent='true'/><actions><action activationType='system' arguments='dismiss' content=''/></actions></toast>")
$n=New-Object Windows.UI.Notifications.ToastNotification $x; $n.Tag='lg-gate-{0}'
[Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier($app).Show($n)
'@
    $code+="`n"+($send -f $index) }
  else {
    $send=@'
$x=[Windows.UI.Notifications.ToastNotificationManager]::GetTemplateContent([Windows.UI.Notifications.ToastTemplateType]::ToastText02)
$t=$x.GetElementsByTagName('text'); [void]$t.Item(0).AppendChild($x.CreateTextNode('Liquid Glass gate')); [void]$t.Item(1).AppendChild($x.CreateTextNode('A test notification; it is cleared in a moment.'))
$n=New-Object Windows.UI.Notifications.ToastNotification $x; $n.Tag='lg-gate-{0}'
[Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier($app).Show($n)
'@
    $code+="`n"+($send -f $index) }
  & (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') -NoProfile -NonInteractive -Command $code | Out-Null
  if($LASTEXITCODE -ne 0){ throw "Windows PowerShell notification command exited with $LASTEXITCODE" } }
function Note([string]$text){ [IO.File]::AppendAllText($runLog,"$([DateTime]::Now.ToString('HH:mm:ss.fff')) $text$([Environment]::NewLine)") }
$flyoutLog=Join-Path $env:TEMP 'LiquidGlass-flyout.txt'
$flyoutStage=Join-Path $env:TEMP 'LiquidGlass-flyout-gate.tmp'; $flyoutIndex=0
$flyoutParts=[Collections.Generic.List[object]]::new(); $stageOffset=$null; $finalMoveFailed=$false
$flyoutOffset=[long](Get-Item -LiteralPath $flyoutLog -ErrorAction SilentlyContinue).Length
function Save-GlassLog {
  do { $name='flyout-{0:D2}.txt' -f (++$script:flyoutIndex); $dest=Join-Path $Out $name } while([IO.File]::Exists($dest))
  [IO.File]::Move($flyoutStage,$dest)
  if($null -ne $stageOffset){ $flyoutParts.Add(@{path=$dest;offset=$stageOffset}); $script:stageOffset=$null }
  Note "glass log moved to $name" }
function Rotate-GlassLog([switch]$Final){
  try {
    # Finish a move that could not be archived before trying to rename the active log again.
    if([IO.File]::Exists($flyoutStage)){ Save-GlassLog }
    $log=Get-Item -LiteralPath $flyoutLog -ErrorAction SilentlyContinue
    if(!$log -or (!$Final -and $log.Length -lt 900KB)){ return }
    for($retry=0;;$retry++){
      try { [IO.File]::Move($flyoutLog,$flyoutStage); $script:stageOffset=$flyoutOffset; $script:flyoutOffset=0; break }
      catch { if($retry -ge 5){ throw }; Start-Sleep -Milliseconds 100 } }
    Save-GlassLog
  } catch { if($Final){ $script:finalMoveFailed=$true }; Note "glass log move failed: $_" } }
# Count only this run's bytes in its archives, even when the first file already had log lines.
function Park-Counts {
  $counts=@{parked=0;park_failed=0;put_back=0}
  if($finalMoveFailed){
    if($null -ne $stageOffset -and [IO.File]::Exists($flyoutStage)){ $flyoutParts.Add(@{path=$flyoutStage;offset=$stageOffset}) }
    if([IO.File]::Exists($flyoutLog)){ $flyoutParts.Add(@{path=$flyoutLog;offset=$flyoutOffset}) } }
  foreach($part in $flyoutParts){
    $file=$null; $reader=$null
    try {
      $file=[IO.File]::Open($part.path,[IO.FileMode]::Open,[IO.FileAccess]::Read,([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
      $file.Position=$part.offset; $reader=[IO.StreamReader]::new($file)
      while($null -ne ($line=$reader.ReadLine())){
        switch -Regex ($line){
          '^\d{2}:\d{2}:\d{2}\.\d{3} wmenu a closed menu window .*: parked off the screen tid=' { ++$counts.parked }
          '^\d{2}:\d{2}:\d{2}\.\d{3} wmenu a closed menu window .*: parking failed tid=' { ++$counts.park_failed }
          '^\d{2}:\d{2}:\d{2}\.\d{3} wmenu a parked menu window was shown again off the screen: put back tid=' { ++$counts.put_back }
        } }
    } catch { Note "glass log park counts unavailable for $($part.path): $_" }
    finally { if($reader){ $reader.Dispose() } elseif($file){ $file.Dispose() } } }
  $counts }
function Blocked { $f=[Gate]::FullScreen(); if($f){ return "full-screen $f" }; $n=(Get-Process -Id ([Gate]::ForegroundPid()) -ErrorAction SilentlyContinue).Name; if($n -like 'GameViewer*'){ return 'GameViewer in front' }; $null }
function Key($k,$up){ [Gate]::keybd_event([byte]$k,0,$(if($up){2}else{0}),[UIntPtr]::Zero) }
function Combo([int[]]$keys){ foreach($k in $keys){ Key $k $false; Start-Sleep -Milliseconds 30 }; for($i=$keys.Count-1;$i -ge 0;--$i){ Key $keys[$i] $true } }
function Cloaked($t){ $h=[Gate]::FindWindowW('Windows.UI.Core.CoreWindow',$t); $c=-1; if($h -ne [IntPtr]::Zero){ [void][Gate]::DwmGetWindowAttribute($h,14,[ref]$c,4) }; $c }
function Is-Shown($flow){
  if($flow -eq 'Switcher'){ [Gate]::SwitcherShown() }
  elseif($flow -in 'ContextMenu','ToolbarMenu','FeTooltips'){ [Gate]::PopupShown($fe,$spec[$flow].minHeight,$spec[$flow].maxHeight) }
  elseif($flow -in 'JumpList','Banner'){ [Gate]::CoreWindowPid($spec[$flow].title,($flow -eq 'Banner')) -ne 0 }
  elseif($flow -eq 'Window'){ [Gate]::IsWindow($fe) -and ([Gate]::IsZoomed($fe) -or !(Same-Rect (Fe-Rect) $placed 2)) }
  elseif($explorerFlows -contains $flow){ [Gate]::Shown($spec[$flow].kind) }
  else { (Cloaked $spec[$flow].title) -eq 0 } }
# The gate's own File Explorer window, in front for its Snap, menu and tooltip flows.
$fe=[IntPtr]::Zero; $placed=$null
$feFlows=@('ContextMenu','ToolbarMenu','FeTooltips','SnapLayouts','SnapAssist','Window')
# Brought in front again when it is not (M6 S8: with the thread input shared, as the foreground lock refuses a
# background process; the window may have opened behind the foreground one).
function InFront { for($n=0;$n -lt 15 -and [Gate]::Foreground() -ne $fe;$n++){ if($n -eq 3 -or $n -eq 9){ [void][Gate]::ToFront($fe) }; Start-Sleep -Milliseconds 100 }; [Gate]::Foreground() -eq $fe }
function Fe-Rect {
  [Gate]::Aware(); $rect=New-Object Gate+RECT
  if([Gate]::GetWindowRect($fe,[ref]$rect)){ $rect } }
function Rect-Text($rect){
  if($rect){ "$($rect.L),$($rect.T) $($rect.R-$rect.L)x$($rect.B-$rect.T)" } else { 'unavailable' } }
function Same-Rect($a,$b,[int]$tolerance=0){
  $a -and $b -and [math]::Abs($a.L-$b.L) -le $tolerance -and [math]::Abs($a.T-$b.T) -le $tolerance -and
    [math]::Abs($a.R-$b.R) -le $tolerance -and [math]::Abs($a.B-$b.B) -le $tolerance }
function Restore-Fe {
  if(!$placed -or ![Gate]::IsWindow($fe)){ return }
  $was=Fe-Rect; $restore=[Gate]::IsIconic($fe) -or [Gate]::IsZoomed($fe)
  if(!$restore -and (Same-Rect $was $placed 2)){ return }
  if($restore){ [void][Gate]::ShowWindow($fe,9) } # SW_RESTORE
  if([Gate]::SetWindowPos($fe,[IntPtr]::Zero,$placed.L,$placed.T,$placed.R-$placed.L,$placed.B-$placed.T,0x14)){
    Note "our window put back: was $(Rect-Text $was)" }
  else { Note "our window could not be put back: was $(Rect-Text $was)" } }
# Keep captures in memory, in the same physical-pixel coordinates as the child rects.
$paintStyle=Join-Path $PSScriptRoot '../../liquid-glass-taskbar/runtime/style.ps1'; $paintChecks=0; $stale=0
function Paint-Ready([uint32]$inputStamp){
  [Gate]::LastInput() -eq $inputStamp -and [Gate]::Foreground() -eq $fe -and !(Blocked) }
function Capture-Rect($rect){
  $bitmap=[Drawing.Bitmap]::new(($rect.R-$rect.L),($rect.B-$rect.T),[Drawing.Imaging.PixelFormat]::Format24bppRgb)
  try {
    $graphics=[Drawing.Graphics]::FromImage($bitmap)
    try { $graphics.CopyFromScreen($rect.L,$rect.T,0,0,$bitmap.Size) } finally { $graphics.Dispose() }
    $bitmap
  } catch { $bitmap.Dispose(); throw } }
function Paint-Region($frame,$whole,[string]$class){
  $r=New-Object Gate+RECT
  if([Gate]::ChildRect($fe,$class,[ref]$r)){
    $region=[Drawing.Rectangle]::new(($r.L-$frame.L),($r.T-$frame.T),($r.R-$r.L),($r.B-$r.T))
    [Drawing.Rectangle]::Intersect($whole,$region) } }
function Paint-Percent($value){ if($null -eq $value){ 'n/a' } else { '{0:0.00}%' -f $value } }
function Paint-Check([uint32]$inputStamp){
  if(!(Paint-Ready $inputStamp)){ return }
  $n=++$script:paintChecks; $a=$null; $b=$null
  try {
    Add-Type -AssemblyName System.Drawing.Common
    try {
      & $paintStyle surfaces 'explorer_windows=off' | Out-Null
      Start-Sleep -Milliseconds 1200
      if(!(Paint-Ready $inputStamp)){ Note "paint check ${n}: skipped after input or focus changed"; return }
      $frame=Fe-Rect; if(!$frame -or $frame.R -le $frame.L -or $frame.B -le $frame.T){ throw 'window bounds not read' }
      $whole=[Drawing.Rectangle]::new(0,0,($frame.R-$frame.L),($frame.B-$frame.T))
      $regions=@{nav=(Paint-Region $frame $whole 'SysTreeView32');files=(Paint-Region $frame $whole 'SHELLDLL_DefView');window=$whole}
      $a=Capture-Rect $frame
      if(!(Paint-Ready $inputStamp) -or !(Same-Rect $frame (Fe-Rect))){ Note "paint check ${n}: skipped after input, focus or bounds changed"; return }
      # RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_FRAME
      if(![Gate]::RedrawWindow($fe,[IntPtr]::Zero,[IntPtr]::Zero,0x585)){ throw 'RedrawWindow failed' }
      Start-Sleep -Milliseconds 700
      if(!(Paint-Ready $inputStamp) -or !(Same-Rect $frame (Fe-Rect))){ Note "paint check ${n}: skipped after input, focus or bounds changed"; return }
      $b=Capture-Rect $frame
    } finally {
      try { & $paintStyle surfaces 'explorer_windows=on' | Out-Null }
      catch { $script:stop="paint check $n could not restore explorer_windows"; Note "$script:stop`: $_" } }
    if($script:stop){ return }
    $dataA=$null; $dataB=$null; $pct=@{}
    try {
      $mode=[Drawing.Imaging.ImageLockMode]::ReadOnly; $format=[Drawing.Imaging.PixelFormat]::Format24bppRgb
      $dataA=$a.LockBits($whole,$mode,$format); $dataB=$b.LockBits($whole,$mode,$format)
      foreach($key in $regions.Keys){
        $r=$regions[$key]; if(!$r -or $r.Width -le 0 -or $r.Height -le 0){ continue }
        $pct[$key]=[Gate]::PaintDifference($dataA.Scan0,$dataA.Stride,$dataB.Scan0,$dataB.Stride,$r.X,$r.Y,$r.Width,$r.Height) }
    } finally { if($dataB){ $b.UnlockBits($dataB) }; if($dataA){ $a.UnlockBits($dataA) } }
    $mark=''; if($pct.nav -gt 1 -or $pct.files -gt 1){ ++$script:stale; $mark=' STALE' }
    Note "paint check ${n}: nav $(Paint-Percent $pct.nav), files $(Paint-Percent $pct.files), window $(Paint-Percent $pct.window)$mark"
  } catch { Note "paint check ${n}: $_" }
  finally { if($b){ $b.Dispose() }; if($a){ $a.Dispose() } } }
# M6 S8: one move or size loop of the window menu (SC_MOVE 0xF010, SC_SIZE 0xF000) on our window: posted,
# the edge keys sent (size), then arrow keys, dx presses across and dy down (negative: left, up), and Enter to
# end it. The mouse does not carry a loop started from the window menu (the 2026-12-04 trial: no movement).
# Returns what went wrong, if anything.
function Size-Loop([int]$command,[int[]]$edges,[int]$dx,[int]$dy){
  $name=if($command -eq 0xF010){'move'}else{'size'}
  [void][Gate]::PostMessageW($fe,0x112,[IntPtr]$command,[IntPtr]::Zero)
  $w=[Diagnostics.Stopwatch]::StartNew(); while(![Gate]::InMoveSize($fe) -and $w.ElapsedMilliseconds -lt 1500){ Start-Sleep -Milliseconds 20 }
  if(![Gate]::InMoveSize($fe)){ return "$name loop not entered" }
  Start-Sleep -Milliseconds 150
  foreach($k in $edges){ Combo @($k); Start-Sleep -Milliseconds 150 }
  $kx=if($dx -lt 0){0x25}else{0x27}; $ky=if($dy -lt 0){0x26}else{0x28}
  for($i=0;$i -lt [math]::Abs($dx);$i++){ Combo @($kx); Start-Sleep -Milliseconds 40 }
  for($i=0;$i -lt [math]::Abs($dy);$i++){ Combo @($ky); Start-Sleep -Milliseconds 40 }
  Start-Sleep -Milliseconds 250; Combo @(0x0D)
  $w.Restart(); while([Gate]::InMoveSize($fe) -and $w.ElapsedMilliseconds -lt 1500){ Start-Sleep -Milliseconds 20 }
  if([Gate]::InMoveSize($fe)){ Combo @(0x1B); return "$name loop not ended by Enter" } }
function Frame-Of { $f=New-Object Gate+RECT; if([Gate]::Frame($fe,[ref]$f)){ $f } }
function Wait-Until([scriptblock]$test,[int]$limit){ $w=[Diagnostics.Stopwatch]::StartNew(); while(!(& $test) -and $w.ElapsedMilliseconds -lt $limit){ Start-Sleep -Milliseconds 20 }; [bool](& $test) }
function Wait-Shown($flow,[int]$limit){ $w=[Diagnostics.Stopwatch]::StartNew(); while(!(Is-Shown $flow) -and $w.ElapsedMilliseconds -lt $limit){ Start-Sleep -Milliseconds 5 }; @((Is-Shown $flow),$w.ElapsedMilliseconds) }
# One opening of an Explorer flow: shown, the memory sampled while it is up, closed (or left to hide
# itself). Returns shown, show_ms, why (a reason it was not opened or not closed by us), mem.
# DesktopName can also return a reason to stop the run after recording the cycle.
function Run-Explorer($flow,[int]$index){
  $r=@{shown=$false;showMs=0;why=$null;mem=$null}
  if($flow -in 'ContextMenu','ToolbarMenu','FeTooltips'){
    if($fe -eq [IntPtr]::Zero -or ![Gate]::IsWindow($fe)){ $r.why='no File Explorer window of our own'; return $r }
    if(!(InFront)){ $r.why='our File Explorer window not in front'; return $r } }
  switch($flow){
    'WinX' { Combo $spec.WinX.keys; $s=Wait-Shown $flow 3000; $r.shown=$s[0]; $r.showMs=$s[1]
      Start-Sleep -Milliseconds ([int]($HoldMs/2)); $r.mem=Sample; Start-Sleep -Milliseconds ([int]($HoldMs/2))
      $r.why=Blocked; if(!$r.why){ Combo @(0x1B) } }
    'Osd' { $v=[GateVolume]::Read(); if($v -lt 0){ $r.why='muted or no volume read: not sent'; return $r }
      # A step each way; down first near the top, so the volume ends where it was.
      $order=if($v -ge 97){ @(0xAE,0xAF) } else { @(0xAF,0xAE) }
      foreach($k in $order){ $scan=if($k -eq 0xAF){0x30}else{0x2E}; [Gate]::keybd_event([byte]$k,[byte]$scan,1,[UIntPtr]::Zero); Start-Sleep -Milliseconds 30; [Gate]::keybd_event([byte]$k,[byte]$scan,3,[UIntPtr]::Zero); Start-Sleep -Milliseconds 150 }
      $s=Wait-Shown $flow 3000; $r.shown=$s[0]; $r.showMs=$s[1]; Start-Sleep -Milliseconds 600; $r.mem=Sample
      $after=[GateVolume]::Read(); if($after -ge 0 -and [math]::Abs($after-$v) -gt 0.5){ Note "volume $v before the OSD cycle, $after after" } }
    'Tooltips' { if(!$script:tips.Count -or ((Get-Date)-$script:tipsAt).TotalMinutes -ge 5){ $script:tips=@(Tip-Targets); $script:tipsAt=Get-Date
        Note "tooltip targets: $(($script:tips | ForEach-Object { "$($_[0]),$($_[1])" }) -join ' ')" }
      if(!$script:tips.Count){ $r.why='no tooltip target found'; return $r }
      $p=New-Object Gate+P; [Gate]::Aware(); [void][Gate]::GetCursorPos([ref]$p); $t=$script:tips[$script:tipTurn % $script:tips.Count]; $script:tipTurn++
      [Gate]::MoveTo($t[0],$t[1]); $s=Wait-Shown $flow 2500; $r.shown=$s[0]; $r.showMs=$s[1]
      Start-Sleep -Milliseconds ([int]($TipHoldMs/2)); $r.mem=Sample; Start-Sleep -Milliseconds ([int]($TipHoldMs/2))
      [Gate]::MoveTo(1280,600); [void][Gate]::SetCursorPos($p.X,$p.Y) }
    { $_ -in 'SnapLayouts','SnapAssist' } {
      if($fe -eq [IntPtr]::Zero -or ![Gate]::IsWindow($fe)){ $r.why='no File Explorer window of our own'; return $r }
      if(!(InFront)){ $r.why='our File Explorer window not in front'; return $r }
      if($flow -eq 'SnapAssist'){
        $candidates=[Gate]::SnapCandidates($fe); if(!$candidates){ $r.why='no other window for Snap Assist'; return $r } }
      $r.paintQuiet=[Gate]::LastInput() -eq $ours
      Combo $spec[$flow].keys; $s=Wait-Shown $flow 3000; $r.shown=$s[0]; $r.showMs=$s[1]; $sent=[Gate]::LastInput()
      if($flow -eq 'SnapAssist' -and !$r.shown){ Note "SnapAssist $index not shown: $candidates other windows; our window $(Rect-Text (Fe-Rect))" }
      Start-Sleep -Milliseconds ([int]($HoldMs/2)); $r.mem=Sample; Start-Sleep -Milliseconds ([int]($HoldMs/2))
      $r.paintQuiet=$r.paintQuiet -and [Gate]::LastInput() -eq $sent
      $r.why=Blocked; if(!$r.why){ Combo @(0x1B) } }
    { $_ -in 'ContextMenu','ToolbarMenu','FeTooltips' } {
      $hover=$flow -eq 'FeTooltips'; $context=$flow -eq 'ContextMenu'
      [Gate]::Aware(); $rect=New-Object Gate+RECT
      if(![Gate]::GetWindowRect($fe,[ref]$rect)){ $r.why='our File Explorer window bounds not read'; return $r }
      $offX=[int](($rect.L+$rect.R)/2); $offY=[int](($rect.T+$rect.B)/2)+150
      if([Gate]::RootAt($offX,$offY) -ne $fe){ $r.why='file view point is outside our File Explorer window'; return $r }
      if($context){ $label='file view point'; $t=@{x=$offX;y=$offY} }
      else {
        $name=if($hover){ $feButtons[$script:feTipTurn % $feButtons.Count]; $script:feTipTurn++ }
          else { $feButtons[$script:menuTurn % $feButtons.Count]; $script:menuTurn++ }
        $label="$name button"; $t=Fe-ButtonPoint $name; if($t.why){ $r.why=$t.why; return $r } }
      if([Gate]::RootAt($t.x,$t.y) -ne $fe){ $r.why="$label is outside our File Explorer window"; return $r }
      $p=New-Object Gate+P; if(![Gate]::GetCursorPos([ref]$p)){ $r.why='cursor position not read'; return $r }
      $r.paintQuiet=[Gate]::LastInput() -eq $ours
      try {
        [Gate]::MoveTo($t.x,$t.y)
        if(![Gate]::PointerOn($t.x,$t.y,$fe)){ $r.why="cursor did not reach the $label"; return $r }
        if(!$hover){ [Gate]::Click($context) }
        $s=Wait-Shown $flow $(if($hover){2500}else{3000}); $r.shown=$s[0]; $r.showMs=$s[1]; $sent=[Gate]::LastInput()
        $hold=if($hover){$TipHoldMs}else{$HoldMs}
        Start-Sleep -Milliseconds ([int]($hold/2)); $r.mem=Sample; Start-Sleep -Milliseconds ([int]($hold/2))
        $r.paintQuiet=$r.paintQuiet -and [Gate]::LastInput() -eq $sent
        if(!$hover){ $r.why=Blocked; if(!$r.why){ Combo @(0x1B); $r.escAt=$runClock.ElapsedMilliseconds } }
        if(!$r.why -and (!$hover -or !(Blocked))){
          [Gate]::MoveTo($offX,$offY); $sent=[Gate]::LastInput(); Start-Sleep -Milliseconds 400
          $r.paintQuiet=$r.paintQuiet -and [Gate]::LastInput() -eq $sent }
      } finally { [void][Gate]::SetCursorPos($p.X,$p.Y) } }
    'Window' {
      if($fe -eq [IntPtr]::Zero -or ![Gate]::IsWindow($fe)){ $r.why='no File Explorer window of our own'; return $r }
      if(!(InFront)){ $r.why='our File Explorer window not in front'; return $r }
      $f0=Frame-Of; if(!$f0){ $r.why='our File Explorer window frame not read'; return $r }
      $p=New-Object Gate+P; if(![Gate]::GetCursorPos([ref]$p)){ $r.why='cursor position not read'; return $r }
      $bad=[Collections.Generic.List[string]]::new(); $w=[Diagnostics.Stopwatch]::StartNew()
      # Arrow presses: 15 across (right on odd cycles, left on even ones) and 10 down; each moves at least 2 px.
      $dx=if($index % 2){ 15 }else{ -15 }; $dy=10
      try {
        # Move: the window menu's Move loop, by arrow keys.
        $e=Size-Loop 0xF010 @() $dx $dy; if($e){ $bad.Add($e) }
        $f1=Frame-Of
        if(!$f1 -or ($f1.L-$f0.L)*[math]::Sign($dx) -lt 2*[math]::Abs($dx) -or ($f1.T-$f0.T) -lt 2*$dy -or
           [math]::Abs(($f1.R-$f1.L)-($f0.R-$f0.L)) -gt 2 -or [math]::Abs(($f1.B-$f1.T)-($f0.B-$f0.T)) -gt 2){ $bad.Add("move: $(Rect-Text $f0) to $(Rect-Text $f1)") }
        elseif($index -le 2){ Note "Window $index moved by $($f1.L-$f0.L),$($f1.T-$f0.T) for $dx,$dy presses" }
        # Size: the Size loop from the bottom-right corner (Right, then Down), 15 presses left and 10 up.
        if(!$bad.Count){
          $e=Size-Loop 0xF000 @(0x27,0x28) -15 -10; if($e){ $bad.Add($e) }
          $f2=Frame-Of
          if(!$f2 -or [math]::Abs($f2.L-$f1.L) -gt 2 -or [math]::Abs($f2.T-$f1.T) -gt 2 -or
             ($f1.R-$f1.L)-($f2.R-$f2.L) -lt 20 -or ($f1.B-$f1.T)-($f2.B-$f2.T) -lt 14){ $bad.Add("size: $(Rect-Text $f1) to $(Rect-Text $f2)") }
          elseif($index -le 2){ Note "Window $index resized by $(($f2.R-$f2.L)-($f1.R-$f1.L)),$(($f2.B-$f2.T)-($f1.B-$f1.T))" } }
        # Maximize (Win+Up), held, then restored (Win+Down).
        if(!$bad.Count -and !(InFront)){ $bad.Add('not in front before maximize') }
        if(!$bad.Count){
          Combo @(0x5B,0x26); if(!(Wait-Until { [Gate]::IsZoomed($fe) } 2000)){ $bad.Add('not maximized by Win+Up') }
          Start-Sleep -Milliseconds ([int]($HoldMs/2)); $r.mem=Sample
          if([Gate]::IsZoomed($fe)){ Combo @(0x5B,0x28); if(!(Wait-Until { ![Gate]::IsZoomed($fe) } 2000)){ $bad.Add('not restored by Win+Down') } } }
        # Snap to the right half (Win+Right); Snap Assist, when it offers the other half, closed with Esc.
        if(!$bad.Count -and !(InFront)){ $bad.Add('not in front before snap') }
        if(!$bad.Count){
          $work=[Gate]::WorkArea($fe); $mid=[int](($work.L+$work.R)/2)
          Combo @(0x5B,0x27)
          $snapped=Wait-Until { $s=Frame-Of; $s -and [math]::Abs($s.R-$work.R) -le 4 -and [math]::Abs($s.L-$mid) -le 24 -and [math]::Abs($s.T-$work.T) -le 4 -and [math]::Abs($s.B-$work.B) -le 4 } 2500
          if(!$snapped){ $bad.Add("not snapped right: $(Rect-Text (Frame-Of)) in $(Rect-Text $work)") }
          Start-Sleep -Milliseconds ([int]($HoldMs/2))
          if([Gate]::Shown(4)){ Combo @(0x1B); Start-Sleep -Milliseconds 300 } }
      } finally { [void][Gate]::SetCursorPos($p.X,$p.Y) }
      $r.shown=$bad.Count -eq 0; $r.showMs=$w.ElapsedMilliseconds
      if($bad.Count){ Note "Window $index`: $($bad -join '; ')" }
      if(!$r.mem){ $r.mem=Sample }
      $r.paintQuiet=$r.shown; $r.why=Blocked
      Restore-Fe }
    'JumpList' {
      if(Get-Process -Name 'WinStore.App' -ErrorAction SilentlyContinue){ $r.why='Microsoft Store is running'; return $r }
      $bar=[Gate]::FindWindowW('Shell_TrayWnd',$null); if($bar -eq [IntPtr]::Zero){ $r.why='taskbar not found'; return $r }
      $t=Button-Point $bar 'Microsoft Store'; if($t.why){ $r.why=$t.why; return $r }
      if([Gate]::RootAt($t.x,$t.y) -ne $bar){ $r.why='Store button point is outside the taskbar'; return $r }
      $p=New-Object Gate+P; if(![Gate]::GetCursorPos([ref]$p)){ $r.why='cursor position not read'; return $r }
      try {
        [Gate]::MoveTo($t.x,$t.y)
        if(![Gate]::PointerOn($t.x,$t.y,$bar)){ $r.why='cursor did not reach the Store button'; return $r }
        [Gate]::Click($true)
        $s=Wait-Shown $flow 3000; $r.shown=$s[0]; $r.showMs=$s[1]
        Start-Sleep -Milliseconds ([int]($HoldMs/2)); $r.mem=Sample; Start-Sleep -Milliseconds ([int]($HoldMs/2))
        $jumpPid=[Gate]::CoreWindowPid($spec.JumpList.title,$false)
        $r.why=Blocked; if(!$r.why -and (!$jumpPid -or [Gate]::ForegroundPid() -ne $jumpPid)){ $r.why='the jump list process is not in front' }
        if(!$r.why){ Combo @(0x1B) } else { Note "JumpList $index Esc held back: $($r.why)" }
      } finally { [void][Gate]::SetCursorPos($p.X,$p.Y) } }
    'Banner' {
      $script:bannerRan=$true
      try {
        Gate-Toast $index; $s=Wait-Shown $flow 6000; $r.shown=$s[0]; $r.showMs=$s[1]
        Start-Sleep -Milliseconds 1000; $r.mem=Sample; Start-Sleep -Milliseconds 1000
      } finally { Gate-Toast } }
    'DesktopName' {
      $d=Desktop-Number; if($d -ne 1){ $r.why="desktop 1 required (current: $($d ?? 'unavailable'))"; return $r }
      Combo $spec.DesktopName.keys; $w=[Diagnostics.Stopwatch]::StartNew(); $sent=[Gate]::LastInput()
      $s=Wait-Shown $flow 3000; $r.shown=$s[0]; $r.showMs=$s[1]; $r.mem=Sample
      $wait=3500-$w.ElapsedMilliseconds; if($wait -gt 0){ Start-Sleep -Milliseconds $wait }
      # Check the desktop again after any wait, before sending the return keys.
      while($true){
        $d=Desktop-Number; if($d -ne 2){ $r.stop="desktop $($d ?? 'unavailable') after switching right, expected 2"; return $r }
        if(!(Blocked) -and ([Gate]::LastInput() -eq $sent -or [Gate]::IdleMs() -ge 60000)){ break }
        if(Time-Limit){ Note 'still on desktop 2 at the time limit; return keys held back'; return $r }
        Start-Sleep -Seconds 5; Dwm-Tick }
      Combo @(0x5B,0x11,0x25); Start-Sleep -Milliseconds 3500
      $d=Desktop-Number; if($d -ne 1){ $r.stop="desktop $($d ?? 'unavailable') after switching left, expected 1" } }
  }
  $r }
$processes=@(@($Flows | ForEach-Object { $spec[$_].process } | Where-Object { $_ } | Select-Object -Unique)+'explorer'+'dwm')
# The Switcher goes once around the input methods (the Space presses per cycle).
$inputMethods=0
if($Flows -contains 'Switcher'){
  $inputMethods=@((Get-WinUserLanguageList) | ForEach-Object { $_.InputMethodTips }).Count
  if($inputMethods -lt 2){ throw "the Switcher flow needs two input methods or more ($inputMethods found)" } }
# M6 S8: DWM and the adapter, a row every -DwmEverySec in dwm.csv (see the header).
$dwmCsv=Join-Path $Out 'dwm.csv'; $dwmLast=$null; $dwmGpu=@{}; $dwmGpuAt=[datetime]::MinValue; $dwmCpu=$null
$dwmRestarts=0; $adapterOut=0; $blindSeen=0; $gaps=0; $adapterWasOut=$false; $wasBlind=$false
$glassFaults=0; $faultedKnown=$null # the families faulted when first read, then every one seen since
$shellPid=$null; $explorerRestarts=0
# The taskbar's Explorer: another one during the run is a failure (none while the taskbar is gone).
function Shell-Check {
  $p=[Gate]::TaskbarPid(); if(!$p){ return }
  if($null -eq $script:shellPid){ $script:shellPid=$p; return }
  if($p -ne $script:shellPid){ ++$script:explorerRestarts; ++$script:failures; Note "the taskbar's Explorer changed: $($script:shellPid) -> $p"; $script:shellPid=$p } }
# The families stopped at their fault limits: the names, none, or $null when the session cannot be asked.
function Faulted-Families {
  try { $text=(& $paintStyle surfaces 2>&1 | ForEach-Object { "$_" }) -join ' '
        if($text -match 'faulted=(\S+)'){ if($Matches[1] -eq 'none'){ ,@() }else{ ,@($Matches[1] -split ',') } }else{ $null } }
  catch { $null } }
$session=(Get-Process -Id $PID).SessionId
function Dwm-Process { Get-Process dwm -ErrorAction SilentlyContinue | Where-Object { $_.SessionId -eq $session } | Select-Object -First 1 }
# GPU time per engine of DWM's process; instances listed again for a new DWM and every 30 minutes.
function Dwm-GpuCounters([int]$id){
  $old=$script:dwmGpu; $script:dwmGpu=@{}
  try {
    foreach($n in (New-Object Diagnostics.PerformanceCounterCategory('GPU Engine')).GetInstanceNames()){
      if($n -notlike "pid_${id}_*"){ continue }
      $script:dwmGpu[$n]=if($old.ContainsKey($n)){ $old[$n] }else{ @{c=(New-Object Diagnostics.PerformanceCounter('GPU Engine','Running Time',$n,$true));last=$null} } }
  } catch { Note "DWM GPU counters not listed: $_" }
  foreach($k in $old.Keys){ if(!$script:dwmGpu.ContainsKey($k)){ try { $old[$k].c.Dispose() } catch {} } }
  $script:dwmGpuAt=Get-Date }
# 100 ns units read since the last call, summed over the counters (a counter that went back is skipped).
function Counter-Delta($entry){
  try { $raw=$entry.c.RawValue } catch { return 0 }
  $d=if($null -ne $entry.last -and $raw -ge $entry.last){ $raw-$entry.last }else{ 0 }; $entry.last=$raw; $d }
function Dwm-Tick([switch]$Force){
  Shell-Check
  $now=Get-Date
  if(!$Force -and $script:dwmLast -and ($now-$script:dwmLast.at).TotalSeconds -lt $DwmEverySec){ return }
  $gap=0; $seconds=0
  if($script:dwmLast){ $seconds=($now-$script:dwmLast.at).TotalSeconds; if($seconds -gt $DwmEverySec+45){ $gap=[int]$seconds } }
  $d=Dwm-Process; $id=if($d){ $d.Id }else{ $null }
  if($script:dwmLast -and $script:dwmLast.id -and $id -ne $script:dwmLast.id){
    ++$script:dwmRestarts; ++$script:failures; Note "DWM process changed: $($script:dwmLast.id) -> $($id ?? 'none')" }
  if($id -and ($id -ne $script:dwmLast.id -or ($now-$script:dwmGpuAt).TotalMinutes -ge 30)){ Dwm-GpuCounters $id }
  if(!$script:dwmCpu){ try { $script:dwmCpu=@{c=(New-Object Diagnostics.PerformanceCounter('Process','% Processor Time','dwm',$true));last=$null} } catch { Note "DWM CPU counter not opened: $_" } }
  $gpu=0; foreach($e in $script:dwmGpu.Values){ $gpu+=Counter-Delta $e }
  $cpu=if($script:dwmCpu){ Counter-Delta $script:dwmCpu }else{ 0 }
  $adapter=[Gate]::EventExists('Local\LiquidGlassDwm.Refresh'); $blind=[Gate]::EventState('Local\LiquidGlassDwm.Blind')
  if($gap){ ++$script:gaps; Note "a gap of $gap s since the last DWM row (asleep, or the gate held up); the rows after it show what came back" }
  if(!$Native){
    if(!$adapter -and !$script:adapterWasOut){ ++$script:adapterOut; ++$script:failures; Note 'the DWM adapter is out (no Refresh event)' }
    if($adapter -and $script:adapterWasOut){ Note 'the DWM adapter is in again' }
    if($blind -eq 1 -and !$script:wasBlind){ ++$script:blindSeen; ++$script:failures; Note "the DWM adapter's Blind event is set" }
    if($blind -ne 1 -and $script:wasBlind){ Note "the DWM adapter's Blind event is clear again" } }
  $script:adapterWasOut=!$adapter; $script:wasBlind=$blind -eq 1
  $faulted=if($Native){ $null }else{ Faulted-Families }
  if($null -ne $faulted){
    if($null -eq $script:faultedKnown){
      $script:faultedKnown=@{}; foreach($f in $faulted){ $script:faultedKnown[$f]=1 }
      if($faulted.Count){ Note "glass families already at their fault limits: $($faulted -join ', ')" } }
    else { foreach($f in $faulted){ if(!$script:faultedKnown.ContainsKey($f)){
      $script:faultedKnown[$f]=1; ++$script:glassFaults; ++$script:failures; Note "the $f glass stopped at its fault limit" } } } }
  # The taskbar as window enumeration and UI Automation see it (S8's 07:44: it left both), noted when that changes.
  $listed=try{ [Gate]::TaskbarListed() }catch{ -2 }; $buttons=Taskbar-Buttons
  $seen="$listed/$([int]($buttons -gt 0))"
  if($null -ne $script:taskbarSeen -and $seen -ne $script:taskbarSeen){ Note "the taskbar as enumeration/UI Automation see it: $($script:taskbarSeen) -> $seen (listed $listed, $buttons buttons)" }
  $script:taskbarSeen=$seen
  $helper=Get-Process lg_backdrop_helper -ErrorAction SilentlyContinue | Where-Object { $_.SessionId -eq $session } | Select-Object -First 1
  $sessionHost=Get-Process session_host -ErrorAction SilentlyContinue | Where-Object { $_.SessionId -eq $session } | Select-Object -First 1
  $per=if($script:dwmLast -and $seconds -gt 0 -and !$gap){ $seconds }else{ $null }
  $row=[ordered]@{time=$now.ToString('yyyy-MM-dd HH:mm:ss');gap_s=$gap;dwm_pid=$id
    dwm_ws_mb=[math]::Round($d.WorkingSet64/1MB,1);dwm_private_mb=[math]::Round($d.PrivateMemorySize64/1MB,1);dwm_handles=$d.HandleCount
    dwm_gpu_ms_per_s=$(if($per){ [math]::Round($gpu/10000/$per,2) }else{ '' });dwm_cpu_ms_per_s=$(if($per){ [math]::Round($cpu/10000/$per,2) }else{ '' })
    helper_pid=$helper.Id;helper_private_mb=[math]::Round($helper.PrivateMemorySize64/1MB,1);adapter=[int]$adapter;blind=$blind
    session_host_pid=$sessionHost.Id;hosts=@(Get-Process shell_glass_host -ErrorAction SilentlyContinue).Count
    explorer_pid=(Get-Process explorer -ErrorAction SilentlyContinue | Where-Object { $_.SessionId -eq $session } | Sort-Object HandleCount | Select-Object -Last 1).Id
    faulted=$(if($null -eq $faulted){ '' }elseif($faulted.Count){ $faulted -join '+' }else{ 'none' })
    taskbar_listed=$listed;taskbar_buttons=$buttons}
  if(![IO.File]::Exists($dwmCsv)){ [IO.File]::WriteAllText($dwmCsv,(($row.Keys) -join ',')+[Environment]::NewLine) }
  # A foreach statement, not the pipeline: the pipeline drops empty values and shifts the columns.
  [IO.File]::AppendAllText($dwmCsv,(@(foreach($v in $row.Values){ "$v" }) -join ',')+[Environment]::NewLine)
  $script:dwmLast=@{at=$now;id=$id} }
# Modern Standby entries (Kernel-Power 506) in the System log since the gate began.
function Standby-Count {
  try { @(Get-WinEvent -FilterHashtable @{LogName='System';ProviderName='Microsoft-Windows-Kernel-Power';Id=506;StartTime=$begin} -ErrorAction Stop).Count }
  catch { if("$_" -match 'No events were found'){ 0 }else{ 'n/a' } } }
$targets=@($Flows | ForEach-Object { $spec[$_].target } | Where-Object { $_ })
function Sample { $row=[ordered]@{}
  foreach($n in $processes){
    $x=Get-Process $n -ErrorAction SilentlyContinue | Sort-Object StartTime | Select-Object -Last 1
    $row["$($n.ToLower())_pid"]=$x.Id; $row["$($n.ToLower())_ws_mb"]=[math]::Round($x.WorkingSet64/1MB,1); $row["$($n.ToLower())_private_mb"]=[math]::Round($x.PrivateMemorySize64/1MB,1); $row["$($n.ToLower())_handles"]=$x.HandleCount }
  foreach($t in $targets){
    $c=Get-CimInstance Win32_Process -Filter "Name='shell_glass_host.exe'" | Where-Object { $_.CommandLine -match "--target $t" } | Select-Object -First 1
    $x=if($c){Get-Process -Id $c.ProcessId -ErrorAction SilentlyContinue}
    $row["host_${t}_pid"]=$x.Id; $row["host_${t}_ws_mb"]=[math]::Round($x.WorkingSet64/1MB,1); $row["host_${t}_private_mb"]=[math]::Round($x.PrivateMemorySize64/1MB,1) }
  $row }
$interval=[math]::Max(10,[int]($Minutes*60/($Flows.Count*$Cycles)))
$done=@{}; $skipStreak=@{}; $gaveUp=@{}; foreach($f in $Flows){ $done[$f]=0; $skipStreak[$f]=0 }
$skips=0; $foreign=0; $failures=0; $begin=Get-Date; $next=$begin; $turn=0; $ours=[Gate]::LastInput(); $stop=$null
$leftTotal=0; $nativeSupervisorNoted=$false
$runClock=[Diagnostics.Stopwatch]::StartNew(); $timeLimit=[TimeSpan]::FromMinutes($Minutes*1.5+10)
Note "gate start: flows $($Flows -join ', '); $Cycles cycles each over $Minutes min, one every $interval s, hold $HoldMs ms (switcher $SwitcherHoldMs ms)$(if($inputMethods){", $inputMethods input methods"})"
Dwm-Tick -Force
function Remaining { @($Flows | Where-Object { $done[$_] -lt $Cycles -and !$gaveUp[$_] }) }
function Skip-Flow($flow,$why){
  ++$script:skips; Note "skipped $flow ($why)"
  if(++$skipStreak[$flow] -eq 12){
    $gaveUp[$flow]=$true; ++$script:failures
    Note "gave up $flow after 12 skips in a row: $why" } }
function Time-Limit {
  if($runClock.Elapsed -lt $timeLimit){ return $false }
  if(!$script:stop){ $script:stop="time limit: $((Remaining) -join ', ') left"; Note "$script:stop`: stopping" }
  $true }
# Our File Explorer window (C:\Windows\Web, through Shell.Application, as a user would open one), when
# no one else has used the PC for 60 s; opened again if it was closed.
function Open-Fe {
  while([Gate]::LastInput() -ne $script:ours -and [Gate]::IdleMs() -lt 60000 -and !(Time-Limit)){ Start-Sleep -Seconds 5; Dwm-Tick }
  if(Time-Limit){ return }
  $base=@{}; foreach($w in [Gate]::Cabinets()){ $base[[long]$w]=1 }
  (New-Object -ComObject Shell.Application).Open('C:\Windows\Web'); $script:fe=[IntPtr]::Zero
  for($n=0;$n -lt 40 -and $script:fe -eq [IntPtr]::Zero;$n++){ Start-Sleep -Milliseconds 100; foreach($w in [Gate]::Cabinets()){ if(!$base.ContainsKey([long]$w)){ $script:fe=$w } } }
  if($script:fe -eq [IntPtr]::Zero){ Note 'no File Explorer window of our own appeared'; return }
  Start-Sleep -Milliseconds 1200; $script:placed=Fe-Rect
  Note "File Explorer window of our own: $(Rect-Text $script:placed)"; $script:ours=[Gate]::LastInput()
  $feButtonCache.Clear(); foreach($name in $feButtons){ if(Time-Limit){ return }; $null=Fe-ButtonPoint $name -Prime } }
$needFe=$KeepFeOpen -or @($Flows | Where-Object { $_ -in $feFlows }).Count -gt 0
try {
Rotate-GlassLog
if($needFe){ Open-Fe }
while((Remaining).Count -gt 0 -or $runClock.Elapsed.TotalMinutes -lt $Minutes){
  Dwm-Tick
  if(Time-Limit){ break }
  if($needFe -and ($script:fe -eq [IntPtr]::Zero -or ![Gate]::IsWindow($script:fe))){ Note 'our File Explorer window is gone: opened again'; Open-Fe }
  if(Time-Limit){ break }
  if((Remaining).Count -eq 0){ Start-Sleep -Seconds 5; continue } # cycles done, the clock still runs
  $wait=[math]::Min(($next-(Get-Date)).TotalMilliseconds,($timeLimit-$runClock.Elapsed).TotalMilliseconds)
  if($wait -gt 0){ Start-Sleep -Milliseconds ([int]$wait) }
  Rotate-GlassLog
  if(Time-Limit){ break }
  $next=$next.AddSeconds($interval)
  # Someone else's input since our last key: pause until 60 s without any.
  if([Gate]::LastInput() -ne $ours){
    ++$foreign; Note "foreign input; paused"
    do { Start-Sleep -Seconds 5; Dwm-Tick } while([Gate]::IdleMs() -lt 60000 -and !(Time-Limit))
    if(Time-Limit){ break }
    Note "resumed after 60 s idle"; $ours=[Gate]::LastInput(); $next=(Get-Date).AddSeconds(2); continue
  }
  # The supervisor runs with an encoded command line: find it through its state file.
  if($targets.Count -or $Native){
    $sv=$null; try { $sv=Get-Content -Raw (Join-Path $env:LOCALAPPDATA 'LiquidGlass\always-on\shell-glass\state.json') | ConvertFrom-Json } catch {}
    $svp=if($sv){ Get-Process -Id $sv.supervisor_pid -ErrorAction SilentlyContinue }
    $same=try{ $svp -and $svp.StartTime -and $svp.StartTime.ToUniversalTime() -eq ([datetime]$sv.supervisor_start).ToUniversalTime() }catch{ $false } # a reused ID may hide its start time
    if(!$same){
      if(!$Native){ $stop='shell glass supervisor not running'; Note "$stop`: stopping"; break }
      if(!$nativeSupervisorNoted){ Note 'shell glass supervisor not running (native baseline)'; $nativeSupervisorNoted=$true } }
  }
  # Flows in turn, each kept to its share.
  $left=Remaining; $flow=$Flows[$turn % $Flows.Count]
  while($left -notcontains $flow){ ++$turn; $flow=$Flows[$turn % $Flows.Count] }
  $why=Blocked; if($why){ ++$skips; Note "skipped $flow ($why)"; continue }
  ++$turn; $index=$done[$flow]+1; $layout=$null; $hideLimit=3000
  $explorer=$explorerFlows -contains $flow
  $usesFe=$flow -in $feFlows; if($usesFe){ Restore-Fe }
  if($explorer){
    if(Is-Shown $flow){ Note "$flow already shown; waiting"; $w=[Diagnostics.Stopwatch]::StartNew(); while((Is-Shown $flow) -and $w.ElapsedMilliseconds -lt 5000){ Start-Sleep -Milliseconds 50 }
      if(Time-Limit){ break }
      if((Is-Shown $flow) -and $flow -in 'WinX','SnapLayouts','SnapAssist'){ Combo @(0x1B); Start-Sleep -Milliseconds 800 }
      if($flow -in $s9Flows -and (Is-Shown $flow)){ Skip-Flow $flow 'already shown'; continue } }
    $res=Run-Explorer $flow $index
    if(!$res.mem){ Skip-Flow $flow $res.why; $ours=[Gate]::LastInput(); continue }
    $shown=$res.shown; $showMs=$res.showMs; $mem=$res.mem; $why=$res.why
    if($flow -in 'Osd','DesktopName'){ $hideLimit=8000 } # they hide themselves
  }
  elseif($flow -ne 'Switcher' -and (Is-Shown $flow)){ Note "$flow already shown; Esc first"; Combo @(0x1B); Start-Sleep -Milliseconds 800 }
  if($explorer){}
  elseif($flow -eq 'Switcher'){
    $layout=[Gate]::Layout()
    try {
      Key 0x5B $false; Start-Sleep -Milliseconds 40; Key 0x20 $false; Start-Sleep -Milliseconds 30; Key 0x20 $true
      $w=[Diagnostics.Stopwatch]::StartNew(); while(!(Is-Shown $flow) -and $w.ElapsedMilliseconds -lt 1500){ Start-Sleep -Milliseconds 5 }; $shown=Is-Shown $flow; $showMs=$w.ElapsedMilliseconds
      Start-Sleep -Milliseconds ([int]($SwitcherHoldMs/2)); $mem=Sample; Start-Sleep -Milliseconds ([int]($SwitcherHoldMs/2))
      # Space once per input method in all, so the switcher goes around to where it began.
      for($i=1;$i -lt $inputMethods;$i++){ Key 0x20 $false; Start-Sleep -Milliseconds 30; Key 0x20 $true; Start-Sleep -Milliseconds 150 }
      Start-Sleep -Milliseconds 150
    } finally { Key 0x5B $true }
    $why=$null
  } else {
    Combo $spec[$flow].keys
    $w=[Diagnostics.Stopwatch]::StartNew(); while(!(Is-Shown $flow) -and $w.ElapsedMilliseconds -lt 3000){ Start-Sleep -Milliseconds 10 }; $shown=Is-Shown $flow; $showMs=$w.ElapsedMilliseconds
    Start-Sleep -Milliseconds ([int]($HoldMs/2)); $mem=Sample; Start-Sleep -Milliseconds ([int]($HoldMs/2))
    $why=Blocked; if(!$why){ Combo @(0x1B) }
  }
  $afterInput=[Gate]::LastInput()
  $w=[Diagnostics.Stopwatch]::StartNew(); while(!$stop -and (Is-Shown $flow) -and $w.ElapsedMilliseconds -lt $hideLimit){ Start-Sleep -Milliseconds 10 }; $hidden=!(Is-Shown $flow); $hideMs=$w.ElapsedMilliseconds
  $leftCount=0
  if($flow -in 'ContextMenu','ToolbarMenu' -and $null -ne $res.escAt){
    # Let the runtime park hidden menus while keeping this wait out of hide_ms.
    $wait=1500-($runClock.ElapsedMilliseconds-$res.escAt); if($wait -gt 0){ Start-Sleep -Milliseconds $wait }
    foreach($rect in [Gate]::HiddenPopups($fe)){ ++$leftCount; Note "$flow $index hidden popup left on screen: $(Rect-Text $rect)" }
    $leftTotal+=$leftCount }
  if($flow -eq 'SnapAssist'){ Start-Sleep -Milliseconds 300; Restore-Fe }
  $ours=if($usesFe){ $afterInput }else{ [Gate]::LastInput() }
  if(!$shown -or !$hidden -or $leftCount){ ++$failures; Note "$flow $index shown=$shown hidden=$hidden left=$leftCount$(if($why){" (Esc held back: $why)"})" }
  $done[$flow]=$index; $skipStreak[$flow]=0
  $row=[ordered]@{time=(Get-Date).ToString('HH:mm:ss');surface=$flow;index=$index;shown=[int]$shown;show_ms=$showMs;hidden=[int]$hidden;hide_ms=$hideMs;left=$leftCount}
  foreach($k in $mem.Keys){ $row[$k]=$mem[$k] }
  $line=($row.Values | ForEach-Object { "$_" }) -join ','
  if(!(Test-Path $csv)){ [IO.File]::WriteAllText($csv,(($row.Keys) -join ',')+[Environment]::NewLine) }
  [IO.File]::AppendAllText($csv,$line+[Environment]::NewLine)
  Shell-Check
  if($index % 10 -eq 0){ Note "$flow $index done (skips $skips, foreign $foreign, failures $failures)"
    if($usesFe -and !$Native -and !$NoPaintCheck -and $res.paintQuiet){ Paint-Check $ours; if($stop){ break } } }
  if($flow -eq 'DesktopName' -and $res.stop){ ++$failures; $stop=$res.stop; Note "$stop`: stopping"; break }
  if($flow -eq 'Switcher'){ Start-Sleep -Milliseconds 300; $after=[Gate]::Layout()
    if($after -ne $layout){ ++$failures; $stop=('input method 0x{0:X8} after the switcher, 0x{1:X8} before' -f $after,$layout); Note "$stop`: stopping"; break } }
}
} finally {
  if($bannerRan){ try { Gate-Toast; Note 'Windows PowerShell notification history cleared at gate end' }
    catch { Note "Windows PowerShell notification history not cleared at gate end: $_" } }
  if($script:fe -ne [IntPtr]::Zero -and [Gate]::IsWindow($script:fe)){
    Restore-Fe
    [void][Gate]::PostMessageW($script:fe,0x10,[IntPtr]::Zero,[IntPtr]::Zero); Note 'our File Explorer window closed' }
  Rotate-GlassLog -Final
  try { Dwm-Tick -Force } catch { Note "last DWM row not written: $_" }
}
$minutes=[math]::Round(((Get-Date)-$begin).TotalMinutes,1)
$parks=Park-Counts
$summary="$(if($Native){'native: '})cycles $(($Flows | ForEach-Object { "$_=$($done[$_])" }) -join ' ') in $minutes min; failures=$failures skips=$skips foreign_pauses=$foreign stale=$stale parked=$($parks.parked) park_failed=$($parks.park_failed) put_back=$($parks.put_back) left=$leftTotal dwm_restarts=$dwmRestarts explorer_restarts=$explorerRestarts adapter_out=$adapterOut blind=$blindSeen glass_faults=$glassFaults gaps=$gaps standby=$(Standby-Count)$(if($gaveUp.Count){"; gave up: $(($Flows | Where-Object { $gaveUp[$_] }) -join ', ')"})$(if($stop){"; stopped: $stop"})"
Note "gate end: $summary"; [IO.File]::WriteAllText((Join-Path $Out 'summary.txt'),$summary+[Environment]::NewLine)
