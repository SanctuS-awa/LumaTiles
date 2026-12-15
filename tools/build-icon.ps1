# Repack the original transparent artwork into Windows PNG-compressed icon frames.
# Run explicitly on Windows when changing the logo. Normal builds use the checked-in ICO.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationCore
$root = Split-Path -Parent $PSScriptRoot
$source = [Uri](Join-Path $root 'docs\images\LumaTiles.png')
$target = Join-Path $root 'src\LumaTiles.ico'
$art = [Windows.Media.Imaging.BitmapFrame]::Create($source)
if ($art.PixelWidth -ne $art.PixelHeight -or $art.PixelWidth -lt 256) {
    throw 'The icon master must be square and at least 256 pixels wide.'
}
# Resample premultiplied colors, so transparent pixels cannot tint the edges.
$pixels = [Windows.Media.Imaging.FormatConvertedBitmap]::new(
    $art, [Windows.Media.PixelFormats]::Pbgra32, $null, 0)
$sizes = 16,20,24,32,40,48,64,80,96,128,256
$frames = [Collections.Generic.List[byte[]]]::new()
foreach ($size in $sizes) {
    $ratio = $size / $pixels.PixelWidth
    $scale = [Windows.Media.ScaleTransform]::new($ratio, $ratio)
    $bitmap = [Windows.Media.Imaging.TransformedBitmap]::new($pixels, $scale)
    if ($bitmap.PixelWidth -ne $size -or $bitmap.PixelHeight -ne $size) {
        throw "Incorrect frame dimensions for $size"
    }
    $encoder = [Windows.Media.Imaging.PngBitmapEncoder]::new()
    $encoder.Frames.Add([Windows.Media.Imaging.BitmapFrame]::Create($bitmap))
    $frame = [IO.MemoryStream]::new()
    try {
        $encoder.Save($frame)
        $frames.Add($frame.ToArray())
    } finally { $frame.Dispose() }
}
$stream = [IO.MemoryStream]::new()
$writer = [IO.BinaryWriter]::new($stream)
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$sizes.Count)
    $offset = 6 + 16 * $sizes.Count
    for ($i = 0; $i -lt $sizes.Count; ++$i) {
        # Width/height zero in the icon directory encodes a 256-pixel frame.
        $edge = [byte]($sizes[$i] % 256)
        $writer.Write([byte[]]@($edge,$edge,0,0))
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]$frames[$i].Length)
        $writer.Write([uint32]$offset)
        $offset += $frames[$i].Length
    }
    foreach ($frame in $frames) { $writer.Write([byte[]]$frame) }
    $writer.Flush()
    [IO.File]::WriteAllBytes($target, $stream.ToArray())
    Write-Output "Wrote $($sizes.Count) PNG frames to $target"
} finally {
    $writer.Dispose()
    $stream.Dispose()
}
