# .\tools\idle.ps1 -TargetPid 1234 -Seconds 60 -OutputPath idle.json
# Reads a running process. No graphics devices are created or enumerated.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateRange(1, 2147483647)][int]$TargetPid,
    [ValidateRange(1, 3600)][int]$Seconds = 60,
    [Parameter(Mandatory)][string]$OutputPath,
    [switch]$SkipGpu
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$qa = [IO.Path]::GetFullPath((Join-Path (Split-Path -Parent $PSScriptRoot) 'qa'))
$leaf = [IO.Path]::GetFileName($OutputPath)
$destination = Join-Path $qa $leaf
if ($leaf -notmatch '^[\w.-]+\.json$' -or
    ($OutputPath -ne $leaf -and $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputPath) -ne $destination)) {
    throw 'Use a JSON filename within the project qa directory.'
}
foreach ($path in @($qa, $destination)) {
    if ((Test-Path -LiteralPath $path) -and
        ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Report directory and destination must not be links.'
    }
}

# Raw WMI performance classes are independent of localized counter names.
# Query only at the edges of the CPU interval to minimize measurement overhead.
function Read-TargetGpuCounters {
    if ($SkipGpu) { return @{ status = 'skipped'; values = @{} } }
    try {
        $values = @{}
        $prefix = "pid_$($TargetPid)_"
        $options = @{
            ClassName = 'Win32_PerfRawData_GPUPerformanceCounters_GPUEngine'
            Filter = "Name LIKE '$prefix%'"
            Property = 'Name', 'RunningTime', 'Timestamp_Sys100NS'
            OperationTimeoutSec = 5
        }
        foreach ($row in (Get-CimInstance @options)) {
            if ($row.Name.StartsWith($prefix)) { $values[$row.Name] = $row }
        }
        return @{ status = 'ok'; values = $values }
    } catch {
        return @{ status = 'unavailable'; values = @{}; reason = $_.Exception.Message }
    }
}

function Read-PrivateWorkingSet {
    try {
        $row = Get-CimInstance -ClassName Win32_PerfRawData_PerfProc_Process -Filter "IDProcess=$TargetPid" -Property WorkingSetPrivate -OperationTimeoutSec 3
        if ($null -ne $row.WorkingSetPrivate) { return [math]::Round($row.WorkingSetPrivate / 1MB, 3) }
    } catch { return $null }
}

function Compare-TargetGpuCounters($before, $after) {
    $gpu = [ordered]@{
        source = 'Win32_PerfRawData_GPUPerformanceCounters_GPUEngine'
        status = 'ok'
        startInstances = $before.values.Count
        endInstances = $after.values.Count
        engines = @()
        observedActiveLuids = @()
        note = 'Only stable PID/engine pairs are compared. Lack of activity does not establish adapter power state.'
    }
    if ($before.status -ne 'ok' -or $after.status -ne 'ok') {
        $failed = if ($before.status -ne 'ok') { $before } else { $after }
        $gpu.status = $failed.status
        if ($failed.ContainsKey('reason')) { $gpu.reason = $failed.reason }
        return $gpu
    }
    $gpu.engines = @(foreach ($name in ($after.values.Keys | Sort-Object)) {
        if (!$before.values.ContainsKey($name) -or
            $name -notmatch '_luid_0x([a-f0-9]+)_0x([a-f0-9]+)_phys_(\d+)_eng_(\d+)_engtype_(.+)$') { continue }
        $a = $before.values[$name]
        $b = $after.values[$name]
        $ticks = [long]$b.Timestamp_Sys100NS - [long]$a.Timestamp_Sys100NS
        $busy = [long]$b.RunningTime - [long]$a.RunningTime
        if ($ticks -le 0 -or $busy -lt 0) { continue }
        [ordered]@{
            adapterLuid = ($Matches[1].PadLeft(8, '0') + ':' + $Matches[2].PadLeft(8, '0')).ToUpperInvariant()
            physicalIndex = [int]$Matches[3]
            engineIndex = [int]$Matches[4]
            engineType = $Matches[5]
            intervalSeconds = [math]::Round($ticks / 1e7, 6)
            busyMilliseconds = $busy / 1e4
            busyPercent = [math]::Round(100.0 * $busy / $ticks, 6)
        }
    })
    if ($gpu.engines.Count -eq 0) { $gpu.status = 'noComparableInstances' }
    elseif ($gpu.engines.Count -ne $gpu.startInstances -or $gpu.engines.Count -ne $gpu.endInstances) {
        $gpu.status = 'partial'
    }
    $gpu.observedActiveLuids = @($gpu.engines | Where-Object { $_.busyMilliseconds -gt 0 } |
        ForEach-Object { $_.adapterLuid } | Sort-Object -Unique)
    return $gpu
}

$target = Get-Process -Id $TargetPid
$logical = [Environment]::ProcessorCount
$samples = [Collections.Generic.List[object]]::new()
try {
    $identity = $target.StartTime.ToUniversalTime()
    $privateStart = Read-PrivateWorkingSet
    $gpuBefore = Read-TargetGpuCounters
    $start = [datetime]::UtcNow
    $clock = [Diagnostics.Stopwatch]::StartNew()
    for ($i = 0; $i -le $Seconds; ++$i) {
        if ($i -gt 0) {
            $delay = [int][math]::Ceiling(1000 * ($samples[0].elapsedSeconds + $i - $clock.Elapsed.TotalSeconds))
            if ($delay -gt 0) { Start-Sleep -Milliseconds $delay }
        }
        $target.Refresh()
        if ($target.HasExited -or $target.StartTime.ToUniversalTime() -ne $identity) {
            throw 'The target exited during measurement. No report was written.'
        }
        $cpu = $target.TotalProcessorTime.TotalSeconds
        $samples.Add([pscustomobject]@{
            elapsedSeconds = $clock.Elapsed.TotalSeconds
            cpuSeconds = $cpu
            workingSetBytes = $target.WorkingSet64
            privateBytes = $target.PrivateMemorySize64
        })
    }
    $gpuAfter = if ($gpuBefore.status -eq 'ok') { Read-TargetGpuCounters } else { $gpuBefore }
    $privateEnd = Read-PrivateWorkingSet
    if ($target.HasExited) { throw 'Target exited during final GPU measurement.' }
    $elapsed = $samples[-1].elapsedSeconds - $samples[0].elapsedSeconds
    $cpuDelta = $samples[-1].cpuSeconds - $samples[0].cpuSeconds
    $working = $samples | Measure-Object -Property workingSetBytes -Average -Maximum
    $privateBytes = $samples | Measure-Object -Property privateBytes -Average -Maximum
    $report = [ordered]@{
        targetPid = $TargetPid
        process = $target.ProcessName
        processStartedUtc = $identity.ToString('o')
        sampledFromUtc = $start.ToString('o')
        elapsedSeconds = $elapsed
        logicalProcessors = $logical
        cpuSeconds = $cpuDelta
        cpuPercentNormalized = [math]::Round(100.0 * $cpuDelta / ($elapsed * $logical), 6)
        workingSetMeanMiB = [math]::Round($working.Average / 1MB, 3)
        workingSetMaxSampleMiB = [math]::Round($working.Maximum / 1MB, 3)
        privateWorkingSetStartMiB = $privateStart
        privateWorkingSetEndMiB = $privateEnd
        privateBytesMeanMiB = [math]::Round($privateBytes.Average / 1MB, 3)
        privateBytesMaxSampleMiB = [math]::Round($privateBytes.Maximum / 1MB, 3)
        gpu = Compare-TargetGpuCounters $gpuBefore $gpuAfter
        samples = $samples.ToArray()
    }
    [void][IO.Directory]::CreateDirectory($qa)
    [IO.File]::WriteAllText($destination, ($report | ConvertTo-Json -Depth 6), [Text.UTF8Encoding]::new($false))
    Write-Output $destination
} finally {
    $target.Dispose()
}
