# Opt-in Windows 11 smoke test. Run on an unlocked x64 desktop with normal
# windows in front, no fullscreen or topmost overlays, and the visible cards
# away from the taskbar. Only the Win+D round trip changes the desktop.
# Example: .\tools\check-show-desktop.ps1 -Target (Get-Process LumaTiles).Id -SimulateWinD
param(
    [Parameter(Mandatory)][int]$Target,
    [switch]$SimulateWinD
)
$ErrorActionPreference = 'Stop'
$app = Get-Process -Id $Target
if ($app.Name -ne 'LumaTiles' -or !$app.Responding -or ![Environment]::Is64BitProcess) {
    throw 'Select a running LumaTiles instance from a 64-bit PowerShell.'
}
if (!('LumaDesktopCheck' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public sealed class LumaDesktopCheck {
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int l,t,r,b; }
    [StructLayout(LayoutKind.Sequential)] struct Point { public int x,y; }
    [StructLayout(LayoutKind.Explicit, Size=40)] struct Input {
        [FieldOffset(0)] public uint type;
        [FieldOffset(8)] public ushort vk;
        [FieldOffset(12)] public uint flags;
    }
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int vk);
    [DllImport("user32.dll")] static extern uint SendInput(uint n,Input[] items,int size);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr w,int cmd);
    [DllImport("user32.dll")] static extern IntPtr GetTopWindow(IntPtr w);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr w);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr w);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point pt);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr w,int flags);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr w,out Rect r);
    [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr w,out int pid);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr w,StringBuilder s,int n);
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr v);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr w,int key,out int v,int size);

    static string Class(IntPtr w) {
        var name=new StringBuilder(80);
        GetClassName(w,name,80);
        return name.ToString();
    }
    public static bool DesktopActive() {
        var name=Class(GetForegroundWindow());
        return name=="Progman" || name=="WorkerW";
    }
    public static void Toggle() {
        foreach(int key in new int[]{1,2,16,17,18,0x5b,0x5c,0x44})
            if(GetAsyncKeyState(key)<0) throw new Exception("User input in progress");
        Input[] keys={new Input{type=1,vk=0x5b,flags=1},new Input{type=1,vk=0x44},
                      new Input{type=1,vk=0x44,flags=2},new Input{type=1,vk=0x5b,flags=3}};
        if(SendInput(4,keys,40)!=4) throw new Exception("Unable to send Win+D");
    }
    public int Cards, Hits, Settings;
    public static LumaDesktopCheck Read(int target) {
        var result=new LumaDesktopCheck();
        var ctx=SetThreadDpiAwarenessContext(new IntPtr(-4));
        try {
            int limit=2048;
            for(var w=GetTopWindow(IntPtr.Zero);w!=IntPtr.Zero&&--limit>0;w=GetWindow(w,2)) {
                int pid;
                GetWindowThreadProcessId(w,out pid);
                if(pid!=target || !IsWindowVisible(w)) continue;
                var cls=Class(w);
                if(cls=="LumaTiles.Settings" && !IsIconic(w)) result.Settings++;
                if(cls!="LumaWidgets.Card") continue;
                result.Cards++;
                Rect r;
                int cloak;
                if(IsIconic(w) || !GetWindowRect(w,out r) ||
                   DwmGetWindowAttribute(w,14,out cloak,4)!=0 || cloak!=0) continue;
                var hit=WindowFromPoint(new Point{x=(r.l+r.r)/2,y=(r.t+r.b)/2});
                if(GetAncestor(hit,2)==w) result.Hits++;
            }
            return result;
        } finally { SetThreadDpiAwarenessContext(ctx); }
    }
}
'@
}
$before = [LumaDesktopCheck]::Read($Target)
if (!$SimulateWinD) { return $before }
if (!$before.Cards -or [LumaDesktopCheck]::DesktopActive()) {
    throw 'Open a normal window and enable at least one widget before testing.'
}
$timer = [Diagnostics.Stopwatch]::StartNew()
[LumaDesktopCheck]::Toggle()
try {
    $first = $null
    foreach ($ms in @(20,30,40,60,100,200,400,500)) {
        Start-Sleep -Milliseconds $ms
        $s = [LumaDesktopCheck]::Read($Target)
        $ready = [LumaDesktopCheck]::DesktopActive() -and $s.Hits -eq $before.Cards -and
                 $s.Cards -eq $before.Cards -and !$s.Settings
        if ($ready -and $null -eq $first) { $first = $timer.ElapsedMilliseconds }
        if ($timer.ElapsedMilliseconds -ge 500 -and !$ready) {
            throw "Desktop check failed. Expected $($before.Cards) cards, hit $($s.Hits)."
        }
    }
} finally {
    # Do not toggle back if the user has already changed focus.
    if ([LumaDesktopCheck]::DesktopActive()) { [LumaDesktopCheck]::Toggle() }
}
Start-Sleep -Milliseconds 850
$after = [LumaDesktopCheck]::Read($Target)
if ([LumaDesktopCheck]::DesktopActive() -or $after.Settings -ne $before.Settings -or
    $after.Cards -ne $before.Cards) { throw 'Desktop did not restore the original windows.' }
"PASS Win+D, $($s.Hits) visible and interactive cards, first full sample at $first ms, windows restored."
