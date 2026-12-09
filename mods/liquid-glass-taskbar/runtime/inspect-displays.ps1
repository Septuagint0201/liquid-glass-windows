[CmdletBinding()]
param()
$ErrorActionPreference='Stop'
# Read-only preparation for physical display tests; never an admission override.
if(!('LgDisplayInventory.Native' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
namespace LgDisplayInventory {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
    public struct MonitorInfo {
        public uint Size; public Rect Bounds, Work; public uint Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string Device;
    }
    [StructLayout(LayoutKind.Sequential)]
    public struct AppBarData {
        public uint Size; public IntPtr Window; public uint Callback, Edge;
        public Rect Bounds; public IntPtr Parameter;
    }
    public class MonitorRow { public string Handle, Device; public bool Primary; public Rect Bounds, Work; }
    public class TaskbarRow { public string Handle, Class, Monitor; public uint ProcessId, Dpi; public bool Visible; public Rect Bounds; }
    public class Inventory {
        public string Utc=DateTime.UtcNow.ToString("o");
        public List<MonitorRow> Monitors=new List<MonitorRow>();
        public List<TaskbarRow> Taskbars=new List<TaskbarRow>();
        public bool AutoHide, ObservationalOnly=true;
    }
    public static class Native {
        delegate bool MonitorCallback(IntPtr monitor, IntPtr dc, IntPtr bounds, IntPtr data);
        delegate bool WindowCallback(IntPtr window, IntPtr data);
        [DllImport("user32.dll", SetLastError=true)] static extern bool EnumDisplayMonitors(IntPtr dc, IntPtr clip, MonitorCallback callback, IntPtr data);
        [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool GetMonitorInfoW(IntPtr monitor, ref MonitorInfo info);
        [DllImport("user32.dll", SetLastError=true)] static extern bool EnumWindows(WindowCallback callback, IntPtr data);
        [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr window, StringBuilder name, int capacity);
        [DllImport("user32.dll", SetLastError=true)] static extern bool GetWindowRect(IntPtr window, out Rect bounds);
        [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
        [DllImport("user32.dll")] static extern uint GetDpiForWindow(IntPtr window);
        [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
        [DllImport("user32.dll")] static extern IntPtr MonitorFromWindow(IntPtr window, uint flags);
        [DllImport("user32.dll", SetLastError=true)] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
        [DllImport("shell32.dll")] static extern UIntPtr SHAppBarMessage(uint message, ref AppBarData data);
        static string Id(IntPtr handle) { return "0x"+handle.ToInt64().ToString("X"); }
        public static Inventory Read() {
            // Physical geometry for this call only; no process/system setting changes.
            var previous=SetThreadDpiAwarenessContext(new IntPtr(-4));
            if(previous==IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
            try {
                var value=new Inventory(); int error=0;
                bool ok=EnumDisplayMonitors(IntPtr.Zero,IntPtr.Zero,(monitor,dc,rect,data)=> {
                    var info=new MonitorInfo(); info.Size=(uint)Marshal.SizeOf(typeof(MonitorInfo));
                    if(!GetMonitorInfoW(monitor,ref info)) { error=Marshal.GetLastWin32Error(); return false; }
                    value.Monitors.Add(new MonitorRow {Handle=Id(monitor),Device=info.Device,Primary=(info.Flags&1)!=0,Bounds=info.Bounds,Work=info.Work});
                    return true;
                },IntPtr.Zero);
                if(!ok) throw new Win32Exception(error!=0?error:Marshal.GetLastWin32Error());
                ok=EnumWindows((window,data)=> {
                    var name=new StringBuilder(256); GetClassNameW(window,name,name.Capacity);
                    var cls=name.ToString(); if(cls!="Shell_TrayWnd" && cls!="Shell_SecondaryTrayWnd") return true;
                    Rect bounds; if(!GetWindowRect(window,out bounds)) {error=Marshal.GetLastWin32Error(); return false;}
                    uint pid; GetWindowThreadProcessId(window,out pid);
                    value.Taskbars.Add(new TaskbarRow {Handle=Id(window),Class=cls,Monitor=Id(MonitorFromWindow(window,0)),
                        ProcessId=pid,Dpi=GetDpiForWindow(window),Visible=IsWindowVisible(window),Bounds=bounds});
                    return true;
                },IntPtr.Zero);
                if(!ok) throw new Win32Exception(error!=0?error:Marshal.GetLastWin32Error());
                var appbar=new AppBarData(); appbar.Size=(uint)Marshal.SizeOf(typeof(AppBarData));
                value.AutoHide=(SHAppBarMessage(4,ref appbar).ToUInt64()&1)!=0; // ABM_GETSTATE, ABS_AUTOHIDE
                return value;
            } finally {
                if(SetThreadDpiAwarenessContext(previous)==IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
            }
        }
    }
}
'@
}
[LgDisplayInventory.Native]::Read() | ConvertTo-Json -Depth 6
