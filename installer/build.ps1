param(
    [string]$Compiler,
    [ValidatePattern('^[0-9a-fA-F]{64}$')][string]$ExpectedSha256
)
$ErrorActionPreference = 'Stop'
function Assert-X64Executable([string]$Path) {
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        $reader.BaseStream.Position = 0x3c
        $reader.BaseStream.Position = $reader.ReadUInt32()
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne 0x8664) {
            throw "Expected a Windows x64 executable at $Path."
        }
    } finally {
        $reader.Dispose()
    }
}
$root = Split-Path -Parent $PSScriptRoot
$cmake = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw
if ($cmake -notmatch 'project\(LumaTiles\s+VERSION\s+(\d+\.\d+\.\d+)\s') {
    throw 'Cannot read the LumaTiles project version.'
}
$version = $Matches[1]
$payload = Join-Path $root "artifacts\LumaTiles-v$version-win-x64"
$app = Get-Item -LiteralPath (Join-Path $payload 'LumaTiles.exe')
Assert-X64Executable $app.FullName
if ($app.VersionInfo.ProductName -ne 'LumaTiles' -or $app.VersionInfo.ProductVersion -ne $version) {
    throw "Expected a LumaTiles $version release build."
}
$hash = (Get-FileHash -LiteralPath $app.FullName -Algorithm SHA256).Hash
if ($ExpectedSha256 -and $ExpectedSha256 -ne $hash) { throw 'Unexpected LumaTiles.exe SHA-256.' }
foreach ($name in @('LICENSE', 'third_party\liquid-glass-fidelity.LICENSE')) {
    $original = Join-Path $root $name
    $copy = Join-Path $payload (Split-Path $name -Leaf)
    if ((Get-FileHash -LiteralPath $original).Hash -ne (Get-FileHash -LiteralPath $copy).Hash) {
        throw "Release license differs from $name."
    }
}
if (!$Compiler) {
    $Compiler = (Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source
    if (!$Compiler) {
        foreach ($base in @("$env:LOCALAPPDATA\Programs", "$env:USERPROFILE\AppData\Local\Programs",
                           [Environment]::GetFolderPath('ProgramFilesX86'), $env:ProgramFiles)) {
            $path = Join-Path $base 'Inno Setup 6\ISCC.exe'
            if (Test-Path -LiteralPath $path -PathType Leaf) { $Compiler = $path; break }
        }
    }
}
if (!$Compiler) { throw 'Install Inno Setup 6.7.3 or specify -Compiler with the path to ISCC.exe.' }
Write-Output "LumaTiles.exe SHA-256 $hash"
& $Compiler "/DReleaseVersion=$version" (Join-Path $PSScriptRoot 'LumaTiles.iss')
if ($LASTEXITCODE -ne 0) { throw "ISCC failed with code $LASTEXITCODE." }
$setup = Join-Path $root "artifacts\LumaTiles-v$version-setup-x64.exe"
Assert-X64Executable $setup
Get-FileHash -LiteralPath $setup -Algorithm SHA256
