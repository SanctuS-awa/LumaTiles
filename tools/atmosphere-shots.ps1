# Contact sheets made from real WGC windows. No redraw, retouch or scaling.
param(
    [Parameter(Mandatory)][string]$Weather,
    [Parameter(Mandatory)][string]$Physics,
    [Parameter(Mandatory)][string]$Output
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$Weather = (Resolve-Path -LiteralPath $Weather).Path
$Physics = (Resolve-Path -LiteralPath $Physics).Path
$Output = [IO.Directory]::CreateDirectory($Output).FullName
if (!(Select-String -Quiet -LiteralPath "$Weather/atmosphere-probe.log" -SimpleMatch 'PASS all weather previews')) { throw 'Missing completed WGC weather probe' }
if (!(Select-String -Quiet -LiteralPath "$Physics/editor-probe.log" -SimpleMatch 'PASS settled battery stays idle')) { throw 'Missing completed WGC drag probe' }

function Export-ProofSheet([string]$File,[int]$Columns,[string[]]$Names,[bool]$Pairs=$false){
    $root=if($Pairs){$Physics}else{$Weather}
    $initial=if($Pairs){'joined-left'}else{$Names[0]}
    $sample=[Drawing.Image]::FromFile("$root/$initial.png")
    $width=$sample.Width
    $height=$sample.Height
    $sample.Dispose()
    $inset=[int][Math]::Round($height*.13)
    $pitchX=if($Pairs){2*$width}else{$width-$inset}
    $pitchY=$height-$inset
    $sheet=[Drawing.Bitmap]::new([int]($pitchX*$Columns+$inset),[int]($pitchY*[Math]::Ceiling($Names.Length/$Columns)+$inset))
    $g=[Drawing.Graphics]::FromImage($sheet)
    try{
        $g.Clear([Drawing.Color]::FromArgb(26,30,38))
        for($i=0;$i -lt $Names.Length;$i++){
            $name=$Names[$i]
            $x=($i%$Columns)*$pitchX
            $y=[int][Math]::Floor($i/$Columns)*$pitchY
            $steps=if($Pairs){2}else{1}
            if($Pairs){
                $delta=(Get-Content -LiteralPath "$root/$name-offset.txt" -Raw).Trim() -split '\s+'
                $x+=[int](($pitchX+$inset-$width-[int]$delta[0])/2)
            }
            for($step=0;$step -lt $steps;$step++){
                $source=if(!$Pairs){$name}elseif($step){$name+'-right'}else{$name+'-left'}
                $img=[Drawing.Image]::FromFile("$root/$source.png")
                try{
                    if($img.Width -ne $width -or $img.Height -ne $height){ throw "Different scales at $source" }
                    if($step){$x+=[int]$delta[0];$y+=[int]$delta[1]}
                    $g.DrawImageUnscaled($img,[int]$x,[int]$y)
                }finally{$img.Dispose()}
            }
        }
        $sheet.Save((Join-Path $Output $File),[Drawing.Imaging.ImageFormat]::Png)
    }finally{$g.Dispose();$sheet.Dispose()}
}
$labels='sunny','cloudy','rain','snow','storm','fog'
Export-ProofSheet 'weather.png' 2 $labels
Export-ProofSheet 'compact.png' 3 @($labels | ForEach-Object {$_+'-compact'})
Export-ProofSheet 'condensation.png' 3 @('fog-before-compact','fog-wipe-compact','fog-restored-compact')
Export-ProofSheet 'separation.png' 1 @('joined','stretched','separated') $true
Export-ProofSheet 'night.png' 2 @('storm-calm','storm','sunny','moon')
