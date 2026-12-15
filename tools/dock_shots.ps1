# Run on an exposed desktop. Only the isolated child receives input messages.
# -Hover moves the pointer over the Dock briefly and restores it without clicks.
# -Record adds a short desktop crop, using only child messages after the hover check.
# Requires the same Python + imageio-ffmpeg environment as encode_recording.py.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $Exe,
    [Parameter(Mandatory)][string] $Folder,
    [switch] $Hover,
    [switch] $Record,
    [ValidateRange(8,120)][int] $IdleSeconds = 8
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$program = (Get-Item -LiteralPath $Exe -ErrorAction Stop).FullName
if ([IO.Path]::GetFileName($program) -ne 'LumaTiles.exe') { throw 'Expected LumaTiles.exe' }
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Folder)
[void][IO.Directory]::CreateDirectory($target)
if ([IO.Directory]::GetFileSystemEntries($target).Length) { throw 'Use an empty output folder.' }

$office = Join-Path $env:ProgramFiles 'Microsoft Office\root\Office16'
$files = @(
    "$env:WINDIR\explorer.exe"
    "$([Environment]::GetFolderPath('ProgramFilesX86'))\Microsoft\Edge\Application\msedge.exe"
    "$env:WINDIR\System32\notepad.exe"
    "$office\POWERPNT.EXE"
    "$office\EXCEL.EXE"
    "$office\ONENOTE.EXE"
    "$env:ProgramFiles\Google\Chrome\Application\chrome.exe"
    "$env:ProgramFiles\Microsoft Visual Studio\18\Community\Common7\IDE\devenv.exe"
    "$office\WINWORD.EXE"
    "$env:ProgramFiles\Microsoft OneDrive\OneDrive.exe"
    "$env:WINDIR\System32\Taskmgr.exe"
)
$pins = @($files | Where-Object { [IO.File]::Exists($_) } | Select-Object -First 8)
if ($pins.Count -lt 6) { throw 'Six or more installed applications required.' }

Add-Type -AssemblyName System.Drawing
if (-not ('LumaShot' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class LumaShot {
    [StructLayout(LayoutKind.Sequential)] public struct Point { public int x,y; }
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int left,top,right,bottom; }
    [StructLayout(LayoutKind.Sequential)] struct Display { public int size; public Rect screen,work; public int flags; }
    [StructLayout(LayoutKind.Sequential)] struct DropFiles { public int offset; public Point pt; public int outside,wide; }
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,string title);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window,out uint process);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr window);
    [DllImport("user32.dll")] static extern int GetWindowLongW(IntPtr window, int field);
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr window,out Rect rect);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr window,ref Point point);
    [DllImport("user32.dll")] static extern IntPtr MonitorFromWindow(IntPtr window,uint flags);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern bool GetMonitorInfo(IntPtr monitor,ref Display display);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr window);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern bool PostMessage(IntPtr window,int msg,IntPtr wp,IntPtr lp);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern IntPtr SendMessageTimeout(IntPtr window,int msg,IntPtr wp,IntPtr lp,int flags,int timeout,out IntPtr result);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr window,int flags);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr window,StringBuilder cls,int size);
    delegate bool WindowVisitor(IntPtr w,IntPtr param);
    [DllImport("user32.dll")] static extern bool EnumWindows(WindowVisitor visit,IntPtr param);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr w,out Rect rect);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr w,int key,out int result,int bytes);
    [DllImport("kernel32.dll")] static extern IntPtr GlobalAlloc(int flags,UIntPtr bytes);
    [DllImport("kernel32.dll")] static extern IntPtr GlobalLock(IntPtr handle);
    [DllImport("kernel32.dll")] static extern bool GlobalUnlock(IntPtr handle);
    [DllImport("kernel32.dll")] static extern IntPtr GlobalFree(IntPtr handle);
    [DllImport("dwmapi.dll")] public static extern int DwmFlush();
    public static IntPtr Find(uint pid) { return Locate(pid,true); }
    static IntPtr Locate(uint pid,bool visible) {
        IntPtr h=IntPtr.Zero;
        while ((h=FindWindowEx(IntPtr.Zero,h,"LumaDock.Window",null))!=IntPtr.Zero) {
            uint id;
            if (GetWindowThreadProcessId(h,out id)!=0 && id==pid && (!visible || IsWindowVisible(h))) return h;
        }
        return IntPtr.Zero;
    }
    public static Rect Client(IntPtr h,uint pid) {
        uint id; Rect r; Point origin=new Point();
        if (GetWindowThreadProcessId(h,out id)==0 || id!=pid || !IsWindowVisible(h) || IsIconic(h)
            || !GetClientRect(h,out r) || !ClientToScreen(h,ref origin)) throw new Exception("Dock unavailable");
        r.left+=origin.x; r.right+=origin.x; r.top+=origin.y; r.bottom+=origin.y;
        return r;
    }
    public static Rect Screen(IntPtr h) {
        Display d=new Display(); d.size=Marshal.SizeOf(d);
        if (!GetMonitorInfo(MonitorFromWindow(h,2),ref d)) throw new Exception("Missing monitor");
        return d.screen;
    }
    public static void EnsureDesktop(IntPtr h, int left,int top,int right,int bottom) {
        // Refuse an obscured scene instead of bringing the Dock to the front.
        var name=new StringBuilder(128);
        Point p=new Point();
        bool visible=false;
        for(p.y=top;p.y<bottom;p.y+=12)
            for(p.x=left;p.x<right;p.x+=12) {
                IntPtr w=GetAncestor(WindowFromPoint(p),2);
                if (w==h) { visible=true; continue; }
                if (w==IntPtr.Zero || GetClassName(w,name,name.Capacity)==0)
                    throw new Exception("Cannot verify desktop visibility");
                switch(name.ToString()) {
                    case "WorkerW": case "Progman": case "Shell_TrayWnd":
                    case "Shell_SecondaryTrayWnd": case "#32769": break;
                    default: throw new Exception("Expose the desktop first. Window class: "+name);
                }
            }
        if (!visible) throw new Exception("Dock hidden by the desktop");
    }
    public static void VerifyCrop(IntPtr h,uint pid,Rect original,int left,int top,int right,int bottom) {
        var r=Client(h,pid);
        if (r.left!=original.left || r.top!=original.top || r.right!=original.right || r.bottom!=original.bottom)
            throw new Exception("The Dock moved during recording.");
        if (GetAsyncKeyState(1)<0 || GetAsyncKeyState(2)<0)
            throw new Exception("Physical pointer is in use.");
        // The initial screenshot checked the desktop with WindowFromPoint. Check
        // all intersecting top-level bounds before and after each frame, too.
        var name=new StringBuilder(128);
        if (!EnumWindows(delegate(IntPtr w,IntPtr unused) {
            Rect b; int cloaked;
            if (w==h || !IsWindowVisible(w) || IsIconic(w)) return true;
            if (!GetWindowRect(w,out b)) return false;
            if (b.bottom<=top || b.top>=bottom || b.right<=left || b.left>=right ||
                b.top>=b.bottom || b.left>=b.right) return true;
            if (DwmGetWindowAttribute(w,14,out cloaked,4)==0 && cloaked!=0) return true;
            if (GetClassName(w,name,name.Capacity)==0) return false;
            switch(name.ToString()) {
                case "WorkerW": case "Progman": case "#32769": return true;
                case "Cua.AgentCursorOverlay": case "CEF-OSC-WIDGET": case "IslandWindow":
                    // Non-interactive transparent system hosts span the monitor
                    // even when their physical controls are outside this crop.
                    int style=GetWindowLongW(w,-20);
                    if ((style&0x20)==0 && (style&0x8080000)!=0x8080000 && name.ToString()!="IslandWindow") return false;
                    for (var y=top+12;y<bottom;y+=112) for(var x=left+12;x<right;x+=172)
                        if(GetAncestor(WindowFromPoint(new Point{x=x,y=y}),2)==w) return false;
                    return true;
                default: return false;
            }
        },IntPtr.Zero)) throw new Exception("Recording area is not clear. Class: "+name);
    }
    public static void Send(IntPtr h,uint pid,int msg,int flags,int x,int y) {
        Client(h,pid);
        IntPtr result;
        if (SendMessageTimeout(h,msg,(IntPtr)flags,(IntPtr)((x&65535)|(y<<16)),34,4000,out result)==IntPtr.Zero)
            throw new Exception("Dock did not process input");
    }
    public static void Drop(IntPtr h,uint pid,string[] paths) {
        Rect r=Client(h,pid);
        byte[] files=Encoding.Unicode.GetBytes(String.Join("\0",paths)+"\0\0");
        DropFiles packet=new DropFiles();
        packet.offset=Marshal.SizeOf(packet);
        packet.pt.x=(r.right-r.left)/2; packet.pt.y=(r.bottom-r.top)/2; packet.wide=1;
        IntPtr handle=GlobalAlloc(0x2042,(UIntPtr)(packet.offset+files.Length));
        if (handle==IntPtr.Zero) throw new Exception("DROPFILES allocation failed");
        try {
            IntPtr addr=GlobalLock(handle);
            if (addr==IntPtr.Zero) throw new Exception("DROPFILES lock failed");
            try {
                Marshal.StructureToPtr(packet,addr,false);
                Marshal.Copy(files,0,IntPtr.Add(addr,packet.offset),files.Length);
            } finally { GlobalUnlock(handle); }
            if (!PostMessage(h,0x233,handle,IntPtr.Zero)) throw new Exception("WM_DROPFILES failed");
            handle=IntPtr.Zero; // DragFinish in the target owns the posted data.
        } finally { if(handle!=IntPtr.Zero) GlobalFree(handle); }
    }
    public static void Close(IntPtr h,uint pid) {
        if (h==IntPtr.Zero) h=Locate(pid,false);
        uint id;
        if (h!=IntPtr.Zero && GetWindowThreadProcessId(h,out id)!=0 && id==pid)
            PostMessage(h,0x10,IntPtr.Zero,IntPtr.Zero);
    }
}
'@
}

$context = [LumaShot]::SetThreadDpiAwarenessContext([IntPtr](-4))
if ($context -eq [IntPtr]::Zero) { throw 'Per-monitor DPI context unavailable.' }
$child = $null
$window = [IntPtr]::Zero
$notes = [Collections.Generic.List[string]]::new()

function Save-DockShot([string]$Name) {
    [void][LumaShot]::DwmFlush()
    $r = [LumaShot]::Client($window, $child.Id)
    $bounds = [LumaShot]::Screen($window)
    $pad = [int](30 * $scale)
    $left = [Math]::Max($bounds.left, $r.left - $pad)
    $top = [Math]::Max($bounds.top, $r.top - $pad)
    $right = [Math]::Min($bounds.right, $r.right + $pad)
    $bottom = [Math]::Min($bounds.bottom, $r.bottom + $pad)
    if ($r.bottom -gt $bounds.bottom - 150*$scale) {
        # Stay within the exposed wallpaper above any second taskbar.
        $bottom = [Math]::Min($bottom, $r.bottom - [int](12*$scale))
    }
    [LumaShot]::EnsureDesktop($window, $left, $top, $right, $bottom)
    $bitmap = [Drawing.Bitmap]::new(($right-$left), ($bottom-$top), [Drawing.Imaging.PixelFormat]::Format24bppRgb)
    try {
        $g = [Drawing.Graphics]::FromImage($bitmap)
        try {
            $g.CopyFromScreen($left, $top, 0, 0, $bitmap.Size, [Drawing.CopyPixelOperation]::SourceCopy)
        } finally { $g.Dispose() }
        $bitmap.Save((Join-Path $target "$Name.png"), [Drawing.Imaging.ImageFormat]::Png)
    } finally { $bitmap.Dispose() }
    $notes.Add("$Name screen=$left,$top,$right,$bottom client=$($r.left),$($r.top),$($r.right),$($r.bottom)")
    if ($Record -and $Name -eq '09-floating-restored') {
        Save-DockMotion $r $left $top $right $bottom
    }
}

function Send-DockPointer([int]$Message, [int]$X = 0, [int]$Y = 0, [int]$Held = 0) {
    [LumaShot]::Send($window, $child.Id, $Message, $Held, $X, $Y)
}
function Clear-DockGesture {
    Send-DockPointer 0x001f # WM_CANCELMODE, no release on icons
    Send-DockPointer 0x02a3 # WM_MOUSELEAVE
}

function Save-DockMotion($Client, [int]$Left, [int]$Top, [int]$Right, [int]$Bottom) {
    $width = $Right - $Left
    $height = $Bottom - $Top
    $raw = Join-Path $target '10-floating-motion.bgra'
    $csv = Join-Path $target '10-floating-motion.csv'
    $rows = [Collections.Generic.List[string]]::new()
    $rows.Add('frame,ms,gesture')
    $format = [Drawing.Imaging.PixelFormat]::Format32bppArgb
    $area = [Drawing.Rectangle]::new(0,0,$width,$height)
    $pixels = [byte[]]::new($width*$height*4)
    $bitmap = $null
    $g = $null
    $out = [IO.File]::Open($raw, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write)
    try {
        try {
            $bitmap = [Drawing.Bitmap]::new($width,$height,$format)
            $g = [Drawing.Graphics]::FromImage($bitmap)
            $clock = [Diagnostics.Stopwatch]::StartNew()
            $pressed = $false
            $cancelled = $false
            $due = 0.0
            $phase = 'rest'
            while ($clock.ElapsedMilliseconds -lt 4000) {
                $wait = $due - $clock.Elapsed.TotalMilliseconds
                if ($wait -gt 1) { [Threading.Thread]::Sleep([int]$wait) }
                [LumaShot]::VerifyCrop($window,$child.Id,$Client,$Left,$Top,$Right,$Bottom)
                $ms = $clock.Elapsed.TotalMilliseconds
                $due = $ms + 1000.0/60
                if ($ms -ge 3200) {
                    if (!$cancelled) { Clear-DockGesture; $cancelled = $true }
                    $phase = 'cancel-and-settle'
                } elseif ($ms -ge 1000) {
                    $reverse = $ms -ge 2220
                    $phase = if ($reverse) { 'return' } else { 'sort-preview' }
                    $t = if ($reverse) { ($ms-2220)/900 } else { ($ms-1000)/1100 }
                    $ease = (1-[Math]::Cos([Math]::PI*[Math]::Min(1.0,$t)))/2
                    $distance = $opposite-$touch
                    $x = if ($reverse) { $opposite-.66*$distance*$ease } else { $touch+$distance*$ease }
                    Send-DockPointer 0x0200 $x ($cy-9*$scale*[Math]::Min(1.0,($ms-1000)/250)) 1
                } elseif ($ms -ge 600) {
                    if (!$pressed) { Send-DockPointer 0x0201 $touch $cy 1; $pressed = $true }
                    $phase = 'press'
                } elseif ($ms -ge 250) {
                    Send-DockPointer 0x0200 $touch $cy
                    $phase = 'hover'
                }
                if ([LumaShot]::DwmFlush() -ne 0) { throw 'DWM synchronization failed.' }
                $g.CopyFromScreen($Left,$Top,0,0,$bitmap.Size,[Drawing.CopyPixelOperation]::SourceCopy)
                $stamp = $clock.ElapsedMilliseconds
                [LumaShot]::VerifyCrop($window,$child.Id,$Client,$Left,$Top,$Right,$Bottom)
                $bits = $bitmap.LockBits($area,[Drawing.Imaging.ImageLockMode]::ReadOnly,$format)
                try {
                    if ($bits.Stride -ne 4*$width) { throw 'Unexpected desktop bitmap stride.' }
                    [Runtime.InteropServices.Marshal]::Copy($bits.Scan0,$pixels,0,$pixels.Length)
                } finally { $bitmap.UnlockBits($bits) }
                $out.Write($pixels,0,$pixels.Length)
                $rows.Add("$($rows.Count-1),$stamp,$phase")
            }
            if (!$pressed -or !$cancelled) { throw 'Interrupted recording.' }
        } finally {
            $out.Dispose()
            if ($g) { $g.Dispose() }
            if ($bitmap) { $bitmap.Dispose() }
            if (!$child.HasExited) { Clear-DockGesture }
        }
        [IO.File]::WriteAllLines($csv,$rows)
        # Only the timestamps are measured here. Do not reconstruct pressure,
        # interpolate frames or collapse waiting time from this desktop capture.
        $encode = @'
import csv, sys, subprocess
from pathlib import Path
sys.path.insert(0, sys.argv[1])
from encode_recording import encode, get_ffmpeg_exe
raw = Path(sys.argv[2])
w, h = map(int, sys.argv[3:])
with raw.with_suffix('.csv').open(encoding='utf-8-sig') as f:
    stamps = [int(r['ms']) for r in csv.DictReader(f)]
if len(stamps) < 2 or raw.stat().st_size != w*h*4*len(stamps):
    raise ValueError('Incomplete recording')
if any(not 0 < b-a <= 550 for a,b in zip(stamps, stamps[1:])):
    raise ValueError('Skipped export to avoid retiming a stalled recording')
from tempfile import TemporaryDirectory
with TemporaryDirectory(dir=raw.parent) as tmp:
    take = Path(tmp)/'dock'
    take.mkdir()
    source = take/'interaction.bgra'
    raw.replace(source)
    encode(source,w,h,stamps,1)
    # The common encoder verifies every decoded frame and PTS, then we only
    # remux the verified stream to give the desktop capture its own title.
    video = Path(tmp)/'final.mp4'
    subprocess.run([get_ffmpeg_exe(),'-nostdin','-v','error','-i',str(take.with_suffix('.mp4')),
        '-c','copy','-metadata','title=LumaTiles desktop interaction','-movflags','+faststart',
        str(video)],check=True)
    video.replace(raw.with_suffix('.mp4'))
'@
        $result = & python -B -c $encode $PSScriptRoot $raw $width $height
        if ($LASTEXITCODE -ne 0) { throw 'Desktop video encoding failed.' }
        $notes.Add("10-floating-motion.mp4 screen=$Left,$Top,$Right,$Bottom frames=$($rows.Count-1) timing=10-floating-motion.csv $result")
    } finally {
        if ([IO.File]::Exists($raw)) { [IO.File]::Delete($raw) }
    }
}
try {
    $child = Start-Process -FilePath $program -ArgumentList ('--stats --data-dir="{0}"' -f $target) -WorkingDirectory $target -WindowStyle Normal -PassThru
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($window -eq [IntPtr]::Zero) {
        if ($child.HasExited -or $timer.ElapsedMilliseconds -gt 12000) { throw 'Test Dock did not appear.' }
        Start-Sleep -Milliseconds 50
        $window = [LumaShot]::Find($child.Id)
    }
    $scale = [LumaShot]::GetDpiForWindow($window) / 96.0
    $notes.Add("pid=$($child.Id) dpi=$($scale * 96) pins=$($pins.Count)")
    $notes.Add(($pins | ForEach-Object { [IO.Path]::GetFileName($_) }) -join ',')
    Start-Sleep -Milliseconds 650
    Save-DockShot '01-empty'
    [LumaShot]::Drop($window, $child.Id, $pins)
    $settingsWidth = 52
    $expectedWidth = [int]((56*$pins.Count + 16 + $settingsWidth + 48)*$scale)
    $timer.Restart()
    do {
        Start-Sleep -Milliseconds 80
        $r = [LumaShot]::Client($window, $child.Id)
        if ($timer.ElapsedMilliseconds -gt 5000) { throw 'WM_DROPFILES did not produce expected layout.' }
    } while ([Math]::Abs(($r.right-$r.left) - $expectedWidth) -gt 2)
    Start-Sleep -Milliseconds 1450
    Save-DockShot '02-desktop'

    $cx = [int](($r.right-$r.left)/2)
    $cy = [int](($r.bottom-$r.top)/2)
    $pitch = 56*$scale
    $first = $cx - $settingsWidth*$scale/2 - ($pins.Count-1)*$pitch/2
    $touch = [int]($first+$pitch)
    $saved = [LumaShot+Point]::new()
    $now = $saved
    if ($Hover -and [LumaShot]::GetCursorPos([ref]$saved)) {
        [void][LumaShot]::SetCursorPos(($r.left+$touch),($r.top+$cy))
        try {
            Start-Sleep -Milliseconds 255
            Save-DockShot '03-hover'
        } finally {
            if ([LumaShot]::GetCursorPos([ref]$now) -and $now.x -eq ($r.left+$touch) -and $now.y -eq ($r.top+$cy)) {
                [void][LumaShot]::SetCursorPos($saved.x,$saved.y)
            }
        }
    } else {
        Send-DockPointer 0x0200 $touch $cy
        Start-Sleep -Milliseconds 215
        Save-DockShot '03-hover'
    }
    Send-DockPointer 0x0201 $touch $cy 1
    Start-Sleep -Milliseconds 265
    Save-DockShot '04-off-center'
    for ($i=1; $i -le 12; $i++) {
        Send-DockPointer 0x0200 ($touch + 3.8*$pitch*$i/12) ($cy - 10*$scale*$i/12) 1
        Start-Sleep -Milliseconds 18
    }
    Start-Sleep -Milliseconds 250
    Save-DockShot '05-reordering'
    Clear-DockGesture
    Start-Sleep -Milliseconds 500
    Save-DockShot '06-cancelled'

    # Press the lower strip of exposed glass. Recompute client coordinates
    # for each step as the application moves its own top-level window.
    $screen = [LumaShot]::Screen($window)
    $dy = [int]($screen.top + ($screen.bottom - $screen.top)*0.53 - $r.top - $cy)
    $dx = [int](($screen.right-$screen.left)*0.155)
    $handleY = [int]($cy + 30*$scale)
    Send-DockPointer 0x0201 $cx $handleY 1
    for ($i=1; $i -le 22; $i++) {
        $live = [LumaShot]::Client($window, $child.Id)
        Send-DockPointer 0x0200 ($cx + $r.left - $live.left + $dx*$i/22) ($handleY + $r.top - $live.top + $dy*$i/22) 1
        Start-Sleep -Milliseconds 18
    }
    $moved = [LumaShot]::Client($window, $child.Id)
    if ([Math]::Abs($moved.top-$r.top-$dy) -gt 15*$scale) { throw 'Base drag failed.' }
    Send-DockPointer 0x0202 ($cx + $r.left - $moved.left + $dx) ($handleY + $r.top - $moved.top + $dy)
    Send-DockPointer 0x02a3
    Start-Sleep -Milliseconds 550
    Save-DockShot '07-floating'
    $opposite = [int]($first + ($pins.Count-2)*$pitch)
    Send-DockPointer 0x0201 $opposite $cy 1
    Start-Sleep -Milliseconds 300
    Save-DockShot '08-floating-press'
    Clear-DockGesture
    Start-Sleep -Milliseconds 650
    Save-DockShot '09-floating-restored'

    $child.Refresh()
    $cpu = $child.TotalProcessorTime.TotalMilliseconds
    $timer.Restart()
    Start-Sleep -Seconds $IdleSeconds
    $child.Refresh()
    $notes.Add("idle_ms=$($timer.ElapsedMilliseconds) cpu_ms=$($child.TotalProcessorTime.TotalMilliseconds-$cpu) working_set=$($child.WorkingSet64) private_bytes=$($child.PrivateMemorySize64)")
} finally {
    try {
        if ($child -and -not $child.HasExited) {
            [LumaShot]::Close($window, $child.Id)
            if (-not $child.WaitForExit(5000)) { Write-Warning 'Test process still running.' }
        }
        [IO.File]::WriteAllLines((Join-Path $target 'shots.txt'), $notes)
        $notes
    } finally {
        [void][LumaShot]::SetThreadDpiAwarenessContext($context)
        if ($child) { $child.Dispose() }
    }
}
