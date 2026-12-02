<#
.SYNOPSIS
  A short, bounded Windows scheduler + CPU-sample + GPU trace (WPR) of a running GT5 replay or race, between two
  readings of its clock. Needs an ELEVATED PowerShell (kernel providers, SeSystemProfilePrivilege).

.DESCRIPTION
  Start this elevated FIRST, then start the measured route from a normal (not elevated) shell, so the game runs as
  in the unobserved runs. This script:
    1. refuses without elevation; refuses if any WPR recording, a session with this instance name, or the
       NT Kernel Logger is already active. It never stops or cancels a session it did not start.
    2. refuses if -Log already exists (a stale log could carry an old VM base); waits for a gt5.exe started from
       -Exe after this script began, and reads "VM initialised (base=...)" from -Log, the runner's STDOUT file
       (scratch\pv\<tag>.out), only once it has been written after that process started.
    3. arms only at the replay's onset, as gt5boot.ps1 does: waits for -ArmPattern (default the RaceStart milestone)
       in -Log, then needs a first clock reading <= ArmMaxMs (2000; the log is flushed once a second) and a non-decreasing clock from there. Before
       onset the word holds unrelated values (2026-12-02: 104962 at boot, which started the first trace in boot);
       a missed onset or a clock that goes back before the start refuses with nothing started;
    4. polls the big-endian clock word (01.04: 0x421850BC, guest milliseconds) every 5 ms;
       at clock >= StartMs - LeadMs: wpr -start CPU -start GPU -filemode -recordtempto <Out>\tmp -instancename <unique>
       (wpr -start took 3.9 s there), then marker "gt5-start" with QPC and clock read before and after the marker
       command (its own latency kept). If that marker's clock is already past StartMs the window is incomplete: fail;
    5. at clock >= StopMs: marker "gt5-stop", then wpr -stop <Out>\trace.etl -instancename <unique>;
    6. while recording, cancels ITS OWN instance on: unreadable, reset or out-of-range clock; clock stalled 3 s;
       game exit; more than MaxRecordSeconds wall; temp files over MaxBytes; free space on <Out>'s drive under
       MinFreeGB. Every wpr command's exit status is checked; -instancename is always the last argument.
    7. writes capture.json (exe/map SHA-256, pid, process start, VM base, instance, QPC/clock at each marker,
       ETL size, result).
  WPR's stack collection costs frame rate: compare the traced run's clock and CPU per simulated second with
  untraced runs of the same build before reading absolute numbers.

  Test hooks (no elevation, no real WPR): -WprPath names a stand-in for wpr.exe and -TestClockFile a text file
  holding the clock value; with both, -TestPid replaces the gt5.exe search and the elevation/log checks are skipped.
#>
param(
    [string]$Exe,
    [string]$Log,
    [Parameter(Mandatory)] [string]$Out,
    [uint32]$StartMs = 12000,
    [uint32]$StopMs = 15000,
    [uint32]$LeadMs = 6000,
    [string]$ArmPattern = '^\[milestone\] RaceStart at',
    [uint32]$ArmMaxMs = 2000,
    [string]$ClockEa = '421850BC',
    [int]$WaitSeconds = 300,
    [int]$MaxRecordSeconds = 25,
    [long]$MaxBytes = 4GB,
    [double]$MinFreeGB = 15,
    [string[]]$Profiles = @('CPU', 'GPU'),
    [string]$WprPath = 'wpr.exe',
    [string]$TestClockFile,
    [int]$TestPid = 0
)
$ErrorActionPreference = 'Stop'
$began = Get-Date
$test = [bool]$TestClockFile
if ($test -and ($WprPath -eq 'wpr.exe' -or -not $TestPid)) { throw 'Test hooks need -WprPath (a stand-in) and -TestPid.' }
$instance = 'gt5diag-' + [guid]::NewGuid().ToString('N').Substring(0, 12)

function Invoke-Wpr([string[]]$WprArgs) {
    $o = (& $WprPath @WprArgs -instancename $instance 2>&1) -join "`n"
    [pscustomobject]@{ code = $LASTEXITCODE; text = $o }
}

if (-not $test) {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    if (-not ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Not elevated: the kernel scheduler and CPU-sample providers need an elevated session. Nothing was started.'
    }
    if (-not $Exe -or -not $Log) { throw '-Exe and -Log are required.' }
    $status = (& $WprPath -status 2>&1) -join "`n"
    if ($status -notmatch 'WPR is not recording') { throw "A WPR recording is already active; not touching it:`n$status" }
    $ets = (& logman query -ets 2>&1) -join "`n"
    if ($ets -match 'NT Kernel Logger') { throw "The NT Kernel Logger is in use by another tool; not touching it:`n$ets" }
    if (Test-Path -LiteralPath $Log) { throw "$Log already exists: start this script before the run, with a fresh tag." }
    $Exe = (Resolve-Path -LiteralPath $Exe).Path
}
if ($StopMs -le $StartMs -or $StopMs - $StartMs -gt 10000) { throw 'StopMs must be after StartMs and at most 10 s later.' }
if ($LeadMs -ge $StartMs) { throw 'LeadMs must be below StartMs.' }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$etl = Join-Path $Out 'trace.etl'; $tmp = Join-Path $Out 'tmp'
if (Test-Path -LiteralPath $etl) { throw "$etl already exists" }
New-Item -ItemType Directory -Force -Path $tmp | Out-Null
$drive = (Get-Item -LiteralPath $Out).PSDrive
function Get-FreeGB { [math]::Round((Get-PSDrive $drive.Name).Free / 1GB, 2) }
if ((Get-FreeGB) -lt $MinFreeGB + 2) { throw "Under $($MinFreeGB + 2) GB free on $($drive.Name):" }

if (-not ('EtwClock' -as [type])) {
    Add-Type @'
using System; using System.ComponentModel; using System.Runtime.InteropServices;
public sealed class EtwClock : IDisposable {
 [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr OpenProcess(uint a,bool i,int p);
 [DllImport("kernel32.dll", SetLastError=true)] static extern bool ReadProcessMemory(IntPtr p,IntPtr a,byte[] b,UIntPtr n,out UIntPtr r);
 [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32.dll")] static extern bool QueryPerformanceCounter(out long c);
 [DllImport("kernel32.dll")] public static extern bool QueryPerformanceFrequency(out long f);
 IntPtr h; IntPtr a; byte[] b = new byte[4];
 public EtwClock(int pid, long addr) { h = OpenProcess(0x410, false, pid); if (h == IntPtr.Zero) throw new Win32Exception(); a = new IntPtr(addr); }
 public long Read() { UIntPtr got; if (!ReadProcessMemory(h, a, b, new UIntPtr(4), out got) || got.ToUInt64() != 4) return -1;
  return ((long)b[0] << 24) | ((long)b[1] << 16) | ((long)b[2] << 8) | b[3]; }
 public void Dispose() { if (h != IntPtr.Zero) { CloseHandle(h); h = IntPtr.Zero; } }
 public static long Qpc() { long c; QueryPerformanceCounter(out c); return c; }
}
'@
}
[long]$freq = 0; [EtwClock]::QueryPerformanceFrequency([ref]$freq) | Out-Null

$deadline = $began.AddSeconds($WaitSeconds)
$proc = $null
if ($test) { $proc = Get-Process -Id $TestPid }
if (-not $test) { Write-Host "Waiting for a fresh game process: $Exe (start the replay from the normal session)." }
while (-not $proc) {
    if ((Get-Date) -gt $deadline) { throw 'gt5.exe from -Exe did not start in time.' }
    $proc = Get-Process gt5 -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -eq $Exe -and $_.StartTime -ge $began } | Select-Object -First 1
    if (-not $proc) { Start-Sleep -Milliseconds 200 }
}
$clock = $null; $base = 0
if (-not $test) {
    while (-not $base) {
        if ($proc.HasExited -or (Get-Date) -gt $deadline) { throw 'Game exited or no VM base in the log in time.' }
        if ((Test-Path -LiteralPath $Log) -and (Get-Item -LiteralPath $Log).LastWriteTime -ge $proc.StartTime) {
            $m = Select-String -LiteralPath $Log -Pattern 'VM initialised \(base=([0-9a-fA-F]+)\)' | Select-Object -First 1
            if ($m) { $base = [Convert]::ToInt64($m.Matches[0].Groups[1].Value, 16) }
        }
        if (-not $base) { Start-Sleep -Milliseconds 200 }
    }
    $clock = [EtwClock]::new($proc.Id, $base + [Convert]::ToInt64($ClockEa, 16))
}
# Onset: the arm line must appear in -Log (written after the process started); in test mode only when -Log is given.
if ($Log -and $ArmPattern) {
    if (-not $test) { Write-Host "Waiting for '$ArmPattern' in the log (replay onset)." }
    while ($true) {
        if ($proc.HasExited -or (Get-Date) -gt $deadline) { throw "Game exited or '$ArmPattern' not in the log in time. Nothing was started." }
        if ((Test-Path -LiteralPath $Log) -and (Get-Item -LiteralPath $Log).LastWriteTime -ge $proc.StartTime -and
            (Select-String -LiteralPath $Log -Pattern $ArmPattern -Quiet)) { break }
        Start-Sleep -Milliseconds 50
    }
}
function Read-Clock {
    if ($test) {   # the test writer replaces the file whole; a read can meet the swap, so retry briefly
        for ($i = 0; $i -lt 5; $i++) {
            try { $t = [IO.File]::ReadAllText($TestClockFile).Trim(); if ($t -match '^\d+$') { return [long]$t }; if ($t) { return -1 } } catch {}
            Start-Sleep -Milliseconds 2
        }
        return -1
    }
    return $clock.Read()
}

$rec = [ordered]@{ exe = $Exe; pid = $proc.Id; process_start = $proc.StartTime.ToString('o'); instance = $instance
    vm_base = ('{0:X}' -f $base); clock_ea = $ClockEa; qpc_freq = $freq; start_ms = $StartMs; stop_ms = $StopMs
    profiles = $Profiles; limits = [ordered]@{ max_record_s = $MaxRecordSeconds; max_bytes = $MaxBytes; min_free_gb = $MinFreeGB }
    lead_ms = $LeadMs; arm_pattern = $ArmPattern; arm_max_ms = $ArmMaxMs; markers = @(); result = 'not started' }
if (-not $test) {
    $rec.exe_sha256 = (Get-FileHash -LiteralPath $Exe -Algorithm SHA256).Hash
    $map = [IO.Path]::ChangeExtension($Exe, '.map')
    $rec.map_sha256 = if (Test-Path -LiteralPath $map) { (Get-FileHash -LiteralPath $map -Algorithm SHA256).Hash } else { $null }
}

# Wait for the clock to reach At. While recording ($Rec), any doubtful clock, stall, exit, wall/size/space limit fails.
function Wait-Clock([uint32]$At, [bool]$Recording, [datetime]$RecStart) {
    $last = -1; $since = Get-Date
    if ($Recording -and $rec.markers.Count) { $last = [long]$rec.markers[-1].clock_after }
    if (-not $Recording) {   # onset: the first reading must be the replay's start, not a stale word
        $v = Read-Clock; $rec.arm_clock = $v
        if ($v -lt 0 -or $v -gt $ArmMaxMs) { throw "Replay onset missed or clock not yet the replay's (first reading $v > $ArmMaxMs ms). Nothing was started." }
        $last = $v
    }
    while ($true) {
        if ($proc.HasExited) { throw 'Game exited.' }
        $now = Get-Date
        $v = Read-Clock
        if ($Recording) {
            if ($v -lt 0 -or $v -gt 900000) { throw "Clock unreadable or out of range ($v) while recording." }
            if ($last -ge 0 -and $v -lt $last) { throw "Clock went back ($last -> $v) while recording." }
            if (($now - $RecStart).TotalSeconds -gt $MaxRecordSeconds) { throw "Recording passed $MaxRecordSeconds s wall." }
            if (($now - $since).TotalSeconds -gt 3) { throw 'Clock stalled 3 s while recording.' }
            if ((Get-Random -Maximum 100) -lt 10) {
                $bytes = (Get-ChildItem -LiteralPath $tmp -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum
                if ($bytes -gt $MaxBytes) { throw "Temp trace files reached $bytes bytes." }
                if ((Get-FreeGB) -lt $MinFreeGB) { throw "Free space under $MinFreeGB GB." }
            }
        } else {
            if ($now -gt $deadline) { throw 'Clock never reached the start before the wait limit.' }
            if ($v -lt 0 -or $v -gt 900000 -or $v -lt $last) { throw "Clock unreadable or went back ($last -> $v) before the start. Nothing was started." }
        }
        if ($v -ge $At -and $v -lt 900000) { return }
        if ($v -ne $last) { $last = $v; $since = $now }
        Start-Sleep -Milliseconds 5
    }
}
function Mark([string]$Name, [long]$MinimumClock) {
    $q0 = [EtwClock]::Qpc(); $c0 = Read-Clock
    if ($c0 -lt $MinimumClock -or $c0 -gt 900000) { throw "Clock unreadable or went back before marker $Name ($MinimumClock -> $c0)." }
    $r = Invoke-Wpr @('-marker', $Name)
    $q1 = [EtwClock]::Qpc(); $c1 = Read-Clock
    if ($r.code) { throw "wpr -marker $Name failed ($($r.code)): $($r.text)" }
    if ($c1 -lt $c0 -or $c1 -gt 900000) { throw "Clock unreadable or went back during marker $Name ($c0 -> $c1)." }
    [ordered]@{ name = $Name; qpc_before = $q0; qpc_after = $q1; marker_ms = [math]::Round(($q1 - $q0) * 1000.0 / $freq, 3)
                clock_before = $c0; clock_after = $c1 }
}

$started = $false
try {
    if (-not $test) { Write-Host "Attached to PID $($proc.Id); waiting for guest clock $StartMs ms. Trace instance: $instance" }
    Wait-Clock ($StartMs - $LeadMs) $false (Get-Date)
    $wargs = @(); foreach ($p in $Profiles) { $wargs += @('-start', $p) }
    $rec.wpr_start_qpc_before = [EtwClock]::Qpc(); $rec.wpr_start_clock_before = Read-Clock
    $r = Invoke-Wpr ($wargs + @('-filemode', '-recordtempto', $tmp))
    if ($r.code) { throw "wpr -start failed ($($r.code)): $($r.text)" }
    $started = $true
    $recStart = Get-Date
    $rec.wpr_start_qpc_after = [EtwClock]::Qpc(); $rec.wpr_start_clock_after = Read-Clock
    if ($rec.wpr_start_clock_after -lt $rec.wpr_start_clock_before -or $rec.wpr_start_clock_after -gt 900000) {
        throw "Clock unreadable or went back during WPR startup ($($rec.wpr_start_clock_before) -> $($rec.wpr_start_clock_after))."
    }
    $rec.markers += Mark 'gt5-start' $rec.wpr_start_clock_after
    if ($rec.markers[0].clock_after -gt $StartMs) { throw "Recording began at clock $($rec.markers[0].clock_after) ms, after StartMs ${StartMs}: raise -LeadMs." }
    Wait-Clock $StopMs $true $recStart
    $rec.markers += Mark 'gt5-stop' $StopMs
    $r = Invoke-Wpr @('-stop', $etl, 'gt5 bounded trace')
    if ($r.code) { throw "wpr -stop failed ($($r.code)): $($r.text)" }
    $started = $false
    $rec.wpr_stop_qpc_after = [EtwClock]::Qpc()
    $rec.result = 'ok'
    $rec.etl_bytes = if (Test-Path -LiteralPath $etl) { (Get-Item -LiteralPath $etl).Length } else { 0 }
} catch {
    $rec.result = "failed: $($_.Exception.Message)"
    throw
} finally {
    if ($started) {
        $c = Invoke-Wpr @('-cancel')   # this script's own instance only
        $rec.result += " (own instance cancelled, exit $($c.code))"
    }
    if ($clock) { $clock.Dispose() }
    $rec.free_gb_after = Get-FreeGB
    $rec | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 -LiteralPath (Join-Path $Out 'capture.json')
}
