# Capture all four pages from the settings HWND of one isolated test instance.
param([Parameter(Mandatory)][string]$Exe,[Parameter(Mandatory)][string]$Directory,[string]$Preview,[switch]$Measure,
      [ValidateRange(0,2)][int]$Theme=0,[ValidateRange(0,7)][int]$Accent=0,[switch]$HideDock,[switch]$Slider)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class SettingsShot {
    [StructLayout(LayoutKind.Sequential)] public struct Rect {public int left,top,right,bottom;}
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,string text);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h,int cmd);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsWindowEnabled(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr h,int id);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr h,uint msg,IntPtr wp,IntPtr lp,uint flags,uint timeout,out UIntPtr reply);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out Rect bounds);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h,IntPtr dc,uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint msg,IntPtr wp,IntPtr lp);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr dpi);
    public static IntPtr Find(uint child,string cls){
        var w=IntPtr.Zero;uint pid;
        while((w=FindWindowEx(IntPtr.Zero,w,cls,null))!=IntPtr.Zero){
            GetWindowThreadProcessId(w,out pid);
            if(pid==child)return w;
        }
        return IntPtr.Zero;
    }
    static bool Owns(uint child,IntPtr h) {
        uint pid;
        return h!=IntPtr.Zero && GetWindowThreadProcessId(h,out pid)!=0 && pid==child;
    }
    public static bool IsPage(uint child,IntPtr h,int page) {
        if(!Owns(child,h) || !IsWindowVisible(h) || IsIconic(h))return false;
        int[] markers={20,10,1100,200};
        for(int i=0;i<markers.Length;++i) {
            var nav=GetDlgItem(h,1200+i);
            var marker=GetDlgItem(h,markers[i]);
            if(!Owns(child,nav) || !IsWindowVisible(nav) || !IsWindowEnabled(nav) ||
               !Owns(child,marker) || IsWindowVisible(marker)!=(page==i))return false;
        }
        return true;
    }
    public static void Navigate(uint child,IntPtr h,int page) {
        Click(child,h,1200+page);
    }
    public static void HoldSlider(uint child,IntPtr h,bool press){
        if(!Owns(child,h))throw new InvalidOperationException("Test panel lost");
        var track=GetDlgItem(h,10);
        Rect r;
        UIntPtr result;
        if(!Owns(child,track)||!IsWindowVisible(track)||!GetWindowRect(track,out r))
            throw new InvalidOperationException("Missing trackbar");
        int packed = (((r.bottom-r.top)/2)<<16)+((r.right-r.left)*7/10);
        if(SendMessageTimeoutW(track,press?0x201u:0x1fu,press?new IntPtr(1):IntPtr.Zero,
                              new IntPtr(packed),3,4000,out result)==IntPtr.Zero)
            throw new InvalidOperationException("Trackbar input failed");
    }
    public static void Click(uint child,IntPtr h,int id) {
        if(!Owns(child,h))throw new InvalidOperationException("Test panel lost");
        var nav=GetDlgItem(h,id);
        UIntPtr result;
        if(!Owns(child,nav) || !IsWindowVisible(nav) || !IsWindowEnabled(nav) ||
           SendMessageTimeoutW(nav,0x00F5,IntPtr.Zero,IntPtr.Zero,3,4000,out result)==IntPtr.Zero)
            throw new InvalidOperationException("Could not click navigation button");
    }
}
'@
$base=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\qa')).Path
$folder=[IO.Path]::GetFullPath((Join-Path $base $Directory))
if (-not $folder.StartsWith($base+'\') -or (Test-Path -LiteralPath $folder)) {throw 'Use a new directory in qa'}
New-Item -ItemType Directory -Path $folder | Out-Null
if($Preview){
    if($Preview -notmatch '^[a-zA-Z0-9_-]+$'){throw 'Expected a widgets_proof directory name'}
    Copy-Item -LiteralPath (Join-Path $base "$Preview\data\settings.dat") -Destination $folder
}
$prev=[SettingsShot]::SetThreadDpiAwarenessContext([IntPtr](-4))
$process=$null
try {
    $process=Start-Process -FilePath (Resolve-Path -LiteralPath $Exe).Path -ArgumentList @("--data-dir=""$folder""","--settings","--defer-weather","--stats") -WindowStyle Hidden -PassThru
    $w=[IntPtr]::Zero
    for ($i=0;$i -lt 100 -and !$w.ToInt64();$i++){
        if($process.HasExited){throw 'LumaTiles exited during startup'}
        Start-Sleep -Milliseconds 90
        $w=[SettingsShot]::Find($process.Id,'LumaTiles.Settings')
    }
    if(!$w.ToInt64()){ throw 'No settings window' }
    [SettingsShot]::ShowWindow($w,4) | Out-Null
    if($Theme){[SettingsShot]::Click($process.Id,$w,(1230+$Theme))}
    if($Accent){[SettingsShot]::Click($process.Id,$w,(1240+$Accent))}
    Start-Sleep -Milliseconds 850
    if($Measure){
        Start-Sleep -Seconds 3
        & (Join-Path $PSScriptRoot 'idle.ps1') -TargetPid $process.Id -Seconds 10 -OutputPath "$Directory-idle.json"
        foreach($sample in @('first.txt','stable.txt')){
            Get-Content -LiteralPath (Join-Path $folder $sample) |
                Select-String '^(ticks|settings_glass_frames|motion_updates|device_resets)='
        }
    }
    $pages=@('settings.png','dock.png','pins.png','widgets.png')
    $order=if($Slider){@(0,1,4,2,3)}else{@(0,1,2,3)}
    foreach($index in $order){
        $page=if($index -eq 4){1}else{$index}
        $name=$pages[$page]
        if($process.HasExited){throw 'Test instance exited'}
        if($index -eq 4){
            $name='slider.png'
            [SettingsShot]::HoldSlider($process.Id,$w,$true)
        }elseif($page -gt 0){[SettingsShot]::Navigate($process.Id,$w,$page)}
        for($i=0;$i -lt 80 -and ![SettingsShot]::IsPage($process.Id,$w,$page);$i++){
            if($process.HasExited){throw 'Test instance exited during navigation'}
            Start-Sleep -Milliseconds 50
        }
        # The page switches before the navigation spring has finished settling.
        if($page -gt 0){Start-Sleep -Milliseconds 750}
        if($index -eq 1 -and $HideDock){
            [SettingsShot]::Click($process.Id,$w,1220)
            Start-Sleep -Milliseconds 500
        }
        $bounds=New-Object SettingsShot+Rect
        if(![SettingsShot]::GetWindowRect($w,[ref]$bounds)){throw 'No visible bounds'}
        $width=$bounds.right-$bounds.left
        $height=$bounds.bottom-$bounds.top
        if($width -le 0 -or $height -le 0){throw 'Invalid settings size'}
        $bitmap=[Drawing.Bitmap]::new($width,$height)
        try {
            if($process.HasExited -or [SettingsShot]::Find($process.Id,'LumaTiles.Settings') -ne $w -or
               ![SettingsShot]::IsPage($process.Id,$w,$page)){throw "Wrong visible page for $name"}
            $graphics=[Drawing.Graphics]::FromImage($bitmap)
            try {
                $dc=$graphics.GetHdc()
                try {
                    if(![SettingsShot]::PrintWindow($w,$dc,2)){throw "Settings capture failed for $name"}
                } finally {$graphics.ReleaseHdc($dc)}
            } finally {$graphics.Dispose()}
            if(![SettingsShot]::IsPage($process.Id,$w,$page)){throw "Page changed while capturing $name"}
            $bitmap.Save((Join-Path $folder $name),[Drawing.Imaging.ImageFormat]::Png)
            "$name $width x $height"
        } finally {
            $bitmap.Dispose()
            if($index -eq 4){[SettingsShot]::HoldSlider($process.Id,$w,$false)}
        }
    }
} finally {
    [SettingsShot]::SetThreadDpiAwarenessContext($prev) | Out-Null
    if($process){
        try {
            if(!$process.HasExited){
                $dock=[SettingsShot]::Find($process.Id,'LumaDock.Window')
                if($dock.ToInt64()){[SettingsShot]::PostMessage($dock,16,[IntPtr]::Zero,[IntPtr]::Zero) | Out-Null}
                if(!$process.WaitForExit(5000)){throw 'Test Dock did not exit normally'}
            }
        } finally {$process.Dispose()}
    }
}
