# Gran Turismo 5: boot to the main menu with milestone-timed presses
# (milestone.ps1, $GT5BootHold), idle there -Settle seconds with a window shot
# every -Gap seconds, and summarise the frame rate.
#   scripts\test\gt5boot.ps1 -Tag t [-Settle 60] [-Gap 10] [-Fresh] [-FreshSave] NAME=VALUE ...
#   -Fresh: first-boot install state (scripts\test\gt5_reset.py), so the
#   install prompts run; -FreshSave also removes the save (GT5 creates it).
#   -Movie: no presses; shots start at installed00.dat instead of the menu,
#   so they cover the logos and the opening movie of an installed boot.
#   -Route carlist|grid|race: drive on to the car list ($GT5CarListHold), the
#   race's grid screen ($GT5GridHold) or into the race ($GT5RaceHold); a
#   PAD_HOLD=... argument still overrides.
#   -ShotsFrom <milestone>: start the shots there instead (grid: RaceLoad,
#   race: RaceStart).
#   -FrameTest (with -Route race): hold Cross (throttle) from RaceStart, log
#   every presented frame (GT5P_FRAME_LOG) and report frames, mean FPS,
#   median/p99/max interval, late (>20 ms) share and FIFO walk ms/frame over
#   the -Settle window after -SampleDelay s (default 20), to
#   scratch\pv\<t>.frames.txt. -Cpu adds per-thread CPU over the window.
#   Each screen milestone reached is printed with its time after the menu.
#   -Track <n> / -Car <n> (with -Route race): Rights on the track list / car
#   list (Get-GT5RaceRoute; -Track 6 is Eiger Nordwand). -Tab <n>: the track
#   list tab first (2 = City; -Tab 2 alone is Rome). Check the shots.
#   -AiDriver (with -Route race): the game's own AI drives the car
#   (GT5P_AI_DRIVER=2), so it stays with the other cars; it ignores
#   -FrameTest's held throttle. -Monza does this by itself, and
#   GT5P_AI_DRIVER=0 gives the old lone car. Compare only runs that both use it,
#   or both do not: builds before 2026-12-23 have no AI driver.
#   -Exe <path>: run another build of gt5.exe (default build\gt5.exe), e.g.
#   build_pgo_use\gt5.exe (scripts\pgo\pgo.py).
#   -ExtraHold "<presses>": appended to the PAD_HOLD script (e.g. a camera
#   change: "@RaceStart+3000-3200:TRIANGLE").
#   -Monza: the full-field slow stretch after a Monza start (progress-gt5.md,
#   2026-11-26): -Route race -Tab 1 -Track 2 -Car 37 -FrameTest, sampled from
#   2 s after RaceStart for 30 s (any of those given explicitly wins), with
#   GT5P_PRESENT_PROF, RSX_DRAWPROF and RSX_REPLAYPROF on. Besides the frame
#   test it averages their lines printed inside the window (recording stages,
#   replay stages, same-pipeline runs, walk/GPU) into scratch\pv\<t>.prof.txt.
#   Pass GT5P_PRESENT_PROF=0 RSX_DRAWPROF=0 RSX_REPLAYPROF=0 to disable those
#   profilers; the runner unsets them because the engine tests their presence.
#   -> scratch\pv\<t>.out/.err, <t>.menu<N>.png
#   -Route replay -ReplayFixture <private.json>: boot GT Mode, verify the
#   selected replay, Play, Select once for bumper view. Restores only pinned
#   saves/replays in a marked isolated root. -SampleDelay/-Settle are replay
#   clock seconds; no throttle or PrintWindow shots. See docs/replay-benchmark.md.
[CmdletBinding(PositionalBinding = $false)]
param([string]$Tag = "gt5", [int]$Settle = 60, [int]$Gap = 10, [switch]$Fresh, [switch]$FreshSave, [switch]$Movie,
      [ValidateSet("menu", "carlist", "grid", "race", "replay")][string]$Route = "menu", [string]$ShotsFrom = "",
      [switch]$FrameTest, [int]$SampleDelay = 20, [switch]$Cpu, [string]$ExtraHold = "", [string]$Exe = "",
      [int]$Track = 0, [int]$Car = 0, [int]$Tab = 0, [switch]$Monza, [string]$ReplayFixture = "",
      [switch]$NoFrameStats, [switch]$AiDriver,
      [Parameter(ValueFromRemainingArguments = $true)] $Vars)
if ($Monza) {
    $Route = "race"; $FrameTest = $true
    if (-not $PSBoundParameters.ContainsKey("Tab")) { $Tab = 1 }
    if (-not $PSBoundParameters.ContainsKey("Track")) { $Track = 2 }
    if (-not $PSBoundParameters.ContainsKey("Car")) { $Car = 37 }
    if (-not $PSBoundParameters.ContainsKey("SampleDelay")) { $SampleDelay = 2 }
    if (-not $PSBoundParameters.ContainsKey("Settle")) { $Settle = 30 }
}
. "$PSScriptRoot\milestone.ps1"
if ($Route -eq 'replay') {
    if ($Tag -notmatch '^[a-zA-Z0-9_.-]+$') { throw 'Replay tag must be a plain filename stem.' }
    if ($Fresh -or $FreshSave -or $Movie -or $ExtraHold -or $ShotsFrom) { throw 'Replay route cannot reset saves, play the movie, override its camera, or override its start milestone.' }
    if ($Settle -le 0 -or $SampleDelay -lt 1) { throw 'Replay needs a positive duration and at least 1 s before sampling.' }
    if (-not $PSBoundParameters.ContainsKey('SampleDelay')) { $SampleDelay = 2 }
    . "$PSScriptRoot\gt5replay.ps1"
    $replay = Initialize-GT5Replay $ReplayFixture
}
Add-Type -AssemblyName System.Drawing
if (-not ("WinShot" -as [type])) {
Add-Type @'
using System; using System.Runtime.InteropServices;
public class WinShot { [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; } }
'@ }
if ($Cpu -and -not ("SpuThreadName" -as [type])) {
Add-Type @'
using System; using System.Runtime.InteropServices;
public class SpuThreadName {
 [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint a, bool i, uint id);
 [DllImport("kernel32.dll")] static extern int GetThreadDescription(IntPtr h, out IntPtr p);
 [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32.dll")] static extern IntPtr LocalFree(IntPtr p);
 [DllImport("kernel32.dll")] static extern bool QueryThreadCycleTime(IntPtr h, out ulong c);
 [DllImport("kernel32.dll")] static extern bool QueryProcessCycleTime(IntPtr h, out ulong c);
 // Exact CPU cycles (TSC rate). The times in seconds are charged by the clock tick (1/64 s), whole ticks at a time.
 public static double Cycles(uint id) { IntPtr h=OpenThread(0x0800,false,id); ulong c=0; if(h!=IntPtr.Zero){ QueryThreadCycleTime(h,out c); CloseHandle(h); } return c; }
 public static double ProcCycles(IntPtr h) { ulong c=0; QueryProcessCycleTime(h,out c); return c; }
 public static string Get(uint id) { IntPtr h=OpenThread(0x0800,false,id), p=IntPtr.Zero;
  if(h==IntPtr.Zero) return "";
  try { return GetThreadDescription(h,out p)>=0 ? Marshal.PtrToStringUni(p) : ""; }
  finally { if(p!=IntPtr.Zero) LocalFree(p); CloseHandle(h); }
 }
}
'@ }
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$dir = "$root\scratch\pv"; New-Item -ItemType Directory -Force $dir | Out-Null
$set = @{ GT5P_NO_SETTINGS = "1"; GT5P_MOUSE_POINTER = "0"; GT5P_DISC_SHADERS = "0"; FS_HIDE = "grim/file/contents"; PS3_VERBOSE = "0"; GT5P_PROFVIEW = "0";
          PAD_MILESTONE_FILES = $GT5MilestoneFiles; PAD_HOLD = $GT5BootHold }
if ($Route -eq "carlist") { $set.PAD_HOLD = $GT5CarListHold }
if ($Route -eq "grid") { $set.PAD_HOLD = $GT5GridHold; if (-not $ShotsFrom) { $ShotsFrom = "RaceLoad" } }
if ($Route -eq "race") { $set.PAD_HOLD = Get-GT5RaceRoute $Track $Car $Tab; if (-not $ShotsFrom) { $ShotsFrom = "RaceStart" } }
if ($Route -eq 'replay') {
    $padFile = Join-Path $dir ("$Tag.replay-pad-" + [guid]::NewGuid().ToString('N') + '.txt')
    $set.GT5P_ROOT = $replay.run_root; $set.PS3_VFS_ROOT = $replay.run_root
    $set.GT5P_GAME_DIR = $replay.game_dir; $set.RSX_SHADER_CACHE = $replay.shader_cache
    $set.PAD_FILE = $padFile; $set.PAD_HOLD_MERGE = '0'
    $set.PAD_HOLD = Get-GT5ReplayRoute ([int]$replay.row)
    $set.PAD_MILESTONE_FILES += ",ReplayTheater=9/QR/Z0,ReplayDetails=9/KZ/MU,ReplaySelected=replay/$($replay.replay_file),ReplayLoad=9/P5/CU"
    $ShotsFrom = 'RaceStart'
}
if ($Movie) { $set.Remove("PAD_HOLD") }
if ($FrameTest) {
    $set.GT5P_FRAME_LOG = "$dir\$Tag.frames.csv"
    if ($Route -ne 'replay') { $set.PAD_HOLD += ",@RaceStart+1000-900000:CROSS" }
}
if ($AiDriver -or $Monza) { $set.GT5P_AI_DRIVER = "2" }
if ($ExtraHold) { $set.PAD_HOLD += ",$ExtraHold" }
if ($Monza) { $set.GT5P_PRESENT_PROF = "1"; $set.RSX_DRAWPROF = "1"; $set.RSX_REPLAYPROF = "1" }
foreach ($v in $Vars) {
    if (-not $v) { continue }; $k, $val = "$v" -split "=", 2
    if ($Route -eq 'replay' -and $k -in @('PAD_HOLD','PAD_FILE','PAD_SCRIPT','PAD_AUTOPRESS','PAD_STICK','PAD_CLOCK','PAD_MILESTONE_FILES','PAD_HOLD_MERGE','GT5P_ROOT','PS3_VFS_ROOT','GT5P_GAME_DIR','GT5P_NO_SETTINGS')) {
        throw "Replay input/fixture overrides are refused: $k"
    }
    $set[$k] = $val
}
# These legacy diagnostics enable on getenv() presence, including value "0".
# An explicit zero must remove the inherited variable as well as -Monza's
# default, so the child genuinely runs without per-draw profiling.
foreach ($k in @("GT5P_NO_SETTINGS", "GT5P_PRESENT_PROF", "RSX_DRAWPROF", "RSX_REPLAYPROF")) {
    if ($set.ContainsKey($k) -and $set[$k] -eq "0") {
        $set.Remove($k)
        Remove-Item "Env:$k" -ErrorAction SilentlyContinue
    }
}
$p = $null
$replayClock = $null; $clockRows = New-Object 'System.Collections.Generic.List[string]'
function Stop-GT5 {
    # Only this script's child belongs to us. Another test session may be
    # waiting to launch; never stop its game during startup or cleanup.
    if ($p -and -not $p.HasExited) {
        Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
        $p.WaitForExit(10000) | Out-Null
    }
}
try {
if ($Route -eq 'replay') {
    # No inherited scripted input may add throttle, speed, or camera changes.
    foreach ($k in @('PAD_SCRIPT','PAD_AUTOPRESS','PAD_STICK','PAD_CLOCK')) { Remove-Item "Env:$k" -ErrorAction SilentlyContinue }
    Set-Content -LiteralPath $padFile -Value '' -Encoding ascii
}
if ($Fresh -or $FreshSave) {
    $a = @("$PSScriptRoot\gt5_reset.py"); if ($FreshSave) { $a += "--save" }
    & "$root\.venv\Scripts\python.exe" @a
}
foreach ($k in $set.Keys) { Set-Item "Env:$k" $set[$k] }
if (-not $Exe) { $Exe = "$root\build\gt5.exe" }
while ($other = @(Get-Process gt5, gt5_211 -ErrorAction SilentlyContinue)) {
    "waiting for gt5.exe pid $(($other | ForEach-Object { $_.Id }) -join ', ')"
    Start-Sleep -Seconds 2
}
$p = Start-Process -FilePath $Exe -WorkingDirectory $root -PassThru `
    -RedirectStandardOutput "$dir\$Tag.out" -RedirectStandardError "$dir\$Tag.err"
foreach ($k in $set.Keys) { Remove-Item "Env:$k" -ErrorAction SilentlyContinue }
$tl = New-LogTail "$dir\$Tag.out"
# GT5BOOT_MENU_LIMIT=<s>: a longer wait for the menu, e.g. a first-start disc shader pass.
$limit = if ($env:GT5BOOT_MENU_LIMIT) { [int]$env:GT5BOOT_MENU_LIMIT } elseif ($Fresh -or $FreshSave) { 600 } else { 240 }
$ms = if ($Movie) { "installed00.dat" } else { "MusicDecode" }
$tm = Wait-Milestone $p $tl $ms $limit
if ($Route -ne 'menu' -or $FrameTest -or $ShotsFrom -in @('TrackList', 'CarList', 'RaceLoad', 'RaceGrid', 'RaceStart')) {
    Assert-GT5DiscOpen $tl.Text
}
if ($Route -eq 'replay') {
    if ($tm -lt 0) { throw 'MusicDecode was not reached.' }
    $nav = Invoke-GT5ReplayNav $p $tl $padFile ([int]$replay.row) -TimeoutSec $limit
    $nav | ForEach-Object { "route $($_.Anchor)+$($_.At) $($_.Button): issued +$($_.IssuedMs) ms, admitted in $($_.AdmitMs) ms" }
    if ((Wait-Milestone $p $tl 'ReplayDetails' 20) -lt 0) { throw 'Replay details were not reached.' }
    Read-LogTail $tl | Out-Null
    $selected = [regex]::Match($tl.Text, '\[milestone\] ReplaySelected at (\d+) ms')
    $details = [regex]::Match($tl.Text, '\[milestone\] ReplayDetails at (\d+) ms')
    if (-not $selected.Success -or -not $details.Success -or
        [Math]::Abs([long]$selected.Groups[1].Value - [long]$details.Groups[1].Value) -gt 1000) {
        throw 'Expected replay was not read while opening these details; Play was not pressed.'
    }
    Start-Sleep -Seconds 3
    Send-GT5PadCommand $p $tl $padFile 'LEFT' | Out-Null # Close -> Play
    Start-Sleep -Milliseconds 1000
    Send-GT5PadCommand $p $tl $padFile 'CROSS' | Out-Null
    if ((Wait-Milestone $p $tl 'ReplayLoad' 30) -lt 0) { throw 'Replay Play did not begin loading.' }
}
$failOn = if ($Route -in @('carlist','grid','race')) { "GTLife" } else { "" }
if ($tm -lt 0) { "$ms not reached (log: $dir\$Tag.out)" }
elseif ($ShotsFrom -and ($t2 = Wait-Milestone $p $tl $ShotsFrom $limit -FailOn $failOn) -lt 0) {
    if ($Route -eq 'replay') { throw 'Replay RaceStart was not reached.' }
    if ($t2 -eq -2) { "route missed Arcade: GT Life opened (log: $dir\$Tag.out)" } else { "$ShotsFrom not reached (log: $dir\$Tag.out)" }
}
else {
    "$ms at $tm s"; if ($ShotsFrom) { "$ShotsFrom $t2 s after that" }
    if ($Route -eq 'replay') {
        $replayClock = Open-GT5ReplayClock $p $tl
        if ($replayClock.Read() -gt 500) { throw 'Replay onset was missed; refusing a shifted sample.' }
        $cameraClock = Wait-GT5ReplayClock $p $replayClock 100
        if (([IO.File]::ReadAllText($padFile)).Trim() -ne '') { throw 'Route command file not empty before Select.' }
        Set-Content -LiteralPath $padFile -Value '0x0001 4' -Encoding ascii # exactly one Select
        $clockStart = Wait-GT5ReplayClock $p $replayClock ($SampleDelay * 1000)
        if ($clockStart -gt $SampleDelay * 1000 + 150) { throw 'Replay sample start was missed.' }
        Read-LogTail $tl | Out-Null
        if ([regex]::Matches($tl.Text, '\[cellPad\] PAD_FILE press 0x0001').Count -ne 1) { throw 'Replay did not consume exactly one Select command.' }
    } elseif ($FrameTest) { Start-Sleep -Seconds $SampleDelay }
    if ($Route -eq 'replay') {
        # Read again after log/Select verification; bracket the CPU window with
        # actual clock observations rather than assigning an older reading to it.
        $clockBeforeCpu = $replayClock.Read()
        if ($clockBeforeCpu -lt $clockStart) { throw 'Replay clock reset before CPU sampling.' }
        $clockStart = $clockBeforeCpu
        if ($clockStart -gt $SampleDelay * 1000 + 150) { throw 'Replay sample start was missed.' }
        $clockRows.Add('unix_ms,replay_ms')
        $clockRows.Add("$([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()),$clockStart")
    }
    $tS0 = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
    $errLine0 = if ($Monza) { @(Get-Content "$dir\$Tag.err" -ErrorAction SilentlyContinue).Count } else { 0 }
    if ($Cpu) {
        $p.Refresh(); $cyc0 = [SpuThreadName]::ProcCycles($p.Handle); $cpu0 = $p.TotalProcessorTime.TotalSeconds; $krn0 = $p.PrivilegedProcessorTime.TotalSeconds
        if ($Route -eq 'replay') { $tS0 = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() }
        $thr0 = @{}; $thrK0 = @{}; $thrC0 = @{}
        foreach ($t in $p.Threads) { $thrC0[$t.Id] = [SpuThreadName]::Cycles($t.Id) }
        foreach ($t in $p.Threads) { $thr0[$t.Id] = $t.TotalProcessorTime.TotalSeconds; $thrK0[$t.Id] = $t.PrivilegedProcessorTime.TotalSeconds }
    }
    $sw = [Diagnostics.Stopwatch]::StartNew(); $i = 0
    if ($Route -eq 'replay') {
        $clockEnd = $clockStart
        while ($clockEnd -lt ($SampleDelay + $Settle) * 1000) {
            if ($sw.Elapsed.TotalSeconds -gt [Math]::Max(120, $Settle * 4)) { throw 'Replay clock stalled during sampling.' }
            Start-Sleep -Milliseconds 50; $p.Refresh()
            if ($p.HasExited) { throw 'Engine exited during replay sampling.' }
            $next = $replayClock.Read()
            if ($next -lt $clockEnd -or $next -gt 900000) { throw 'Replay clock reset during sampling.' }
            $clockEnd = $next
            $clockRows.Add("$([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()),$clockEnd")
        }
        if ($clockEnd -gt ($SampleDelay + $Settle) * 1000 + 150) { throw 'Replay sample end was missed.' }
    } else { while ($sw.Elapsed.TotalSeconds -lt $Settle) {
        Start-Sleep -Seconds $Gap; $i++
        $p.Refresh(); if ($p.HasExited) { "exited"; break }
        $h = $p.MainWindowHandle; if ($h -eq 0) { continue }
        $r = New-Object WinShot+RECT; [WinShot]::GetClientRect($h, [ref]$r) | Out-Null
        $bmp = New-Object System.Drawing.Bitmap ([Math]::Max($r.R, 16)), ([Math]::Max($r.B, 16))
        $g = [System.Drawing.Graphics]::FromImage($bmp); $dc = $g.GetHdc()
        [WinShot]::PrintWindow($h, $dc, 3) | Out-Null; $g.ReleaseHdc($dc); $g.Dispose()
        $bmp.Save("$dir\$Tag.menu$i.png"); $bmp.Dispose()
    } }
    $tS1 = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
    $errLine1 = if ($Monza) { @(Get-Content "$dir\$Tag.err" -ErrorAction SilentlyContinue).Count } else { 0 }
    if ($Cpu -and -not $p.HasExited) {
        $p.Refresh(); $cyc1 = [SpuThreadName]::ProcCycles($p.Handle); $cpu1 = $p.TotalProcessorTime.TotalSeconds; $krn1 = $p.PrivilegedProcessorTime.TotalSeconds
        if ($Route -eq 'replay') { $tS1 = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() }
        $span = ($tS1 - $tS0) / 1000.0
        if ($Route -eq 'replay') {
            # The loop's final clock row can precede tS1 by a millisecond.
            # Take a real trailing observation after the CPU read, before slow
            # per-thread formatting. Keep the requested stop reading unchanged.
            $clockAfterCpu = $replayClock.Read()
            if ($clockAfterCpu -lt $clockEnd -or $clockAfterCpu -gt 900000) { throw 'Replay clock reset after CPU sampling.' }
            $clockRows.Add("$([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()),$clockAfterCpu")
        }
        $rows = foreach ($t in $p.Threads) { $d = $t.TotalProcessorTime.TotalSeconds - [double]$thr0[$t.Id]
            # KernelPct: share of this thread's CPU spent in the kernel (waits, wakes, syscalls).
            $k = $t.PrivilegedProcessorTime.TotalSeconds - [double]$thrK0[$t.Id]
            if ($d -gt 0.02 * $span) { [pscustomobject]@{ Tid = $t.Id; PctCore = (100 * $d / $span); CpuSeconds = $d; Mcycles = [Math]::Round(([SpuThreadName]::Cycles($t.Id) - [double]$thrC0[$t.Id]) / 1e6); KernelPct = [Math]::Round(100 * $k / $d, 1); Name = [SpuThreadName]::Get($t.Id) } } }
        [ordered]@{ sample_start_ms=$tS0; sample_end_ms=$tS1; seconds=$span;
            process_cpu_seconds=($cpu1-$cpu0); process_kernel_seconds=($krn1-$krn0); process_mcycles=(($cyc1-$cyc0)/1e6); threads=@($rows) } |
            ConvertTo-Json -Depth 5 | Set-Content "$dir\$Tag.cpu.json"
        $rep = "process {0:N2} cores over {1:N0} s, {2:N2} of them in the kernel; {3:N0} Mcycles/s`n" -f (($cpu1 - $cpu0) / $span), $span, (($krn1 - $krn0) / $span), (($cyc1 - $cyc0) / 1e6 / $span)
        $rep += ($rows | Sort-Object PctCore -Descending | Select-Object -First 20 | Format-Table -AutoSize | Out-String)
        $rep | Set-Content "$dir\$Tag.cpu.txt"; $rep
    }
    if ($Route -eq 'replay') {
        $replayPath = Join-Path $replay.run_root "gamedata\dev_hdd0\game\BCUS98114\USRDIR\replay\$($replay.replay_file)"
        if ((Get-FileHash -LiteralPath $replayPath -Algorithm SHA256).Hash -ne $replay.replay_sha256) { throw 'Replay file changed during the run.' }
        $wall = ($tS1 - $tS0) / 1000.0; $sim = ($clockEnd - $clockStart) / 1000.0
        [ordered]@{ fixture_sha256=$replay.manifest_sha256; replay_sha256=$replay.replay_sha256;
            target=$replay.target; row=$replay.row; camera='bumper'; select_count=1; select_clock_ms=$cameraClock;
            exe_sha256=(Get-FileHash -LiteralPath $Exe -Algorithm SHA256).Hash;
            sample_start_ms=$tS0; sample_end_ms=$tS1; replay_start_ms=$clockStart; replay_end_ms=$clockEnd;
            wall_seconds=$wall; replay_seconds=$sim; clock_ratio=($sim/$wall);
            process_cpu_per_sim_second=$(if ($Cpu) { ($cpu1-$cpu0)/$sim } else { $null })
        } | ConvertTo-Json | Set-Content "$dir\$Tag.replay.json"
        'Replay: {0:N3}-{1:N3} s, {2:N4}x clock/wall, bumper view' -f ($clockStart/1000.0), ($clockEnd/1000.0), ($sim/$wall)
    }
    # -NoFrameStats: the caller scores the run itself (release_gate.py soaks;
    # a 2-hour race has ~430,000 frames).
    if ($FrameTest -and -not $NoFrameStats) {
        Start-Sleep -Milliseconds 1500
        $frl = New-Object 'System.Collections.Generic.List[double[]]'
        # The game may still hold the file open for writing: share it.
        $fs = New-Object IO.FileStream("$dir\$Tag.frames.csv", [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
        $rd = New-Object IO.StreamReader($fs)
        try { while ($null -ne ($ln = $rd.ReadLine())) {
            $c = $ln -split ","; if ($c.Count -ne 3) { continue }
            $v = [double[]]$c; if ($v[0] -ge $tS0 -and $v[0] -le $tS1) { $frl.Add($v) } } } finally { $rd.Dispose() }
        $fr = $frl.ToArray()
        $ivl = New-Object 'System.Collections.Generic.List[double]'
        for ($k = 1; $k -lt $fr.Count; $k++) { $ivl.Add($fr[$k][0] - $fr[$k - 1][0]) }
        $iv = $ivl.ToArray()
        if ($iv.Count -gt 10) {
            $sorted = $iv | Sort-Object
            $pct = { param($q) $sorted[[Math]::Min($sorted.Count - 1, [int]($q * $sorted.Count))] }
            $late = @($iv | Where-Object { $_ -gt 20 }).Count
            $walk = ($fr | ForEach-Object { $_[1] } | Measure-Object -Average).Average
            $walkCpu = ($fr | ForEach-Object { $_[2] } | Measure-Object -Average).Average
            $span = ($fr[-1][0] - $fr[0][0]) / 1000.0
            $txt = "frames {0} over {1:N1} s: {2:N1} FPS; interval median {3:N1} ms, p99 {4:N1} ms, max {5:N1} ms; late (>20 ms) {6:N1}%; walk {7:N2} ms/frame (cpu {8:N2})" -f `
                $fr.Count, $span, (($fr.Count - 1) / $span), (& $pct 0.5), (& $pct 0.99), $sorted[-1], (100.0 * $late / $iv.Count), $walk, $walkCpu
            $txt | Set-Content "$dir\$Tag.frames.txt"; "FrameTest: $txt"
            [ordered]@{
                tag = $Tag; route = $Route; exe = $Exe
                sample_start_ms = $tS0; sample_end_ms = $tS1
                frames = $fr.Count; seconds = $span; fps = (($fr.Count - 1) / $span)
                median_ms = (& $pct 0.5); p99_ms = (& $pct 0.99); max_ms = $sorted[-1]
                late_percent = (100.0 * $late / $iv.Count); walk_ms = $walk; walk_cpu_ms = $walkCpu
                spu_dma_fast = $set.SPU_DMA_FAST; ps3_verbose = $set.PS3_VERBOSE
            } | ConvertTo-Json | Set-Content "$dir\$Tag.frames.json"
        } else { "FrameTest: too few frames in the window ($($fr.Count))" }
    }
    if ($Monza -and -not $NoFrameStats) {
        # The 5 s profiler lines printed between the window's start and end.
        $lines = @(Get-Content "$dir\$Tag.err" -ErrorAction SilentlyContinue)
        $last = [Math]::Min($errLine1, $lines.Count) - 1
        $win = if ($last -ge $errLine0) { @($lines[$errLine0..$last]) } else { @() }
        function Get-ProfAvg([string[]]$rows, [string]$pattern) {
            $sum = [ordered]@{}; $n = 0
            foreach ($r in $rows) {
                $n++
                foreach ($m in [regex]::Matches($r, $pattern)) {
                    $k = $m.Groups['k'].Value; $sum[$k] = [double]$sum[$k] + [double]$m.Groups['v'].Value
                }
            }
            if ($n -eq 0) { return "no lines in the window" }
            "($n lines) " + (($sum.Keys | ForEach-Object { "{0} {1:N2}" -f $_, ($sum[$_] / $n) }) -join ", ")
        }
        $dp = @($win | Where-Object { $_ -like '`[drawprof`]*' })
        $rp = @($win | Where-Object { $_ -like '`[replayprof`]*' })
        $pt = @($win | Where-Object { $_ -like '`[present-thread`] 5 s:*' })
        $pp = @($win | Where-Object { $_ -like '`[present-prof`]*' })
        $rpStages = @($rp | ForEach-Object { ($_ -split '\|')[0] })
        $prof = @(
            "recording stages, ms/frame: " + (Get-ProfAvg $dp '(?<k>[a-z_]+) (?<v>[\d.]+) ms \(')
            "replay stages, ms/frame: " + (Get-ProfAvg $rpStages '(?<k>[a-z]+) (?<v>[\d.]+)')
            "replay counts per frame: " + (Get-ProfAvg $rp '(?<v>[\d.]+) (?<k>draws|pipeline changes|target switches)')
            "draws per frame in same-pipeline runs of length: " + (Get-ProfAvg $rp '(?<k>1|2-3|4-7|8-15|16-63|64\+): [\d.]+/(?<v>[\d.]+)')
            "present thread, ms/frame: " + (Get-ProfAvg $pt '(?<k>replay) (?<v>[\d.]+) ms|waited (?<v>[\d.]+) ms (?<k>for it)|(?<v>[\d.]+) ms (?<k>for the GPU)|\((?<v>[\d.]+) (?<k>KiB)\)')
            "present loop, s per 5 s (gpu ms/frame): " + (Get-ProfAvg $pp '(?<k>fifo|present|pump) (?<v>[\d.]+)s|gpu (?<v>[\d.]+) ms (?<k>avg)')
        )
        $prof | Set-Content "$dir\$Tag.prof.txt"
        $prof | ForEach-Object { "Monza: $_" }
    }
}
} finally {
    Stop-GT5
    if ($replayClock) { $replayClock.Dispose() }
    if ($Route -eq 'replay') {
        if ($clockRows.Count) { $clockRows | Set-Content "$dir\$Tag.clock.csv" }
        Remove-GT5ReplayInput $padFile
    }
}
# Screen milestones, in seconds after the menu (MusicDecode).
$mt = @{}; Select-String -Path "$dir\$Tag.out" -Pattern '^\[milestone\] (\S+) at (\d+) ms' |
    ForEach-Object { $mt[$_.Matches[0].Groups[1].Value] = [int]$_.Matches[0].Groups[2].Value }
if ($mt.MusicDecode) {
    ($mt.GetEnumerator() | Where-Object { $_.Value -gt $mt.MusicDecode } | Sort-Object Value |
        ForEach-Object { "{0} +{1:N1}" -f $_.Key, (($_.Value - $mt.MusicDecode) / 1000) }) -join ", "
}
# Frames per 5 s from the present thread, oldest first.
$f = Select-String -Path "$dir\$Tag.err" -Pattern 'present-thread\] 5 s: (\d+) frames' |
     ForEach-Object { $_.Matches[0].Groups[1].Value }
"frames per 5 s: $($f -join ' ')"
